#include "savestate_sync.h"
#include <string.h>

void vp_state_screen_init(VpStateScreen *s) {
    memset(s,0,sizeof(*s));
    s->row=1;
}

bool vp_state_screen_can_pull(const VpStateScreen *s) {
    const VpRemoteState *remote;
    if (s->busy || s->row<1 || s->row>VP_STATE_SLOTS ||
        s->remote_selected>=s->remote.count) return false;
    remote=&s->remote.states[s->remote_selected];
    return !remote->missing && (!remote->emulator[0] ||
        vp_states_core_matches(remote->emulator,s->paths.core_id));
}

VpStateOperation vp_state_screen_input(VpStateScreen *s,VpStateInput input) {
    if (s->busy) return VP_STATE_OP_NONE;
    if (s->confirm!=VP_STATE_OP_NONE) {
        if (input==VP_STATE_INPUT_BACK) s->confirm=VP_STATE_OP_NONE;
        else if (input==VP_STATE_INPUT_UP || input==VP_STATE_INPUT_DOWN ||
                 input==VP_STATE_INPUT_LEFT || input==VP_STATE_INPUT_RIGHT)
            s->confirm_accept=!s->confirm_accept;
        else if (input==VP_STATE_INPUT_CROSS) {
            VpStateOperation operation=s->confirm_accept?s->confirm:VP_STATE_OP_NONE;
            s->confirm=VP_STATE_OP_NONE;
            return operation;
        }
        return VP_STATE_OP_NONE;
    }
    if (input==VP_STATE_INPUT_UP) s->row=(s->row+VP_STATE_SLOTS)%(VP_STATE_SLOTS+1);
    else if (input==VP_STATE_INPUT_DOWN) s->row=(s->row+1)%(VP_STATE_SLOTS+1);
    else if (input==VP_STATE_INPUT_LEFT || input==VP_STATE_INPUT_RIGHT) {
        if (!s->row && s->remote.count) {
            s->remote_selected=(s->remote_selected+s->remote.count+
                (input==VP_STATE_INPUT_LEFT?-1:1))%s->remote.count;
            return VP_STATE_OP_PREVIEW;
        }
        if (s->row) s->row=1+(s->row-1+VP_STATE_SLOTS+
            (input==VP_STATE_INPUT_LEFT?-1:1))%VP_STATE_SLOTS;
    } else if (input==VP_STATE_INPUT_REFRESH) return VP_STATE_OP_LIST;
    else if (input==VP_STATE_INPUT_CROSS && !s->row) s->row=1;
    else if (s->row>=1 && s->row<=VP_STATE_SLOTS) {
        if ((input==VP_STATE_INPUT_PUSH || input==VP_STATE_INPUT_CROSS) && s->local[s->row-1].exists)
            s->confirm=VP_STATE_OP_PUSH;
        else if (input==VP_STATE_INPUT_PULL && vp_state_screen_can_pull(s)) s->confirm=VP_STATE_OP_PULL;
        s->confirm_accept=false;
    }
    return VP_STATE_OP_NONE;
}

bool vp_state_result_current(unsigned long request,unsigned long current,
                             unsigned long revision,unsigned long current_revision,
                             const char *item,const char *current_item) {
    return request==current && revision==current_revision && item && current_item &&
        !strcmp(item,current_item);
}
