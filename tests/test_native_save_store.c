#define _POSIX_C_SOURCE 200809L
#include "native_save_store.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path,const void *data,size_t size) {
    assert(vp_state_prepare_parent(path));
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fwrite(data,1,size,f)==size && !fclose(f));
}
static void join(char *out,const char *root,const char *tail) {
    assert(snprintf(out,VP_STATE_PATH,"%s/%s",root,tail)<VP_STATE_PATH);
}
static void le64(unsigned char *out,unsigned long long value) {
    for (unsigned i=0;i<8;i++) out[i]=(unsigned char)(value>>(i*8));
}
static const unsigned char snapshot[]={'D','S','V','S',3,0,0,0,0,0,0,3,0};

int main(void) {
    char scratch[VP_STATE_PATH],path[VP_STATE_PATH],expected[VP_STATE_PATH];
    char error[VP_TEXT],name[VP_PATH],prepared[VP_STATE_PATH];
    VpItem item={0}; VpLaunchConfig config; VpNativeSave native; VpStatePaths paths;
    VpLocalState local[VP_STATE_SLOTS]; VpNativeStage stage;
    const unsigned long long title=0x0004000000123400ULL, extra=0x1234;
    unsigned char rom[0xa00]={0},state[257]={0};
    const char *base=getenv("TMPDIR");
    int written=snprintf(scratch,sizeof(scratch),"%s/native-store-XXXXXX",base?base:"/tmp");
    assert(written>0 && written<(int)sizeof(scratch));
    char *root=mkdtemp(scratch); assert(root);
    printf("scratch: %s\n",root); fflush(stdout);
    vp_launch_config_init(&config);
    item.source=VP_SOURCE_ROMM; item.kind=VP_KIND_ROM; item.installed=true;
    strcpy(item.remote_id,"7"); strcpy(item.platform,"nds");
    join(item.launch_target,root,"roms/Game.nds"); put(item.launch_target,"rom",3);
    assert(vp_native_resolve(&item,&config,"",NULL,VP_SYNC_SAVES,0,&native,&paths,error,sizeof(error)));
    assert(!strcmp(paths.slot[0],"ux0:data/dsvita/saves/Game.nds.sav"));
    assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_SAVES,0,&native,&paths,error,sizeof(error)));
    join(expected,root,"saves/Game.nds.sav"); assert(!strcmp(paths.slot[0],expected));
    assert(native.backend==VP_SYNC_BACKEND_DSVITA && native.count==1 && !paths.slot[1][0]);
    assert(!strcmp(paths.core_id,"dsvita") && !strcmp(paths.core_name,"DSVita"));
    assert(vp_native_scan(&native,VP_SYNC_SAVES,&paths,local,error,sizeof(error)) && !local[0].exists);
    put(paths.slot[0],"battery",7);
    assert(vp_native_prepare_upload(&native,VP_SYNC_SAVES,paths.slot[0],1,prepared,sizeof(prepared),error,sizeof(error)));
    assert(!strcmp(prepared,paths.slot[0]));
    assert(vp_native_upload_name(&native,VP_SYNC_SAVES,&item,1,name,sizeof(name)) && !strcmp(name,"Game-1.sav"));
    join(path,root,"download.sav"); put(path,snapshot,sizeof(snapshot));
    assert(!vp_native_prepare_download(&native,VP_SYNC_SAVES,path,1,&stage,error,sizeof(error)) && !stage.count && error[0]);
    assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,0,&native,&paths,error,sizeof(error)));
    assert(native.total==1 && native.count==1 && native.slot_number[0]==1);
    join(expected,root,"roms/savestates/Game-1.sav"); assert(!strcmp(expected,paths.slot[0]));
    for (unsigned i=1;i<=6;i++) {
        assert(snprintf(path,sizeof(path),"%s/roms/savestates/Game-%u.sav",root,i)<(int)sizeof(path));
        put(path,snapshot,sizeof(snapshot));
    }
    join(path,root,"roms/savestates/Other-1.sav"); put(path,"battery",7);
    assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,1,&native,&paths,error,sizeof(error)));
    assert(native.page==1 && native.count==3 && native.total==7);
    assert(native.slot_number[0]==5 && native.slot_number[1]==6 && native.slot_number[2]==7);
    assert(vp_native_scan(&native,VP_SYNC_STATES,&paths,local,error,sizeof(error)));
    assert(local[0].exists && local[0].size==sizeof(snapshot) && !local[2].exists);
    join(path,root,"download.sav"); put(path,"battery",7);
    assert(!vp_native_prepare_download(&native,VP_SYNC_STATES,path,1,&stage,error,sizeof(error)));
    put(path,snapshot,sizeof(snapshot));
    assert(vp_native_prepare_download(&native,VP_SYNC_STATES,path,1,&stage,error,sizeof(error)) && !stage.count);
    assert(vp_native_upload_name(&native,VP_SYNC_STATES,&item,2,name,sizeof(name)) && !strcmp(name,"Game-2.sav"));
    join(item.launch_target,root,"roms/Game.zip");
    assert(!vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,0,&native,&paths,error,sizeof(error)) && error[0] && !paths.slot[0][0]);
    strcpy(item.platform,"3ds"); join(item.launch_target,root,"roms/Game.cxi");
    memcpy(rom+0x100,"NCCH",4); rom[0x104]=5; le64(rom+0x118,title);
    rom[0x181]=4; rom[0x18f]=4;
    le64(rom+0x3c8,title); le64(rom+0x400,title); le64(rom+0x430,extra);
    put(item.launch_target,rom,sizeof(rom));
    assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,2,&native,&paths,error,sizeof(error)));
    assert(native.title_id==title && native.extdata_id==extra && native.page==2 && native.count==1 && native.total==9);
    assert(native.slot_number[0]==9 && !paths.slot[1][0] && !strcmp(paths.core_id,"azahar"));
    join(expected,root,"states/0004000000123400.09.cst"); assert(!strcmp(expected,paths.slot[0]));
    memcpy(state,"CST\033",4); le64(state+4,title); state[256]=1;
    join(path,root,"download.cst"); put(path,state,sizeof(state));
    assert(vp_native_prepare_download(&native,VP_SYNC_STATES,path,2,&stage,error,sizeof(error)));
    state[4]^=1; put(path,state,sizeof(state));
    assert(!vp_native_prepare_download(&native,VP_SYNC_STATES,path,2,&stage,error,sizeof(error)) && !stage.count);
    assert(vp_native_upload_name(&native,VP_SYNC_STATES,&item,3,name,sizeof(name)) && !strcmp(name,"Game-3.cst"));
    assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_SAVES,0,&native,&paths,error,sizeof(error)));
    assert(strstr(native.data_directory,"/title/00040000/00123400/data"));
    assert(strstr(native.extdata_directory,"/extdata/00000000/00001234"));
#if defined(__vita__) || defined(VP_NATIVE_VITA_LAYOUT)
    join(expected,root,"sdmc/title/00040000/00123400/data");
#else
    join(expected,root,"sdmc/Nintendo 3DS/00000000000000000000000000000000/00000000000000000000000000000000/title/00040000/00123400/data");
#endif
    assert(!strcmp(native.data_directory,expected));
    assert(vp_native_upload_name(&native,VP_SYNC_SAVES,&item,3,name,sizeof(name)) && !strcmp(name,"Game-3.zip"));
    /* Encrypted exheaders never supply an extdata ID, even with plausible bytes. */
    rom[0x18f]=0; put(item.launch_target,rom,sizeof(rom));
    assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_SAVES,0,&native,&paths,error,sizeof(error)));
    assert(!native.extdata_id && !native.extdata_directory[0]);
    /* A bounded NCSD main partition has the same identity; out-of-file ranges fail. */
    {
        unsigned char cartridge[0xc00]={0};
        memcpy(cartridge+0x100,"NCSD",4); cartridge[0x120]=1; cartridge[0x124]=5;
        memcpy(cartridge+0x200,rom,sizeof(rom)); put(item.launch_target,cartridge,sizeof(cartridge));
        assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,0,&native,&paths,error,sizeof(error)) && native.title_id==title);
        cartridge[0x124]=6; put(item.launch_target,cartridge,sizeof(cartridge));
        assert(!vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,0,&native,&paths,error,sizeof(error)) && error[0]);
    }
    /* Identity reads are bounded even for multi-gigabyte cartridge images. */
    rom[0x104]=0; rom[0x105]=0; rom[0x106]=0x60; put(item.launch_target,rom,sizeof(rom));
    {
        FILE *file=fopen(item.launch_target,"r+b"); assert(file);
        assert(!ftruncate(fileno(file),(off_t)3*1024*1024*1024) && !fclose(file));
        assert(vp_native_resolve(&item,&config,root,root,VP_SYNC_STATES,0,&native,&paths,error,sizeof(error)) && native.title_id==title);
    }
    assert(vp_launch_config_set(&config,"rom.7","OTHER"));
    assert(!vp_native_resolve(&item,&config,root,root,VP_SYNC_SAVES,0,&native,&paths,error,sizeof(error)));
    assert(vp_launch_config_remove(&config,"rom.7")); strcpy(item.platform,"nds");
    join(item.launch_target,root,"roms/Game.nds"); join(path,root,"linked-root");
    assert(!symlink(root,path));
    assert(!vp_native_resolve(&item,&config,path,root,VP_SYNC_SAVES,0,&native,&paths,error,sizeof(error)) && !paths.slot[0][0]);
    puts("native paths, identity, paging and payload separation: PASS");
    return 0;
}
