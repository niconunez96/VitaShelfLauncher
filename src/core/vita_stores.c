#include "vita_stores.h"
#include "vita_titles.h"

#include <string.h>

static const VpKnownStore known_stores[] = {
    { "PS Vita Alive", "PSVAS1178" },
    { "VitaForge", "VITAFORGE" },
    { "VitaDB Downloader", "VITADBDLD" },
    { "NeoVitaDB Downloader", "NEOVITADB" },
    { "Vita HomeBrew Browser", "VHBB00001" },
    { "Better Homebrew Browser", "BHBB00001" },
    { "EasyVPK", "ESVPK0009" },
    { "VPKMirror", "VPKMIRROR" },
    { "Homebrew Downloader", "RTST00010" },
    { "BrewStore", "BREWSVITA" },
    { "PS Vita Hub", "PSVITAHUB" },
    { "Wolff's Store", "WFFS00042" },
    { "PVITA", "VHOM00001" },
    { "Horizon", "VLCH00001" },
    { "VitaOS", "VITAOS001" },
    { "Better Browser Downloader", "VPKSOURCE" }
};

size_t vp_known_store_count(void) {
    return sizeof(known_stores) / sizeof(known_stores[0]);
}

const VpKnownStore *vp_known_store(size_t index) {
    return index < vp_known_store_count() ? &known_stores[index] : NULL;
}

const VpKnownStore *vp_known_store_find(const char *title_id) {
    size_t i;
    if (!title_id || !vp_vita_title_id_valid(title_id)) return NULL;
    for (i = 0; i < vp_known_store_count(); i++)
        if (!strcmp(known_stores[i].title_id, title_id)) return &known_stores[i];
    return NULL;
}

void vp_installed_stores(const VpCatalog *catalog, VpStoreList *out) {
    size_t i, j;
    if (!out) return;
    out->count = 0;
    if (!catalog) return;
    for (i = 0; i < vp_known_store_count() && out->count < VP_MAX_KNOWN_STORES; i++) {
        const VpKnownStore *store = &known_stores[i];
        for (j = 0; j < catalog->count; j++) {
            const VpItem *item = &catalog->items[j];
            if (item->source != VP_SOURCE_LOCAL || !item->installed) continue;
            if (strcmp(item->platform, "psvita")) continue;
            if (strcmp(item->launch_target, store->title_id)) continue;
            out->items[out->count].catalog_index = j;
            out->items[out->count].definition = store;
            out->count++;
            break;
        }
    }
}
