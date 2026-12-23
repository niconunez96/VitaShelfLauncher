#pragma once
#include <stdbool.h>

#define UPDATE_ROOT "ux0:data/vitashelflauncher/update"
#define UPDATE_VPK UPDATE_ROOT ".vpk"
#define UPDATE_FAILED UPDATE_ROOT ".failed"

bool vp_stage_update(void);
