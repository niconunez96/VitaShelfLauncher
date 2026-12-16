#define _POSIX_C_SOURCE 200809L
#include "native_save_internal.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __vita__
#include <psp2/io/stat.h>
#endif

bool vp_native_error(char *error,size_t cap,const char *message) {
    if (error && cap) (void)snprintf(error,cap,"%s",message);
    return false;
}
bool vp_native_join(char *out,size_t cap,const char *root,const char *tail) {
    size_t n=strlen(root);
    int written=snprintf(out,cap,"%s%s%s",root,n && root[n-1]=='/'?"":"/",tail);
    return written>=0 && (size_t)written<cap;
}
static uint64_t little(const unsigned char *p,unsigned bytes) {
    uint64_t out=0;
    for (unsigned i=0;i<bytes;i++) out|=(uint64_t)p[i]<<(i*8);
    return out;
}
static bool read_at(FILE *file,uint64_t offset,void *out,size_t size) {
    return offset<=LONG_MAX && !fseek(file,(long)offset,SEEK_SET) && fread(out,1,size,file)==size;
}
static bool regular(const char *path,struct stat *st) {
    return vp_native_safe_path(path) && !lstat(path,st) && S_ISREG(st->st_mode) && st->st_size>0;
}
static bool rom_size(const char *path,uint64_t *size) {
    struct stat st;
    if (!vp_native_safe_path(path) || lstat(path,&st) || !S_ISREG(st.st_mode)) return false;
#ifdef __vita__
    /* Match vita_backend.c's 64-bit size query: newlib st_size wraps on
     * multi-gigabyte 3DS images, while the header reads themselves are tiny. */
    SceIoStat info;
    if (sceIoGetstat(path,&info)<0 || info.st_size<=0) return false;
    *size=(uint64_t)info.st_size;
#else
    if (st.st_size<=0) return false;
    *size=(uint64_t)st.st_size;
#endif
    return true;
}
static bool snapshot(const VpNativeSave *native,const char *path) {
    unsigned char header[256]; struct stat st; bool ok=false;
    if (!regular(path,&st) || (unsigned long long)st.st_size>VP_NATIVE_FILE_BYTES) return false;
    FILE *file=fopen(path,"rb"); if (!file) return false;
    if (native->backend==VP_SYNC_BACKEND_DSVITA) {
        if (fread(header,1,11,file)==11 && !memcmp(header,"DSVS",4) && little(header+4,2)==3 &&
            little(header+7,4)<=16U*1024U*1024U && (uint64_t)st.st_size>11+little(header+7,4)) ok=true;
    } else if (native->backend==VP_SYNC_BACKEND_AZAHAR) {
        ok=st.st_size>256 && fread(header,1,256,file)==256 && !memcmp(header,"CST\033",4) &&
            little(header+4,8)==native->title_id;
    }
    if (fclose(file)) ok=false;
    return ok;
}
/* NCCH/NCSD offsets are from Azahar beta-1 ncch_container.h. Only the main
 * partition is used; compressed/installed-title wrappers are not guessed. */
static bool identity(const char *path,VpNativeSave *native) {
    unsigned char header[512],exheader[0x400];
    uint64_t offset=0,extent,content; bool ok=false;
    if (!rom_size(path,&extent) || extent<512) return false;
    FILE *file=fopen(path,"rb"); if (!file) return false;
    if (!read_at(file,0,header,sizeof(header))) goto done;
    if (!memcmp(header+0x100,"NCSD",4)) {
        offset=little(header+0x120,4)*512;
        uint64_t length=little(header+0x124,4)*512;
        if (offset<512 || offset>extent || length<512 || length>extent-offset) goto done;
        extent=length;
        if (!read_at(file,offset,header,sizeof(header))) goto done;
    }
    if (memcmp(header+0x100,"NCCH",4)) goto done;
    content=little(header+0x104,4)*512;
    if (content<512 || content>extent) goto done;
    native->title_id=little(header+0x118,8);
    /* SD application saves only, never system titles, DLC, updates or NAND. */
    if ((native->title_id>>32)!=0x00040000 && (native->title_id>>32)!=0x00040002) goto done;
    ok=true;
    if (!(header[0x18f]&4) || little(header+0x180,4)!=0x400 || content<0x600 ||
        !read_at(file,offset+512,exheader,sizeof(exheader))) goto done;
    /* The extended header must be decrypted and internally consistent. An
     * encrypted exheader can contain plausible numbers, not trustworthy IDs. */
    if (little(exheader+0x200,8)!=native->title_id || little(exheader+0x1c8,8)!=native->title_id) goto done;
    if (exheader[0x24f]>>1) {
        /* ReadExtdataId prefers id0..id5, but explicitly calls it a guess when
         * several are nonzero. Only a unique ID is safe for this two-target API. */
        uint64_t ids[2]={little(exheader+0x240,8),little(exheader+0x230,8)},found=0;
        for (unsigned i=0;i<2;i++) for (int shift=40;shift>=0;shift-=20) {
            uint64_t value=(ids[i]>>shift)&0xfffff;
            if (value && found && value!=found) { native->extdata_id=0; goto done; }
            if (value) found=value;
        }
        native->extdata_id=found;
    } else {
        uint64_t extra=little(exheader+0x230,8);
        /* Normal SD extdata only, not shared/system extdata IDs. */
        if (extra && extra<=0xffffffffULL) native->extdata_id=extra;
    }
done:
    if (fclose(file)) ok=false;
    return ok;
}
static int number_order(const void *a,const void *b) {
    unsigned x=*(const unsigned *)a,y=*(const unsigned *)b;
    return x>y?1:x<y?-1:0;
}
static bool ds_numbers(const char *directory,const char *stem,VpNativeSave *native,
                       VpStatePaths *paths,char *error,size_t cap) {
    unsigned *numbers=calloc(VP_NATIVE_MAX_ENTRIES+1,sizeof(*numbers));
    DIR *dir=NULL; struct dirent *entry; size_t count=0,visited=0,n=strlen(stem); bool ok=false;
    char path[VP_STATE_PATH],file[VP_STATE_PATH];
    if (!numbers) return vp_native_error(error,cap,"Not enough memory for native snapshot list");
    if (!vp_native_safe_path(directory)) goto done;
    dir=opendir(directory);
    if (!dir && errno!=ENOENT) goto done;
    if (dir) for (;;) {
        unsigned number=0; const char *p;
        errno=0; entry=readdir(dir);
        if (!entry) { if (errno) goto done; break; }
        if (++visited>4096) goto done;
        if (strncmp(entry->d_name,stem,n) || entry->d_name[n]!='-') continue;
        p=entry->d_name+n+1;
        if (*p<'1' || *p>'9') continue;
        while (*p>='0' && *p<='9') {
            unsigned digit=(unsigned)(*p++-'0');
            if (number>(UINT_MAX-digit)/10) goto done;
            number=number*10+digit;
        }
        if (strcmp(p,".sav")) continue;
        if (count==VP_NATIVE_MAX_ENTRIES || !vp_native_join(path,sizeof(path),directory,entry->d_name) ||
            !snapshot(native,path)) goto done;
        numbers[count++]=number;
    }
    qsort(numbers,count,sizeof(*numbers),number_order);
    unsigned unused=1;
    for (size_t i=0;i<count;i++) {
        if (i && numbers[i]==numbers[i-1]) goto done;
        if (numbers[i]==unused) unused++;
    }
    numbers[count++]=unused;
    qsort(numbers,count,sizeof(*numbers),number_order);
    native->total=count;
    if (native->page>(count-1)/VP_STATE_SLOTS) native->page=(count-1)/VP_STATE_SLOTS;
    for (size_t i=native->page*VP_STATE_SLOTS;i<count && native->count<VP_STATE_SLOTS;i++) {
        size_t slot=native->count++;
        native->slot_number[slot]=numbers[i];
        if (snprintf(file,sizeof(file),"%s-%u.sav",stem,numbers[i])>=(int)sizeof(file) ||
            !vp_native_join(paths->slot[slot],sizeof(paths->slot[slot]),directory,file) ||
            !vp_native_safe_path(paths->slot[slot])) goto done;
    }
    ok=true;
done:
    if (dir && closedir(dir)) ok=false;
    free(numbers);
    return ok || vp_native_error(error,cap,"Cannot enumerate native snapshots safely (invalid file or list limit)");
}

bool vp_native_resolve(const VpItem *item,const VpLaunchConfig *config,
                       const char *dsroot,const char *azroot,VpSyncKind kind,size_t page,
                       VpNativeSave *native,VpStatePaths *paths,char *error,size_t cap) {
    VpNativeSave result={0}; VpStatePaths resolved={0}; VpSyncSupport support;
    char parent[VP_STATE_PATH],directory[VP_STATE_PATH],file[VP_STATE_PATH],stem[VP_PATH];
    const char *name,*dot,*root; bool ok=false; size_t n;
    if (error && cap) error[0]=0;
    if (native) memset(native,0,sizeof(*native));
    if (paths) memset(paths,0,sizeof(*paths));
    if (!native || !paths || (kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES))
        return vp_native_error(error,cap,"Invalid native save request");
    support=vp_sync_support(item,config);
    if ((support.backend!=VP_SYNC_BACKEND_DSVITA && support.backend!=VP_SYNC_BACKEND_AZAHAR) ||
        !(kind==VP_SYNC_SAVES?support.saves:support.states))
        return vp_native_error(error,cap,"Select a supported native launch profile for this installed ROM");
    result.backend=support.backend; result.page=page;
    root=result.backend==VP_SYNC_BACKEND_DSVITA?(dsroot && *dsroot?dsroot:"ux0:data/dsvita"):
        (azroot && *azroot?azroot:"ux0:data/azahar");
    if (!vp_native_safe_path(root) || !vp_native_safe_path(item->launch_target) ||
        !(name=strrchr(item->launch_target,'/')) || !name[1] ||
        !(dot=strrchr(++name,'.')) || dot==name || (n=(size_t)(dot-name))>=sizeof(stem))
        return vp_native_error(error,cap,"Use absolute, non-symlink native ROM and save paths without dot components");
    memcpy(stem,name,n); stem[n]=0;
    if (result.backend==VP_SYNC_BACKEND_DSVITA) {
        if (strcmp(dot,".nds") && strcmp(dot,".NDS"))
            return vp_native_error(error,cap,"DSVita sync requires a directly installed .nds ROM, not an archive");
        strcpy(resolved.core_id,"dsvita"); strcpy(resolved.core_name,"DSVita");
        if (kind==VP_SYNC_SAVES) {
            result.count=result.total=1; result.page=0;
            ok=snprintf(file,sizeof(file),"saves/%s.sav",name)<(int)sizeof(file) &&
                vp_native_join(resolved.slot[0],sizeof(resolved.slot[0]),root,file) && vp_native_safe_path(resolved.slot[0]);
        } else {
            n=(size_t)(name-item->launch_target)-1;
            memcpy(parent,item->launch_target,n); parent[n]=0;
            ok=vp_native_join(directory,sizeof(directory),parent,"savestates") &&
                ds_numbers(directory,stem,&result,&resolved,error,cap);
        }
    } else {
        strcpy(resolved.core_id,"azahar"); strcpy(resolved.core_name,"Azahar");
        if (!identity(item->launch_target,&result))
            return vp_native_error(error,cap,"Cannot resolve Azahar title identity: use a bounded NCCH/NCSD ROM; wrappers and homebrew are unsupported");
        if (kind==VP_SYNC_STATES) {
            /* beta-1 VitaFrontend::Ui::DrawSavestates exposes 1..9, not the
             * core's reserved/automatic slots 0, 10 and 11. */
            result.total=9;
            if (result.page>2) result.page=2;
            ok=true;
            for (size_t i=result.page*VP_STATE_SLOTS;i<9 && result.count<VP_STATE_SLOTS;i++) {
                size_t slot=result.count++; result.slot_number[slot]=(unsigned)i+1;
                if (snprintf(file,sizeof(file),"states/%016llX.%02u.cst",result.title_id,(unsigned)i+1)>=(int)sizeof(file) ||
                    !vp_native_join(resolved.slot[slot],sizeof(resolved.slot[slot]),root,file) ||
                    !vp_native_safe_path(resolved.slot[slot])) ok=false;
            }
        } else {
            /* GetSDMCLayoutRoot in beta-1 service/fs/archive.h deliberately
             * removes ID0/ID1 on Vita to stay under its ten-component limit. */
#if defined(__vita__) || defined(VP_NATIVE_VITA_LAYOUT)
            const char *sd="sdmc";
#else
            const char *sd="sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000";
#endif
            result.count=result.total=1; result.page=0;
            ok=vp_native_join(directory,sizeof(directory),root,sd) &&
                snprintf(file,sizeof(file),"title/%08x/%08x/data",(unsigned)(result.title_id>>32),(unsigned)result.title_id)<(int)sizeof(file) &&
                vp_native_join(result.data_directory,sizeof(result.data_directory),directory,file) &&
                vp_native_safe_path(result.data_directory);
            if (ok && result.extdata_id) ok=snprintf(file,sizeof(file),"extdata/%08x/%08x",(unsigned)(result.extdata_id>>32),(unsigned)result.extdata_id)<(int)sizeof(file) &&
                vp_native_join(result.extdata_directory,sizeof(result.extdata_directory),directory,file) && vp_native_safe_path(result.extdata_directory);
            if (ok) strcpy(resolved.slot[0],result.data_directory);
        }
    }
    if (!ok) return error && *error?false:vp_native_error(error,cap,"Native save path is too long, unsafe or inaccessible");
    *native=result; *paths=resolved; return true;
}

bool vp_native_scan(const VpNativeSave *native,VpSyncKind kind,const VpStatePaths *paths,
                    VpLocalState *local,char *error,size_t cap) {
    if (!local) return false;
    memset(local,0,VP_STATE_SLOTS*sizeof(*local));
    if (!native || !paths || native->count>VP_STATE_SLOTS ||
        (kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES)) return vp_native_error(error,cap,"Invalid native save scan");
    if (kind==VP_SYNC_SAVES && native->backend==VP_SYNC_BACKEND_AZAHAR)
        return vp_native_folder_summary(native,local,error,cap);
    for (size_t i=0;i<native->count;i++) {
        if (!vp_native_safe_path(paths->slot[i]) || !vp_state_local_read(paths->slot[i],local+i) ||
            (local[i].exists && !(kind==VP_SYNC_STATES?snapshot(native,paths->slot[i]):vp_save_file_raw(paths->slot[i]))))
            return vp_native_error(error,cap,"Invalid or unreadable native save payload");
    }
    return true;
}
bool vp_native_upload_name(const VpNativeSave *native,VpSyncKind kind,const VpItem *item,
                           unsigned long long nonce,char *name,size_t cap) {
    char base[VP_PATH]; const char *suffix; char *dot;
    if (!native || !name || !cap || !vp_sync_upload_name(kind,item,nonce,base,sizeof(base))) return false;
    if (native->backend==VP_SYNC_BACKEND_DSVITA) suffix="sav";
    else if (native->backend==VP_SYNC_BACKEND_AZAHAR) suffix=kind==VP_SYNC_STATES?"cst":"zip";
    else return false;
    dot=strrchr(base,'.'); if (!dot) return false;
    int n=snprintf(name,cap,"%.*s.%s",(int)(dot-base),base,suffix);
    if (n<0 || (size_t)n>=cap) { name[0]=0; return false; }
    return true;
}
bool vp_native_prepare_upload(const VpNativeSave *native,VpSyncKind kind,const char *source,
                              unsigned long long nonce,char *prepared,size_t prepared_cap,char *error,size_t cap) {
    if (!native || !prepared || !prepared_cap || !source ||
        (native->backend!=VP_SYNC_BACKEND_DSVITA && native->backend!=VP_SYNC_BACKEND_AZAHAR) ||
        (kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES)) return false;
    prepared[0]=0;
    if (kind==VP_SYNC_SAVES && native->backend==VP_SYNC_BACKEND_AZAHAR)
        return vp_native_archive_write(native,nonce,prepared,prepared_cap,error,cap);
    if (!(kind==VP_SYNC_STATES?snapshot(native,source):vp_native_safe_path(source) && vp_save_file_raw(source)))
        return vp_native_error(error,cap,"Invalid native save payload; snapshots and battery saves are not interchangeable");
    int n=snprintf(prepared,prepared_cap,"%s",source);
    return n>=0 && (size_t)n<prepared_cap;
}
bool vp_native_prepare_download(const VpNativeSave *native,VpSyncKind kind,const char *download,
                                unsigned long long nonce,VpNativeStage *stage,char *error,size_t cap) {
    if (!stage) return false;
    memset(stage,0,sizeof(*stage));
    if (!native || (native->backend!=VP_SYNC_BACKEND_DSVITA && native->backend!=VP_SYNC_BACKEND_AZAHAR) ||
        (kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES)) return vp_native_error(error,cap,"Invalid native save request");
    if (kind==VP_SYNC_SAVES && native->backend==VP_SYNC_BACKEND_AZAHAR)
        return vp_native_archive_read(native,download,nonce,stage,error,cap);
    return (kind==VP_SYNC_STATES?snapshot(native,download):vp_native_safe_path(download) && vp_save_file_raw(download)) ||
        vp_native_error(error,cap,"Invalid native save payload; snapshot header or title identity does not match");
}
