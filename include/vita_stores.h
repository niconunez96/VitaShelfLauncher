#ifndef VP_VITA_STORES_H
#define VP_VITA_STORES_H
#include "vitashelflauncher.h"

#define VP_MAX_KNOWN_STORES 16
#define VP_STORE_TITLE_ID_LEN 10

typedef struct {
    const char *name;
    char title_id[VP_STORE_TITLE_ID_LEN];
} VpKnownStore;

typedef struct {
    size_t catalog_index;
    const VpKnownStore *definition;
} VpInstalledStore;

typedef struct {
    VpInstalledStore items[VP_MAX_KNOWN_STORES];
    size_t count;
} VpStoreList;

size_t vp_known_store_count(void);
const VpKnownStore *vp_known_store(size_t index);
const VpKnownStore *vp_known_store_find(const char *title_id);
void vp_installed_stores(const VpCatalog *catalog, VpStoreList *out);
#endif
