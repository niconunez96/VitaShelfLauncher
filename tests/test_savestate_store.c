#define _POSIX_C_SOURCE 200809L
#include "savestate_store.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *data) {
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(data,1,strlen(data),f)==strlen(data)); assert(!fclose(f));
}
static void bytes(const char *path, const char *data) {
    char buf[64]={0}; FILE *f=fopen(path,"rb"); assert(f);
    assert(fread(buf,1,sizeof(buf)-1,f)==strlen(data)); assert(!fclose(f));
    assert(!strcmp(buf,data));
}
static int fail_promotion(const char *from, const char *to, void *context) {
    (void)context;
    if (!strcmp(from,"stage")) return -1;
    return rename(from,to);
}
static int no_overwrite(const char *from,const char *to,void *context) {
    (void)context;
    if (!access(to,F_OK)) return -1;
    return rename(from,to);
}
int main(void) {
    char temporary[512], error[192], expected[512], cfg[512];
    const char *base=getenv("TMPDIR");
    assert(snprintf(temporary,sizeof(temporary),"%s/vp-state-store-XXXXXX",base?base:"/tmp")<(int)sizeof(temporary));
    char *root=mkdtemp(temporary);
    VpItem item={0}; VpLaunchConfig config; VpStatePaths paths; VpLocalState local;
    unsigned int i;
    bool correct_paths=true;
    VpStateFileOps ops={fail_promotion,NULL};
    VpStateFileOps non_overwriting_ops={no_overwrite,NULL};
    assert(root); assert(!chdir(root));
    assert(!mkdir("roms",0700)); assert(!mkdir("config",0700));
    assert(!mkdir("config/Snes9x 2005",0700));
    item.source=VP_SOURCE_ROMM; item.kind=VP_KIND_ROM; item.installed=true;
    strcpy(item.platform,"snes"); strcpy(item.remote_id,"7");
    assert(snprintf(item.launch_target,sizeof(item.launch_target),"%s/roms/A Game.zip",root)>0);
    strcpy(item.fs_name,"DO NOT USE.sfc");
    vp_launch_config_init(&config);
    assert(vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    assert(!strcmp(paths.core_id,"snes9x2005") && !strcmp(paths.core_name,"Snes9x 2005"));
    for (i=0;i<4;i++) {
        (void)snprintf(expected,sizeof(expected),"%s/states/A Game.state%s",root,i==0?"":i==1?"1":i==2?"2":"3");
        assert(!strcmp(expected,paths.slot[i]));
    }
    put("retroarch.cfg","sort_savestates_enable = \"true\"\nsort_savestates_by_content_enable = \"true\"\n");
    assert(vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    (void)snprintf(expected,sizeof(expected),"%s/states/roms/Snes9x 2005/A Game.state",root);
    correct_paths=correct_paths && !strcmp(expected,paths.slot[0]);
    put("config/Snes9x 2005/Snes9x 2005.cfg","savestate_directory = \"default\"\nsort_savestates_enable = \"false\"\n");
    put("config/Snes9x 2005/roms.cfg","savestates_in_content_dir = \"true\"\n");
    assert(vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    (void)snprintf(expected,sizeof(expected),"%s/roms/roms/A Game.state",root);
    correct_paths=correct_paths && !strcmp(expected,paths.slot[0]);
    assert(!mkdir("Custom States",0700));
    (void)snprintf(cfg,sizeof(cfg),"savestates_in_content_dir = \"false\"\nsavestate_directory = \"%s/Custom States\" # comment\n",root);
    put("config/Snes9x 2005/A Game.cfg",cfg);
    assert(vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    (void)snprintf(expected,sizeof(expected),"%s/Custom States/roms/A Game.state",root);
    assert(!strcmp(expected,paths.slot[0]));
    put("config/Snes9x 2005/A Game.cfg","savestate_directory = \"../unsafe\"\n");
    assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)) && error[0] && !paths.slot[0][0]);
    put("config/Snes9x 2005/A Game.cfg","sort_savestates_enable = \"maybe\"\n");
    assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    put("config/Snes9x 2005/A Game.cfg","");
    assert(vp_launch_config_set(&config,"rom.7","RETROVITA:app0:/gpsp_libretro.self"));
    assert(vp_state_paths(&item,&config,root,&paths,error,sizeof(error)) && !strcmp(paths.core_id,"gpsp"));
    assert(vp_launch_config_set(&config,"rom.7","RETROVITA:app0:/unknown_libretro.self"));
    assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    assert(vp_launch_config_set(&config,"rom.7","OTHER:app0:/gpsp_libretro.self"));
    assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    assert(vp_launch_config_remove(&config,"rom.7"));
    item.multi_file=true; assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    item.multi_file=false; item.installed=false; assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    item.installed=true; strcpy(item.launch_target,"/tmp/../escape.sfc");
    assert(!vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    strcpy(item.launch_target,"ux0:data/roms/A Game.zip");
    assert(vp_state_paths(&item,&config,"ux0:data/retroarch",&paths,error,sizeof(error)));
    assert(!strcmp(paths.slot[3],"ux0:data/retroarch/states/A Game.state3"));
    assert(vp_save_paths(&item,&config,"ux0:data/retroarch",&paths,error,sizeof(error)));
    assert(!strcmp(paths.slot[0],"ux0:data/retroarch/savefiles/Snes9x 2005/A Game.srm") && !paths.slot[1][0]);
    (void)snprintf(item.launch_target,sizeof(item.launch_target),"%s/roms/A Game.zip",root);
    put("retroarch.cfg","savefile_directory = \"default\"\nsort_savefiles_enable = \"true\"\nsort_savefiles_by_content_enable = \"true\"\n");
    put("config/Snes9x 2005/Snes9x 2005.cfg","sort_savefiles_enable = \"false\"\n");
    put("config/Snes9x 2005/roms.cfg","savefiles_in_content_dir = \"true\"\n");
    put("config/Snes9x 2005/A Game.cfg","");
    assert(vp_save_paths(&item,&config,root,&paths,error,sizeof(error)));
    (void)snprintf(expected,sizeof(expected),"%s/roms/roms/A Game.srm",root);
    assert(!strcmp(paths.slot[0],expected));
    (void)snprintf(cfg,sizeof(cfg),"savefiles_in_content_dir = \"false\"\nsavefile_directory = \"%s/Custom States\"\n",root);
    put("config/Snes9x 2005/A Game.cfg",cfg);
    assert(vp_save_paths(&item,&config,root,&paths,error,sizeof(error)));
    (void)snprintf(expected,sizeof(expected),"%s/Custom States/roms/A Game.srm",root);
    assert(!strcmp(paths.slot[0],expected));
    put("config/Snes9x 2005/A Game.cfg","savefile_directory = \"../unsafe\"\n");
    assert(!vp_save_paths(&item,&config,root,&paths,error,sizeof(error)));
    put("config/Snes9x 2005/A Game.cfg","save_file_compression = \"true\"\n");
    assert(!vp_save_paths(&item,&config,root,&paths,error,sizeof(error)));
    /* Save-only settings must not change legacy state resolution. */
    assert(vp_state_paths(&item,&config,root,&paths,error,sizeof(error)));
    assert(vp_state_local_read("missing",&local) && !local.exists);
    put("slot",""); assert(vp_state_local_read("slot",&local) && !local.exists);
    put("slot","old"); put("slot.png","png");
    assert(vp_state_local_read("slot",&local) && local.exists && local.size==3);
    assert(strlen(local.updated_at)==19 && !strcmp(local.preview,"slot.png"));
    assert(!vp_state_install("missing","slot")); bytes("slot","old");
    put("stage",""); assert(!vp_state_install("stage","slot")); bytes("slot","old");
    assert(!vp_state_install("roms","slot")); bytes("slot","old");
    put("stage","new"); put("slot.vp-recovery","recovery");
    assert(!vp_state_install("stage","slot")); bytes("slot","old"); bytes("slot.vp-recovery","recovery");
    assert(!remove("slot.vp-recovery"));
    assert(!vp_state_install_with_ops("stage","slot",&ops));
    bytes("stage","new"); bytes("slot","old"); bytes("slot.png","png");
    assert(access("slot.vp-recovery",F_OK) && access("slot.png.vp-recovery",F_OK));
    assert(vp_state_install_with_ops("stage","slot",&non_overwriting_ops)); bytes("slot","new");
    assert(access("slot.png",F_OK));
    assert(!vp_state_install("slot","slot")); bytes("slot","new");
    put("stage","next"); assert(!vp_state_install("stage","missing/slot"));
    bytes("stage","next"); bytes("slot","new");
    put("slot.png","keep image"); put("slot.rtc","keep clock");
    assert(!vp_save_install_with_ops("stage","slot",&ops));
    bytes("slot","new"); bytes("slot.png","keep image"); bytes("slot.rtc","keep clock");
    assert(vp_save_install_with_ops("stage","slot",&non_overwriting_ops));
    bytes("slot","next"); bytes("slot.png","keep image"); bytes("slot.rtc","keep clock");
    put("stage","#RZIPv compressed");
    assert(!vp_save_install("stage","slot")); bytes("slot","next");
    put("stage","DSVS snapshot");
    assert(!vp_save_file_raw("stage") && !vp_save_install("stage","slot"));
    bytes("stage","DSVS snapshot"); bytes("slot","next");
    bytes("slot.png","keep image"); bytes("slot.rtc","keep clock");
    put("stage","CST\033 snapshot");
    assert(!vp_save_file_raw("stage") && !vp_save_install("stage","slot"));
    bytes("stage","CST\033 snapshot"); bytes("slot","next");
    assert(access("slot.vp-recovery",F_OK));
    assert(!remove("slot.png")); assert(!remove("slot.rtc"));
    assert(!remove("stage")); assert(!remove("slot"));
    assert(!remove("retroarch.cfg"));
    assert(!remove("config/Snes9x 2005/A Game.cfg"));
    assert(!remove("config/Snes9x 2005/roms.cfg"));
    assert(!remove("config/Snes9x 2005/Snes9x 2005.cfg"));
    assert(!rmdir("config/Snes9x 2005")); assert(!rmdir("config")); assert(!rmdir("roms"));
    assert(!rmdir("Custom States"));
    assert(!chdir("/")); assert(!rmdir(root));
    if (!correct_paths) { fputs("RetroArch content/core sorting order mismatch\n",stderr); return 1; }
    puts("savestate store: ok"); return 0;
}
