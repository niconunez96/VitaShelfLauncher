#ifndef VP_SAVESTATE_SYNC_H
#define VP_SAVESTATE_SYNC_H

#include "savestate_store.h"
#include "native_save_store.h"

typedef enum {
    VP_STATE_OP_NONE, VP_STATE_OP_LIST, VP_STATE_OP_PULL, VP_STATE_OP_PUSH, VP_STATE_OP_PREVIEW
} VpStateOperation;
typedef enum {
    VP_STATE_INPUT_UP, VP_STATE_INPUT_DOWN, VP_STATE_INPUT_LEFT, VP_STATE_INPUT_RIGHT,
    VP_STATE_INPUT_CROSS, VP_STATE_INPUT_PUSH, VP_STATE_INPUT_PULL, VP_STATE_INPUT_BACK,
    VP_STATE_INPUT_REFRESH, VP_STATE_INPUT_PREVIOUS_TAB, VP_STATE_INPUT_NEXT_TAB
} VpStateInput;

/* UI-owned; a background task never writes this object. */
typedef struct {
    VpSyncKind kind;
    VpSyncSupport support;
    VpNativeSave native;
    VpStatePaths paths;
    VpLocalState local[VP_STATE_SLOTS];
    VpStateList remote;
    size_t row, remote_selected;
    VpStateOperation confirm;
    bool confirm_accept, busy, ready;
    bool push_overwrite; /* chosen push mode: false = new copy, true = replace selected remote */
    unsigned long generation;
    char error[VP_TEXT];
    char remote_preview[VP_STATE_PATH];
} VpStateScreen;

/* Immutable command and worker-owned result. Keep off the Vita thread stack. */
typedef struct {
    VpSyncKind kind;
    VpStateOperation operation;
    unsigned long generation;
    unsigned long long nonce;
    VpLaunchConfig launches;
    char retroarch_root[VP_STATE_PATH];
    char dsvita_root[VP_STATE_PATH];
    char azahar_root[VP_STATE_PATH];
    VpNativeSave native;
    VpNativeStage native_stage;
    VpStatePaths paths;
    VpLocalState local[VP_STATE_SLOTS];
    VpStateList remote;
    VpRemoteState selected;
    size_t slot;
    bool overwrite; /* PUSH only: replace selected remote bytes instead of a new entry */
    char staging[VP_STATE_PATH], preview_staging[VP_STATE_PATH];
    char error[VP_TEXT];
} VpStateTask;

void vp_state_screen_init(VpStateScreen *screen);
size_t vp_state_screen_local_count(const VpStateScreen *screen);
bool vp_state_screen_can_pull(const VpStateScreen *screen);
/* True when the selected remote entry can be replaced in place by a push. */
bool vp_state_screen_can_overwrite(const VpStateScreen *screen);
VpStateOperation vp_state_screen_input(VpStateScreen *screen, VpStateInput input);
bool vp_state_result_current(unsigned long request, unsigned long current,
                             unsigned long revision, unsigned long current_revision,
                             const char *item, const char *current_item);
/* Caller runs on the singleton network worker, then joins before reading. */
bool vp_state_task_run(VpStateTask *task, const VpRommConfig *config, const VpItem *item);
/* UI-thread commit after identity validation. No transfer or decoding here. */
bool vp_state_task_commit(VpStateTask *task);
void vp_state_task_discard(VpStateTask *task);
/* Removes orphaned remote-preview snapshots left by crashes/forced exits. */
void vp_state_preview_cache_cleanup(void);

#endif
