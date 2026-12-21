#ifndef VP_ROM_FOLDERS_H
#define VP_ROM_FOLDERS_H
#include "vitashelflauncher.h"

#define VP_FOLDER_LIMIT 512
#define VP_PSP_FOLDER "ux0:pspemu/ISO"
typedef struct { char paths[VP_FOLDER_SYSTEMS][VP_PATH]; } VpFolders;
typedef struct {
    char path[VP_PATH], names[VP_FOLDER_LIMIT][VP_PATH];
    size_t count;
    bool partial;
} VpBrowser;

void vp_folders_load(VpFolders *folders);
bool vp_folder_set(VpFolders *folders, int system, const char *path);
bool vp_browser_open(VpBrowser *browser, const char *path);
bool vp_browser_step(VpBrowser *browser, int row); /* -1: parent */
size_t vp_folders_scan(const VpFolders *folders, VpCatalog *out, bool *partial);
size_t vp_folders_publish(VpCatalog *catalog, VpCatalog *scan);
#endif
