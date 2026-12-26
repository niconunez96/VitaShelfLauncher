"""Exercise real admission, completion and queue handoff without Vita or network."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PREFIX = r'''
#include "savestate_sync.h"
#include "ui_presentation.h"
#include "rom_folders.h"
#include "integrations.h"
#include "vita_titles.h"
#include "i18n.h"
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#define SCE_CTRL_CROSS 1U
#define SCE_CTRL_SQUARE 2U
#define SCE_CTRL_TRIANGLE 4U
#define SCE_CTRL_CIRCLE 8U
#define SCE_CTRL_LEFT 16U
#define SCE_CTRL_RIGHT 32U
#define SCE_CTRL_LTRIGGER 64U
#define SCE_CTRL_RTRIGGER 128U
static VpApp app;
static VpStateScreen state_screen;
static VpItem state_item;
static VpStateOperation state_requested;
static VpLibraryModal library_modal;
static VpRommConfig romm_config;
static VpHomebrewConfig homebrew_config;
static VpRommConnection romm_connection;
static VpLaunchConfig launch_config;
static VpDownloadQueue download_queue;
static unsigned long integration_revision=1;
static char retroarch_root[VP_STATE_PATH],dsvita_root[VP_STATE_PATH],azahar_root[VP_STATE_PATH];
static char steamgrid_api_key[VP_TEXT],romm_pair_code[VP_TEXT];
static VpConnectionState steamgrid_state,image_service_state;
static bool romm_check_pending,local_scan_pending,state_textures_dirty;
static bool folder_scan_pending;
static bool folder_refresh_pending;
static int folder_system=-1;
static size_t missing_count;
static VpBrowser browser;
static VpFolders folders;
static bool catalog_view_cache_dirty,cover_cache_dirty,stores_dirty;
static char catalog_server[VP_URL],catalog_synced_at[VP_TEXT];
static size_t catalog_omitted;
static unsigned long long now;
static int launches,running,joins,fail_create,promotions;
static unsigned long long sceKernelGetProcessTimeWide(void) { return now; }
static bool state_job_start(VpStateOperation);
static bool start_next_download(void);
static bool sync_cover_metadata(VpApp *a) {(void)a;return false;}
static bool load_library_preferences(VpApp *a) {(void)a;return true;}
static bool save_romm_config(void) {return true;}
static void apply_provider_catalog(VpApp *a,VpCatalog *c) {(void)a;(void)c;}
static void vp_vita_log_sync_end(const VpRommConfig *c,unsigned long long t,unsigned long n,unsigned long d,unsigned long f) {(void)c;(void)t;(void)n;(void)d;(void)f;}
static void vp_ui_audio_play(int sound) {(void)sound;}
#define VP_UI_SOUND_DOWNLOAD_COMPLETE 1
typedef struct {unsigned day,month,year,hour,minute;} SceDateTime;
static int sceRtcGetCurrentClockLocalTime(SceDateTime *d) {(void)d;return -1;}
bool vp_state_task_commit(VpStateTask *t) {(void)t;promotions++;return true;}
void vp_state_task_discard(VpStateTask *t) {(void)t;}
'''
STUBS = r'''
static struct { VpUiSyncStatus status; } sync_results[VP_INTEGRATION_COUNT];
static void sync_result_publish(VpBackgroundJob *j) {(void)j;}
static void *background_job_run(void *p) {(void)p;return NULL;}
static int fake_create(pthread_t *t,const pthread_attr_t *a,void *(*r)(void *),void *p) {
    (void)t;(void)a;(void)r;(void)p;
    assert(!running && background_job.active); launches++;
    if (fail_create) return 11;
    running=1;return 0;
}
static int fake_join(pthread_t t,void **p) {
    (void)t;(void)p;assert(running==1 && background_job.active);running=0;joins++;return 0;
}
#define pthread_create fake_create
#define pthread_join fake_join
static void show_notification(VpApp *a,const char *f,...) {
    va_list v;va_start(v,f);vsnprintf(a->notice,sizeof(a->notice),vp_tr(f),v);va_end(v);
}
static void finish(void) { assert(running==1);background_job.completed=true;background_job.succeeded=true; }
'''
CASES = r'''
int main(int argc,char **argv) {
    assert(argc==2);vp_language_set(VP_LANG_EN);vp_launch_config_init(&launch_config);
    app.catalog.count=1;strcpy(app.catalog.items[0].id,"romm:7");state_item=app.catalog.items[0];
    state_screen.kind=VP_SYNC_STATES;state_screen.generation=3;romm_connection.revision=7;
    state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_RETROARCH,true,true};
    library_modal=VP_LIBRARY_MODAL_SAVESTATES;
    strcpy(romm_config.base_url,"https://fixture.invalid");strcpy(romm_config.token,"fixture");
    download_queue.count=1;strcpy(download_queue.entries[0].item.id,"romm:8");
    download_queue.entries[0].state=VP_DOWNLOAD_PENDING;
    if (!strcmp(argv[1],"touch")) {
        state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_DSVITA,true,true};
        state_screen.ready=true;state_screen.row=1;
        state_screen.native.count=1;state_screen.native.total=1;
        VpUiRect r=vp_ui_state_slot(1);
        assert(!sync_touch(r.x,r.y) && state_screen.row==1);
        state_screen.native.count=4;state_screen.native.total=5;
        r=vp_ui_state_page(1);
        assert(sync_touch(r.x,r.y)==SCE_CTRL_RIGHT && state_screen.row==4);
        assert(vp_state_screen_input(&state_screen,VP_STATE_INPUT_RIGHT)==VP_STATE_OP_LIST);
        assert(state_screen.native.page==1 && state_screen.row==1);
        state_screen.native.count=1;state_screen.ready=true;
        assert(!sync_touch(r.x,r.y) && state_screen.native.page==1);
        r=vp_ui_state_page(0);
        assert(sync_touch(r.x,r.y)==SCE_CTRL_LEFT);
        assert(vp_state_screen_input(&state_screen,VP_STATE_INPUT_LEFT)==VP_STATE_OP_LIST);
        assert(state_screen.native.page==0);
        state_screen.support.states=false;state_screen.row=1;
        for (int x=200;x<782;x+=100) assert(!sync_touch(x,488));
        assert(state_screen.row==1 && !state_screen.busy && !launches && !promotions);
        r=vp_ui_state_tab(0);
        assert(sync_touch(r.x,r.y)==SCE_CTRL_LTRIGGER);
        state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_RETROARCH,true,true};
        state_screen.ready=true;
        r=vp_ui_state_slot(3);
        assert(!sync_touch(r.x,r.y) && state_screen.row==4);
        assert(sync_touch(220,488)==SCE_CTRL_CROSS);
        puts("touch: PASS");return 0;
    }
    if (!strcmp(argv[1],"capabilities")) {
        VpItem *item=&app.catalog.items[0];
        item->source=VP_SOURCE_ROMM;item->kind=VP_KIND_ROM;item->installed=true;
        strcpy(item->remote_id,"7");strcpy(item->platform,"nds");
        strcpy(item->launch_target,"fixture/Game.nds");
        library_modal=VP_LIBRARY_MODAL_ACTIONS;
        assert(item_has_savestates(item) && library_modal_rows()==4);
        assert(vp_launch_config_set(&launch_config,"rom.7","OTHER"));
        assert(!item_has_savestates(item) && library_modal_rows()==3);
        assert(vp_launch_config_remove(&launch_config,"rom.7"));
        assert(item_has_savestates(item) && library_modal_rows()==4);
        item->installed=false;
        assert(!item_has_savestates(item) && library_modal_rows()==3);
        assert(!launches && !promotions);puts("capabilities: PASS");return 0;
    }
    if (!strcmp(argv[1],"unsupported")) {
        state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_DSVITA,true,false};
        VpStateTask old=background_job.states;VpDownloadQueue queue=download_queue;
        for (int op=VP_STATE_OP_LIST;op<=VP_STATE_OP_PREVIEW;op++)
            assert(!state_job_start((VpStateOperation)op));
        assert(!launches && !promotions && !state_screen.busy && !state_retry.active);
        assert(!memcmp(&old,&background_job.states,sizeof old));
        assert(!memcmp(&queue,&download_queue,sizeof queue));
        puts("unsupported: PASS");return 0;
    }
    if (!strcmp(argv[1],"native-page")) {
        state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_AZAHAR,true,true};
        state_screen.native.backend=VP_SYNC_BACKEND_AZAHAR;
        state_screen.native.page=2;state_screen.native.count=3;state_screen.native.title_id=42;
        strcpy(dsvita_root,"fixture/dsvita");strcpy(azahar_root,"fixture/azahar");
        assert(state_job_start(VP_STATE_OP_LIST));
        assert(background_job.states.native.page==2 && background_job.states.native.title_id==42);
        assert(!strcmp(background_job.states.dsvita_root,dsvita_root));
        assert(!strcmp(background_job.states.azahar_root,azahar_root));
        assert(launches==1 && !promotions);puts("native-page: PASS");return 0;
    }
    if (!strcmp(argv[1],"ordinary")) {
        request_romm_check();assert(start_next_download());
        printf("validate:%d:%d:%d\n",background_job.kind,romm_check_pending,romm_connection.state);
        finish();background_job_poll(&app);assert(background_job.kind==VP_JOB_DOWNLOAD_ROM);
        printf("download:%d:%d\n",download_queue.entries[0].state,launches);
        strcpy(romm_pair_code,"PAIR1234");request_romm_pairing(&app);puts(app.notice);
        assert(request_user_job(&app,VP_JOB_CHECK_IMAGES));puts(app.notice);
        assert(!request_user_job(&app,VP_JOB_CHECK_STEAMGRID));puts(app.notice);
        finish();background_job_poll(&app);assert(pending_user_job.active && !romm_pairing.active);
        assert(background_job.kind==VP_JOB_PAIR_AND_SYNC);puts(app.notice);
        finish();background_job_poll(&app);assert(start_pending_user_job());puts(app.notice);
        printf("launches:%d joins:%d promotions:%d\n",launches,joins,promotions);return 0;
    }
    if (!strcmp(argv[1],"terminal")) {
        assert(state_job_start(VP_STATE_OP_LIST));
        strcpy(background_job.states.paths.core_id,"gpsp");
        finish();background_job_poll(&app);
        assert(running && background_job.kind==VP_JOB_DOWNLOAD_ROM && launches==2 && joins==1);
        puts("terminal: PASS");return 0;
    }
    assert(background_job_start(VP_JOB_CHECK_IMAGES,NULL,NULL,NULL));
    finish(); /* Completed-but-uncollected still owns admission. */
    VpStateTask old=background_job.states;VpDownloadQueue queue=download_queue;
    assert(!state_job_start(VP_STATE_OP_LIST));
    assert(!memcmp(&old,&background_job.states,sizeof old));
    assert(!memcmp(&queue,&download_queue,sizeof queue));
    if (!strncmp(argv[1],"refuse-",7)) {
        state_retry.active=false;
        VpStateOperation op=!strcmp(argv[1],"refuse-push")?VP_STATE_OP_PUSH:VP_STATE_OP_PULL;
        assert(!state_job_start(op));assert(!state_retry.active);
        assert(!strcmp(state_screen.error,"Another task is running. Triangle retries."));
        now=20000000;state_job_retry_poll();
        assert(launches==1 && promotions==0 && !memcmp(&old,&background_job.states,sizeof old));
        assert(!memcmp(&queue,&download_queue,sizeof queue));puts("refuse: PASS");return 0;
    }
    assert(state_retry.active && launches==1);
    assert(!strcmp(state_screen.error,"Another task is running. Retrying automatically..."));
    if (!strcmp(argv[1],"manual-reset")) {
        now=1000000;
        assert(vp_state_screen_input(&state_screen,VP_STATE_INPUT_REFRESH)==VP_STATE_OP_LIST);
        assert(!state_job_start(VP_STATE_OP_LIST));
        background_job_poll(&app);
        now=2000000;state_job_retry_poll();assert(launches==1 && state_retry.active);
        now=3000000;state_job_retry_poll();assert(launches==2 && !state_retry.active);
        puts("manual-reset: PASS");return 0;
    }
    if (!strcmp(argv[1],"save")) {
        state_screen.kind=VP_SYNC_SAVES;state_screen.generation++;
        assert(!state_job_start(VP_STATE_OP_LIST));
        background_job_poll(&app);
        now=2000000;state_job_retry_poll();
        assert(background_job.states.kind==VP_SYNC_SAVES && !state_retry.active);
        puts("save: PASS");return 0;
    }
    if (!strcmp(argv[1],"exhaust")) {
        for (unsigned i=1;i<=5;i++) {
            now=2000000ULL*i-1;state_job_retry_poll();assert(state_retry.remaining==6-i);
            now++;state_job_retry_poll();assert(launches==1 && state_retry.remaining==5-i);
        }
        assert(!state_retry.active && !strcmp(state_screen.error,"Another task is running. Triangle retries."));
        finish();background_job_poll(&app);assert(background_job.kind==VP_JOB_DOWNLOAD_ROM);
        finish();background_job_poll(&app);
        assert(vp_state_screen_input(&state_screen,VP_STATE_INPUT_REFRESH)==VP_STATE_OP_LIST);
        assert(state_job_start(VP_STATE_OP_LIST));assert(state_screen.busy);puts("exhaust: PASS");return 0;
    }
    if (!strcmp(argv[1],"explicit")) {
        strcpy(romm_pair_code,"RETAIN12");request_romm_pairing(&app);
        assert(request_user_job(&app,VP_JOB_CHECK_STEAMGRID));
        background_job_poll(&app);assert(pending_user_job.active && !romm_pairing.active);
        assert(background_job.kind==VP_JOB_PAIR_AND_SYNC && !strcmp(background_job.pair_code,"RETAIN12"));
        now=2000000;state_job_retry_poll();assert(state_retry.active);
        finish();background_job_poll(&app);assert(start_pending_user_job());
        finish();background_job_poll(&app);now=4000000;state_job_retry_poll();
        assert(background_job.kind==VP_JOB_SAVESTATES);puts("explicit: PASS");return 0;
    }
    background_job_poll(&app);assert(!running && launches==1 && state_retry.active);
    if (!strcmp(argv[1],"cancel") || !strcmp(argv[1],"reopen")) {
        library_modal=VP_LIBRARY_MODAL_NONE;state_job_retry_poll();
        assert(!state_retry.active && background_job.kind==VP_JOB_DOWNLOAD_ROM);
        if (!strcmp(argv[1],"reopen")) {
            library_modal=VP_LIBRARY_MODAL_SAVESTATES;state_screen.generation++;
            assert(!state_job_start(VP_STATE_OP_LIST));finish();background_job_poll(&app);
            now=2000000;state_job_retry_poll();assert(background_job.states.generation==4);
        }
        puts("cancel/reopen: PASS");return 0;
    }
    if (!strncmp(argv[1],"stale-",6)) {
        if (!strcmp(argv[1],"stale-item")) strcpy(app.catalog.items[0].id,"romm:9");
        if (!strcmp(argv[1],"stale-server")) romm_connection.revision++;
        if (!strcmp(argv[1],"stale-kind")) state_screen.kind=VP_SYNC_SAVES;
        if (!strcmp(argv[1],"stale-generation")) state_screen.generation++;
        if (!strcmp(argv[1],"stale-empty")) app.catalog.count=0;
        state_job_retry_poll();assert(!state_retry.active && background_job.kind==VP_JOB_DOWNLOAD_ROM);
        assert(promotions==0);puts("stale: PASS");return 0;
    }
    if (!strcmp(argv[1],"late")) {
        now=100000000;state_job_retry_poll();assert(launches==2 && !state_retry.active);
        for (int i=0;i<10;i++) state_job_retry_poll();
        assert(launches==2 && promotions==0);puts("late: PASS");return 0;
    }
    if (!strcmp(argv[1],"launch-fail")) {
        fail_create=1;now=2000000;state_job_retry_poll();
        assert(!state_retry.active && !running && promotions==0);
        assert(!strcmp(state_screen.error,"Could not start sync. Triangle retries."));
        assert(download_queue.entries[0].state==VP_DOWNLOAD_FAILED);
        puts("launch-fail: PASS");return 0;
    }
    now=1999999;state_job_retry_poll();assert(!running && launches==1);
    now=2000000;state_job_retry_poll();assert(running && launches==2 && !state_retry.active);
    assert(background_job.kind==VP_JOB_SAVESTATES && background_job.states.operation==VP_STATE_OP_LIST);
    strcpy(background_job.states.paths.core_id,"gpsp");background_job.states.remote.count=1;
    finish();background_job_poll(&app);assert(running && launches==3);
    assert(background_job.kind==VP_JOB_SAVESTATES && background_job.states.operation==VP_STATE_OP_PREVIEW);
    assert(download_queue.entries[0].state==VP_DOWNLOAD_PENDING);
    finish();background_job_poll(&app);
    assert(running && background_job.kind==VP_JOB_DOWNLOAD_ROM && launches==4 && joins==3);
    assert(download_queue.entries[0].state==VP_DOWNLOAD_DOWNLOADING && promotions==0);
    puts("chain: PASS");return 0;
}
'''


class SavestateRetryTest(unittest.TestCase):
    def test_real_completion_and_scheduling(self):
        source = (ROOT / "src/vita/main.c").read_text()

        def body(name):
            match = re.search(r"static [^\n]+\b" + name + r"\([^;]*?\)\s*\{", source)
            self.assertIsNotNone(match, name)
            return source[match.start():source.index("\n}", match.start()) + 2] + "\n"

        types = source[source.index("typedef enum {\n    VP_JOB_NONE"):
                       source.index("static struct {\n    VpUiSyncStatus status;")]
        retry = source[source.index("#define VP_STATE_RETRY_LIMIT"):
                       source.index("} state_retry;") + len("} state_retry;")]
        functions = "".join(body(name) for name in (
            "item_has_savestates", "library_modal_rows",
            "background_job_label", "background_job_active_label", "sync_job_title",
            "request_romm_check", "background_job_start", "start_pending_romm_pairing",
            "state_job_start", "state_job_publish", "request_user_job", "start_pending_user_job",
            "request_romm_pairing", "start_next_download", "background_job_poll", "state_job_retry_poll"))
        touch_start = source.index("        if (library_modal==VP_LIBRARY_MODAL_SAVESTATES) {",
                                   source.index("static unsigned int touch_navigation_pressed("))
        touch_end = source.index("\n        float progress", touch_start)
        functions += ("static unsigned int sync_touch(int x,int y) { int slot;\n" +
                      source[touch_start:touch_end] + "\nreturn 0;\n}\n")
        with tempfile.TemporaryDirectory(prefix="state-retry-") as directory:
            binary = Path(directory) / "probe"
            subprocess.run([
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-pthread",
                "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/vitashelflauncher.c",
                "src/core/savestates.c", "src/core/vita_titles.c", "src/vita/savestate_session.c",
                "src/vita/rom_folders.c",
                "src/core/i18n.c", "src/vita/ui_presentation.c", "-lm", "-o", str(binary)],
                input=PREFIX + types + retry + STUBS + functions + CASES,
                text=True, cwd=ROOT, check=True)
            for case in ("ordinary", "terminal", "chain", "cancel", "reopen", "exhaust", "explicit",
                         "late", "launch-fail", "refuse-push", "refuse-pull", "stale-item", "stale-server",
                          "stale-kind", "stale-generation", "stale-empty", "manual-reset", "save",
                          "unsupported", "native-page", "capabilities", "touch"):
                expected = {
                    "ordinary": "validate:3:0:1\ndownload:1:2\n"
                                "RomM redemption queued: game download\n"
                                "Image Service: connection — queued (game download)\n"
                                "SteamGridDB: connection — failed: another task is pending; wait for it to finish\n"
                                "Redeeming code and syncing catalog\nImage Service: connection — started\n"
                                "launches:4 joins:3 promotions:0\n",
                    "cancel": "cancel/reopen: PASS\n", "reopen": "cancel/reopen: PASS\n",
                    "refuse-push": "refuse: PASS\n", "refuse-pull": "refuse: PASS\n",
                }.get(case, "stale: PASS\n" if case.startswith("stale-") else case + ": PASS\n")
                with self.subTest(case=case):
                    result = subprocess.run([str(binary), case], text=True, capture_output=True,
                                            cwd=directory, timeout=5)
                    self.assertEqual((result.returncode, result.stdout, result.stderr), (0, expected, ""))


if __name__ == "__main__":
    unittest.main()
