#include "catalog_cache.h"
#include <stddef.h>
#include <string.h>

/* Frozen native-ABI layouts: V4's 64-bit size changes alignment on Vita, so
 * offsets in the current VpItem cannot describe a legacy record's stride. */
typedef struct {
    char id[VP_TEXT],title[VP_TEXT],platform[VP_TEXT],platform_display[VP_TEXT],description[VP_TEXT];
    char launch_target[VP_PATH],remote_id[32],fs_name[VP_TEXT],download_url[VP_URL],cover_url[VP_URL];
    VpSource source;
    VpKind kind;
    bool installed,favorite,multi_file;
    unsigned long last_played;
    char background_url[VP_URL];
    bool hidden;
} VpCacheV3Item;

bool vp_catalog_cache_read(FILE *file,unsigned int version,VpCatalog *catalog) {
    size_t i,count=0,legacy_size;
    if (!file || !catalog) return false;
    memset(catalog,0,sizeof(*catalog));
    if (version==4U) {
        bool valid=fread(catalog,sizeof(VpCacheV4),1,file)==1 && catalog->count<=VP_MAX_ITEMS;
        memset(catalog->configured,0,sizeof(catalog->configured));
        return valid;
    }
    legacy_size=version==1U ? offsetof(VpCacheV3Item,background_url) :
                version==2U ? offsetof(VpCacheV3Item,hidden) :
                version==3U ? sizeof(VpCacheV3Item) : 0;
    if (legacy_size==0) return false;
    for (i=0;i<VP_MAX_ITEMS;i++) {
        VpCacheV3Item old;
        size_t prefix=version==3U ? offsetof(VpCacheV3Item,hidden)+sizeof(old.hidden) : legacy_size;
        if (fread(&old,legacy_size,1,file)!=1) return false;
        memcpy(&catalog->items[i],&old,prefix);
    }
    if (fread(&count,sizeof(count),1,file)!=1 || count>VP_MAX_ITEMS) return false;
    catalog->count=count;
    return true;
}
