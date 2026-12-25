#pragma once
#include <stdbool.h>

#define UPDATE_ROOT "ux0:data/vitashelflauncher/update"
#define UPDATE_VPK UPDATE_ROOT ".vpk"
#define UPDATE_FAILED UPDATE_ROOT ".failed"
#define UPDATE_PENDING UPDATE_ROOT ".pending"
#define UPDATE_HELPER_ID "VSHELFUPD"
#define UPDATE_HELPER_STAGE UPDATE_ROOT ".helper"

bool vp_stage_update(void);
bool vp_stage_companion(void);
