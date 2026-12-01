#ifndef VP_SAVESTATE_STORE_H
#define VP_SAVESTATE_STORE_H

#include "savestates.h"

typedef struct {
    char slot[VP_STATE_SLOTS][VP_STATE_PATH];
    char core_id[64];
    char core_name[96];
} VpStatePaths;

typedef struct {
    bool exists;
    unsigned long long size;
    char updated_at[40];
    char preview[VP_STATE_PATH];
} VpLocalState;

bool vp_state_paths(const VpItem *item, const VpLaunchConfig *config,
                      const char *retroarch_root, VpStatePaths *out, char *error, size_t cap);
/* One raw SRAM target in slot[0]; no memory-card, arcade or multi-file conversion. */
bool vp_save_paths(const VpItem *item, const VpLaunchConfig *config,
                    const char *retroarch_root, VpStatePaths *out, char *error, size_t cap);
bool vp_save_file_raw(const char *path);
/* Missing/empty files are successful empty slots; other inspection errors fail. */
bool vp_state_local_read(const char *path, VpLocalState *out);
bool vp_state_prepare_parent(const char *path);
/* Caller owns staging and serializes all access to a slot. No directory creation.
 * Keeps <destination>.vp-recovery on rollback failure; never overwrites that backup.
 * On success removes the old <destination>.png; install a new preview separately.
 * On failure rolls state and preview back, or retains their recovery backups. */
bool vp_state_install(const char *staging, const char *destination);
/* SRAM promotion preserves unrelated .png/RTC files; no preview is installed. */
bool vp_save_install(const char *staging, const char *destination);

/* Optional narrow rename seam for deterministic filesystem-failure tests. */
typedef struct {
    int (*rename_file)(const char *from, const char *to, void *context);
    void *context;
} VpStateFileOps;
bool vp_state_install_with_ops(const char *staging, const char *destination,
                                 const VpStateFileOps *ops);
bool vp_save_install_with_ops(const char *staging, const char *destination,
                                const VpStateFileOps *ops);

#endif
