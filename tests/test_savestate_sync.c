#define _POSIX_C_SOURCE 200809L
#include "savestate_sync.h"
#include "savestate_http.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int downloads,uploads,updates,preview_requests;
static bool transfer_ok=true;
static bool save_mode;
static const char *native_core, *native_extension, *native_download;
static bool expect_image;
static const char *download_bytes="remote bytes";
static size_t download_len;
static const unsigned char preview_png[]={
    0x89,'P','N','G',0x0D,0x0A,0x1A,0x0A,
    0,0,0,13,'I','H','D','R',
    0,0,0,1,0,0,0,1,8,6,0,0,0
};
static const char *metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"remote.state\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"gpsp\"}]";
static void put(const char *path,const char *bytes) {
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(bytes,1,strlen(bytes),f)==strlen(bytes)); assert(!fclose(f));
}
static void expect(const char *path,const char *bytes) {
    char buffer[32]={0}; FILE *f=fopen(path,"rb"); assert(f);
    assert(fread(buffer,1,sizeof(buffer)-1,f)==strlen(bytes)); assert(!fclose(f));
    assert(!strcmp(buffer,bytes));
}
long vp_states_http_json(const VpRommConfig *c,const char *url,char *out,size_t cap,char *error,size_t ecap) {
    (void)c;(void)error;(void)ecap;
    assert(!strcmp(url,save_mode?"https://fixture.invalid/romm/api/saves?rom_id=7":"https://fixture.invalid/romm/api/states?rom_id=7"));
    (void)snprintf(out,cap,"%s",metadata); return 200;
}
bool vp_states_http_download(const VpRommConfig *c,const char *url,const char *path,size_t max,char *err,size_t cap) {
    char expected[512];
    (void)max;(void)err;(void)cap; downloads++;
    if (strstr(url,"/screenshots/")) {
        preview_requests++;
        (void)snprintf(expected,sizeof(expected),"%s/api/screenshots/5/content",c->base_url);
        assert(!strcmp(url,expected));
        if (transfer_ok) {
            FILE *f=fopen(path,"wb"); assert(f);
            assert(fwrite(preview_png,1,sizeof(preview_png),f)==sizeof(preview_png)); assert(!fclose(f));
        }
        return transfer_ok;
    }
    (void)snprintf(expected,sizeof(expected),"%s/api/%s/9/content",c->base_url,save_mode?"saves":"states");
    assert(!strcmp(url,expected));
    if (transfer_ok) {
        if (native_download) {
            unsigned char buffer[4096]; size_t n;
            FILE *in=fopen(native_download,"rb"),*out=fopen(path,"wb"); assert(in && out);
            while ((n=fread(buffer,1,sizeof(buffer),in))) assert(fwrite(buffer,1,n,out)==n);
            assert(!ferror(in) && !fclose(in) && !fclose(out)); return true;
        }
        size_t n=download_len?download_len:strlen(download_bytes);
        FILE *f=fopen(path,"wb"); assert(f);
        assert(fwrite(download_bytes,1,n,f)==n); assert(!fclose(f));
    }
    return transfer_ok;
}
bool vp_saves_http_upload(const VpRommConfig *c,const char *url,const char *source,const char *name,
                           char *out,size_t cap,char *err,size_t ecap) {
    (void)c;(void)err;(void)ecap; uploads++;
    if (native_core) {
        char expected[512];
        assert(snprintf(expected,sizeof(expected),"https://fixture.invalid/romm/api/saves?rom_id=7&emulator=%s",native_core)<(int)sizeof(expected));
        assert(!strcmp(url,expected));
        assert(snprintf(expected,sizeof(expected),"Game-12345.%s",native_extension)<(int)sizeof(expected));
        assert(!strcmp(name,expected));
        if (!strcmp(native_extension,"sav")) expect(source,"remote bytes");
        else { FILE *f=fopen(source,"rb"); char magic[2]; assert(f && fread(magic,1,2,f)==2 && !memcmp(magic,"PK",2) && !fclose(f)); }
        (void)snprintf(out,cap,"{\"id\":10}"); return transfer_ok;
    }
    assert(!strcmp(url,"https://fixture.invalid/romm/api/saves?rom_id=7&emulator=gpsp"));
    assert(!strcmp(name,"Game-12345.srm")); expect(source,"remote bytes");
    (void)snprintf(out,cap,"{\"id\":10}"); return transfer_ok;
}
bool vp_states_http_upload(const VpRommConfig *c,const char *url,const char *source,const char *name,
                            const char *image,char *out,size_t cap,char *err,size_t ecap) {
    (void)c;(void)err;(void)ecap; uploads++;
    if (native_core) {
        char expected[512];
        assert(snprintf(expected,sizeof(expected),"https://fixture.invalid/romm/api/states?rom_id=7&emulator=%s",native_core)<(int)sizeof(expected));
        assert(!strcmp(url,expected));
        assert(snprintf(expected,sizeof(expected),"Game-12345.%s",native_extension)<(int)sizeof(expected));
        assert(!strcmp(name,expected) && !!image[0]==expect_image);
        if (expect_image) {
            FILE *f=fopen(image,"rb"); unsigned char bytes[sizeof(preview_png)]; assert(f);
            assert(fread(bytes,1,sizeof(bytes),f)==sizeof(bytes) && !memcmp(bytes,preview_png,sizeof(bytes)) && !fclose(f));
        }
        FILE *f=fopen(source,"rb"); unsigned char bytes[512]; assert(f);
        assert(fread(bytes,1,sizeof(bytes),f)==download_len && !memcmp(bytes,download_bytes,download_len) && !fclose(f));
        (void)snprintf(out,cap,"{\"id\":10}"); return transfer_ok;
    }
    assert(!strcmp(url,"https://fixture.invalid/romm/api/states?rom_id=7&emulator=gpsp"));
    assert(!strcmp(name,"Game-12345.state") && !image[0]); expect(source,"remote bytes");
    (void)snprintf(out,cap,"{\"id\":10}"); return transfer_ok;
}
bool vp_saves_http_update(const VpRommConfig *c,const char *url,const char *source,const char *name,
                           char *out,size_t cap,char *err,size_t ecap) {
    (void)c;(void)err;(void)ecap; updates++;
    assert(!strcmp(url,"https://fixture.invalid/romm/api/saves/9"));
    assert(!strcmp(name,"Game.sav")); expect(source,"remote bytes");
    (void)snprintf(out,cap,"{\"id\":9}"); return transfer_ok;
}
bool vp_states_http_update(const VpRommConfig *c,const char *url,const char *source,const char *name,
                            const char *image,char *out,size_t cap,char *err,size_t ecap) {
    (void)c;(void)err;(void)ecap; updates++;
    assert(!strcmp(url,"https://fixture.invalid/romm/api/states/9"));
    assert(!strcmp(name,"remote.state") && !image[0]); expect(source,"remote bytes");
    (void)snprintf(out,cap,"{\"id\":9}"); return transfer_ok;
}
static void binary(const char *path,const void *bytes,size_t n) {
    assert(vp_state_prepare_parent(path)); FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(bytes,1,n,f)==n && !fclose(f));
}
static void native_workers(const char *root,VpStateTask *task,const VpRommConfig *config,VpItem *item) {
    static const unsigned char ds[]={'D','S','V','S',3,0,0,0,0,0,0,3,0};
    unsigned char rom[0xa00]={0},cst[257]={0};
    char path[VP_STATE_PATH],archive[VP_STATE_PATH],staged[VP_STATE_PATH],metadata_bytes[16]={0};
    unsigned long long title=0x0004000000123400ULL;
    memset(task,0,sizeof(*task)); vp_launch_config_init(&task->launches);
    strcpy(task->dsvita_root,root); strcpy(task->azahar_root,root); task->nonce=12345;
    strcpy(item->platform,"nds");
    assert(snprintf(item->launch_target,sizeof(item->launch_target),"%s/native/Game.nds",root)<(int)sizeof(item->launch_target));
    binary(item->launch_target,"rom",3);
    native_core="dsvita"; native_extension="sav"; save_mode=false;
    metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"remote.sav\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"dsvita\"}]";
    task->operation=VP_STATE_OP_LIST;
    assert(vp_state_task_run(task,config,item) && task->native.backend==VP_SYNC_BACKEND_DSVITA && task->native.count==1);
    assert(task->native.slot_number[0]==1 && !task->local[0].exists);
    task->selected=task->remote.states[0]; task->operation=VP_STATE_OP_PULL;
    download_bytes=(const char *)ds; download_len=sizeof(ds);
    assert(vp_state_task_run(task,config,item) && !task->local[0].exists);
    assert(access(task->paths.slot[0],F_OK));
    vp_state_task_discard(task); assert(access(task->paths.slot[0],F_OK));
    assert(vp_state_task_run(task,config,item) && vp_state_task_commit(task));
    assert(task->local[0].exists && task->local[0].size==sizeof(ds));
    task->operation=VP_STATE_OP_PUSH; assert(vp_state_task_run(task,config,item));
    assert(snprintf(path,sizeof(path),"%s.png",task->paths.slot[0])<(int)sizeof(path));
    binary(path,preview_png,sizeof(preview_png)); expect_image=true;
    assert(vp_state_task_run(task,config,item)); expect_image=false; assert(!remove(path));
    task->overwrite=true; strcpy(task->selected.emulator,"gpsp");
    int prior_updates=updates;
    assert(!vp_state_task_run(task,config,item) && updates==prior_updates);
    task->overwrite=false;
    int before=downloads;
    task->operation=VP_STATE_OP_PULL; strcpy(task->selected.emulator,"azahar");
    assert(!vp_state_task_run(task,config,item) && downloads==before);
    strcpy(task->selected.emulator,"dsvita"); download_bytes="battery"; download_len=7;
    assert(!vp_state_task_run(task,config,item) && !task->staging[0]);
    task->kind=VP_SYNC_SAVES; save_mode=true; task->operation=VP_STATE_OP_LIST;
    assert(vp_state_task_run(task,config,item) && !task->local[0].exists);
    task->selected=task->remote.states[0]; task->operation=VP_STATE_OP_PULL;
    download_bytes=(const char *)ds; download_len=sizeof(ds);
    assert(!vp_state_task_run(task,config,item) && access(task->paths.slot[0],F_OK));
    download_bytes="remote bytes"; download_len=0;
    assert(vp_state_task_run(task,config,item) && vp_state_task_commit(task));
    task->operation=VP_STATE_OP_PUSH; assert(vp_state_task_run(task,config,item));
    strcpy(item->platform,"3ds");
    assert(snprintf(item->launch_target,sizeof(item->launch_target),"%s/native/Game.cxi",root)<(int)sizeof(item->launch_target));
    memcpy(rom+0x100,"NCCH",4); rom[0x104]=5; rom[0x181]=4; rom[0x18f]=4;
    for (unsigned i=0;i<8;i++) { rom[0x118+i]=(unsigned char)(title>>(i*8)); rom[0x3c8+i]=rom[0x118+i]; rom[0x400+i]=rom[0x118+i]; }
    rom[0x430]=0x34; rom[0x431]=0x12; binary(item->launch_target,rom,sizeof(rom));
    native_core="azahar"; native_extension="cst"; save_mode=false;
    task->kind=VP_SYNC_STATES; task->operation=VP_STATE_OP_LIST; task->native.page=2;
    metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"remote.cst\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"azahar\"}]";
    assert(vp_state_task_run(task,config,item) && task->native.count==1 && task->native.slot_number[0]==9);
    memcpy(cst,"CST\033",4); memcpy(cst+4,rom+0x118,8); cst[256]=1;
    download_bytes=(const char *)cst; download_len=sizeof(cst);
    task->selected=task->remote.states[0]; task->operation=VP_STATE_OP_PULL;
    assert(vp_state_task_run(task,config,item) && vp_state_task_commit(task));
    task->operation=VP_STATE_OP_PUSH; assert(vp_state_task_run(task,config,item));
    task->kind=VP_SYNC_SAVES; save_mode=true; task->operation=VP_STATE_OP_LIST;
    metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"remote.zip\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"azahar\"}]";
    assert(vp_state_task_run(task,config,item) && !task->local[0].exists);
    assert(snprintf(path,sizeof(path),"%s/00000001/save.bin",task->native.data_directory)<(int)sizeof(path));
    binary(path,"new data",8);
    assert(snprintf(path,sizeof(path),"%s/00000001.metadata",task->native.data_directory)<(int)sizeof(path));
    binary(path,metadata_bytes,sizeof(metadata_bytes));
    assert(snprintf(path,sizeof(path),"%s/user/save.bin",task->native.extdata_directory)<(int)sizeof(path)); binary(path,"new extra",9);
    assert(snprintf(path,sizeof(path),"%s/metadata",task->native.extdata_directory)<(int)sizeof(path)); binary(path,metadata_bytes,sizeof(metadata_bytes));
    assert(vp_native_prepare_upload(&task->native,VP_SYNC_SAVES,task->paths.slot[0],99,archive,sizeof(archive),task->error,sizeof(task->error)));
    assert(snprintf(path,sizeof(path),"%s/00000001/save.bin",task->native.data_directory)<(int)sizeof(path)); put(path,"old data");
    task->selected=task->remote.states[0]; task->operation=VP_STATE_OP_PULL; native_download=archive;
    assert(vp_state_task_run(task,config,item) && task->native_stage.count==2); expect(path,"old data");
    strcpy(staged,task->native_stage.directory[0]); vp_state_task_discard(task); expect(path,"old data");
    assert(!access(staged,F_OK));
    task->nonce++;
    assert(vp_state_task_run(task,config,item) && access(staged,F_OK));
    assert(vp_state_task_commit(task)); expect(path,"new data");
    assert(task->local[0].exists && task->local[0].size==49);
    task->operation=VP_STATE_OP_PUSH; task->nonce=12345; native_extension="zip";
    assert(vp_state_task_run(task,config,item));
    before=uploads; transfer_ok=false;
    assert(!vp_state_task_run(task,config,item) && uploads==before+1); expect(path,"new data");
    transfer_ok=true;
    before=uploads; assert(vp_launch_config_set(&task->launches,"rom.7","OTHER"));
    assert(!vp_state_task_run(task,config,item) && uploads==before);
    vp_state_task_discard(task); vp_native_cleanup();
    native_core=native_download=NULL;
}
int main(void) {
    char scratch[512],*root,error[192];
    const char *temporary=getenv("TMPDIR");
    assert(snprintf(scratch,sizeof(scratch),"%s/state-sync-XXXXXX",temporary?temporary:"/tmp")<(int)sizeof(scratch));
    root=mkdtemp(scratch);
    VpStateTask *task=calloc(1,sizeof(*task)); VpRommConfig config={0}; VpItem item={0};
    assert(root && task); printf("scratch: %s\n",root); fflush(stdout); assert(!chdir(root));
    strcpy(config.base_url,"https://fixture.invalid/romm");
    item.source=VP_SOURCE_ROMM; item.kind=VP_KIND_ROM; item.installed=true;
    strcpy(item.id,"romm:7"); strcpy(item.remote_id,"7"); strcpy(item.platform,"gba");
    (void)snprintf(item.launch_target,sizeof(item.launch_target),"%s/roms/Game.gba",root);
    vp_launch_config_init(&task->launches); strcpy(task->retroarch_root,root);
    task->operation=VP_STATE_OP_LIST;
    assert(vp_state_task_run(task,&config,&item));
    assert(task->remote.count==1 && !task->local[0].exists);
    task->selected=task->remote.states[0]; task->slot=0; task->nonce=12345;
    assert(vp_state_prepare_parent(task->paths.slot[0])); put(task->paths.slot[0],"old bytes");
    task->operation=VP_STATE_OP_PULL;
    assert(vp_state_task_run(task,&config,&item)); expect(task->paths.slot[0],"old bytes");
    /* A canceled/stale UI discards staging before any local overwrite. */
    vp_state_task_discard(task); expect(task->paths.slot[0],"old bytes");
    assert(vp_state_task_run(task,&config,&item));
    assert(vp_state_task_commit(task)); expect(task->paths.slot[0],"remote bytes");
    assert(task->local[0].exists); vp_state_task_discard(task);
    transfer_ok=false;
    assert(!vp_state_task_run(task,&config,&item)); expect(task->paths.slot[0],"remote bytes");
    /* The UI has already confirmed the mismatch; the worker must honor that choice. */
    transfer_ok=true; strcpy(task->selected.emulator,"snes9x");
    assert(vp_state_task_run(task,&config,&item)); assert(downloads==4);
    vp_state_task_discard(task); expect(task->paths.slot[0],"remote bytes");
    strcpy(config.base_url,"https://fixture.invalid/team/states/romm");
    strcpy(task->selected.emulator,"gpsp"); strcpy(task->selected.screenshot_id,"5");
    task->nonce=12346;
    assert(vp_state_task_run(task,&config,&item)); assert(preview_requests==1);
    vp_state_task_discard(task); expect(task->paths.slot[0],"remote bytes");
    strcpy(config.base_url,"https://fixture.invalid/romm");
    task->selected.screenshot_id[0]=0; task->nonce=12345;
    /* Preview snapshots are grouped by console under cache/rommstate/<platform>. */
    {
        char expected[VP_STATE_PATH];
        strcpy(item.platform,"Super Nintendo!");
        assert(vp_launch_config_set(&task->launches,"rom.7","RETROVITA:app0:/gpsp_libretro.self"));
        task->operation=VP_STATE_OP_PREVIEW;
        task->selected.screenshot_id[0]='5'; task->selected.screenshot_id[1]=0;
        task->nonce=777;
        assert(vp_state_task_run(task,&config,&item));
        assert(snprintf(expected,sizeof(expected),"ux0:data/vitashelflauncher/cache/rommstate/super_nintendo/state-777.png")<(int)sizeof(expected));
        assert(!strcmp(task->preview_staging,expected));
        vp_state_task_discard(task);
        task->selected.screenshot_id[0]=0;
    }
    strcpy(item.platform,"gba");
    assert(vp_launch_config_remove(&task->launches,"rom.7"));
    task->nonce=12345;
    transfer_ok=true; task->operation=VP_STATE_OP_PUSH;
    assert(vp_state_task_run(task,&config,&item)); assert(uploads==1);
    expect(task->paths.slot[0],"remote bytes");
    /* Overwrite replaces the selected remote entry in place. */
    task->overwrite=true;
    assert(vp_state_task_run(task,&config,&item) && updates==1 && uploads==1);
    task->selected.missing=true;
    assert(!vp_state_task_run(task,&config,&item) && updates==1);
    task->selected.missing=false;
    strcpy(task->selected.emulator,"snes9x");
    assert(!vp_state_task_run(task,&config,&item) && updates==1);
    strcpy(task->selected.emulator,"gpsp"); task->overwrite=false;
    metadata="{\"items\":[]}"; task->operation=VP_STATE_OP_LIST;
    assert(!vp_state_task_run(task,&config,&item));
    assert(vp_state_paths(&item,&task->launches,root,&task->paths,error,sizeof(error)));
    assert(!remove(task->paths.slot[0]));
    /* Preserve populated siblings while pulling slot 1, including a fresh task. */
    {
        const char *old[]={"slot zero","unused","slot two","slot three"};
        VpStateTask *reopened=calloc(1,sizeof(*reopened));
        char image[VP_STATE_PATH]; unsigned char actual[sizeof(preview_png)];
        assert(reopened);
        metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"remote.state\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"gpsp\"}]";
        for (size_t i=0;i<VP_STATE_SLOTS;i++) if (i!=1) {
            put(task->paths.slot[i],old[i]);
            assert(snprintf(image,sizeof(image),"%s.png",task->paths.slot[i])<(int)sizeof(image));
            put(image,old[i]);
        }
        put("states/Game.statezu","legacy state");
        put("states/Game.statezu.png","legacy image");
        task->operation=VP_STATE_OP_LIST;
        assert(vp_state_task_run(task,&config,&item));
        assert(!task->local[1].exists && !task->local[1].preview[0]);
        task->selected=task->remote.states[0];
        strcpy(task->selected.screenshot_id,"5");
        task->slot=1; task->operation=VP_STATE_OP_PULL;
        assert(vp_state_task_run(task,&config,&item));
        assert(vp_state_task_commit(task)); vp_state_task_discard(task);
        vp_launch_config_init(&reopened->launches);
        strcpy(reopened->retroarch_root,root);
        reopened->operation=VP_STATE_OP_LIST;
        assert(vp_state_task_run(reopened,&config,&item));
        for (size_t i=0;i<VP_STATE_SLOTS;i++) {
            assert(reopened->local[i].exists && reopened->local[i].preview[0]);
            expect(reopened->paths.slot[i],i==1?"remote bytes":old[i]);
            assert(snprintf(image,sizeof(image),"%s.png",reopened->paths.slot[i])<(int)sizeof(image));
            assert(!strcmp(reopened->local[i].preview,image));
            if (i==1) {
                FILE *f=fopen(image,"rb"); assert(f);
                assert(fread(actual,1,sizeof(actual),f)==sizeof(actual));
                assert(fgetc(f)==EOF && !fclose(f));
                assert(!memcmp(actual,preview_png,sizeof(actual)));
            } else expect(image,old[i]);
            assert(!remove(image)); assert(!remove(reopened->paths.slot[i]));
        }
        expect("states/Game.statezu","legacy state");
        expect("states/Game.statezu.png","legacy image");
        assert(!remove("states/Game.statezu"));
        assert(!remove("states/Game.statezu.png")); free(reopened);
    }
    /* Download each slot independently, then rescan as reopening the modal does.
     * A malformed legacy file must not count as any slot or be modified. */
    put("states/Game.statezu","legacy bytes");
    put("states/Game.statezu.png","legacy preview");
    metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"remote.state\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"gpsp\"}]";
    for (size_t slot=0;slot<VP_STATE_SLOTS;slot++) {
        char preview[VP_STATE_PATH];
        task->operation=VP_STATE_OP_LIST;
        assert(vp_state_task_run(task,&config,&item));
        for (size_t i=0;i<VP_STATE_SLOTS;i++) assert(!task->local[i].exists);
        task->selected=task->remote.states[0]; task->slot=slot;
        strcpy(task->selected.screenshot_id,"5");
        task->operation=VP_STATE_OP_PULL;
        assert(vp_state_task_run(task,&config,&item) && vp_state_task_commit(task));
        vp_state_task_discard(task);
        for (size_t refresh=0;refresh<2;refresh++) {
            for (size_t i=0;i<VP_STATE_SLOTS;i++) {
                assert(task->local[i].exists==(i==slot));
                if (i==slot) {
                    expect(task->paths.slot[i],"remote bytes");
                    assert(snprintf(preview,sizeof(preview),"%s.png",task->paths.slot[i])<(int)sizeof(preview));
                    assert(!strcmp(task->local[i].preview,preview));
                } else {
                    assert(access(task->paths.slot[i],F_OK)!=0);
                    assert(!task->local[i].preview[0]);
                }
            }
            task->operation=VP_STATE_OP_LIST;
            assert(vp_state_task_run(task,&config,&item));
        }
        expect("states/Game.statezu","legacy bytes");
        expect("states/Game.statezu.png","legacy preview");
        assert(!remove(task->paths.slot[slot])); assert(!remove(preview));
    }
    assert(!remove("states/Game.statezu")); assert(!remove("states/Game.statezu.png"));
    task->slot=0;
    save_mode=true; task->kind=VP_SYNC_SAVES;
    metadata="[{\"id\":9,\"rom_id\":7,\"file_name\":\"Game.sav\",\"updated_at\":\"2026-11-30T00:00:00Z\",\"emulator\":\"mGBA\"}]";
    task->operation=VP_STATE_OP_LIST;
    assert(vp_state_task_run(task,&config,&item));
    assert(task->remote.count==1 && !task->paths.slot[1][0]);
    task->selected=task->remote.states[0];
    assert(vp_state_prepare_parent(task->paths.slot[0])); put(task->paths.slot[0],"old save");
    task->operation=VP_STATE_OP_PULL;
    assert(vp_state_task_run(task,&config,&item)); expect(task->paths.slot[0],"old save");
    vp_state_task_discard(task); expect(task->paths.slot[0],"old save");
    assert(vp_state_task_run(task,&config,&item) && vp_state_task_commit(task));
    expect(task->paths.slot[0],"remote bytes"); vp_state_task_discard(task);
    task->operation=VP_STATE_OP_PUSH;
    assert(vp_state_task_run(task,&config,&item) && uploads==2);
    task->overwrite=true;
    assert(vp_state_task_run(task,&config,&item) && updates==2);
    task->overwrite=false;
    task->operation=VP_STATE_OP_PULL;
    int before=downloads;
    strcpy(task->selected.name,"Game.state");
    assert(!vp_state_task_run(task,&config,&item) && downloads==before);
    strcpy(task->selected.name,"Game.srm"); download_bytes="#RZIPv compressed";
    assert(!vp_state_task_run(task,&config,&item));
    assert(!task->staging[0]); expect(task->paths.slot[0],"remote bytes");
    task->slot=1;
    assert(!vp_state_task_run(task,&config,&item));
    assert(!remove(task->paths.slot[0])); assert(!rmdir("savefiles/gpSP")); assert(!rmdir("savefiles"));
    assert(!rmdir("states"));
    {
        char preview_dir[512];
        assert(snprintf(preview_dir,sizeof(preview_dir),"ux0:data/vitashelflauncher/cache/rommstate/super_nintendo")<(int)sizeof(preview_dir));
        (void)rmdir(preview_dir);
        (void)rmdir("ux0:data/vitashelflauncher/cache/rommstate");
        (void)rmdir("ux0:data/vitashelflauncher/cache");
        (void)rmdir("ux0:data/vitashelflauncher");
        (void)rmdir("ux0:data");
        (void)rmdir("ux0:");
    }
    native_workers(root,task,&config,&item);
    printf("scratch: %s\n",root);
    assert(!chdir("/"));
    puts("savestate worker staging, failure, confirmed core override and upload: PASS");
    free(task); return 0;
}
