#define _POSIX_C_SOURCE 200809L
#include "native_save_internal.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zip.h>

typedef struct {
    char name[VP_STATE_PATH];
    unsigned long long size;
    zip_uint64_t index;
    bool directory;
} Entry;
typedef struct {
    Entry entry[VP_NATIVE_MAX_ENTRIES];
    size_t count;
    unsigned long long bytes;
    time_t modified;
} Inventory;

/* FAT/exFAT-safe names. Azahar's physical depth-fold separator (U+2215) is
 * preserved as bytes, not reinterpreted as a path separator. Other non-ASCII
 * names fail closed rather than promise Unicode case-collision detection. */
static bool relative(const char *name) {
    const unsigned char *p=(const unsigned char *)name,*part=p; unsigned depth=1;
    if (!*p || *p=='/' || strlen(name)>=VP_STATE_PATH) return false;
    for (;;) {
        unsigned char c=*p;
        if (!c || c=='/') {
            size_t n=(size_t)(p-part);
            if (!n || (n==1 && *part=='.') || (n==2 && part[0]=='.' && part[1]=='.') ||
                p[-1]=='.' || p[-1]==' ' || n>255) return false;
            if (!c) return true;
            if (++depth>16) return false;
            part=++p; continue;
        }
        if (c==0xe2 && p[1]==0x88 && p[2]==0x95) { p+=3; continue; }
        if (c<32 || c>=127 || strchr("\\:<>|\"*?",c)) return false;
        p++;
    }
}
/* Check component spelling as well as full names: Foo/a and foo/b collide on
 * the target even though their full names differ. Also reject file ancestors. */
static bool append(Inventory *list,const char *name,bool directory,unsigned long long size,zip_uint64_t index) {
    if (list->count==VP_NATIVE_MAX_ENTRIES || !relative(name) || size>VP_NATIVE_FILE_BYTES ||
        size>VP_NATIVE_MAX_BYTES-list->bytes) return false;
    for (size_t i=0;i<list->count;i++) {
        const Entry *old=list->entry+i; const char *a=old->name,*b=name;
        for (;;) {
            const char *ae=strchr(a,'/'),*be=strchr(b,'/');
            size_t an=ae?(size_t)(ae-a):strlen(a),bn=be?(size_t)(be-b):strlen(b),k;
            if (an!=bn) break;
            for (k=0;k<an;k++) if (tolower((unsigned char)a[k])!=tolower((unsigned char)b[k])) break;
            if (k!=an) break;
            if (memcmp(a,b,an)) return false;
            if (!ae || !be) {
                if ((!ae && !be) || (!ae && !old->directory) || (!be && !directory)) return false;
                break;
            }
            a=ae+1; b=be+1;
        }
    }
    Entry *out=list->entry+list->count++;
    strcpy(out->name,name); out->directory=directory; out->size=size; out->index=index;
    list->bytes+=size; return true;
}
static bool walk(Inventory *list,const char *root,const char *name,unsigned depth) {
    char path[VP_STATE_PATH],child[VP_STATE_PATH]; struct stat st; DIR *dir; struct dirent *entry; bool ok=true;
    if (depth>16 || !vp_native_join(path,sizeof(path),root,name) || !vp_native_safe_path(path) || lstat(path,&st) ||
        (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) || (S_ISREG(st.st_mode) && st.st_nlink>1) || st.st_size<0 ||
        !append(list,name,S_ISDIR(st.st_mode),S_ISDIR(st.st_mode)?0:(unsigned long long)st.st_size,0)) return false;
    if (st.st_mtime>list->modified) list->modified=st.st_mtime;
    if (!S_ISDIR(st.st_mode)) return true;
    dir=opendir(path); if (!dir) return false;
    for (;;) {
        errno=0; entry=readdir(dir);
        if (!entry) { if (errno) ok=false; break; }
        if (!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        if (!vp_native_join(child,sizeof(child),name,entry->d_name) || !walk(list,root,child,depth+1)) { ok=false; break; }
    }
    if (closedir(dir)) ok=false;
    return ok;
}
static bool tree(Inventory *list,const char *path,const char *prefix,bool *present) {
    struct stat st; char parent[VP_STATE_PATH]; const char *name=strrchr(path,'/'); size_t before=list->count;
    *present=false;
    if (!vp_native_safe_path(path) || !name || !name[1]) return false;
    if (lstat(path,&st)) return errno==ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    size_t n=(size_t)(name-path); memcpy(parent,path,n); parent[n]=0;
    if (!walk(list,parent,name+1,0)) return false;
    /* Replace only the collected root component; all paths stay relative. */
    for (size_t i=before;i<list->count;i++) {
        char replaced[VP_STATE_PATH]; const char *tail=list->entry[i].name+strlen(name+1);
        int written=snprintf(replaced,sizeof(replaced),"%s%s",prefix,tail);
        if (written<0 || (size_t)written>=sizeof(replaced)) return false;
        strcpy(list->entry[i].name,replaced);
    }
    *present=true; return true;
}
static const Entry *find(const Inventory *list,const char *name) {
    for (size_t i=0;i<list->count;i++) if (!strcmp(list->entry[i].name,name)) return list->entry+i;
    return NULL;
}
static bool layout(const Inventory *list,bool data,bool extra) {
    const Entry *root,*meta,*save;
    if (!data && !extra) return false;
    if (data) {
        root=find(list,"data"); meta=find(list,"data/00000001.metadata"); save=find(list,"data/00000001");
        if (!root || !root->directory || !save || !save->directory || !meta || meta->directory || meta->size!=16) return false;
    }
    if (extra) {
        root=find(list,"extra"); meta=find(list,"extra/metadata"); save=find(list,"extra/user");
        if (!root || !root->directory || !save || !save->directory || !meta || meta->directory || meta->size!=16) return false;
        const Entry *boss=find(list,"extra/boss"),*icon=find(list,"extra/icon");
        if ((boss && !boss->directory) || (icon && icon->directory)) return false;
    }
    for (size_t i=0;i<list->count;i++) {
        const char *name=list->entry[i].name;
        char parent[VP_STATE_PATH]; strcpy(parent,name);
        /* Explicit directory entries keep the count bound honest: extraction
         * cannot create thousands of uncounted implicit parent directories. */
        for (char *slash=strchr(parent,'/');slash;slash=strchr(slash+1,'/')) {
            *slash=0; const Entry *entry=find(list,parent); *slash='/';
            if (!entry || !entry->directory) return false;
        }
        if (!strcmp(name,"manifest.txt")) continue;
        if (data && (!strcmp(name,"data") || !strcmp(name,"data/00000001.metadata") ||
            !strcmp(name,"data/00000001") || !strncmp(name,"data/00000001/",14))) continue;
        if (extra && (!strcmp(name,"extra") || !strcmp(name,"extra/metadata") || !strcmp(name,"extra/icon") ||
            !strcmp(name,"extra/user") || !strncmp(name,"extra/user/",11) || !strcmp(name,"extra/boss") || !strncmp(name,"extra/boss/",11))) continue;
        return false;
    }
    return true;
}
static bool collect(const VpNativeSave *native,Inventory *list,bool *data,bool *extra) {
    *data=*extra=false;
    if (native->backend!=VP_SYNC_BACKEND_AZAHAR || !native->title_id || !native->data_directory[0] ||
        !tree(list,native->data_directory,"data",data)) return false;
    if (native->extdata_id && native->extdata_directory[0] && !tree(list,native->extdata_directory,"extra",extra)) return false;
    return true;
}
bool vp_native_folder_summary(const VpNativeSave *native,VpLocalState *out,char *error,size_t cap) {
    Inventory *list=calloc(1,sizeof(*list)); bool data,extra,ok=false;
    memset(out,0,sizeof(*out));
    if (!list) return vp_native_error(error,cap,"Not enough memory to inspect native save folders");
    if (collect(native,list,&data,&extra) && ((!data && !extra) || layout(list,data,extra))) {
        if (list->bytes) {
            struct tm *tm=localtime(&list->modified);
            ok=tm && strftime(out->updated_at,sizeof(out->updated_at),"%Y-%m-%d %H:%M:%S",tm);
            if (ok) { out->exists=true; out->size=list->bytes; }
        } else ok=true;
    }
    free(list);
    return ok || vp_native_error(error,cap,"Native save folders are incomplete, unsafe or exceed sync limits");
}
static bool manifest_text(const VpNativeSave *native,bool data,bool extra,char *text,size_t cap) {
    int n=snprintf(text,cap,"VitaShelf-Azahar-1\nTitle=%016llX\nExtdata=%016llX\nData=%u\nExtra=%u\n",
        native->title_id,native->extdata_id,data?1U:0U,extra?1U:0U);
    return n>=0 && (size_t)n<cap;
}
static bool attributes(zip_t *zip,zip_uint64_t index,bool directory) {
    return !zip_file_set_mtime(zip,index,315532800,0) &&
        !zip_file_set_external_attributes(zip,index,0,ZIP_OPSYS_UNIX,(directory?0040755U:0100644U)<<16) &&
        !zip_set_file_compression(zip,index,ZIP_CM_STORE,0);
}
static int entry_order(const void *a,const void *b) {
    return strcmp(((const Entry *)a)->name,((const Entry *)b)->name);
}
bool vp_native_archive_write(const VpNativeSave *native,unsigned long long nonce,
                             char *prepared,size_t prepared_cap,char *error,size_t cap) {
    Inventory *list=calloc(1,sizeof(*list)); bool data,extra,ok=false,created=false; zip_t *zip=NULL;
    char manifest[160],path[VP_STATE_PATH],name[VP_STATE_PATH]; int ze;
    if (!list) return vp_native_error(error,cap,"Not enough memory for native save archive");
    if (!collect(native,list,&data,&extra) || !layout(list,data,extra) ||
        !manifest_text(native,data,extra,manifest,sizeof(manifest))) goto done;
    /* The reader counts the manifest too; never upload a bundle it must reject. */
    if (list->count>=VP_NATIVE_MAX_ENTRIES ||
        strlen(manifest)>VP_NATIVE_MAX_BYTES-list->bytes) goto done;
    if (snprintf(prepared,prepared_cap,"%s.vp-upload-%llu.zip",native->data_directory,nonce)>=(int)prepared_cap ||
        !vp_state_prepare_parent(prepared)) goto done;
    zip=zip_open(prepared,ZIP_CREATE|ZIP_EXCL,&ze); if (!zip) goto done;
    created=true;
    zip_source_t *source=zip_source_buffer(zip,manifest,strlen(manifest),0);
    if (!source) goto done;
    zip_int64_t index=zip_file_add(zip,"manifest.txt",source,0);
    if (index<0) { zip_source_free(source); goto done; }
    if (!attributes(zip,(zip_uint64_t)index,false)) goto done;
    qsort(list->entry,list->count,sizeof(Entry),entry_order);
    for (size_t i=0;i<list->count;i++) {
        Entry *entry=list->entry+i;
        if (entry->directory) {
            if (snprintf(name,sizeof(name),"%s/",entry->name)>=(int)sizeof(name)) goto done;
            index=zip_dir_add(zip,name,ZIP_FL_ENC_UTF_8);
        } else {
            bool main=!strncmp(entry->name,"data/",5);
            if (!vp_native_join(path,sizeof(path),main?native->data_directory:native->extdata_directory,entry->name+(main?5:6)) ||
                !vp_native_safe_path(path)) goto done;
            source=entry->size?zip_source_file(zip,path,0,(zip_int64_t)entry->size):zip_source_buffer(zip,"",0,0);
            if (!source) goto done;
            index=zip_file_add(zip,entry->name,source,ZIP_FL_ENC_UTF_8);
            if (index<0) { zip_source_free(source); goto done; }
        }
        if (index<0 || !attributes(zip,(zip_uint64_t)index,entry->directory)) goto done;
    }
    if (zip_close(zip)) goto done;
    zip=NULL; ok=true;
done:
    if (zip) zip_discard(zip);
    if (!ok) {
        if (created) (void)remove(prepared);
        if (prepared_cap) prepared[0]=0;
        vp_native_error(error,cap,"Cannot create native ZIP: missing components, unsafe paths or archive limits");
    }
    free(list); return ok;
}

/* Reading every byte through EOF checks CRC, including entries that will not
 * be promoted. This pass completes before any extraction directory is made. */
static bool stream(zip_t *zip,const Entry *entry,FILE *output,char *capture,size_t cap) {
    unsigned char buffer[4096]; zip_int64_t n; unsigned long long total=0; bool ok=true;
    zip_file_t *file=zip_fopen_index(zip,entry->index,0); if (!file) return false;
    while ((n=zip_fread(file,buffer,sizeof(buffer)))>0) {
        if ((unsigned long long)n>entry->size-total) { ok=false; break; }
        if (output && fwrite(buffer,1,(size_t)n,output)!=(size_t)n) { ok=false; break; }
        if (capture) {
            if (total+(unsigned long long)n>=cap) { ok=false; break; }
            memcpy(capture+(size_t)total,buffer,(size_t)n);
        }
        total+=(unsigned long long)n;
    }
    if (n<0 || total!=entry->size) ok=false;
    if (zip_fclose(file)) ok=false;
    if (ok && capture) capture[(size_t)total]=0;
    return ok;
}
static bool zip_inventory(zip_t *zip,Inventory *list) {
    zip_int64_t count=zip_get_num_entries(zip,0);
    if (count<=0 || count>VP_NATIVE_MAX_ENTRIES) return false;
    for (zip_int64_t i=0;i<count;i++) {
        zip_stat_t st; zip_uint8_t os; zip_uint32_t attr; char name[VP_STATE_PATH];
        const zip_uint64_t required=ZIP_STAT_NAME|ZIP_STAT_SIZE|ZIP_STAT_COMP_METHOD|ZIP_STAT_ENCRYPTION_METHOD|ZIP_STAT_CRC;
        if (zip_stat_index(zip,(zip_uint64_t)i,0,&st) || (st.valid&required)!=required ||
            st.encryption_method!=ZIP_EM_NONE || (st.comp_method!=ZIP_CM_STORE && st.comp_method!=ZIP_CM_DEFLATE) ||
            !st.name || !*st.name || strlen(st.name)>=sizeof(name) ||
            zip_file_get_external_attributes(zip,(zip_uint64_t)i,0,&os,&attr)) return false;
        strcpy(name,st.name); size_t n=strlen(name); bool directory=name[n-1]=='/';
        if (directory) name[--n]=0;
        unsigned type=(attr>>16)&0170000U;
        if ((os==ZIP_OPSYS_UNIX || os==19) && type && type!=(directory?0040000U:0100000U)) return false;
        if (os!=ZIP_OPSYS_UNIX && os!=19 && os!=ZIP_OPSYS_DOS && os!=10) return false;
        if ((directory && st.size) || (!directory && (attr&0x10)) ||
            !append(list,name,directory,st.size,(zip_uint64_t)i)) return false;
    }
    return true;
}
static bool exists(const char *path,bool *present) {
    struct stat st;
    if (!lstat(path,&st)) { *present=true; return true; }
    *present=false; return errno==ENOENT;
}
static bool stage_directory(VpNativeStage *stage,const char *destination,unsigned long long nonce) {
    size_t i=stage->count; bool present; char marker[VP_STATE_PATH];
    if (i>=2 || !vp_native_safe_path(destination) ||
        snprintf(stage->directory[i],sizeof(stage->directory[i]),"%s.vp-stage-%llu",destination,nonce)>=(int)sizeof(stage->directory[i]) ||
        !vp_native_safe_path(stage->directory[i]) || !exists(stage->directory[i],&present) || present ||
        !vp_native_join(marker,sizeof(marker),stage->directory[i],".marker") ||
        !vp_state_prepare_parent(stage->directory[i]) || mkdir(stage->directory[i],0700)) return false;
    strcpy(stage->destination[i],destination); stage->count++;
    return true;
}
bool vp_native_archive_read(const VpNativeSave *native,const char *download,unsigned long long nonce,
                            VpNativeStage *stage,char *error,size_t cap) {
    Inventory *list=calloc(1,sizeof(*list)),*old=NULL; zip_t *zip=NULL; int ze; bool ok=false,data=false,extra=false;
    char manifest[160],expected[160],path[VP_STATE_PATH]; struct stat st;
    if (!list) return vp_native_error(error,cap,"Not enough memory to validate native ZIP");
    if (!vp_native_safe_path(download) || lstat(download,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 ||
        (unsigned long long)st.st_size>VP_NATIVE_ARCHIVE_BYTES) goto done;
    zip=zip_open(download,ZIP_RDONLY|ZIP_CHECKCONS,&ze); if (!zip || !zip_inventory(zip,list)) goto done;
    const Entry *info=find(list,"manifest.txt");
    if (!info || info->directory || !stream(zip,info,NULL,manifest,sizeof(manifest))) goto done;
    bool recognized=false;
    for (unsigned flags=1;flags<4;flags++) {
        if (!manifest_text(native,(flags&1)!=0,(flags&2)!=0,expected,sizeof(expected))) goto done;
        if (info->size==strlen(expected) && !memcmp(manifest,expected,(size_t)info->size)) {
            data=(flags&1)!=0; extra=(flags&2)!=0; recognized=true; break;
        }
    }
    if (!recognized || (extra && (!native->extdata_id || !native->extdata_directory[0])) || !layout(list,data,extra)) goto done;
    for (size_t i=0;i<list->count;i++) if (!stream(zip,list->entry+i,NULL,NULL,0)) goto done;
    /* Check the entire live subtree for links/limits on the worker. Promotion
     * subsequently inspects only two roots, never recursively walks on UI. */
    old=calloc(1,sizeof(*old)); if (!old) goto done;
    bool present;
    if ((data && !tree(old,native->data_directory,"data",&present)) ||
        (extra && !tree(old,native->extdata_directory,"extra",&present))) goto done;
    if (data && !stage_directory(stage,native->data_directory,nonce)) goto done;
    if (extra && !stage_directory(stage,native->extdata_directory,nonce)) goto done;
    qsort(list->entry,list->count,sizeof(Entry),entry_order);
    for (size_t i=0;i<list->count;i++) {
        const Entry *entry=list->entry+i; bool main=!strncmp(entry->name,"data",4);
        if (!strcmp(entry->name,"manifest.txt") || !strcmp(entry->name,"data") || !strcmp(entry->name,"extra")) continue;
        size_t target=main?0:(data?1:0); const char *tail=entry->name+(main?5:6);
        if (!vp_native_join(path,sizeof(path),stage->directory[target],tail) || !vp_state_prepare_parent(path)) goto done;
        if (entry->directory) {
            if (mkdir(path,0700)) goto done;
        } else {
            FILE *file=fopen(path,"wbx"); if (!file) goto done;
            bool wrote=stream(zip,entry,file,NULL,0);
            if (fclose(file)) wrote=false;
            if (!wrote) goto done;
        }
    }
    ok=true;
done:
    if (zip) zip_discard(zip);
    free(old); free(list);
    if (!ok) { vp_native_discard(stage); vp_native_cleanup(); vp_native_error(error,cap,"Invalid or unsafe native ZIP: layout, identity, components, limits or CRC mismatch"); }
    return ok;
}

/* UI publication only enqueues owned paths. The singleton worker drains this
 * bounded queue before its next task; neither side races an unprotected queue. */
#define CLEANUP_MAX 64
static pthread_mutex_t cleanup_mutex=PTHREAD_MUTEX_INITIALIZER;
static char cleanup_paths[CLEANUP_MAX][VP_STATE_PATH];
static size_t cleanup_count;

static bool stage_owned(const char *directory,const char *destination) {
    size_t n=strlen(destination);
    if (!n || strncmp(directory,destination,n) || strncmp(directory+n,".vp-stage-",10)) return false;
    const char *p=directory+n+10; if (!*p) return false;
    for (;*p;p++) if (*p<'0' || *p>'9') return false;
    return vp_native_safe_path(directory) && vp_native_safe_path(destination);
}
void vp_native_discard(VpNativeStage *stage) {
    if (!stage || stage->count>2) return;
    pthread_mutex_lock(&cleanup_mutex);
    if (cleanup_count+stage->count<=CLEANUP_MAX) {
        for (size_t i=0;i<stage->count;i++) if (stage_owned(stage->directory[i],stage->destination[i]))
            strcpy(cleanup_paths[cleanup_count++],stage->directory[i]);
        memset(stage,0,sizeof(*stage));
    }
    /* A saturated queue leaves recoverable staging in place, never deletes on
     * UI or turns an original rollback-failed recovery into a cleanup job. */
    pthread_mutex_unlock(&cleanup_mutex);
}
void vp_native_cleanup(void) {
    char path[VP_STATE_PATH];
    for (;;) {
        pthread_mutex_lock(&cleanup_mutex);
        if (!cleanup_count) { pthread_mutex_unlock(&cleanup_mutex); break; }
        strcpy(path,cleanup_paths[--cleanup_count]);
        pthread_mutex_unlock(&cleanup_mutex);
        Inventory *list=calloc(1,sizeof(*list)); bool present;
        if (!list) continue;
        if (tree(list,path,"owned",&present) && present) {
            /* DFS inventory is parent before child. Delete backwards and never
             * follow a link; inaccessible or changed trees remain recoverable. */
            for (size_t i=list->count;i>0;i--) {
                char child[VP_STATE_PATH]; const Entry *entry=list->entry+i-1;
                if (!strcmp(entry->name,"owned")) strcpy(child,path);
                else if (!vp_native_join(child,sizeof(child),path,entry->name+6)) continue;
                if (vp_native_safe_path(child)) {
                    if (entry->directory) (void)rmdir(child);
                    else (void)remove(child);
                }
            }
        }
        free(list);
    }
}
static int move(const VpStateFileOps *ops,const char *from,const char *to) {
    return ops?ops->rename_file(from,to,ops->context):rename(from,to);
}
bool vp_native_commit_with_ops(VpNativeStage *stage,const VpStateFileOps *ops,char *error,size_t cap) {
    char recovery[2][VP_STATE_PATH]; bool original[2]={false,false},backed[2]={false,false},promoted[2]={false,false};
    struct stat st,parent; char path[VP_STATE_PATH]; bool ok=false;
    if (!stage || !stage->count || stage->count>2 || (ops && !ops->rename_file)) return false;
    pthread_mutex_lock(&cleanup_mutex);
    if (cleanup_count+stage->count>CLEANUP_MAX) goto done;
    for (size_t i=0;i<stage->count;i++) {
        bool present;
        if (!stage_owned(stage->directory[i],stage->destination[i]) ||
            snprintf(recovery[i],sizeof(recovery[i]),"%s.vp-recovery",stage->destination[i])>=(int)sizeof(recovery[i]) ||
            !exists(recovery[i],&present) || present || !exists(stage->destination[i],original+i) ||
            (original[i] && (lstat(stage->destination[i],&st) || !S_ISDIR(st.st_mode))) ||
            lstat(stage->directory[i],&st) || !S_ISDIR(st.st_mode)) goto done;
        strcpy(path,stage->destination[i]); char *slash=strrchr(path,'/'); if (!slash) goto done; *slash=0;
        if (stat(path,&parent) || parent.st_dev!=st.st_dev) goto done;
        if (i && (!strcmp(stage->destination[0],stage->destination[1]) ||
            !strncmp(stage->destination[1],stage->destination[0],strlen(stage->destination[0])) ||
            !strncmp(stage->destination[0],stage->destination[1],strlen(stage->destination[1])))) goto done;
    }
    for (size_t i=0;i<stage->count;i++) if (original[i]) {
        if (move(ops,stage->destination[i],recovery[i])) goto rollback;
        backed[i]=true;
    }
    for (size_t i=0;i<stage->count;i++) {
        if (move(ops,stage->directory[i],stage->destination[i])) goto rollback;
        promoted[i]=true;
    }
    for (size_t i=0;i<stage->count;i++) if (backed[i]) strcpy(cleanup_paths[cleanup_count++],recovery[i]);
    memset(stage,0,sizeof(*stage)); ok=true; goto done;
rollback:
    for (size_t i=stage->count;i>0;i--) if (promoted[i-1])
        (void)move(ops,stage->destination[i-1],stage->directory[i-1]);
    for (size_t i=stage->count;i>0;i--) if (backed[i-1]) {
        /* Never replace an occupied target after a failed inverse promotion. */
        bool present;
        if (exists(stage->destination[i-1],&present) && !present) (void)move(ops,recovery[i-1],stage->destination[i-1]);
    }
done:
    pthread_mutex_unlock(&cleanup_mutex);
    return ok || vp_native_error(error,cap,"Cannot replace native save folders; originals remain at targets or .vp-recovery backups");
}
bool vp_native_commit(VpNativeStage *stage,char *error,size_t cap) {
    return vp_native_commit_with_ops(stage,NULL,error,cap);
}
