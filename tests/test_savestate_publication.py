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
    romm_connection.revision=4; task->generation=3; task->operation=VP_STATE_OP_PULL;
    library_modal=VP_LIBRARY_MODAL_SAVESTATES;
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
                "-x", "c", "-", "src/core/savestates.c", "src/vita/savestate_session.c", "src/core/i18n.c",
                "-o", str(binary)], input=PREFIX + body + CASES, text=True, cwd=ROOT, check=True)
            for case in ("item", "revision", "generation", "kind", "fresh", "save-fresh"):
                result = subprocess.run([str(binary), case], cwd=directory, text=True,
                                        capture_output=True, check=True)
                self.assertEqual(result.stdout, "publication identity and busy ownership: PASS\n")
                self.assertEqual(result.stderr, "")


if __name__ == "__main__":
    unittest.main()
