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
    for (size_t count=0;count<=4;count++) {
        r=vp_ui_state_remote();
        assert(vp_ui_touch_sync_row(false,count,r.x,r.y)==(count?0:-1));
        for (size_t i=0;i<4;i++) {
            r=vp_ui_state_slot(i);
            assert(vp_ui_touch_sync_row(false,count,r.x,r.y)==(i<count?(int)i+1:-1));
        }
    }
    r=vp_ui_save_local();
    assert(vp_ui_touch_sync_row(true,0,r.x,r.y)==-1);
    assert(vp_ui_touch_sync_row(true,1,r.x,r.y)==1);
    for (size_t page=0;page<2;page++) {
        r=vp_ui_state_page(page);
        assert(vp_ui_touch_state_page(r.x,r.y)==(int)page);
        assert(vp_ui_touch_state_page(r.x+r.w-1,r.y+r.h-1)==(int)page);
        assert(vp_ui_touch_state_page(r.x+r.w,r.y)==-1);
        assert(vp_ui_touch_state_page(r.x,r.y+r.h)==-1);
        assert(r.y>=vp_ui_state_remote().y+vp_ui_state_remote().h);
        assert(r.y+r.h<=vp_ui_state_slot(0).y);
    }
    puts("savestate modal geometry and touch boundaries: PASS");
    return 0;
}
