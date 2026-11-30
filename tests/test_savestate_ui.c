#include "ui_presentation.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    VpUiRect r=vp_ui_state_remote();
    assert(vp_ui_touch_state_row(r.x,r.y)==0);
    assert(vp_ui_touch_state_row(r.x+r.w-1,r.y+r.h-1)==0);
    assert(vp_ui_touch_state_row(r.x+r.w,r.y)==-1);
    assert(vp_ui_touch_state_row(r.x,r.y+r.h)==-1);
    for (size_t i=0;i<4;i++) {
        r=vp_ui_state_slot(i);
        assert(r.x>=0 && r.x+r.w<=960 && r.y+r.h<464);
        assert(vp_ui_touch_state_row(r.x,r.y)==(int)i+1);
        assert(vp_ui_touch_state_row(r.x+r.w-1,r.y+r.h-1)==(int)i+1);
        assert(vp_ui_touch_state_row(r.x+r.w,r.y)==-1);
    }
    for (size_t i=0;i<2;i++) {
        r=vp_ui_state_tab(i);
        assert(vp_ui_touch_state_tab(r.x,r.y)==(int)i);
        assert(vp_ui_touch_state_tab(r.x+r.w-1,r.y+r.h-1)==(int)i);
        assert(vp_ui_touch_state_tab(r.x+r.w,r.y)==-1);
        assert(vp_ui_touch_state_tab(r.x,r.y+r.h)==-1);
        assert(r.y+r.h<vp_ui_state_remote().y);
    }
    r=vp_ui_save_local();
    assert(vp_ui_touch_save_row(r.x,r.y)==1 && vp_ui_touch_save_row(r.x+r.w-1,r.y+r.h-1)==1);
    assert(vp_ui_touch_save_row(r.x+r.w,r.y)==-1);
    puts("savestate modal geometry and touch boundaries: PASS");
    return 0;
}
