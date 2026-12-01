#include "savestate_sync.h"
#include <string.h>

void vp_state_screen_init(VpStateScreen *s) {
    memset(s,0,sizeof(*s));
    s->row=1;
}

size_t vp_state_screen_local_count(const VpStateScreen *s) {
    return s->kind==VP_SYNC_SAVES?1:VP_STATE_SLOTS;
}

bool vp_state_screen_can_pull(const VpStateScreen *s) {
    const VpRemoteState *remote;
    if (s->busy || s->row<1 || s->row>vp_state_screen_local_count(s) ||
        s->remote_selected>=s->remote.count) return false;
    remote=&s->remote.states[s->remote_selected];
    if (remote->missing) return false;
    /* A state from another core stays selectable: the UI asks before downloading it. */
    return s->kind!=VP_SYNC_SAVES || vp_saves_supported_name(remote->name);
}

bool vp_state_screen_can_overwrite(const VpStateScreen *s) {
    const VpRemoteState *remote;
    if (s->busy || s->remote_selected>=s->remote.count) return false;
    remote=&s->remote.states[s->remote_selected];
    if (remote->missing) return false;
    if (s->kind==VP_SYNC_SAVES) return vp_saves_supported_name(remote->name);
    /* RomM keeps the stored emulator on update: only allow an unknown or matching core. */
    return !remote->emulator[0] || vp_states_core_matches(remote->emulator,s->paths.core_id);
}

VpStateOperation vp_state_screen_input(VpStateScreen *s,VpStateInput input) {
    if (s->busy) return VP_STATE_OP_NONE;
    if (s->confirm!=VP_STATE_OP_NONE) {
        if (input==VP_STATE_INPUT_BACK) { s->confirm=VP_STATE_OP_NONE; s->push_overwrite=false; }
        else if (input==VP_STATE_INPUT_UP || input==VP_STATE_INPUT_DOWN ||
                 input==VP_STATE_INPUT_LEFT || input==VP_STATE_INPUT_RIGHT)
            s->confirm_accept=!s->confirm_accept;
        else if (input==VP_STATE_INPUT_CROSS) {
            VpStateOperation operation=s->confirm;
            bool accept=s->confirm_accept;
            bool overwrite_ok=operation==VP_STATE_OP_PUSH && vp_state_screen_can_overwrite(s);
            s->confirm=VP_STATE_OP_NONE;
            if (operation==VP_STATE_OP_PUSH) {
                /* With a valid target both choices push; otherwise the classic dialog gates. */
                s->push_overwrite=overwrite_ok && accept;
                return overwrite_ok || accept ? VP_STATE_OP_PUSH : VP_STATE_OP_NONE;
            }
            s->push_overwrite=false;
            return accept ? operation : VP_STATE_OP_NONE;
        }
        return VP_STATE_OP_NONE;
    }
    if (input==VP_STATE_INPUT_PREVIOUS_TAB || input==VP_STATE_INPUT_NEXT_TAB) {
        VpSyncKind kind=s->kind==VP_SYNC_STATES?VP_SYNC_SAVES:VP_SYNC_STATES;
        unsigned long generation=s->generation+1;
        vp_state_screen_init(s);
        s->kind=kind; s->generation=generation;
        return VP_STATE_OP_LIST;
    }
    size_t count=vp_state_screen_local_count(s);
    if (input==VP_STATE_INPUT_UP) s->row=(s->row+count)%(count+1);
    else if (input==VP_STATE_INPUT_DOWN) s->row=(s->row+1)%(count+1);
    else if (input==VP_STATE_INPUT_LEFT || input==VP_STATE_INPUT_RIGHT) {
        if (!s->row && s->remote.count) {
            s->remote_selected=(s->remote_selected+s->remote.count+
                (input==VP_STATE_INPUT_LEFT?-1:1))%s->remote.count;
            return VP_STATE_OP_PREVIEW;
        }
        if (s->row) s->row=1+(s->row-1+count+
            (input==VP_STATE_INPUT_LEFT?-1:1))%count;
    } else if (input==VP_STATE_INPUT_REFRESH) return VP_STATE_OP_LIST;
    else if (input==VP_STATE_INPUT_CROSS && !s->row) s->row=1;
    else if (s->row>=1 && s->row<=count) {
        if (input==VP_STATE_INPUT_PUSH && s->local[s->row-1].exists) {
            s->confirm=VP_STATE_OP_PUSH;
            s->confirm_accept=vp_state_screen_can_overwrite(s);
            s->push_overwrite=s->confirm_accept;
        } else if ((input==VP_STATE_INPUT_PULL || input==VP_STATE_INPUT_CROSS) &&
                   vp_state_screen_can_pull(s)) {
            s->confirm=VP_STATE_OP_PULL;
            s->confirm_accept=false;
            s->push_overwrite=false;
        }
    }
    return VP_STATE_OP_NONE;
}

bool vp_state_result_current(unsigned long request,unsigned long current,
                             unsigned long revision,unsigned long current_revision,
                             const char *item,const char *current_item) {
    return request==current && revision==current_revision && item && current_item &&
        !strcmp(item,current_item);
}
