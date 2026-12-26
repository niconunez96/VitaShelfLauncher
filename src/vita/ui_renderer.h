#ifndef VP_UI_RENDERER_H
#define VP_UI_RENDERER_H
#include <vita2d.h>
#include "vitashelflauncher.h"
#include "ui_text.h"
#include "ui_presentation.h"
#include "integrations.h"
#include "vita_stores.h"
#include "savestate_sync.h"
#include "updater.h"

/* Read-only presentation snapshot. All catalog actions remain in main/core. */
typedef struct {
    const VpApp *app;
    VpUiFonts *font;
    const VpPlatformGroup *groups;
    size_t group_count;
    const size_t *visible;
    size_t visible_count;
    vita2d_texture *covers[VP_UI_GRID_WINDOW];
    vita2d_texture *background;
    const VpDownloadQueue *downloads;
    size_t download_selection;
    VpLibraryModal library_modal;
    size_t library_modal_row;
    int library_modal_rows;
    bool can_add_platform;
    const char *folder_path;
    const char *picker_names[VP_PICKER_ROWS];
    size_t picker_first;
    float library_modal_progress;
    const VpStateScreen *states;
    vita2d_texture *state_previews[VP_STATE_SLOTS+1];
    const VpStoreList *stores;
    size_t store_selection;
    float store_scroll;
    vita2d_texture *store_icons[VP_MAX_KNOWN_STORES];
    int settings_section, settings_field;
    bool settings_detail, settings_integration_open;
    int settings_integration;
    bool language_selector_active;
    int language_selector_option;
    bool language_selector_error;
    bool steamgrid_configured;
    const char *image_service_host;
    VpConnectionState steamgrid_state, image_service_state;
    VpUiSyncStatus sync;
    VpUiPreferences preferences;
    const char *app_version;
    const VpUpdateView *update;
    bool romm_catalog_available;
    char romm_last_sync[32];
    const char *romm_url, *pair_code, *active_theme;
    VpRommConnectionState romm_state;
    bool busy;
    unsigned int notice_id;
    char date[32], time[16];
    int battery_percent;
    bool battery_charging;
    unsigned long long storage_free, storage_total;
    bool touch_scrolling;
    float touch_scroll, list_scroll, grid_scroll;
    size_t selected_position;
    int carousel_base;
    vita2d_texture *selected_cover;
    bool information_open;
    size_t information_item;
    VpUiRect information_anchor;
} VpUiFrame;

void vp_ui_prepare(const VpUiFrame *frame);
void vp_ui_render(const VpUiFrame *frame);
void vp_ui_load_theme(const char *ini);
int vp_ui_touch_platform(int x, int y);
int vp_ui_touch_information(int x, int y, VpUiRect *anchor);
float vp_ui_scroll_origin(VpLibraryLevel level);
void vp_ui_shutdown(void);
#endif
