#include "savestate_sync.h"
#include <string.h>

void vp_state_screen_init(VpStateScreen *s) {
    memset(s,0,sizeof(*s));
    s->row=1;
}

size_t vp_state_screen_local_count(const VpStateScreen *s) {
    if (!(s->kind==VP_SYNC_SAVES?s->support.saves:s->support.states)) return 0;
    if (s->support.backend==VP_SYNC_BACKEND_NONE) return 0;
    if (s->support.backend!=VP_SYNC_BACKEND_RETROARCH)
        return s->kind==VP_SYNC_SAVES?1:
            (s->native.count<VP_STATE_SLOTS?s->native.count:VP_STATE_SLOTS);
    return s->kind==VP_SYNC_SAVES?1:VP_STATE_SLOTS;
}

bool vp_state_screen_can_pull(const VpStateScreen *s) {
    const VpRemoteState *remote;
    if (s->busy || s->row<1 || s->row>vp_state_screen_local_count(s) ||
        s->remote_selected>=s->remote.count) return false;
    remote=&s->remote.states[s->remote_selected];
    if (remote->missing) return false;
    if (s->support.backend!=VP_SYNC_BACKEND_RETROARCH)
        return vp_sync_remote_supported(s->support.backend,s->kind,remote,false);
    /* A state from another core stays selectable: the UI asks before downloading it. */
    return s->kind!=VP_SYNC_SAVES || vp_saves_supported_name(remote->name);
}

bool vp_state_screen_can_overwrite(const VpStateScreen *s) {
    const VpRemoteState *remote;
    if (s->busy || !vp_state_screen_local_count(s) || s->remote_selected>=s->remote.count) return false;
    remote=&s->remote.states[s->remote_selected];
    if (remote->missing) return false;
    if (s->support.backend!=VP_SYNC_BACKEND_RETROARCH)
        return vp_sync_remote_supported(s->support.backend,s->kind,remote,true);
    if (s->kind==VP_SYNC_SAVES) return vp_saves_supported_name(remote->name);
    /* RomM keeps the stored emulator on update: only allow an unknown or matching core. */
    return !remote->emulator[0] || vp_states_core_matches(remote->emulator,s->paths.core_id);
}

VpStateOperation vp_state_screen_input(VpStateScreen *s,VpStateInput input) {
    if (s->busy) return VP_STATE_OP_NONE;
    bool supported=s->support.backend!=VP_SYNC_BACKEND_NONE &&
        (s->kind==VP_SYNC_SAVES?s->support.saves:s->support.states);
    if (s->confirm!=VP_STATE_OP_NONE) {
        if (!supported) return VP_STATE_OP_NONE;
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
        VpSyncSupport support=s->support;
        VpNativeSave native=s->native;
        if (!support.saves && !support.states) return VP_STATE_OP_NONE;
        vp_state_screen_init(s);
        s->support=support; s->native=native;
        s->native.page=0; s->native.count=0; s->native.total=0;
        s->kind=kind; s->generation=generation;
        return (kind==VP_SYNC_SAVES?support.saves:support.states)?VP_STATE_OP_LIST:VP_STATE_OP_NONE;
    }
    if (!supported) return VP_STATE_OP_NONE;
    size_t count=vp_state_screen_local_count(s);
    if (input==VP_STATE_INPUT_UP) s->row=(s->row+count)%(count+1);
    else if (input==VP_STATE_INPUT_DOWN) s->row=(s->row+1)%(count+1);
    else if (input==VP_STATE_INPUT_LEFT || input==VP_STATE_INPUT_RIGHT) {
        if (!s->row && s->remote.count) {
            s->remote_selected=(s->remote_selected+s->remote.count+
                (input==VP_STATE_INPUT_LEFT?-1:1))%s->remote.count;
            return VP_STATE_OP_PREVIEW;
        }
        if (s->row && count) {
            if (s->kind==VP_SYNC_STATES && s->support.backend!=VP_SYNC_BACKEND_RETROARCH &&
                ((input==VP_STATE_INPUT_LEFT && s->row==1 && s->native.page>0) ||
                 (input==VP_STATE_INPUT_RIGHT && s->row==count &&
                  s->native.page*VP_STATE_SLOTS+count<s->native.total))) {
                if (input==VP_STATE_INPUT_LEFT) { s->native.page--; s->row=VP_STATE_SLOTS; }
                else { s->native.page++; s->row=1; }
                s->generation++; s->ready=false;
                return VP_STATE_OP_LIST;
            }
            s->row=1+(s->row-1+count+(input==VP_STATE_INPUT_LEFT?-1:1))%count;
        }
    } else if (input==VP_STATE_INPUT_REFRESH) return VP_STATE_OP_LIST;
    else if (input==VP_STATE_INPUT_CROSS && !s->row && count) s->row=1;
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
