#ifndef VP_NATIVE_SAVE_STORE_H
#define VP_NATIVE_SAVE_STORE_H

#include "savestate_store.h"

/* A four-card window over native emulator snapshot numbers, never RetroArch slots. */
typedef struct {
    VpSyncBackend backend;
    size_t page, count, total;
    unsigned int slot_number[VP_STATE_SLOTS];
    unsigned long long title_id, extdata_id;
    char data_directory[VP_STATE_PATH];
    char extdata_directory[VP_STATE_PATH];
} VpNativeSave;

/* Prepared on the worker; publication performs only bounded rename operations. */
typedef struct {
    size_t count;
    char directory[2][VP_STATE_PATH];
    char destination[2][VP_STATE_PATH];
} VpNativeStage;

bool vp_native_resolve(const VpItem *item, const VpLaunchConfig *config,
                       const char *dsvita_root, const char *azahar_root,
                       VpSyncKind kind, size_t page, VpNativeSave *native,
                       VpStatePaths *paths, char *error, size_t cap);
bool vp_native_scan(const VpNativeSave *native, VpSyncKind kind,
                    const VpStatePaths *paths, VpLocalState *local,
                    char *error, size_t cap);
bool vp_native_upload_name(const VpNativeSave *native, VpSyncKind kind,
                           const VpItem *item, unsigned long long nonce,
                           char *name, size_t cap);
/* For folder saves, returns an owned ZIP staging file. Otherwise returns source. */
bool vp_native_prepare_upload(const VpNativeSave *native, VpSyncKind kind,
                              const char *source, unsigned long long nonce,
                              char *prepared, size_t prepared_cap,
                              char *error, size_t cap);
/* Validate native snapshots or fully validate/extract a folder archive off-thread. */
bool vp_native_prepare_download(const VpNativeSave *native, VpSyncKind kind,
                                const char *download, unsigned long long nonce,
                                VpNativeStage *stage, char *error, size_t cap);
bool vp_native_commit(VpNativeStage *stage, char *error, size_t cap);
/* Narrow rename failure seam, with the same recovery policy as single-file installs. */
bool vp_native_commit_with_ops(VpNativeStage *stage, const VpStateFileOps *ops,
                               char *error, size_t cap);
/* Bounded UI-side handoff; recursive cleanup is deferred to the worker. */
void vp_native_discard(VpNativeStage *stage);
void vp_native_cleanup(void);

#endif
