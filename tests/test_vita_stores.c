#include "vita_stores.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static VpItem *add_store(VpCatalog *catalog, const char *title_id, VpSource source, bool installed,
                         const char *platform) {
    VpItem item;
    memset(&item, 0, sizeof(item));
    snprintf(item.id, sizeof(item.id), "local:%s", title_id);
    snprintf(item.title, sizeof(item.title), "%s Title", title_id);
    snprintf(item.platform, sizeof(item.platform), "%s", platform);
    snprintf(item.launch_target, sizeof(item.launch_target), "%s", title_id);
    item.source = source;
    item.kind = VP_KIND_STORE;
    item.installed = installed;
    return vp_catalog_add(catalog, &item);
}

int main(void) {
    VpCatalog catalog;
    VpStoreList stores;
    const VpKnownStore *store;
    size_t i, count = vp_known_store_count();

    assert(count == VP_MAX_KNOWN_STORES);
    for (i = 0; i < count; i++) {
        store = vp_known_store(i);
        assert(store && store->name && *store->name);
        assert(vp_known_store_find(store->title_id) == store);
    }
    assert(vp_known_store(count) == NULL);
    assert(!vp_known_store_find(NULL));
    assert(!vp_known_store_find("PSVAS117"));
    assert(!vp_known_store_find("PCSE00120"));

    vp_catalog_init(&catalog);
    vp_installed_stores(&catalog, &stores);
    assert(stores.count == 0);

    assert(add_store(&catalog, "PSVAS1178", VP_SOURCE_LOCAL, false, "psvita"));
    assert(add_store(&catalog, "PCSE00120", VP_SOURCE_LOCAL, true, "psvita"));
    assert(add_store(&catalog, "VITADBDLD", VP_SOURCE_HOMEBREW, true, "psvita"));
    assert(add_store(&catalog, "VITAFORGE", VP_SOURCE_LOCAL, true, "psp"));
    vp_installed_stores(&catalog, &stores);
    assert(stores.count == 0);

    assert(add_store(&catalog, "VITADBDLD", VP_SOURCE_LOCAL, true, "psvita"));
    assert(add_store(&catalog, "VITAFORGE", VP_SOURCE_LOCAL, true, "psvita"));
    assert(add_store(&catalog, "PSVAS1178", VP_SOURCE_LOCAL, true, "psvita"));
    vp_installed_stores(&catalog, &stores);
    assert(stores.count == 3);
    assert(!strcmp(stores.items[0].definition->title_id, "PSVAS1178"));
    assert(!strcmp(stores.items[1].definition->title_id, "VITAFORGE"));
    assert(!strcmp(stores.items[2].definition->title_id, "VITADBDLD"));
    for (i = 0; i < stores.count; i++)
        assert(!strcmp(catalog.items[stores.items[i].catalog_index].launch_target,
                       stores.items[i].definition->title_id));

    vp_installed_stores(NULL, &stores);
    assert(stores.count == 0);
    vp_installed_stores(&catalog, NULL);
    return 0;
}
