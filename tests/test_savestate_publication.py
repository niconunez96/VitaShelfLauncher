"""Compile the actual Vita publication function; never publish stale state bytes."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PREFIX = r'''
#include "savestate_sync.h"
#include "ui_presentation.h"
#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static VpApp app;
static VpStateScreen state_screen;
static struct { VpStateTask states; VpItem item; } background_job;
static VpRommConnection romm_connection;
static VpLibraryModal library_modal;
static bool state_textures_dirty;
static int promotions,discards,starts;
static void show_notification(VpApp *a,const char *f,...) { (void)a;(void)f; }
static bool state_job_start(VpStateOperation op) { (void)op;starts++;return true; }
bool vp_state_task_commit(VpStateTask *t) { (void)t;promotions++;return true; }
void vp_state_task_discard(VpStateTask *t) { (void)t;discards++; }
'''
CASES = r'''
int main(int argc,char **argv) {
    VpStateTask *task=&background_job.states;
    unsigned long revision=4;
    assert(argc==2);
    app.catalog.count=1;
    strcpy(app.catalog.items[0].id,"romm:7");
    strcpy(background_job.item.id,"romm:7");
    state_screen.busy=true; state_screen.ready=true; state_screen.generation=3;
    state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_RETROARCH,true,true};
    romm_connection.revision=4; task->generation=3; task->operation=VP_STATE_OP_PULL;
    library_modal=VP_LIBRARY_MODAL_SAVESTATES;
    if (!strncmp(argv[1],"list-",5)) {
        bool save=strstr(argv[1],"save")!=NULL;
        task->operation=VP_STATE_OP_LIST;
        task->kind=state_screen.kind=save?VP_SYNC_SAVES:VP_SYNC_STATES;
        strcpy(task->paths.core_id,"gpsp");
        task->local[0].exists=true;
        task->remote.count=2;
        strcpy(task->remote.states[0].id,"90");
        strcpy(task->remote.states[0].name,save?"newest.zip":"newest.state");
        strcpy(task->remote.states[1].id,"22");
        strcpy(task->remote.states[1].name,save?"older.sav":"older.state");
        strcpy(task->remote.states[1].emulator,"gpsp");
        if (!strcmp(argv[1],"list-native") || !strcmp(argv[1],"list-native-save")) {
            state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_AZAHAR,true,true};
            task->native.backend=VP_SYNC_BACKEND_AZAHAR;
            task->native.page=save?0:1; task->native.count=save?1:2; task->native.total=save?1:6;
            task->native.slot_number[0]=8; task->native.slot_number[1]=12;
            task->native.title_id=42; task->paths.core_id[0]=0;
            strcpy(task->paths.slot[0],"fixture/000000000000002A.08.cst");
            strcpy(state_screen.remote.states[0].id,"22");
            state_screen.remote.count=1;
            state_job_publish(true,revision);
            assert(state_screen.ready && state_screen.native.page==(save?0U:1U));
            assert(state_screen.native.title_id==42 && state_screen.native.slot_number[1]==12);
            assert(vp_state_screen_local_count(&state_screen)==(save?1U:2U));
            assert(state_screen.remote_selected==1 && !strcmp(state_screen.remote.states[1].id,"22"));
            assert(!state_screen.busy && discards==1 && promotions==0 && starts==(save?0:1));
            puts("publication identity and busy ownership: PASS");return 0;
        }
        if (!strcmp(argv[1],"list-other")) strcpy(task->remote.states[0].emulator,"snes9x");
        if (!strcmp(argv[1],"list-save-missing")) {
            strcpy(task->remote.states[0].name,"newest.sav");
            task->remote.states[0].missing=true;
        }
        if (!strcmp(argv[1],"list-ra-refresh")) {
            state_screen.remote.count=1;
            strcpy(state_screen.remote.states[0].id,"22");
        }
        state_job_publish(true,revision);
        assert(state_screen.remote_selected==0 && !strcmp(state_screen.remote.states[0].id,"90"));
        assert(!state_screen.busy && discards==1 && promotions==0);
        assert(starts==(save?0:1));
        state_screen.row=1;
        vp_state_screen_input(&state_screen,VP_STATE_INPUT_PUSH);
        assert(state_screen.confirm==VP_STATE_OP_PUSH);
        assert(state_screen.confirm_accept==(!strcmp(argv[1],"list-unknown") || !strcmp(argv[1],"list-ra-refresh")));
        puts("publication identity and busy ownership: PASS");
        return 0;
    }
    if (!strcmp(argv[1],"item")) strcpy(app.catalog.items[0].id,"romm:8");
    if (!strcmp(argv[1],"revision")) revision=3;
    if (!strcmp(argv[1],"generation")) task->generation=2;
    if (!strcmp(argv[1],"kind")) task->kind=VP_SYNC_SAVES;
    if (!strcmp(argv[1],"save-fresh")) task->kind=state_screen.kind=VP_SYNC_SAVES;
    state_job_publish(true,revision);
    assert(discards==1 && starts==0);
    if (!strcmp(argv[1],"fresh") || !strcmp(argv[1],"save-fresh")) assert(promotions==1 && !state_screen.busy);
    else {
        assert(promotions==0);
        if (!strcmp(argv[1],"generation") || !strcmp(argv[1],"kind")) assert(state_screen.busy);
        else assert(!state_screen.busy && !state_screen.ready && state_screen.error[0]);
    }
    puts("publication identity and busy ownership: PASS");
    return 0;
}
'''


class SavestatePublicationTest(unittest.TestCase):
    def test_stale_results_release_only_their_own_screen_without_promoting(self):
        source = (ROOT / "src/vita/main.c").read_text()
        start = source.index("static void state_job_publish(bool succeeded,unsigned long revision) {")
        body = source[start:source.index("\n}", start) + 2]
        with tempfile.TemporaryDirectory(prefix="state-publication-") as directory:
            binary = Path(directory) / "probe"
            subprocess.run([
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Iinclude", "-Isrc/vita",
                "-x", "c", "-", "src/core/vitashelflauncher.c", "src/core/savestates.c", "src/vita/savestate_session.c", "src/core/i18n.c",
                "-o", str(binary)], input=PREFIX + body + CASES, text=True, cwd=ROOT, check=True)
            for case in ("item", "revision", "generation", "kind", "fresh", "save-fresh",
                         "list-unknown", "list-other", "list-save-unsupported", "list-save-missing", "list-native",
                         "list-native-save", "list-ra-refresh"):
                result = subprocess.run([str(binary), case], cwd=directory, text=True,
                                        capture_output=True, check=True)
                self.assertEqual(result.stdout, "publication identity and busy ownership: PASS\n")
                self.assertEqual(result.stderr, "")


if __name__ == "__main__":
    unittest.main()
