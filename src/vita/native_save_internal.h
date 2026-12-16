#ifndef VP_NATIVE_SAVE_INTERNAL_H
#define VP_NATIVE_SAVE_INTERNAL_H

#include "native_save_store.h"
#include <stdint.h>

#define VP_NATIVE_MAX_ENTRIES 1024
#define VP_NATIVE_MAX_BYTES (240ULL*1024*1024)
#define VP_NATIVE_ARCHIVE_BYTES (256ULL*1024*1024)
#define VP_NATIVE_FILE_BYTES (64ULL*1024*1024)

/* Reuses the store's absolute-path, dot-component and no-symlink policy. */
bool vp_native_safe_path(const char *path);
bool vp_native_error(char *error,size_t cap,const char *message);
bool vp_native_join(char *out,size_t cap,const char *root,const char *tail);
bool vp_native_folder_summary(const VpNativeSave *native,VpLocalState *out,char *error,size_t cap);
bool vp_native_archive_write(const VpNativeSave *native,unsigned long long nonce,
                             char *prepared,size_t prepared_cap,char *error,size_t cap);
bool vp_native_archive_read(const VpNativeSave *native,const char *download,
                            unsigned long long nonce,VpNativeStage *stage,char *error,size_t cap);

#endif
