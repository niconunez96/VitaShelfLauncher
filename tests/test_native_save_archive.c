#define _POSIX_C_SOURCE 200809L
#include "native_save_internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zip.h>

static const char manifest[]="VitaShelf-Azahar-1\nTitle=0004000000123400\nExtdata=0000000000001234\nData=1\nExtra=1\n";
static const char meta[16]="format metadata";
static void join(char *out,const char *root,const char *tail) {
    assert(snprintf(out,VP_STATE_PATH,"%s/%s",root,tail)<VP_STATE_PATH);
}
static void put(const char *path,const void *data,size_t size) {
    assert(vp_state_prepare_parent(path)); FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(data,1,size,f)==size && !fclose(f));
}
static void expect(const char *path,const void *data,size_t size) {
    unsigned char bytes[128]; FILE *f=fopen(path,"rb"); assert(f && size<=sizeof(bytes));
    assert(fread(bytes,1,sizeof(bytes),f)==size && !memcmp(bytes,data,size) && !fclose(f));
}
static void add(zip_t *z,const char *name,const void *bytes,size_t size) {
    zip_source_t *source=zip_source_buffer(z,bytes,size,0); assert(source);
    zip_int64_t index=zip_file_add(z,name,source,ZIP_FL_ENC_UTF_8); assert(index>=0);
    assert(!zip_set_file_compression(z,(zip_uint64_t)index,ZIP_CM_STORE,0));
}
static void bundle(const char *path,const char *bad,int mode) {
    char description[sizeof(manifest)]; strcpy(description,manifest);
    if (mode==3) strstr(description,"Data=1")[5]='0';
    if (mode==4) strstr(description,"Extra=1")[6]='0';
    int error; zip_t *z=zip_open(path,ZIP_CREATE|ZIP_EXCL,&error); assert(z);
    add(z,"manifest.txt",description,strlen(description));
    if (mode!=3) {
    assert(zip_dir_add(z,"data/",0)>=0 && zip_dir_add(z,"data/00000001/",0)>=0);
    if (mode!=1) add(z,"data/00000001.metadata",meta,sizeof(meta));
    add(z,"data/00000001/save.bin","new-save",8);
    }
    if (mode!=4) {
    assert(zip_dir_add(z,"extra/",0)>=0 && zip_dir_add(z,"extra/user/",0)>=0);
    add(z,"extra/metadata",meta,sizeof(meta)); add(z,"extra/user/save.bin","new-extra",9);
    }
    if (bad) {
        add(z,bad,"evil",4);
        if (mode==2) assert(!zip_file_set_external_attributes(z,(zip_uint64_t)(zip_get_num_entries(z,0)-1),0,ZIP_OPSYS_UNIX,0120777U<<16));
    }
    assert(!zip_close(z));
}
static void patch_zip(const char *path,int mode) {
    unsigned char bytes[16384]; FILE *f=fopen(path,"r+b"); assert(f);
    size_t size=fread(bytes,1,sizeof(bytes),f); assert(size && size<sizeof(bytes));
    bool changed=false;
    for (size_t i=0;i+4<size;i++) {
        if (mode==0 && i+24<=size && !memcmp(bytes+i,"data/00000001/SAVE.bin",22)) {
            memcpy(bytes+i+14,"save",4); changed=true;
        }
        if (mode && i+10<size && (!memcmp(bytes+i,"PK\003\004",4) || !memcmp(bytes+i,"PK\001\002",4))) {
            size_t flags=i+(bytes[i+2]==3?6:8),method=flags+2;
            if (mode==1) bytes[flags]|=1; /* Encryption, both local and central headers. */
            else bytes[method]=12; /* Unsupported BZip2 method, without invoking a codec. */
            changed=true;
        }
    }
    assert(changed && !fseek(f,0,SEEK_SET) && fwrite(bytes,1,size,f)==size && !fclose(f));
}
static void unchanged(const VpNativeSave *native,const char *other) {
    char path[VP_STATE_PATH]; join(path,native->data_directory,"00000001/save.bin"); expect(path,"old-save",8);
    join(path,native->data_directory,"00000001/stale.bin"); expect(path,"stale",5);
    join(path,native->data_directory,"00000001.metadata"); expect(path,meta,sizeof(meta));
    join(path,native->extdata_directory,"user/save.bin"); expect(path,"old-extra",9);
    expect(other,"unrelated",9);
}
typedef struct { unsigned calls; bool rollback; } Failure;
static int fail_move(const char *from,const char *to,void *context) {
    Failure *f=context; f->calls++;
    if (f->calls==4 || (f->rollback && strstr(from,".vp-recovery"))) return -1;
    if (!access(to,F_OK)) return -1;
    return rename(from,to);
}
static void manifest_entry_limit(const char *root) {
    VpNativeSave native={0}; VpNativeStage stage={0};
    char path[VP_STATE_PATH],archive[VP_STATE_PATH],error[VP_TEXT];
    native.backend=VP_SYNC_BACKEND_AZAHAR; native.title_id=0x0004000000123400ULL;
    join(native.data_directory,root,"limits/data");
    join(path,native.data_directory,"00000001.metadata"); put(path,meta,sizeof(meta));
    /* Root, save directory, metadata, and manifest all consume entry budget. */
    for (unsigned i=0;i<VP_NATIVE_MAX_ENTRIES-4;i++) {
        assert(snprintf(path,sizeof(path),"%s/00000001/file-%u",native.data_directory,i)<(int)sizeof(path));
        put(path,"",0);
    }
    assert(vp_native_prepare_upload(&native,VP_SYNC_SAVES,native.data_directory,100,
        archive,sizeof(archive),error,sizeof(error)));
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,archive,101,&stage,error,sizeof(error)));
    vp_native_discard(&stage); vp_native_cleanup();
    join(path,native.data_directory,"00000001/one-too-many"); put(path,"",0);
    assert(!vp_native_prepare_upload(&native,VP_SYNC_SAVES,native.data_directory,102,
        archive,sizeof(archive),error,sizeof(error)) && !archive[0] && error[0]);
    assert(snprintf(path,sizeof(path),"%s.vp-upload-102.zip",native.data_directory)<(int)sizeof(path));
    assert(access(path,F_OK));
}
int main(void) {
    char scratch[VP_STATE_PATH];
    const char *base=getenv("TMPDIR");
    int written=snprintf(scratch,sizeof(scratch),"%s/native-archive-XXXXXX",base?base:"/tmp");
    assert(written>0 && written<(int)sizeof(scratch));
    char *root=mkdtemp(scratch); assert(root);
    char path[VP_STATE_PATH],download[VP_STATE_PATH],other[VP_STATE_PATH],error[VP_TEXT];
    char first[VP_STATE_PATH],second[VP_STATE_PATH]; VpNativeStage stage;
    VpNativeSave native={0}; VpLocalState summary;
    printf("scratch: %s\n",root); fflush(stdout);
    native.backend=VP_SYNC_BACKEND_AZAHAR; native.title_id=0x0004000000123400ULL; native.extdata_id=0x1234;
    join(native.data_directory,root,"title/data"); join(native.extdata_directory,root,"extra/00001234");
    join(path,native.data_directory,"00000001/save.bin"); put(path,"old-save",8);
    join(path,native.data_directory,"00000001/stale.bin"); put(path,"stale",5);
    join(path,native.data_directory,"00000001.metadata"); put(path,meta,sizeof(meta));
    join(path,native.extdata_directory,"user/save.bin"); put(path,"old-extra",9);
    join(path,native.extdata_directory,"metadata"); put(path,meta,sizeof(meta));
    join(other,root,"other/title.bin"); put(other,"unrelated",9);
    assert(vp_native_prepare_upload(&native,VP_SYNC_SAVES,native.data_directory,1,first,sizeof(first),error,sizeof(error)));
    assert(vp_native_prepare_upload(&native,VP_SYNC_SAVES,native.data_directory,2,second,sizeof(second),error,sizeof(error)));
    {
        char refused[VP_STATE_PATH];
        assert(!vp_native_prepare_upload(&native,VP_SYNC_SAVES,native.data_directory,1,refused,sizeof(refused),error,sizeof(error)) && !refused[0]);
    }
    {
        FILE *a=fopen(first,"rb"),*b=fopen(second,"rb"); int x,y; assert(a && b);
        do { x=fgetc(a); y=fgetc(b); assert(x==y); } while (x!=EOF);
        assert(!ferror(a) && !ferror(b) && !fclose(a) && !fclose(b));
    }
    {
        VpStatePaths paths={0}; VpLocalState local[VP_STATE_SLOTS]; native.count=1;
        strcpy(paths.slot[0],native.data_directory);
        assert(vp_native_scan(&native,VP_SYNC_SAVES,&paths,local,error,sizeof(error)));
        summary=local[0]; assert(summary.exists && summary.size==54 && summary.updated_at[0]);
    }
    const char *bad[]={"../escape","/absolute","data/../escape","data/./escape","data//escape", "data/ux0:escape",
        "data/back\\slash","nand/system", "data/00000001/SAVE.bin","extra/user/Save.bin", "data/00000001/link"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        assert(snprintf(download,sizeof(download),"%s/bad-%u.zip",root,i)<(int)sizeof(download));
        bundle(download,bad[i],i==10?2:0);
        assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,download,10+i,&stage,error,sizeof(error)));
        assert(error[0] && !stage.count); unchanged(&native,other);
    }
    join(download,root,"missing.zip"); bundle(download,NULL,1);
    assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,download,30,&stage,error,sizeof(error)) && !stage.count);
    unchanged(&native,other);
    join(download,root,"wrong-title.zip"); bundle(download,NULL,0);
    {
        VpNativeSave wrong=native; wrong.title_id++;
        assert(!vp_native_prepare_download(&wrong,VP_SYNC_SAVES,download,31,&stage,error,sizeof(error)) && !stage.count);
        wrong=native; wrong.extdata_id++;
        assert(!vp_native_prepare_download(&wrong,VP_SYNC_SAVES,download,31,&stage,error,sizeof(error)) && !stage.count);
    }
    join(download,root,"crc.zip"); bundle(download,NULL,0);
    {
        FILE *f=fopen(download,"r+b"); char bytes[8192]; assert(f);
        size_t n=fread(bytes,1,sizeof(bytes),f); assert(n && n<sizeof(bytes)); bool found=false;
        for (size_t i=0;i+8<=n;i++) if (!memcmp(bytes+i,"new-save",8)) {
            assert(!fseek(f,(long)i,SEEK_SET) && fputc('X',f)!=EOF); found=true; break;
        }
        assert(found && !fclose(f));
    }
    assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,download,32,&stage,error,sizeof(error)) && !stage.count);
    unchanged(&native,other);
    for (int mode=0;mode<3;mode++) {
        assert(snprintf(download,sizeof(download),"%s/zip-method-%d.zip",root,mode)<(int)sizeof(download));
        bundle(download,mode==0?"data/00000001/SAVE.bin":NULL,0); patch_zip(download,mode);
        assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,download,33+mode,&stage,error,sizeof(error)) && !stage.count);
        unchanged(&native,other);
    }
    join(download,root,"too-many.zip");
    {
        int ze; zip_t *z=zip_open(download,ZIP_CREATE|ZIP_EXCL,&ze); assert(z);
        for (unsigned i=0;i<1025;i++) {
            char name[32]; assert(snprintf(name,sizeof(name),"entry-%u",i)<(int)sizeof(name)); add(z,name,"",0);
        }
        assert(!zip_close(z));
    }
    assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,download,36,&stage,error,sizeof(error)) && !stage.count);
    unchanged(&native,other);
    join(download,root,"too-large.zip"); bundle(download,NULL,0);
    join(path,root,"sparse-fixture");
    {
        FILE *file=fopen(path,"wb"); assert(file);
        assert(!ftruncate(fileno(file),64*1024*1024+1) && !fclose(file));
        int ze; zip_t *z=zip_open(download,0,&ze); assert(z);
        zip_source_t *source=zip_source_file(z,path,0,-1); assert(source);
        zip_int64_t index=zip_file_add(z,"data/00000001/huge",source,0); assert(index>=0);
        assert(!zip_set_file_compression(z,(zip_uint64_t)index,ZIP_CM_DEFLATE,1) && !zip_close(z));
    }
    assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,download,36,&stage,error,sizeof(error)) && !stage.count);
    unchanged(&native,other);
    /* An explicit omitted component is not an instruction to delete its target. */
    join(download,root,"extra-only.zip"); bundle(download,NULL,3);
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,download,37,&stage,error,sizeof(error)) && stage.count==1);
    assert(!strcmp(stage.destination[0],native.extdata_directory));
    vp_native_discard(&stage); vp_native_cleanup(); unchanged(&native,other);
    /* First pull has no live target, but still validates and prepares both roots. */
    join(download,root,"first-pull.zip"); bundle(download,NULL,0);
    {
        VpNativeSave missing=native;
        join(missing.data_directory,root,"missing/data"); join(missing.extdata_directory,root,"missing/extra");
        assert(vp_native_prepare_download(&missing,VP_SYNC_SAVES,download,38,&stage,error,sizeof(error)) && stage.count==2);
        assert(access(missing.data_directory,F_OK) && access(missing.extdata_directory,F_OK));
        assert(vp_native_commit(&stage,error,sizeof(error)));
        join(path,missing.data_directory,"00000001/save.bin"); expect(path,"new-save",8);
        join(path,missing.extdata_directory,"user/save.bin"); expect(path,"new-extra",9);
    }
    unchanged(&native,other);
    join(download,root,"good.zip"); bundle(download,NULL,0);
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,download,40,&stage,error,sizeof(error)) && stage.count==2);
    unchanged(&native,other);
    strcpy(path,stage.directory[0]); vp_native_discard(&stage);
    assert(!stage.count && !access(path,F_OK)); vp_native_cleanup(); assert(access(path,F_OK));
    unchanged(&native,other);
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,download,41,&stage,error,sizeof(error)));
    Failure failure={0}; VpStateFileOps ops={fail_move,&failure};
    assert(!vp_native_commit_with_ops(&stage,&ops,error,sizeof(error)) && failure.calls>=6);
    unchanged(&native,other); vp_native_discard(&stage); vp_native_cleanup();
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,download,42,&stage,error,sizeof(error)));
    assert(snprintf(path,sizeof(path),"%s.vp-recovery",native.data_directory)<(int)sizeof(path));
    assert(!mkdir(path,0700));
    assert(!vp_native_commit(&stage,error,sizeof(error))); unchanged(&native,other);
    assert(!rmdir(path)); vp_native_discard(&stage); vp_native_cleanup();
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,download,43,&stage,error,sizeof(error)));
    assert(vp_native_commit(&stage,error,sizeof(error)) && !stage.count);
    join(path,native.data_directory,"00000001/save.bin"); expect(path,"new-save",8);
    join(path,native.data_directory,"00000001/stale.bin"); assert(access(path,F_OK));
    join(path,native.extdata_directory,"user/save.bin"); expect(path,"new-extra",9); expect(other,"unrelated",9);
    vp_native_cleanup();
    /* Failed recovery is never a cleanup candidate or silently overwritten. */
    assert(vp_native_prepare_download(&native,VP_SYNC_SAVES,download,44,&stage,error,sizeof(error)));
    failure=(Failure){0,true};
    assert(!vp_native_commit_with_ops(&stage,&ops,error,sizeof(error)));
    vp_native_discard(&stage); vp_native_cleanup();
    assert(snprintf(path,sizeof(path),"%s.vp-recovery/00000001/save.bin",native.data_directory)<(int)sizeof(path));
    expect(path,"new-save",8); expect(other,"unrelated",9);
    manifest_entry_limit(root);
    puts("native ZIP validation, deterministic upload, deferred cleanup and two-target rollback: PASS");
    return 0;
}
