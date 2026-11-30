#ifndef VP_SAVESTATES_H
#define VP_SAVESTATES_H

#include "vitashelflauncher.h"

#define VP_STATE_SLOTS 4
#define VP_STATE_MAX_REMOTE 32
#define VP_STATE_PATH 512

typedef struct {
    char id[32];
    char name[VP_TEXT];
    char emulator[64];
    char updated_at[40];
    char screenshot_id[32];
    bool missing;
} VpRemoteState;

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

#endif
