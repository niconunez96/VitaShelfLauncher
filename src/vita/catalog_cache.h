#ifndef VP_CATALOG_CACHE_H
#define VP_CATALOG_CACHE_H
#include "vitashelflauncher.h"
#include <stdio.h>
/* Keep the original ABI, including target-specific padding after count. */
typedef struct { VpItem items[VP_MAX_ITEMS]; size_t count; } VpCacheV4;
/* Reads V1-V4 payloads after the existing magic/version/server header, zeroing
 * metadata absent from legacy records. The caller
 * publishes the result only after this function and fclose both succeed. */
bool vp_catalog_cache_read(FILE *file,unsigned int version,VpCatalog *catalog);
#endif
