#pragma once
#include "update.h"

typedef enum { VP_UPDATE_NONE, VP_UPDATE_OFFER, VP_UPDATE_BUSY, VP_UPDATE_ERROR,
               VP_UPDATE_SPACE, VP_UPDATE_READY } VpUpdateState;
typedef struct {
    const VpRelease *release;
    VpUpdateState state;
    int row, choice, percent;
    bool checking;
    const char *notice;
} VpUpdateView;

const char *vp_update_init(void);
void vp_update_check(VpUpdateView *view);
bool vp_update_poll(VpUpdateView *view, bool can_open, unsigned pressed, int tap);
bool vp_update_idle(void);
