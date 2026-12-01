#include "savestate_sync.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    static VpStateScreen screen;
    vp_state_screen_init(&screen);
    strcpy(screen.paths.core_id,"gpsp");
    screen.row=1;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH)==VP_STATE_OP_NONE);
    assert(screen.confirm==VP_STATE_OP_NONE);
    screen.local[0].exists=true;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH)==VP_STATE_OP_NONE);
    assert(screen.confirm==VP_STATE_OP_PUSH && !screen.confirm_accept);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS)==VP_STATE_OP_NONE);
    assert(screen.confirm==VP_STATE_OP_NONE); /* Cancel is the default. */
    vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH);
    vp_state_screen_input(&screen,VP_STATE_INPUT_UP);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS)==VP_STATE_OP_PUSH);
    screen.busy=true;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH)==VP_STATE_OP_NONE);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_REFRESH)==VP_STATE_OP_NONE);
    screen.busy=false;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PULL)==VP_STATE_OP_NONE);
    screen.remote.count=2;
    strcpy(screen.remote.states[0].emulator,"snes9x");
    strcpy(screen.remote.states[1].emulator,"gpsp");
    /* A different core now opens an explicit confirmation instead of ignoring Square. */
    assert(vp_state_screen_can_pull(&screen));
    screen.remote_selected=1;
    assert(vp_state_screen_can_pull(&screen));
    vp_state_screen_input(&screen,VP_STATE_INPUT_PULL);
    assert(screen.confirm==VP_STATE_OP_PULL);
    vp_state_screen_input(&screen,VP_STATE_INPUT_BACK);
    assert(screen.confirm==VP_STATE_OP_NONE);
    vp_state_screen_input(&screen,VP_STATE_INPUT_PULL);
    vp_state_screen_input(&screen,VP_STATE_INPUT_DOWN);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS)==VP_STATE_OP_PULL);
    screen.remote.states[1].missing=true;
    assert(!vp_state_screen_can_pull(&screen));
    screen.remote.states[1].missing=false;
    screen.remote.states[1].emulator[0]=0;
    assert(vp_state_screen_can_pull(&screen)); /* Explicit confirmation warns unknown core. */
    /* A compatible remote defaults the push dialog to overwrite; Left chooses a new copy. */
    screen.row=1;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH)==VP_STATE_OP_NONE);
    assert(screen.confirm==VP_STATE_OP_PUSH && screen.confirm_accept && screen.push_overwrite);
    vp_state_screen_input(&screen,VP_STATE_INPUT_LEFT);
    assert(!screen.confirm_accept);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS)==VP_STATE_OP_PUSH && !screen.push_overwrite);
    vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS)==VP_STATE_OP_PUSH && screen.push_overwrite);
    /* A remote state from another core cannot be replaced in place. */
    screen.remote_selected=0;
    assert(!vp_state_screen_can_overwrite(&screen));
    vp_state_screen_input(&screen,VP_STATE_INPUT_PUSH);
    assert(screen.confirm==VP_STATE_OP_PUSH && !screen.confirm_accept);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS)==VP_STATE_OP_NONE);
    screen.remote_selected=1;
    screen.row=0;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_LEFT)==VP_STATE_OP_PREVIEW);
    assert(screen.remote_selected==0);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_RIGHT)==VP_STATE_OP_PREVIEW);
    assert(screen.remote_selected==1);
    vp_state_screen_input(&screen,VP_STATE_INPUT_CROSS);
    assert(screen.row==1 && screen.confirm==VP_STATE_OP_NONE);
    assert(vp_state_result_current(4,4,2,2,"romm:7","romm:7"));
    assert(!vp_state_result_current(3,4,2,2,"romm:7","romm:7"));
    assert(!vp_state_result_current(4,4,1,2,"romm:7","romm:7"));
    assert(!vp_state_result_current(4,4,2,2,"romm:7","romm:8"));
    screen.ready=true; screen.generation=10; screen.row=4;
    strcpy(screen.remote_preview,"old.png");
    assert(screen.kind==VP_SYNC_STATES);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_NEXT_TAB)==VP_STATE_OP_LIST);
    assert(screen.kind==VP_SYNC_SAVES && screen.generation==11 && screen.row==1);
    assert(!screen.ready && !screen.remote.count && !screen.paths.slot[0][0] && !screen.remote_preview[0]);
    assert(vp_state_screen_local_count(&screen)==1);
    screen.ready=true; screen.remote.count=1;
    strcpy(screen.remote.states[0].name,"Game.sav");
    strcpy(screen.remote.states[0].emulator,"other-emulator");
    assert(vp_state_screen_can_pull(&screen)); /* Save formats, not core identity. */
    assert(vp_state_screen_can_overwrite(&screen));
    vp_state_screen_input(&screen,VP_STATE_INPUT_PULL);
    assert(screen.confirm==VP_STATE_OP_PULL && !screen.confirm_accept);
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PREVIOUS_TAB)==VP_STATE_OP_NONE);
    assert(screen.kind==VP_SYNC_SAVES && !screen.confirm_accept);
    vp_state_screen_input(&screen,VP_STATE_INPUT_BACK);
    strcpy(screen.remote.states[0].name,"Game.zip");
    assert(!vp_state_screen_can_pull(&screen));
    assert(!vp_state_screen_can_overwrite(&screen));
    screen.busy=true;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_NEXT_TAB)==VP_STATE_OP_NONE);
    assert(screen.kind==VP_SYNC_SAVES);
    screen.busy=false;
    assert(vp_state_screen_input(&screen,VP_STATE_INPUT_PREVIOUS_TAB)==VP_STATE_OP_LIST);
    assert(screen.kind==VP_SYNC_STATES && vp_state_screen_local_count(&screen)==4);
    puts("savestate confirmation, selection and stale-result rules: PASS");
    return 0;
}
