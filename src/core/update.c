#include "update.h"
#include <string.h>

static bool number(const char **cursor, unsigned *out, char delimiter) {
    const char *p = *cursor;
    size_t length = strspn(p, "0123456789");
    if (!length || length > 8 || (length > 1 && *p == '0') || p[length] != delimiter) return false;
    *out = 0;
    for (size_t i = 0; i < length; i++) *out = *out * 10 + (p[i] - '0');
    *cursor = p + length + 1;
    return true;
}

static bool version(const char **p, unsigned v[3], char end) {
    return *(*p)++ == 'v' && number(p, v, '.') && number(p, v+1, '.') && number(p, v+2, end);
}

static void wrap_notes(VpRelease *r, const char *p) {
    while (*p && r->count < 128) {
        p += strspn(p, " \r\n\t");
        if (!*p) break;
        size_t n = strcspn(p, "\r\n");
        if (n > 56) {
            n = 56;
            while (n && p[n] != ' ') n--;
            if (!n) {
                n = 56;
                while (n && (p[n] & 0xc0) == 0x80) n--;
                if (!n) break;
            }
        }
        memcpy(r->lines[r->count++], p, n);
        p += n;
    }
}

VpReleaseStatus vp_update_parse(VpRelease *r, const char *current, const char *manifest) {
    const char *p = manifest;
    unsigned old[3], next[3];
    memset(r, 0, sizeof(*r));
    r->invalid_field = "installed_version";
    if (!version(&current, old, '\0')) return VP_RELEASE_INVALID;
    r->invalid_field = "release_tag";
    if (!version(&p, next, '\n')) return VP_RELEASE_INVALID;
    memcpy(r->tag, manifest, (size_t)(p - manifest - 1));
    r->invalid_field = "vpk_size";
    if (!number(&p, &r->size, '\n') || !r->size) return VP_RELEASE_INVALID;
    r->invalid_field = "expanded_size";
    if (!number(&p, &r->expanded, '\n') || !r->expanded) return VP_RELEASE_INVALID;
    r->invalid_field = "sha256";
    if (strspn(p, "0123456789abcdef") != 64 || p[64] != '\n') return VP_RELEASE_INVALID;
    r->invalid_field = NULL;
    int i = 0;
    while (i < 3 && old[i] == next[i]) i++;
    if (i == 3 || old[i] > next[i]) return VP_RELEASE_CURRENT;
    memcpy(r->digest, p, 64);
    wrap_notes(r, p + 65);
    return VP_RELEASE_NEW;
}

int vp_update_hit(int x, int y) {
    if (y >= 406 && y < 462) {
        if (x >= 224 && x < 464) return 0;
        if (x >= 496 && x < 736) return 1;
    }
    if (x >= 760 && x < 824 && y >= 156 && y < 380) return y < 268 ? 2 : 3;
    return -1;
}
