#ifndef VP_SAVESTATES_H
#define VP_SAVESTATES_H

#include "vitashelflauncher.h"

#define VP_STATE_SLOTS 4
#define VP_STATE_MAX_REMOTE 32
#define VP_STATE_PATH 512

typedef enum { VP_SYNC_STATES, VP_SYNC_SAVES } VpSyncKind;

typedef enum {
    VP_SYNC_BACKEND_NONE, VP_SYNC_BACKEND_RETROARCH,
    VP_SYNC_BACKEND_DSVITA, VP_SYNC_BACKEND_AZAHAR
} VpSyncBackend;

typedef struct {
    VpSyncBackend backend;
    bool saves, states;
} VpSyncSupport;

typedef struct {
    char id[32];
    char name[VP_TEXT];
    char emulator[64];
    char updated_at[40];
    char screenshot_id[32];
    bool missing;
} VpRemoteState;

/* Pure launch-profile capabilities; missing local progress is still supported. */
VpSyncSupport vp_sync_support(const VpItem *item, const VpLaunchConfig *config);
bool vp_sync_remote_supported(VpSyncBackend backend, VpSyncKind kind,
                              const VpRemoteState *remote, bool overwrite);

typedef struct {
    VpRemoteState states[VP_STATE_MAX_REMOTE];
    size_t count;
    bool truncated;
} VpStateList;

/* Complete bounded JSON array; failure clears out. Unknown metadata is never a path. */
bool vp_states_parse(const char *json, const char *rom_id, VpStateList *out);
bool vp_states_list_url(const char *base_url, const char *rom_id, char *dest, size_t cap);
bool vp_states_content_url(const char *base_url, const char *state_id, char *dest, size_t cap);
bool vp_states_upload_url(const char *base_url, const char *rom_id, const char *core,
                          char *dest, size_t cap);
/* False includes unknown metadata; equality is core identity, not format compatibility. */
bool vp_states_core_matches(const char *remote, const char *local_core_id);
/* Shared identity/name map for known Vita cores; rejects unrecognized aliases. */
bool vp_states_core_info(const char *value, char *id, size_t id_cap, char *name, size_t name_cap);
bool vp_states_upload_name(const VpItem *item, unsigned long long nonce, char *dest, size_t cap);

/* Mode is explicit; existing state entry points retain their original behavior. */
bool vp_sync_list_url(VpSyncKind kind, const char *base_url, const char *rom_id, char *dest, size_t cap);
bool vp_sync_content_url(VpSyncKind kind, const char *base_url, const char *id, char *dest, size_t cap);
bool vp_sync_upload_url(VpSyncKind kind, const char *base_url, const char *rom_id,
                        const char *core, char *dest, size_t cap);
/* PUT target that replaces an existing entry's bytes; RomM keeps its file name and emulator. */
bool vp_sync_update_url(VpSyncKind kind, const char *base_url, const char *id, char *dest, size_t cap);
bool vp_sync_upload_name(VpSyncKind kind, const VpItem *item, unsigned long long nonce, char *dest, size_t cap);
/* Raw .srm/.sav candidates only; extension does not prove format compatibility. */
bool vp_saves_supported_name(const char *name);

#endif
