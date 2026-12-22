#include "update.h"
#include <assert.h>
#include <string.h>

#define HASH "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define BODY "\n120\n320\n" HASH "\nFirst\n\nSecond"

int main(void) {
    VpRelease r;
    assert(vp_update_parse(&r, "v0.9.99", "v0.10.0" BODY) == VP_RELEASE_NEW);
    assert(!strcmp(r.tag,"v0.10.0") && r.size == 120 && r.expanded == 320);
    assert(!strcmp(r.digest,HASH) && r.count == 2 && !strcmp(r.lines[1],"Second"));
    assert(vp_update_parse(&r,"v1.0.0","v0.99.99" BODY) == VP_RELEASE_CURRENT);
    assert(vp_update_parse(&r,"v1.0.0","v1.0.0" BODY) == VP_RELEASE_CURRENT);
    assert(vp_update_parse(&r,"v1.0.0","v1.0.0\n") == VP_RELEASE_INVALID);
    assert(!vp_update_parse(&r,"v1.0.0","v1.0.1-beta" BODY));
    assert(!vp_update_parse(&r,"dev","v1.0.1" BODY));
    assert(!vp_update_parse(&r,"v1.0.0","v1.0.1\n120\n320\nabc\n"));
    assert(!vp_update_parse(&r,"v1.0.0","v1.0.1\n999999999999\n320\n" HASH "\n"));
    assert(vp_update_hit(224,406)==0 && vp_update_hit(464,406)==-1);
    assert(vp_update_hit(496,461)==1 && vp_update_hit(496,462)==-1);
    assert(vp_update_hit(760,267)==2 && vp_update_hit(760,268)==3);
}
