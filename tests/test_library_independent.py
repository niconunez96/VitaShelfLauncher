"""Host regressions for persisted library state and filtered Vita navigation."""
import hashlib
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src/vita/main.c").read_text()


def body(signature):
    start = SOURCE.index(signature)
    return SOURCE[start:SOURCE.index("\n}", start) + 2]


PREFIX = r"""
#include "library_preferences.h"
#include "vita_titles.h"
#include "ui_presentation.h"
#include "vita_stores.h"
#include "i18n.h"
#include "savestate_sync.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define VP_LIBRARY_PREFERENCES_PATH "library.ini"
#define VP_LIBRARY_PREFERENCES_PARTIAL "library.ini.part"
#define VP_LIBRARY_PREFERENCES_LINE 1024
static VpApp app;
static VpRommConfig romm_config;
static bool rename_fails, catalog_view_cache_dirty=true;
static VpLibraryLevel cached_library_level;
static char cached_platform[VP_TEXT];
static VpPlatformGroup platform_groups[VP_MAX_LIBRARY_GROUPS];
static size_t platform_group_count, visible_count_cache, visible_indexes[VP_MAX_ITEMS];
static VpLibraryModal library_modal;
static VpStateScreen state_screen;
static VpItem state_item;
static unsigned long state_generation;
static bool state_textures_dirty;
static int state_requests;
static VpStateOperation last_state_operation;
static bool state_job_start(VpStateOperation operation) {
    state_requests++; last_state_operation=operation; return true;
}
static bool information_open;
static size_t information_item;
static VpUiRect information_anchor;
static int vp_ui_touch_information(int x,int y,VpUiRect *anchor) { (void)x;(void)y;(void)anchor;return -1; }
static bool language_selector_active;
static int language_selector_option;
static size_t library_modal_row;
#include "rom_folders.h"
enum { SCE_CTRL_START=8192 };
static int missing_systems[VP_FOLDER_SYSTEMS], folder_system=-1;
static size_t missing_count;
static bool folder_scan_pending;
static VpBrowser browser;
static VpFolders folders;
static unsigned long long library_modal_opened_at;
static VpLaunchConfig launch_config;
static int config_saves;
enum { SCE_CTRL_UP=1, SCE_CTRL_DOWN=2, SCE_CTRL_CROSS=4, SCE_CTRL_CIRCLE=8,
 SCE_CTRL_SQUARE=16,SCE_CTRL_TRIANGLE=32,SCE_CTRL_SELECT=256,
 VP_UI_SOUND_NAVIGATION,VP_UI_SOUND_BACK,VP_UI_SOUND_ENTER,VP_UI_SOUND_DOWNLOAD_COMPLETE };
static int sceIoMkdir(const char *p,int m) { (void)p;(void)m;return 0; }
static int sceIoRemove(const char *p) { return remove(p); }
static int sceIoRename(const char *a,const char *b) {
    if (rename_fails && !strcmp(a,VP_LIBRARY_PREFERENCES_PARTIAL)) return -1;
    return rename(a,b);
}
static unsigned long long sceKernelGetProcessTimeWide(void) { return 1; }
static int notifications;
static const char *last_notification;
static void show_notification(VpApp *v,const char *s,...) {
    (void)v; notifications++; last_notification=s;
}
static void vp_ui_audio_play(int s) { (void)s; }
static bool save_romm_config(void) { config_saves++; return true; }
static bool start_next_download(void) { return false; }
static bool settings_ime_active;
static size_t list_start,grid_start;
static VpStoreList store_list;
static size_t store_selection, store_start;
static int vp_ui_touch_platform(int x,int y) { (void)x;(void)y;return -1; }
static float library_modal_progress(void) { return 1.f; }
#define VP_UI_SOUND_TAB 50
#define SCE_CTRL_LEFT 64
#define SCE_CTRL_RIGHT 128
#define SCE_CTRL_LTRIGGER 1024
#define SCE_CTRL_RTRIGGER 2048
"""

CASES = r"""
static void seed(void) {
    vp_app_init(&app); strcpy(romm_config.base_url,"https://example.test");
    app.catalog.count=2;
    strcpy(app.catalog.items[0].id,"local:PCSA00001");
    strcpy(app.catalog.items[0].platform,"psvita");
    strcpy(app.catalog.items[0].title,"Alpha");
    strcpy(app.catalog.items[0].launch_target,"PCSA00001");
    app.catalog.items[0].source=VP_SOURCE_LOCAL;
    app.catalog.items[0].installed=true;
    strcpy(app.catalog.items[1].id,"romm:7");
    strcpy(app.catalog.items[1].remote_id,"7");
    strcpy(app.catalog.items[1].platform,"snes");
    strcpy(app.catalog.items[1].title,"Zelda");
    strcpy(app.catalog.items[1].launch_target,"downloads/zelda.sfc");
    app.catalog.items[1].source=VP_SOURCE_ROMM;
}
int main(int argc,char **argv) {
    assert(argc==2); seed(); vp_launch_config_init(&launch_config);
    if (!strcmp(argv[1],"roundtrip")) {
        app.catalog.items[0].favorite=true; app.catalog.items[1].hidden=true;
        app.library_filters=(VpLibraryFilters){.show_hidden=true,.downloaded_only=true}; assert(save_library_preferences(&app));
        static VpCatalog fresh; fresh=app.catalog;
        fresh.items[1].hidden=false; fresh.items[1].favorite=false;
        vp_catalog_replace_providers(&app.catalog,&fresh); assert(load_library_preferences(&app));
        assert(app.catalog.items[0].favorite && app.catalog.items[1].hidden);
        assert(app.library_filters.show_hidden && app.library_filters.downloaded_only);
        vp_library_preferences_reset(&app.catalog,&app.library_filters); assert(load_library_preferences(&app));
        assert(app.catalog.items[0].favorite && app.catalog.items[1].hidden);
        size_t ix[VP_MAX_ITEMS]; VpPlatformGroup g[VP_MAX_LIBRARY_GROUPS];
        assert(vp_catalog_library_platforms(&app.catalog,&app.library_filters,g,VP_MAX_LIBRARY_GROUPS)==2);
        assert(!strcmp(g[0].platform,VP_FAVORITES_PLATFORM) && g[0].count==1);
        assert(vp_catalog_library_items(&app.catalog,g[0].platform,&app.library_filters,ix,VP_MAX_ITEMS)==1 && ix[0]==0);
        assert(!strcmp(app.catalog.items[0].launch_target,"PCSA00001"));
        app.catalog.items[1].favorite=true; app.catalog.items[1].installed=true;
        assert(vp_catalog_library_platforms(&app.catalog,&app.library_filters,g,VP_MAX_LIBRARY_GROUPS)==3);
        assert(g[0].count==2);
        assert(vp_catalog_library_items(&app.catalog,VP_FAVORITES_PLATFORM,&app.library_filters,ix,VP_MAX_ITEMS)==2);
        assert(ix[0]==0 && ix[1]==1);
        assert(!strcmp(app.catalog.items[1].platform,"snes"));
        assert(!strcmp(app.catalog.items[1].launch_target,"downloads/zelda.sfc"));
        static VpCatalog empty;
        assert(vp_catalog_library_platforms(&empty,&app.library_filters,g,VP_MAX_LIBRARY_GROUPS)==1 && g[0].count==0);
        app.library_filters=(VpLibraryFilters){0};
        assert(!vp_library_item_visible(&app.catalog.items[1],&app.library_filters));
        assert(vp_catalog_library_items(&app.catalog,"snes",&app.library_filters,ix,0)==0);
        puts("roundtrip: PASS");
    } else if (!strcmp(argv[1],"save")) {
        app.catalog.items[0].favorite=true; assert(save_library_preferences(&app));
    } else if (!strcmp(argv[1],"rename-failure")) {
        rename_fails=true; app.library_filters.show_hidden=true;
        printf("save=%d\n",save_library_preferences(&app));
    } else if (!strcmp(argv[1],"startup")) {
        app.catalog.items[0].favorite=true; app.catalog.items[0].hidden=true;
        assert(save_library_preferences(&app));
        VpItem local=app.catalog.items[0];
        app.catalog.items[0]=app.catalog.items[1]; app.catalog.count=1;
        assert(load_library_preferences(&app));
        app.library_filters.show_hidden=true; assert(save_library_preferences(&app));
        local.favorite=false; local.hidden=false; assert(vp_catalog_add(&app.catalog,&local));
        assert(load_library_preferences(&app));
        printf("favorite=%d hidden=%d\n",app.catalog.items[1].favorite,app.catalog.items[1].hidden);
    } else if (!strcmp(argv[1],"selection")) {
        app.selected_platform=2; refresh_catalog_view_cache(&app); assert(platform_group_count==3);
        library_modal=VP_LIBRARY_MODAL_FILTERS; library_modal_row=1;
        handle_library_modal_input(SCE_CTRL_CROSS);
        printf("selected=%zu groups=%zu\n",app.selected_platform,platform_group_count);
    } else if (!strcmp(argv[1],"platform-options")) {
        app.library_level=VP_LEVEL_PLATFORMS; app.selected_platform=2;
        refresh_catalog_view_cache(&app); assert(platform_group_count==3);
        assert(!strcmp(platform_groups[app.selected_platform].platform,"snes"));
        assert(touch_navigation_pressed(620,513)==SCE_CTRL_SQUARE);
        shortcuts(SCE_CTRL_SQUARE); assert(library_modal==VP_LIBRARY_MODAL_PLATFORM);
        assert(library_modal_rows()==3);
        handle_library_modal_input(SCE_CTRL_DOWN);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_FOLDER && folder_system==vp_folder_system("snes"));
        handle_library_modal_input(SCE_CTRL_CIRCLE);
        assert(library_modal==VP_LIBRARY_MODAL_NONE && !folder_scan_pending);
        shortcuts(SCE_CTRL_SQUARE);
        handle_library_modal_input(SCE_CTRL_UP); assert(library_modal_row==2);
        handle_library_modal_input(SCE_CTRL_DOWN); assert(library_modal_row==0);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(vp_library_platform_hidden(&app.library_filters,"snes"));
        catalog_view_cache_dirty=true; refresh_catalog_view_cache(&app);
        printf("hidden=1 groups=%zu",platform_group_count);
        app.library_filters.show_hidden=true; catalog_view_cache_dirty=true;
        refresh_catalog_view_cache(&app); printf(" shown=%zu",platform_group_count);
        app.selected_platform=2; library_modal=VP_LIBRARY_MODAL_PLATFORM; library_modal_row=0;
        handle_library_modal_input(SCE_CTRL_CROSS);
        printf(" restored=%d\n",vp_library_platform_hidden(&app.library_filters,"snes")?1:0);
    } else if (!strcmp(argv[1],"platform-limit-feedback")) {
        for (size_t i=0;i<VP_MAX_PLATFORMS;i++) {
            char slug[32];
            snprintf(slug,sizeof(slug),"archived%zu",i);
            assert(vp_library_platform_set_hidden(&app.library_filters,slug));
        }
        VpLibraryFilters before=app.library_filters;
        app.library_level=VP_LEVEL_PLATFORMS; app.selected_platform=2;
        refresh_catalog_view_cache(&app);
        assert(!strcmp(platform_groups[2].platform,"snes"));
        shortcuts(SCE_CTRL_SQUARE);
        assert(library_modal==VP_LIBRARY_MODAL_PLATFORM);
        int previous=notifications;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(notifications==previous+1);
        assert(!strcmp(last_notification,"No se pudo ocultar la plataforma: límite alcanzado"));
        assert(library_modal==VP_LIBRARY_MODAL_PLATFORM && library_modal_row==0);
        assert(memcmp(&app.library_filters,&before,sizeof(before))==0);
        assert(platform_group_count==3);
        puts("platform-limit-feedback: PASS");
    } else if (!strcmp(argv[1],"empty-actions")) {
        app.library_level=VP_LEVEL_ROMS; strcpy(app.active_platform,"snes"); app.selected_item=1;
        refresh_catalog_view_cache(&app); assert(visible_count_cache==1);
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=1;
        handle_library_modal_input(SCE_CTRL_CROSS); assert(!visible_count_cache);
        shortcuts(SCE_CTRL_SQUARE);
        if (library_modal!=VP_LIBRARY_MODAL_NONE) handle_library_modal_input(SCE_CTRL_CROSS);
        printf("unselected-local-favorite=%d\n",app.catalog.items[0].favorite);
    } else if (!strcmp(argv[1],"arcade-cores")) {
        size_t index; int before; const VpLaunchProfile *profile;
        app.library_level=VP_LEVEL_ROMS; strcpy(app.active_platform,"arcade");
        strcpy(app.catalog.items[1].platform,"arcade"); strcpy(app.catalog.items[1].fs_name,"tmnt2.zip");
        app.selected_item=1; refresh_catalog_view_cache(&app); assert(visible_count_cache==1);
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=2;
        assert(library_modal_rows()==4);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_CORES && library_modal_row==1);
        handle_library_modal_input(SCE_CTRL_CIRCLE);
        assert(library_modal==VP_LIBRARY_MODAL_ACTIONS && library_modal_row==2);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_CORES && library_modal_row==1);
        for (index=0; index<vp_arcade_core_count(); index++) {
            const VpArcadeCore *core=vp_arcade_core(index);
            if (core && !strcmp(core->id,"mame2000")) break;
        }
        assert(index<vp_arcade_core_count()); before=config_saves; library_modal_row=index;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_NONE && config_saves==before+1);
        profile=vp_launch_config_find(&launch_config,"rom.7");
        assert(profile && !strcmp(profile->core,"app0:/mame2000_libretro.self"));
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=2;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_CORES && library_modal_row==index);
        library_modal_row=0; before=config_saves;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_NONE && config_saves==before+1);
        assert(vp_launch_config_find(&launch_config,"rom.7")==NULL);
        strcpy(app.catalog.items[1].platform,"snes"); library_modal=VP_LIBRARY_MODAL_ACTIONS;
        assert(library_modal_rows()==3);
        puts("arcade-cores: PASS");
    } else if (!strcmp(argv[1],"3ds-emulators")) {
        size_t index; int before; const VpLaunchProfile *profile;
        app.library_level=VP_LEVEL_ROMS; strcpy(app.active_platform,"n3ds");
        strcpy(app.catalog.items[1].platform,"n3ds"); strcpy(app.catalog.items[1].fs_name,"MH4U.3ds");
        app.selected_item=1; refresh_catalog_view_cache(&app); assert(visible_count_cache==1);
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=2;
        assert(library_modal_rows()==4);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_3DS && library_modal_row==1);
        handle_library_modal_input(SCE_CTRL_CIRCLE);
        assert(library_modal==VP_LIBRARY_MODAL_ACTIONS && library_modal_row==2);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_3DS && library_modal_row==1);
        for (index=0; index<vp_3ds_emulator_count(); index++) {
            const Vp3dsEmulator *emulator=vp_3ds_emulator(index);
            if (emulator && !strcmp(emulator->id,"azahar-mh4u")) break;
        }
        assert(index<vp_3ds_emulator_count()); before=config_saves; library_modal_row=index;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_NONE && config_saves==before+1);
        profile=vp_launch_config_find(&launch_config,"rom.7");
        assert(profile && !strcmp(profile->titleid,"AZAHMH4UB") && profile->core[0]=='\0');
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=2;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_3DS && library_modal_row==index);
        library_modal_row=0; before=config_saves;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_NONE && config_saves==before+1);
        assert(vp_launch_config_find(&launch_config,"rom.7")==NULL);
        strcpy(app.catalog.items[1].platform,"snes"); library_modal=VP_LIBRARY_MODAL_ACTIONS;
        assert(library_modal_rows()==3);
        puts("3ds-emulators: PASS");
    } else if (!strcmp(argv[1],"3ds-platform-default")) {
        size_t index;
        assert(vp_launch_config_set(&launch_config,"n3ds","AZAHMH4UB"));
        app.library_level=VP_LEVEL_ROMS; strcpy(app.active_platform,"n3ds");
        strcpy(app.catalog.items[1].platform,"n3ds"); strcpy(app.catalog.items[1].fs_name,"MH4U.3ds");
        app.selected_item=1; refresh_catalog_view_cache(&app); assert(visible_count_cache==1);
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=2;
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_3DS);
        for (index=0; index<vp_3ds_emulator_count(); index++) {
            const Vp3dsEmulator *emulator=vp_3ds_emulator(index);
            if (emulator && !strcmp(emulator->id,"azahar-mh4u")) break;
        }
        assert(index<vp_3ds_emulator_count() && library_modal_row==index);
        puts("3ds-platform-default: PASS");
    } else if (!strcmp(argv[1],"savestate-actions")) {
        app.library_level=VP_LEVEL_ROMS; strcpy(app.active_platform,"snes"); app.selected_item=1;
        app.catalog.items[1].installed=true; app.catalog.items[1].kind=VP_KIND_ROM;
        strcpy(romm_config.token,"fixture"); refresh_catalog_view_cache(&app);
        library_modal=VP_LIBRARY_MODAL_ACTIONS; library_modal_row=2;
        assert(library_modal_rows()==4);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(library_modal==VP_LIBRARY_MODAL_SAVESTATES && state_requests==1);
        assert(last_state_operation==VP_STATE_OP_LIST && state_item.remote_id[0]);
        state_screen.ready=true; state_screen.busy=false; state_screen.local[0].exists=true;
        handle_library_modal_input(SCE_CTRL_SQUARE);
        assert(state_screen.confirm==VP_STATE_OP_PUSH && state_requests==1);
        handle_library_modal_input(SCE_CTRL_CROSS); /* Default Cancel, no request. */
        assert(state_screen.confirm==VP_STATE_OP_NONE && state_requests==1);
        handle_library_modal_input(SCE_CTRL_SQUARE);
        handle_library_modal_input(SCE_CTRL_LEFT);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(state_requests==2 && last_state_operation==VP_STATE_OP_PUSH);
        assert(touch_navigation_pressed(65,277)==0 && state_screen.row==1);
        assert(touch_navigation_pressed(80,488)==0); /* D-pad hint is not an upload action. */
        assert(touch_navigation_pressed(193,488)==0);
        assert(touch_navigation_pressed(194,488)==SCE_CTRL_CROSS);
        assert(touch_navigation_pressed(387,488)==SCE_CTRL_CROSS);
        assert(touch_navigation_pressed(388,488)==SCE_CTRL_SQUARE);
        assert(touch_navigation_pressed(601,488)==SCE_CTRL_SQUARE);
        assert(touch_navigation_pressed(602,488)==SCE_CTRL_TRIANGLE);
        assert(touch_navigation_pressed(781,488)==SCE_CTRL_TRIANGLE);
        assert(touch_navigation_pressed(782,488)==SCE_CTRL_CIRCLE);
        assert(touch_navigation_pressed(896,488)==0);
        unsigned long previous=state_screen.generation;
        handle_library_modal_input(SCE_CTRL_RTRIGGER);
        assert(state_screen.kind==VP_SYNC_SAVES && state_screen.row==1 && !state_screen.ready);
        assert(state_requests==3 && last_state_operation==VP_STATE_OP_LIST);
        assert(state_screen.generation>previous && state_generation==state_screen.generation);
        state_screen.busy=true;
        handle_library_modal_input(SCE_CTRL_LTRIGGER);
        assert(state_screen.kind==VP_SYNC_SAVES && state_requests==3);
        state_screen.busy=false; state_screen.ready=true; state_screen.local[0].exists=true;
        handle_library_modal_input(SCE_CTRL_SQUARE);
        handle_library_modal_input(SCE_CTRL_LTRIGGER);
        assert(state_screen.confirm==VP_STATE_OP_PUSH && state_screen.kind==VP_SYNC_SAVES);
        handle_library_modal_input(SCE_CTRL_CIRCLE);
        state_screen.remote.count=1;
        strcpy(state_screen.remote.states[0].name,"Game.sav");
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(state_screen.confirm==VP_STATE_OP_PULL && state_requests==3);
        handle_library_modal_input(SCE_CTRL_CIRCLE);
        assert(touch_navigation_pressed(800,300)==0 && state_screen.row==1);
        VpUiRect tab=vp_ui_state_tab(1);
        unsigned int touch=touch_navigation_pressed(tab.x+1,tab.y+1);
        assert(touch==SCE_CTRL_RTRIGGER);
        handle_library_modal_input(touch);
        assert(state_screen.kind==VP_SYNC_STATES && state_requests==4);
        assert(state_screen.generation>previous);
        state_screen.ready=true; state_screen.busy=false; state_screen.remote.count=1;
        strcpy(state_screen.remote.states[0].name,"Game.state");
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(state_screen.confirm==VP_STATE_OP_PULL && state_requests==4);
        handle_library_modal_input(SCE_CTRL_RIGHT);
        handle_library_modal_input(SCE_CTRL_CROSS);
        assert(state_requests==5 && last_state_operation==VP_STATE_OP_PULL);
        handle_library_modal_input(SCE_CTRL_CIRCLE);
        assert(library_modal==VP_LIBRARY_MODAL_ACTIONS);
        puts("savestate-actions: PASS");
    } else if (!strcmp(argv[1],"download")) {
        app.library_filters.downloaded_only=true; refresh_catalog_view_cache(&app);
        assert(platform_group_count==2); complete_download(); refresh_catalog_view_cache(&app);
        printf("groups=%zu installed=%d\n",platform_group_count,app.catalog.items[1].installed);
    } else if (!strcmp(argv[1],"touch")) {
        app.active_screen=VP_SCREEN_LIBRARY;
        assert(touch_navigation_pressed(556,513)==SCE_CTRL_TRIANGLE);
        assert(touch_navigation_pressed(557,513)==SCE_CTRL_SQUARE);
        assert(touch_navigation_pressed(681,492)==SCE_CTRL_SELECT);
        assert(touch_navigation_pressed(809,533)==SCE_CTRL_SELECT);
        assert(touch_navigation_pressed(810,513)==SCE_CTRL_CIRCLE);
        assert(touch_navigation_pressed(905,513)==0);
        assert(touch_navigation_pressed(620,513)==SCE_CTRL_SQUARE);
        app.library_level=VP_LEVEL_ROMS;
        assert(touch_navigation_pressed(344,513)==0);
        assert(touch_navigation_pressed(360,513)==SCE_CTRL_CROSS); /* explicit bottom-bar action */
        assert(touch_navigation_pressed(490,513)==SCE_CTRL_TRIANGLE);
        assert(touch_navigation_pressed(575,513)==SCE_CTRL_SQUARE);
        assert(touch_navigation_pressed(714,513)==SCE_CTRL_SELECT);
        assert(touch_navigation_pressed(828,513)==SCE_CTRL_CIRCLE);
        assert(touch_navigation_pressed(905,513)==0);
        puts("touch: PASS");
    } else if (!strcmp(argv[1],"settings-touch")) {
        printf("save-icon-touch=%d\n",vp_ui_touch_view_toggle(815,513));
    } else if (!strcmp(argv[1],"capacity")) {
        strcpy(app.catalog.items[1].platform,"psvita");
        size_t ix[2]={99,12345};
        size_t n=vp_catalog_library_items(&app.catalog,"psvita",&app.library_filters,ix,1);
        printf("count=%zu guard=%zu\n",n,ix[1]);
    }
    return 0;
}
"""


class LibraryStateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="vitashelf-library-state-")
        cls.directory = Path(cls.temporary.name)
        start = SOURCE.index("if (app.library_level != VP_LEVEL_ROMS)", SOURCE.index("int main(void)"))
        end = SOURCE.index("\n                if (pressed & SCE_CTRL_CIRCLE)", start)
        shortcuts = "static void shortcuts(unsigned int pressed) {\n" + SOURCE[start:end] + "\n}\n"
        functions = "\n".join(body(s) for s in (
            "static bool item_has_savestates(", "static const char *library_platform_slug(",
            "static int library_modal_rows(", "static bool write_library_preference_line(",
            "static bool save_library_preferences(", "static bool load_library_preferences(",
            "static void refresh_catalog_view_cache(", "static void close_library_modal(",
            "static size_t launch_choice_index(", "static void open_library_modal(",
            "static void browse_folder(", "static void save_folder(", "static size_t picker_first(",
            "static void persist_library_preferences(",
            "static void handle_library_modal_input("))
        start = SOURCE.index("        VpItem *completed = vp_catalog_find(&app->catalog, item.id);")
        end = SOURCE.index("    } else if (kind == VP_JOB_INSTALL_HOMEBREW)", start)
        download = "static void complete_download(void) { VpApp *value=&app; VpItem item=app.catalog.items[1]; const char *destination=\"downloads/zelda.sfc\"; char resolved[VP_PATH]; (void)snprintf(resolved,sizeof(resolved),\"%s\",destination);\n" + SOURCE[start:end].replace("app->", "value->").replace("show_notification(app,", "show_notification(value,") + "\n}\n"
        start = SOURCE.index("static unsigned int touch_navigation_pressed(")
        end = SOURCE.index("    if (app.active_screen != VP_SCREEN_SETTINGS)", start)
        touch = SOURCE[start:end] + "return 0;\n}\n"
        cls.binary = cls.directory / "library-state"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Iinclude", "-Isrc/vita",
                        "-x", "c", "-", "src/core/vitashelflauncher.c", "src/core/vita_titles.c", "src/core/vita_stores.c", "src/vita/rom_folders.c",
                         "src/core/library_preferences.c", "src/vita/ui_presentation.c", "src/core/i18n.c",
                         "src/core/savestates.c", "src/vita/savestate_session.c",
                    "-lm", "-o", str(cls.binary)],
                       cwd=ROOT, input=PREFIX + functions + shortcuts + download + touch + CASES, text=True, check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def run_case(self, case):
        result = subprocess.run([str(self.binary), case], cwd=self.directory, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        return result.stdout

    def test_roundtrip_resync_and_filters(self):
        self.assertEqual(self.run_case("roundtrip"), "roundtrip: PASS\n")

    def test_savestate_action_and_default_cancel_do_not_transfer(self):
        self.assertEqual(self.run_case("savestate-actions"), "savestate-actions: PASS\n")

    def test_failed_save_preserves_bytes(self):
        self.run_case("save")
        path = self.directory / "library.ini"
        before = hashlib.sha256(path.read_bytes()).hexdigest()
        self.assertEqual(self.run_case("rename-failure"), "save=0\n")
        after = hashlib.sha256(path.read_bytes()).hexdigest() if path.exists() else "MISSING"
        self.assertEqual(after, before)

    def test_startup_filter_save_preserves_local_preferences(self):
        self.assertEqual(self.run_case("startup"), "favorite=1 hidden=1\n")

    def test_filtered_platform_selection_stays_valid(self):
        selected, groups = self.run_case("selection").strip().split()
        self.assertLess(int(selected.split("=")[1]), int(groups.split("=")[1]))

    def test_platform_options_hide_and_reveal_platform(self):
        self.assertEqual(self.run_case("platform-options"), "hidden=1 groups=2 shown=3 restored=0\n")

    def test_platform_capacity_reports_failure_and_preserves_preferences(self):
        self.run_case("save")
        path = self.directory / "library.ini"
        before = hashlib.sha256(path.read_bytes()).hexdigest()
        self.assertEqual(self.run_case("platform-limit-feedback"), "platform-limit-feedback: PASS\n")
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), before)

    def test_empty_collection_cannot_edit_another_game(self):
        self.assertEqual(self.run_case("empty-actions"), "unselected-local-favorite=0\n")

    def test_arcade_core_picker_persists_and_clears_override(self):
        self.assertEqual(self.run_case("arcade-cores"), "arcade-cores: PASS\n")

    def test_3ds_emulator_picker_persists_and_clears_override(self):
        self.assertEqual(self.run_case("3ds-emulators"), "3ds-emulators: PASS\n")

    def test_3ds_platform_default_is_highlighted(self):
        self.assertEqual(self.run_case("3ds-platform-default"), "3ds-platform-default: PASS\n")

    def test_download_completion_updates_filters(self):
        self.assertEqual(self.run_case("download"), "groups=3 installed=1\n")

    def test_existing_settings_save_icon_remains_touchable(self):
        self.assertEqual(self.run_case("settings-touch"), "save-icon-touch=1\n")

    def test_bounded_item_output(self):
        self.assertEqual(self.run_case("capacity"), "count=1 guard=12345\n")

    def test_touch_entry_points(self):
        self.assertEqual(self.run_case("touch"), "touch: PASS\n")


if __name__ == "__main__":
    unittest.main()
