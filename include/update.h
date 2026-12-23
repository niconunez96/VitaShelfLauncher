#pragma once
#include <stdbool.h>
#include <stddef.h>

#define VP_UPDATE_ROWS 7
typedef struct {
    const char *invalid_field;
    char tag[32], digest[65];
    unsigned size, expanded;
    int count;
    char lines[128][57];
} VpRelease;

typedef enum { VP_RELEASE_INVALID, VP_RELEASE_CURRENT, VP_RELEASE_NEW } VpReleaseStatus;
VpReleaseStatus vp_update_parse(VpRelease *release, const char *current, const char *manifest);
int vp_update_hit(int x, int y);
