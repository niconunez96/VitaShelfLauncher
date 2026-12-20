#define _POSIX_C_SOURCE 200809L
#include "rom_folders.h"
#include "vita_titles.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static VpCatalog catalog, scan;
static VpBrowser browser;

int main(void) {
    char root[]="/tmp/vitashelf-folders-XXXXXX";
    VpFolders folders={0};
    int snes=vp_folder_system("snes"), missing[VP_FOLDER_SYSTEMS];
    bool partial;
    VpPlatformGroup groups[4];
    assert(mkdtemp(root) && !chdir(root));
    assert(!mkdir("ux0:data",0700) && !mkdir("ux0:data/vitashelflauncher",0700));
    assert(!mkdir("ux0:roms",0700) && !mkdir("ux0:roms/USA",0700));
    assert(!mkdir("ux0:roms/Europe",0700));
    assert(!fclose(fopen("ux0:roms/USA/Game.SFC","wb")));
    assert(!fclose(fopen("ux0:roms/track.bin","wb")));
    assert(!symlink(".","ux0:roms/loop"));
    assert(vp_browser_open(&browser,"ux0:roms") && browser.count==2);
    assert(vp_browser_step(&browser,0) && !strcmp(browser.path,"ux0:roms/Europe"));
    assert(!browser.count && vp_browser_step(&browser,-1));
    assert(!vp_folder_set(&folders,snes,"ux0:roms/../data"));
    assert(!vp_folder_set(&folders,vp_folder_system("psp"),browser.path));
    assert(vp_folder_set(&folders,snes,browser.path));
    assert(vp_folder_set(&folders,vp_folder_system("dreamcast"),"ux0:roms"));
    vp_folders_load(&folders);
    assert(!vp_folders_scan(&folders,&scan,&partial) && !partial && scan.count==1);
    assert(!strcmp(scan.items[0].launch_target,"ux0:roms/USA/Game.SFC"));
    assert(scan.items[0].installed && !strcmp(scan.items[0].title,"Game"));
    VpItem remote=scan.items[0];
    remote.source=VP_SOURCE_ROMM;
    strcpy(remote.id,"romm:1");
    remote.installed=false;
    assert(vp_catalog_add(&catalog,&remote));
    assert(!vp_folders_publish(&catalog,&scan) && catalog.count==2);
    assert(vp_missing_systems(&catalog,missing)==6);
    assert(vp_catalog_library_platforms(&catalog,NULL,groups,4)==3);
    assert(groups[1].count==0 && groups[2].count==2);
    catalog.items[0].installed=true;
    assert(!vp_folders_publish(&catalog,&scan) && catalog.count==1);
    assert(vp_folder_set(&folders,snes,""));
    vp_folders_load(&folders);
    assert(!folders.paths[snes][0] && !access("ux0:roms/USA/Game.SFC",F_OK));
    assert(vp_folder_set(&folders,snes,"uma0:missing"));
    assert(!vp_folders_scan(&folders,&scan,&partial) && partial);
    assert(!unlink("ux0:roms/USA/Game.SFC") && !unlink("ux0:roms/track.bin"));
    assert(!unlink("ux0:roms/loop") && !rmdir("ux0:roms/USA") && !rmdir("ux0:roms/Europe"));
    assert(!unlink("ux0:data/vitashelflauncher/folders.ini"));
    assert(!rmdir("ux0:data/vitashelflauncher") && !rmdir("ux0:data") && !rmdir("ux0:roms"));
    assert(!chdir("/") && !rmdir(root));
    return 0;
}
