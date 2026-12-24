#include "ui_renderer.h"
#include "ui_backdrop.h"
#include "i18n.h"
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C(r,g,b,a) ((unsigned int)(r)|((unsigned int)(g)<<8)|((unsigned int)(b)<<16)|((unsigned int)(a)<<24))
typedef struct { const char *name; vita2d_texture *texture; bool attempted; } Asset;
#define A(name) {name,NULL,false}
static Asset assets[]={
    A("focus"),A("console_surface"),A("console_focus"),A("platform_nes"),A("platform_famicom"),A("platform_snes"),
    A("platform_gameboy"),A("platform_gameboycolor"),A("platform_gba"),A("platform_nds"),
    A("platform_genesis"),A("platform_mastersystem"),A("platform_gamegear"),A("platform_psx"),
    A("platform_psp"),A("platform_vita"),A("platform_arcade"),A("platform_neogeo"),A("platform_pce"),
    A("platform_atari2600"),A("platform_wonderswan"),A("platform_homebrew"),A("platform_generic"),
    A("platform_dreamcast"),A("platform_n3ds"),A("platform_gamecube"),A("platform_ps2"),A("platform_wii"),
    A("header_nes"),A("header_famicom"),A("header_snes"),A("header_gameboy"),A("header_gameboycolor"),
    A("header_gba"),A("header_nds"),A("header_genesis"),A("header_mastersystem"),A("header_gamegear"),
    A("header_psx"),A("header_psp"),A("header_vita"),A("header_arcade"),A("header_neogeo"),A("header_pce"),
    A("header_atari2600"),A("header_wonderswan"),A("header_homebrew"),A("header_generic"),
    A("header_dreamcast"),A("header_n3ds"),A("header_gamecube"),A("header_ps2"),A("header_wii"),
    A("ui_library"),A("ui_store"),A("ui_settings"),A("ui_download"),A("ui_check"),A("ui_star"),
    A("ui_home"),A("ui_key"),A("ui_sync"),A("ui_folder"),A("ui_general"),A("ui_interface"),
    A("ui_storage"),A("ui_info"),A("ui_server"),A("ui_psx"),A("ui_romm"),A("ui_buttons"),
    A("wallpaper_dark-blue"),A("wallpaper_violet"),A("wallpaper_blue-waves"),A("wallpaper_light-blue")
};
#undef A
static unsigned int bg,surface,ink,muted,accent;
static unsigned int wall_primary,wall_muted,panel_primary,panel_muted;
static int asset_budget;
static unsigned long long notice_at;
static char last_notice[VP_TEXT];
static unsigned int last_notice_id;
static VpUiAppearance appearance={180,14,255};
static const VpLanguage language_options[VP_LANG_COUNT]={VP_LANG_ES,VP_LANG_EN};
static VpUiConsoleMotion console_motion;
static VpUiCarouselMotion carousel_motion;
static bool carousel_touch_scrolling;
/* Snapshot of actual drawn cover geometry, in painter order, for front-touch. */
static VpUiInfoTarget information_targets[VP_UI_GRID_WINDOW];
static size_t information_count;

int vp_ui_touch_information(int x,int y,VpUiRect *anchor) {
    int hit=vp_ui_information_hit(information_targets,information_count,x,y);
    if (hit<0) return -1;
    *anchor=vp_ui_information_icon(information_targets[hit].cover);
    return (int)information_targets[hit].item;
}

int vp_ui_touch_platform(int x,int y) { return vp_ui_console_motion_touch(&console_motion,x,y); }
float vp_ui_scroll_origin(VpLibraryLevel level) {
    return level==VP_LEVEL_PLATFORMS?console_motion.scroll:carousel_motion.scroll;
}

void vp_ui_load_theme(const char *ini) { vp_ui_appearance_load(&appearance,ini); }
static unsigned int alpha(unsigned int c,unsigned int a) { return (c&0xffffffu)|(a<<24); }
static unsigned int rgb(uint32_t c) { return C((c>>16)&255,(c>>8)&255,c&255,255); }
static unsigned int mix(unsigned int a,unsigned int b,float t) {
    unsigned int result=0;
    int channel;
    for (channel=0;channel<3;channel++) {
        float from=(float)((a>>(channel*8))&255),to=(float)((b>>(channel*8))&255);
        result|=(unsigned int)(from+(to-from)*t)<<(channel*8);
    }
    return result|0xff000000u;
}
static unsigned int color(const char *s,unsigned int fallback) {
    unsigned int r,g,b;
    return sscanf(s,"#%02x%02x%02x",&r,&g,&b)==3?C(r,g,b,255):fallback;
}

/* Theme strings change only in Settings; reparse them on change, not per frame. */
#define VP_THEME_CACHE_SLOTS 5
static char theme_cache_keys[VP_THEME_CACHE_SLOTS][16];
static unsigned int theme_cache_colors[VP_THEME_CACHE_SLOTS];
static unsigned int cached_color(const char *s,unsigned int fallback,size_t slot) {
    if (s==NULL || strcmp(theme_cache_keys[slot],s)!=0) {
        theme_cache_colors[slot]=s==NULL?fallback:color(s,fallback);
        (void)snprintf(theme_cache_keys[slot],sizeof(theme_cache_keys[slot]),"%s",s==NULL?"":s);
    }
    return theme_cache_colors[slot];
}

static void resolve_text_colors(const VpUiFrame *f) {
    switch (f->preferences.text_color) {
        case VP_UI_TEXT_COLOR_LIGHT:
            wall_primary=C(243,247,255,255); wall_muted=C(224,234,250,235);
            panel_primary=C(21,36,70,255); panel_muted=C(44,63,102,255);
            break;
        case VP_UI_TEXT_COLOR_DARK:
            wall_primary=C(28,42,76,255); wall_muted=C(46,64,104,235);
            panel_primary=C(19,33,64,255); panel_muted=C(42,60,96,255);
            break;
        case VP_UI_TEXT_COLOR_BLACK:
            wall_primary=C(10,16,30,255); wall_muted=C(24,32,52,235);
            panel_primary=C(8,14,28,255); panel_muted=C(28,38,58,255);
            break;
        default:
            wall_primary=ink; wall_muted=C(237,244,255,240);
            panel_primary=ink; panel_muted=C(237,244,255,240);
            break;
    }
}

static void round_rect(float x,float y,float w,float h,float radius,unsigned int c) {
    static const float cs[]={1.f,.9659258f,.8660254f,.7071068f,.5f,.258819f,0.f};
    float r=fminf(radius,fminf(w,h)/2);
    vita2d_color_vertex *vertices;
    int corner,step,index=1;
    if (w<=0 || h<=0) return;
    /* One non-overlapping fan: translucent rectangles/circles would blend over
     * each other and leave dark discs at every corner. Pool lifetime spans GPU use. */
    vertices=vita2d_pool_memalign(30*sizeof(*vertices),sizeof(float));
    if (!vertices) return;
    vertices[0]=(vita2d_color_vertex){x+w/2,y+h/2,.5f,c};
    for (corner=0;corner<4;corner++) for (step=0;step<=6;step++) {
        float a=cs[step],b=cs[6-step],px,py;
        if (corner==0) { px=x+w-r+r*b; py=y+r-r*a; }
        else if (corner==1) { px=x+w-r+r*a; py=y+h-r+r*b; }
        else if (corner==2) { px=x+r-r*b; py=y+h-r+r*a; }
        else { px=x+r-r*a; py=y+r-r*b; }
        vertices[index++]=(vita2d_color_vertex){px,py,.5f,c};
    }
    vertices[index++]=vertices[1];
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_FAN,vertices,(size_t)index);
}

static vita2d_texture *asset(const char *name) {
    size_t i;
    for (i=0;i<sizeof(assets)/sizeof(assets[0]);i++) {
        Asset *a=&assets[i];
        if (strcmp(name,a->name)) continue;
        if (!a->attempted && asset_budget>0) {
            char path[160]; unsigned char header[29]={0}; SceUID fd;
            bool heading=!strncmp(name,"header_",7),wallpaper=!strncmp(name,"wallpaper_",10);
            unsigned int w=wallpaper?240:(!strcmp(name,"console_surface")?136:
                (!strncmp(name,"platform_",9) || !strcmp(name,"ui_buttons")?128:
                (!strcmp(name,"focus") || !strcmp(name,"console_focus")?96:64)));
            unsigned int h=wallpaper?136:(!strcmp(name,"console_surface")?170:w);
            a->attempted=true; --asset_budget;
            (void)snprintf(path,sizeof(path),"app0:assets/blueglass/%s/%s.png",wallpaper?"wallpapers":(heading?"headers":(!strncmp(name,"platform_",9)?"logos":"ui")),name);
            fd=sceIoOpen(path,SCE_O_RDONLY,0);
            if (fd>=0) {
                int count=sceIoRead(fd,header,sizeof(header));
                SceOff length=sceIoLseek(fd,0,SCE_SEEK_END); sceIoClose(fd);
                unsigned int actual_w=(unsigned int)header[18]*256+header[19];
                unsigned int actual_h=(unsigned int)header[22]*256+header[23];
                if (count==(int)sizeof(header) && length>0 && length<=512*1024 && vp_safe_cover_png(header,sizeof(header)) &&
                    (heading?(actual_w>0 && actual_w<=128 && actual_h>0 && actual_h<=64):(actual_w==w && actual_h==h))) {
                    a->texture=vita2d_load_PNG_file(path);
                    if (a->texture) vita2d_texture_set_filters(a->texture,SCE_GXM_TEXTURE_FILTER_LINEAR,SCE_GXM_TEXTURE_FILTER_LINEAR);
                }
            }
        }
        return a->texture;
    }
    return NULL;
}

static void fit(vita2d_texture *texture,float x,float y,float w,float h,unsigned int tint) {
    float tw,th,s;
    if (!texture) return;
    tw=(float)vita2d_texture_get_width(texture); th=(float)vita2d_texture_get_height(texture);
    if (tw<=0 || th<=0) return;
    s=fminf(w/tw,h/th);
    vita2d_draw_texture_tint_scale(texture,x+(w-tw*s)/2,y+(h-th*s)/2,s,s,tint);
}

static void icon(const char *name,float x,float y,float size) {
    vita2d_texture *texture=asset(name);
    if (texture) fit(texture,x,y,size,size,0xffffffffu);
}

static void text(const VpUiFrame *f,VpTypeRole role,int x,int y,int width,unsigned int c,const char *value) {
    vp_ui_text(f->font,role,false,x,y,width,c,vp_tr(value));
}

static void paragraph(const VpUiFrame *f,VpTypeRole role,int x,int y,int width,int lines,
                      unsigned int c,const char *value) {
    vp_ui_paragraph(f->font,role,x,y,width,lines,c,vp_tr(value));
}

/* Nine slices preserve the corner radius and glow at every card size. */
static void focus(VpUiRect r) {
    vita2d_texture *texture=asset("focus");
    int ix,iy;
    float xs[]={r.x-18,r.x+14,r.x+r.w-14,r.x+r.w+18};
    float ys[]={r.y-18,r.y+14,r.y+r.h-14,r.y+r.h+18};
    if (!texture) {
        round_rect(r.x-3,r.y-3,r.w+6,r.h+6,16,C(130,220,255,255));
        round_rect(r.x,r.y,r.w,r.h,14,C(40,100,220,255));
        return;
    }
    for (iy=0;iy<3;iy++) for (ix=0;ix<3;ix++) {
        float w=xs[ix+1]-xs[ix],h=ys[iy+1]-ys[iy];
        if (w>0 && h>0)
            vita2d_draw_texture_tint_part_scale(texture,xs[ix],ys[iy],ix*32,iy*32,32,32,w/32,h/32,0xffffffffu);
    }
}

static void glass(VpUiRect r,bool selected,bool dark) {
    unsigned int fill=dark?alpha(mix(bg,C(15,24,50,255),.45f),180):alpha(mix(surface,ink,.55f),70);
    round_rect(r.x,r.y+5,r.w,r.h,14,C(14,33,77,30));
    round_rect(r.x-1,r.y-1,r.w+2,r.h+2,15,C(224,239,255,90));
    round_rect(r.x,r.y,r.w,r.h,14,selected?alpha(accent,140):fill);
    if (selected) focus(r);
}

static void toggle(VpUiRect r,bool on) {
    float radius=r.h/2;
    round_rect(r.x,r.y,r.w,r.h,radius,on?alpha(accent,235):C(24,42,78,255));
    round_rect(on?r.x+r.w-r.h+2:r.x+2,r.y+2,r.h-4,r.h-4,radius-2,C(240,247,255,255));
}

static void console_card(VpUiRect r,bool selected,float lift) {
    vita2d_texture *material=asset("console_surface"),*ring=selected?asset("console_focus"):NULL;
    int ix,iy;
    float xs[]={r.x-18,r.x+14,r.x+r.w-14,r.x+r.w+18};
    float ys[]={r.y-18,r.y+14,r.y+r.h-14,r.y+r.h+18};
    if (lift>0) round_rect(r.x-4*lift,r.y+6,r.w+8*lift,r.h+4*lift,18,C(8,15,35,(unsigned int)(40*lift)));
    round_rect(r.x,r.y+4+5*lift,r.w,r.h,14,C(10,18,40,(unsigned int)(45+35*lift)));
    /* Draw the fallback outline underneath the opaque surface, never over its body. */
    if (selected && !ring) round_rect(r.x-2,r.y-2,r.w+4,r.h+4,16,C(174,210,255,255));
    if (material) fit(material,r.x,r.y,r.w,r.h,0xffffffffu);
    else {
        round_rect(r.x,r.y,r.w,r.h,14,C(88,101,133,255));
        round_rect(r.x+1,r.y+1,r.w-2,r.h-2,13,C(32,40,62,255));
    }
    if (!ring) return;
    for (iy=0;iy<3;iy++) for (ix=0;ix<3;ix++) {
        float w=xs[ix+1]-xs[ix],h=ys[iy+1]-ys[iy];
        if ((ix!=1 || iy!=1) && w>0 && h>0)
            vita2d_draw_texture_tint_part_scale(ring,xs[ix],ys[iy],ix*32,iy*32,32,32,w/32,h/32,0xffffffffu);
    }
}

static const char *platform_asset(const VpUiFrame *f) {
    if (f->app->active_screen!=VP_SCREEN_LIBRARY) return NULL;
    if (f->app->library_level==VP_LEVEL_PLATFORMS)
        return f->group_count?vp_ui_platform(f->groups[f->app->selected_platform].platform)->asset:NULL;
    return vp_ui_platform(f->app->active_platform)->asset;
}

static const char *heading_asset(const VpUiFrame *f) {
    static char name[64];
    const char *logo=platform_asset(f);
    if (!logo) return NULL;
    if (!strcmp(logo,"platform_psx")) return "ui_psx";
    if (!strcmp(logo,"ui_star")) return "ui_star";
    (void)snprintf(name,sizeof(name),"header_%s",logo+9);
    return name;
}

void vp_ui_prepare(const VpUiFrame *f) {
    static const char *common[]={"ui_info","focus","ui_buttons","ui_library","ui_store","ui_settings","ui_download","ui_check","ui_star","ui_psx"};
    size_t i;
    bool platforms=f->app->active_screen==VP_SCREEN_LIBRARY && f->app->library_level==VP_LEVEL_PLATFORMS;
    bool carousel=f->app->active_screen==VP_SCREEN_LIBRARY && f->app->library_level==VP_LEVEL_ROMS &&
        f->app->active_view==VP_VIEW_CAROUSEL && f->visible_count>0;
    asset_budget=3;
    for (i=0;i<sizeof(common)/sizeof(common[0]);i++) (void)asset(common[i]);
    unsigned long long now=sceKernelGetProcessTimeWide();
    if (platforms) {
        vp_ui_console_motion_update(&console_motion,f->app->selected_platform,f->group_count,
            now,appearance.motion_ms);
        if (f->touch_scrolling)
            vp_ui_console_motion_drag(&console_motion,f->touch_scroll,now);
        (void)asset("console_surface"); (void)asset("console_focus");
        for (i=0;i<f->group_count;i++) if (vp_ui_console_motion_visible(&console_motion,i))
            (void)asset(vp_ui_platform(f->groups[i].platform)->asset);
    } else memset(&console_motion,0,sizeof(console_motion));
    if (f->app->active_screen==VP_SCREEN_SETTINGS) {
        const char *icons[]={"ui_server","ui_download","ui_romm","ui_info","ui_home","ui_key","ui_sync","ui_folder","ui_interface"};
        for (i=0;i<sizeof(icons)/sizeof(icons[0]);i++) (void)asset(icons[i]);
        if (f->settings_detail && f->settings_section==VP_SETTINGS_APPEARANCE)
            for (i=0;i<VP_UI_WALLPAPER_COUNT;i++) (void)asset(vp_ui_wallpaper((int)i)->thumbnail);
    }
    if (carousel) {
        if (carousel_touch_scrolling && !f->touch_scrolling)
            vp_ui_carousel_motion_rebase(&carousel_motion);
        vp_ui_carousel_motion_update(&carousel_motion,f->selected_position,f->visible_count,
            now,appearance.motion_ms);
        if (f->touch_scrolling)
            vp_ui_carousel_motion_drag(&carousel_motion,f->touch_scroll,now);
    } else memset(&carousel_motion,0,sizeof(carousel_motion));
    carousel_touch_scrolling=carousel && f->touch_scrolling;
    if (heading_asset(f)) (void)asset(heading_asset(f));
    asset_budget=0;
    vp_ui_backdrop_prepare(f->preferences.wallpaper,sceKernelGetProcessTimeWide());
}

static void backdrop(const VpUiFrame *f,unsigned long long now) {
    int y;
    bool settings=f->app->active_screen==VP_SCREEN_SETTINGS;
    vp_ui_backdrop_draw(now,appearance.motion_ms,(unsigned int)appearance.wallpaper_alpha,
        f->preferences.animated);
    if (!settings && f->app->library_level==VP_LEVEL_ROMS && f->background && f->app->active_view!=VP_VIEW_GRID)
        fit(f->background,370,58,590,380,C(255,255,255,125));
    for (y=0;y<72;y+=8) vita2d_draw_rectangle(0,y,960,8,C(21,35,73,(unsigned int)(80-y)));
}

static void header(const VpUiFrame *f) {
    static const char *names[]={"Biblioteca","Tienda","Ajustes"};
    static const char *icons[]={"ui_library","ui_store","ui_settings"};
    int i;
    static const int tab_x[]={68,218,330},tab_w[]={146,108,120};
    round_rect(64,13,390,44,22,C(100,126,181,65));
    for (i=0;i<3;i++) {
        bool selected=(int)f->app->active_screen==i;
        VpUiRect r={tab_x[i],17,tab_w[i],36};
        if (selected) { round_rect(r.x,r.y,r.w,r.h,18,C(16,82,215,210)); focus(r); }
        icon(icons[i],r.x+12,r.y+7,23);
        vp_ui_text(f->font,VP_TYPE_NAV,selected,r.x+42,r.y+24,r.w-46,selected?ink:C(231,237,255,210),vp_tr(names[i]));
    }
    text(f,VP_TYPE_STATUS,664,39,100,wall_primary,f->date);
    vita2d_draw_line(772,23,772,43,alpha(wall_primary,140));
    text(f,VP_TYPE_STATUS,784,39,60,wall_primary,f->time);
    vita2d_draw_line(852,23,852,43,alpha(wall_primary,140));
    if (f->battery_percent>=0) {
        char percentage[16]; int percent=f->battery_percent>100?100:f->battery_percent;
        (void)snprintf(percentage,sizeof(percentage),"%d%%",percent);
        text(f,VP_TYPE_STATUS,864,39,44,wall_primary,percentage);
        round_rect(912,25,30,15,3,C(237,244,255,245));
        vita2d_draw_rectangle(942,29,3,7,ink);
        round_rect(914,27,26,11,2,C(38,61,108,255));
        if (percent) vita2d_draw_rectangle(915,28,24*percent/100.f,9,f->battery_charging?C(98,218,249,255):C(107,235,126,255));
    }
}

static void favorite_star(float x,float y,float size) {
    const VpUiPlatform *favorites=vp_ui_platform(VP_FAVORITES_PLATFORM);
    fit(asset(favorites->asset),x,y,size,size,rgb(favorites->rgb));
}

static void heading(const VpUiFrame *f) {
    char subtitle[96]; const char *title=vp_tr("Biblioteca"),*logo=heading_asset(f);
    if (f->app->active_screen!=VP_SCREEN_LIBRARY) return;
    if (f->app->library_level==VP_LEVEL_ROMS) {
        if (!strcmp(f->app->active_platform,VP_FAVORITES_PLATFORM)) title=vp_tr(VP_FAVORITES_DISPLAY);
        else title=f->visible_count?f->app->catalog.items[f->visible[f->selected_position]].platform_display:f->app->active_platform;
        (void)snprintf(subtitle,sizeof(subtitle),vp_tr("%u juegos"),(unsigned)f->visible_count);
    } else (void)snprintf(subtitle,sizeof(subtitle),vp_tr("%u consolas   •   %u juegos"),(unsigned)f->group_count,(unsigned)f->app->catalog.count);
    if (logo && !strcmp(logo,"ui_star"))
        favorite_star(74,94,28);
    else if (logo && !strcmp(logo,"ui_psx")) icon(logo,61,81,54);
    else if (logo) fit(asset(logo),24,76,128,64,0xffffffffu);
    text(f,VP_TYPE_PAGE_TITLE,172,115,620,wall_primary,title);
    text(f,VP_TYPE_PAGE_SUBTITLE,173,140,610,wall_muted,subtitle);
    if (f->app->library_level==VP_LEVEL_ROMS && f->visible_count) {
        char count[32]; (void)snprintf(count,sizeof(count),vp_tr("%u / %u"),(unsigned)f->selected_position+1,(unsigned)f->visible_count);
        text(f,VP_TYPE_STATUS,870,141,70,wall_primary,count);
    }
}

static void platform_card(const VpUiFrame *f,size_t i) {
    const VpUiPlatform *platform=vp_ui_platform(f->groups[i].platform);
    VpUiRect r=vp_ui_console_motion_tile(&console_motion,i);
    float scale=r.w/136.f;
    console_card(r,i==f->app->selected_platform,console_motion.lift[i]);
    if (!strcmp(platform->asset,"ui_star")) {
        float size=40*scale;
        favorite_star(r.x+(r.w-size)/2,r.y+(r.h-size)/2-6*scale,size);
    } else fit(asset(platform->asset),r.x+10*scale,r.y+22*scale,r.w-20*scale,116*scale,0xffffffffu);
    round_rect(r.x+(r.w-42*scale)/2,r.y+r.h-16*scale,42*scale,4*scale,2*scale,rgb(platform->rgb));
}

static void platforms(const VpUiFrame *f) {
    size_t i;
    vita2d_set_clip_rectangle(24,210,944,444);
    vita2d_enable_clipping();
    for (i=0;i<f->group_count;i++) {
        if (i!=f->app->selected_platform && vp_ui_console_motion_visible(&console_motion,i)) platform_card(f,i);
    }
    if (vp_ui_console_motion_visible(&console_motion,f->app->selected_platform))
        platform_card(f,f->app->selected_platform);
    vita2d_disable_clipping();
    if (f->group_count) {
        const VpPlatformGroup *group=&f->groups[f->app->selected_platform]; char detail[VP_TEXT+40];
        (void)snprintf(detail,sizeof(detail),vp_tr("%s  ·  %u juegos"),group->display,(unsigned)group->count);
        text(f,VP_TYPE_CONSOLE_TITLE,48,462,850,wall_primary,detail);
    }
}

static void hidden_overlay(VpUiRect r) {
    float size=fminf(36.f,fminf(r.w,r.h)*.55f);
    float cx=r.x+r.w/2.f,cy=r.y+r.h/2.f;
    const unsigned int ink=C(211,222,239,255),disc=C(18,27,46,255);
    round_rect(r.x,r.y,r.w,r.h,10,C(8,14,28,170));
    vita2d_draw_fill_circle(cx,cy,size*.68f,disc);
    /* Outline eye and diagonal slash, scaled down for list thumbnails. */
    for (int side=-1;side<=1;side+=2) {
        for (int step=0;step<12;step++) {
            float t=step/12.f,next=(step+1)/12.f;
            float x=cx+(t-.5f)*size,xx=cx+(next-.5f)*size;
            float y=cy+side*sinf(t*3.14159265f)*size*.27f;
            float yy=cy+side*sinf(next*3.14159265f)*size*.27f;
            vita2d_draw_line(x,y-.5f,xx,yy-.5f,ink);
            vita2d_draw_line(x,y+.5f,xx,yy+.5f,ink);
        }
    }
    vita2d_draw_fill_circle(cx,cy,size*.13f,ink);
    vita2d_draw_fill_circle(cx,cy,size*.075f,disc);
    for (int offset=-2;offset<=2;offset++)
        vita2d_draw_line(cx-size*.43f,cy-size*.43f+offset,
                         cx+size*.43f,cy+size*.43f+offset,disc);
    vita2d_draw_line(cx-size*.43f,cy-size*.43f-.5f,cx+size*.43f,cy+size*.43f-.5f,ink);
    vita2d_draw_line(cx-size*.43f,cy-size*.43f+.5f,cx+size*.43f,cy+size*.43f+.5f,ink);
}

static void cover(vita2d_texture *texture,const VpItem *item,VpUiRect r,unsigned int tint) {
    round_rect(r.x,r.y,r.w,r.h,10,C(17,31,65,225));
    if (texture) fit(texture,r.x+3,r.y+3,r.w-6,r.h-6,tint);
    else {
        fit(asset(vp_ui_platform(item->platform)->asset),r.x+12,r.y+r.h*.2f,r.w-24,r.h*.4f,0xffffffffu);
        /* Missing artwork remains identifiable and actionable offline. */
    }
    if (item->hidden) hidden_overlay(r);
}

static void information_icon(VpUiRect cover,size_t item) {
    VpUiRect r=vp_ui_information_icon(cover);
    vita2d_texture *texture=asset("ui_info");
    round_rect(r.x,r.y,r.w,r.h,22,C(12,25,52,240));
    if (texture) fit(texture,r.x+6,r.y+6,r.w-12,r.h-12,0xffffffffu);
    else {
        /* Keep the control identifiable while loading, or if its PNG is missing. */
        vita2d_draw_fill_circle(r.x+r.w/2.f,r.y+13,2.5f,C(245,248,255,255));
        round_rect(r.x+r.w/2.f-2,r.y+20,4,13,2,C(245,248,255,255));
    }
    if (information_count<VP_UI_GRID_WINDOW)
        information_targets[information_count++]=(VpUiInfoTarget){cover,item};
}

static void romm_badge(const VpUiFrame *f,int x,int y) {
    if (x<0 || x+60>960 || y<0 || y+22>544) return;
    round_rect(x,y,60,22,7,C(13,32,79,240));
    text(f,VP_TYPE_GRID_TITLE,x+6,y+16,48,C(143,227,255,255),"RomM");
}

static void carousel_card(const VpUiFrame *f,int position,int base) {
    size_t index=vp_ui_wrap_index(base+position,f->visible_count);
    VpUiRect r;
    float weight;
    unsigned int tint;
    r=vp_ui_carousel_motion_tile(&carousel_motion,base+position);
    weight=vp_ui_carousel_motion_focus(&carousel_motion,base+position);
    tint=alpha(mix(C(245,248,255,255),0xffffffffu,weight),(unsigned int)(210+45.f*weight));
    const VpItem *item=&f->app->catalog.items[f->visible[index]];
    cover(f->covers[position+VP_UI_CAROUSEL_REACH],item,r,tint);
    if (item->source==VP_SOURCE_ROMM) romm_badge(f,r.x+6,r.y+r.h-28);
    if (position) vita2d_draw_rectangle(r.x,r.y+r.h+4,r.w,18,C(148,175,233,35));
    else focus(r);
    information_icon(r,f->visible[index]);
}

static void carousel_cards(const VpUiFrame *f,int base) {
    int position,count=(int)f->visible_count;
    int first=-count/2;
    if (!(count%2) && carousel_motion.scroll>=(float)base) first++;
    for (position=-VP_UI_CAROUSEL_REACH;position<=VP_UI_CAROUSEL_REACH;position++) {
        float offset=(float)(base+position)-carousel_motion.scroll;
        if (fabsf(offset)>VP_UI_CAROUSEL_PAGE/2.f+.5f) continue;
        if (count<VP_UI_CAROUSEL_PAGE && (position<first || position>=first+count)) continue;
        if (!position) continue;
        carousel_card(f,position,base);
    }
    carousel_card(f,0,base);
}

static void tag(const VpUiFrame *f,int x,int y,int width,const char *value) {
    round_rect(x,y,width,22,7,C(85,111,173,100));
    vita2d_draw_line(x+6,y,x+width-6,y,C(255,255,255,210));
    text(f,VP_TYPE_GRID_TITLE,x+7,y+16,width-14,C(250,252,255,255),value);
}

enum { HERO_STAR_SPACE=30 };

static void game_title(const VpUiFrame *f,const VpItem *item,VpTypeRole role,int x,int y,int width,unsigned int color) {
    if (item->favorite) {
        bool grid=role==VP_TYPE_GRID_TITLE;
        int space=grid?22:HERO_STAR_SPACE;
        favorite_star(x,y-(grid?14:20),grid?18:24);
        x+=space;
        width-=space;
    }
    text(f,role,x,y,width,color,item->title);
}

static void roms(const VpUiFrame *f) {
    size_t pos=f->selected_position,i,start;
    const VpItem *selected=&f->app->catalog.items[f->visible[pos]];
    if (f->app->active_view==VP_VIEW_GRID) {
        float scroll=f->grid_scroll;
        size_t window=scroll>floorf(scroll)?VP_UI_GRID_WINDOW:VP_UI_GRID_PAGE;
        start=(size_t)floorf(scroll)*VP_UI_GRID_COLUMNS;
        vita2d_set_clip_rectangle(24,148,944,480);
        vita2d_enable_clipping();
        for (i=start;i<f->visible_count && i<start+window;i++) {
            const VpItem *item=&f->app->catalog.items[f->visible[i]];
            bool active=i==pos; VpUiRect r=vp_ui_scrolled_grid_tile(i,scroll);
            cover(f->covers[i-start],item,r,0xffffffffu);
            if (active) {
                round_rect(r.x,r.y+r.h-29,r.w,29,8,C(13,32,79,225));
                if (r.y+r.h-10>=148 && r.y+r.h-10<=480)
                    game_title(f,item,VP_TYPE_GRID_TITLE,r.x+9,r.y+r.h-10,r.w-18,C(250,252,255,255));
                focus(r);
            } else if (item->favorite) favorite_star(r.x+r.w-26,r.y+56,20);
            icon(item->installed?"ui_check":"ui_download",r.x+5,r.y+5,19);
            if (item->source==VP_SOURCE_ROMM) romm_badge(f,r.x+28,r.y+5);
            information_icon(r,f->visible[i]);
        }
        vita2d_disable_clipping();
    } else if (f->app->active_view==VP_VIEW_LIST) {
        VpUiRect hero={382,160,212,262};
        float scroll=f->list_scroll;
        start=(size_t)floorf(scroll);
        round_rect(37,174,3,258,1,C(235,244,255,140));
        vita2d_set_clip_rectangle(48,166,356,440);
        vita2d_enable_clipping();
        for (i=start;i<f->visible_count && i<start+VP_UI_LIST_PAGE+1;i++) {
            const VpItem *item=&f->app->catalog.items[f->visible[i]];
            VpUiRect r=vp_ui_scrolled_list_row(i,scroll); bool active=i==pos;
            if (active) glass(r,true,false);
            fit(f->covers[i-start],r.x+10,r.y+4,38,40,0xffffffffu);
            int badge_space=item->source==VP_SOURCE_ROMM ? 68 : 0;
            if (badge_space) romm_badge(f,r.x+r.w-72,r.y+13);
            vp_ui_text(f->font,VP_TYPE_LIST_TITLE,active,r.x+62,r.y+29,r.w-74-badge_space,
                       item->hidden?alpha(panel_primary,140):panel_primary,item->title);
            if (item->hidden) hidden_overlay((VpUiRect){r.x+10,r.y+4,38,40});
        }
        vita2d_disable_clipping();
        if ((float)pos>=scroll && (float)pos<scroll+VP_UI_LIST_PAGE)
            round_rect(36,174+(int)lroundf(((float)pos-scroll)*54.f),5,44,2,C(28,94,203,210));
        cover(f->selected_cover,selected,hero,0xffffffffu); focus(hero);
        information_icon(hero,f->visible[pos]);
        game_title(f,selected,VP_TYPE_HERO_TITLE,620,203,300,wall_primary);
        tag(f,620,218,86,vp_ui_platform_label(selected->platform));
        paragraph(f,VP_TYPE_DESCRIPTION,620,269,292,8,wall_muted,
            selected->description[0]?selected->description:"Sin descripción disponible.");
    } else {
        carousel_cards(f,f->touch_scrolling?f->carousel_base:(int)pos);
        {
            int title_width=vp_ui_text_width(f->font,VP_TYPE_HERO_TITLE,false,selected->title);
            const char *platform=vp_ui_platform_label(selected->platform);
            int tag_width=vp_ui_text_width(f->font,VP_TYPE_GRID_TITLE,false,platform)+14,x;
            if (selected->favorite) title_width+=HERO_STAR_SPACE;
            if (title_width>560) title_width=560;
            x=(960-title_width-tag_width-12)/2;
            game_title(f,selected,VP_TYPE_HERO_TITLE,x,438,title_width,wall_primary);
            tag(f,x+title_width+12,419,tag_width,platform);
            for (i=0;i<f->visible_count && i<7;i++)
                vita2d_draw_fill_circle(480+((int)i-(int)(f->visible_count<7?f->visible_count:7)/2)*15,462,3.5f,
                    i==pos%7?wall_primary:alpha(wall_muted,230));
        }
    }
}

static const char *download_label(VpDownloadState state) {
    switch (state) {
        case VP_DOWNLOAD_PENDING:return vp_tr("En cola"); case VP_DOWNLOAD_DOWNLOADING:return vp_tr("Descargando");
        case VP_DOWNLOAD_COMPLETED:return vp_tr("Completada"); case VP_DOWNLOAD_FAILED:return vp_tr("Fallida");
        case VP_DOWNLOAD_CANCELED:return vp_tr("Cancelada"); case VP_DOWNLOAD_PAUSED:return vp_tr("Pausada");
    }
    return vp_tr("Desconocido");
}

static void empty(const VpUiFrame *f,const char *symbol,const char *title,const char *message) {
    VpUiRect r={180,190,600,230}; glass(r,false,false); icon(symbol,448,211,64);
    text(f,VP_TYPE_HERO_TITLE,210,321,540,panel_primary,title);
    paragraph(f,VP_TYPE_PAGE_SUBTITLE,210,358,540,2,panel_muted,message);
}

static void stores(const VpUiFrame *f) {
    const VpStoreList *list=f->stores;
    size_t count=list?list->count:0,i,start=(size_t)floorf(f->store_scroll);
    char subtitle[96];
    icon("ui_store",44,81,54);
    text(f,VP_TYPE_PAGE_TITLE,114,115,620,wall_primary,vp_tr("Tiendas"));
    (void)snprintf(subtitle,sizeof(subtitle),vp_tr("%u tiendas instaladas"),(unsigned)count);
    text(f,VP_TYPE_PAGE_SUBTITLE,115,140,610,wall_muted,subtitle);
    if (!count) {
        empty(f,"ui_store",vp_tr("No hay tiendas instaladas"),
              vp_tr("Instala una tienda con VitaShell para verla aquí."));
        return;
    }
    if (count>VP_UI_STORE_PAGE) {
        char position[32];
        (void)snprintf(position,sizeof(position),vp_tr("%u / %u"),(unsigned)f->store_selection+1,(unsigned)count);
        text(f,VP_TYPE_STATUS,870,141,70,wall_primary,position);
    }
    vita2d_set_clip_rectangle(24,158,944,330);
    vita2d_enable_clipping();
    for (i=start;i<count && i<start+VP_UI_STORE_PAGE+1;i++) {
        const VpInstalledStore *store=&list->items[i];
        VpUiRect r=vp_ui_scrolled_store_row(i,f->store_scroll);
        bool active=i==f->store_selection;
        glass(r,active,false);
        if (f->store_icons[i]) fit(f->store_icons[i],r.x+8,r.y+6,44,44,0xffffffffu);
        else icon("ui_store",r.x+8,r.y+6,44);
        text(f,VP_TYPE_SETTINGS_ROW,r.x+64,r.y+31,r.w-180,panel_primary,store->definition->name);
        text(f,VP_TYPE_DESCRIPTION,r.x+r.w-112,r.y+34,100,panel_muted,store->definition->title_id);
    }
    vita2d_disable_clipping();
}

static void settings_empty(const VpUiFrame *f,const char *symbol,const char *title,const char *message) {
    VpUiRect r=vp_ui_settings_content_card();
    glass(r,false,false); icon(symbol,r.x+(r.w-64)/2,r.y+21,64);
    text(f,VP_TYPE_HERO_TITLE,r.x+30,r.y+131,r.w-60,panel_primary,title);
    paragraph(f,VP_TYPE_PAGE_SUBTITLE,r.x+30,r.y+168,r.w-60,2,panel_muted,message);
}

static const char *connection_label(VpConnectionState state, bool images) {
    switch (state) {
        case VP_CONNECTION_UNCONFIGURED:return vp_tr(images?"Configura el host de tu servicio de imágenes.":"Ingresa tu API key de SteamGridDB.");
        case VP_CONNECTION_NOT_CHECKED:return vp_tr("Selecciona Probar conexión para verificar la configuración.");
        case VP_CONNECTION_CHECKING:return vp_tr("Comprobando la conexión...");
        case VP_CONNECTION_CONNECTED:return vp_tr("Conectado correctamente.");
        case VP_CONNECTION_INVALID_KEY:return vp_tr(images?"El servicio rechazó la conexión. Revisa el host.":"API key inválida o sin permisos. Revisa la clave.");
        case VP_CONNECTION_RATE_LIMITED:return vp_tr("Límite de solicitudes alcanzado. Reintenta más tarde.");
        case VP_CONNECTION_INVALID_RESPONSE:return vp_tr("Respuesta no válida. Revisa el host y el servicio.");
        case VP_CONNECTION_UNREACHABLE:return vp_tr("No se pudo conectar. Revisa la red y reintenta.");
    }
    return vp_tr("Sin datos de conexión.");
}

static void sync_status(const VpUiFrame *f, int y) {
    char label[128], detail[VP_TEXT];
    const VpUiSyncStatus *status = &f->sync;
    unsigned int percent = vp_ui_sync_percent(status);
    unsigned int tint = status->state == VP_SYNC_FAILED ? C(245,165,151,255) :
        status->state == VP_SYNC_PARTIAL ? C(245,202,120,255) : panel_primary;
    vp_ui_sync_text(status, label, sizeof(label));
    text(f,VP_TYPE_DESCRIPTION,316,y,584,tint,label);
    round_rect(316,y+9,584,4,2,C(238,245,255,60));
    if (percent) round_rect(316,y+9,584*percent/100.f,4,2,tint);
    if (status->state == VP_SYNC_RUNNING && status->operation == VP_SYNC_CATALOG && !status->detail[0])
        paragraph(f,VP_TYPE_DESCRIPTION,316,y+35,584,2,panel_muted,
                  vp_tr("Actualizando el catálogo en segundo plano."));
    else {
        if (status->state == VP_SYNC_RUNNING) {
            (void)snprintf(detail,sizeof(detail),vp_tr("%u listas · %u sin coincidencia · %u fallidas"),
                (unsigned)status->ready,(unsigned)status->missing,(unsigned)status->failed);
            if (status->detail[0]) (void)snprintf(detail,sizeof(detail),"%s",status->detail);
        } else (void)snprintf(detail,sizeof(detail),"%s",status->detail);
        paragraph(f,VP_TYPE_DESCRIPTION,316,y+35,584,2,panel_muted,detail);
    }
}

static void settings(const VpUiFrame *f) {
    const char *names[]={vp_tr("Integraciones"),vp_tr("Descargas"),vp_tr("Apariencia"),
                         vp_tr("Idioma"),vp_tr("Acerca de")};
    static const char *icons[]={"ui_server","ui_download","ui_interface","ui_key","ui_info"};
    int i,section=f->settings_section;
    icon("ui_settings",44,199,54);
    text(f,VP_TYPE_PAGE_TITLE,104,239,200,wall_primary,"Ajustes");
    paragraph(f,VP_TYPE_PAGE_SUBTITLE,48,280,222,3,wall_muted,"Personaliza tu experiencia en VitaShelf Launcher.");
    if (!f->settings_detail) {
        for (i=0;i<VP_SETTINGS_COUNT;i++) {
            VpUiRect r=vp_ui_settings_row((size_t)i); glass(r,section==i,false);
            icon(icons[i],r.x+22,r.y+9,32);
            text(f,VP_TYPE_SETTINGS_ROW,r.x+80,r.y+32,r.w-116,panel_primary,names[i]);
            vita2d_draw_line(r.x+r.w-28,r.y+18,r.x+r.w-21,r.y+25,panel_primary);
            vita2d_draw_line(r.x+r.w-21,r.y+25,r.x+r.w-28,r.y+32,panel_primary);
        }
        return;
    }
    if (section==VP_SETTINGS_APPEARANCE) {
        char color_value[64];
        for (i=0;i<VP_UI_WALLPAPER_COUNT;i++) {
            VpUiRect r=vp_ui_wallpaper_tile((size_t)i);
            const VpUiWallpaper *wallpaper=vp_ui_wallpaper(i);
            glass(r,f->settings_field==i,false);
            fit(asset(wallpaper->thumbnail),r.x+23,r.y+6,240,110,C(255,255,255,255));
            round_rect(r.x+8,r.y+102,r.w-16,26,8,C(15,30,61,230));
            text(f,VP_TYPE_DESCRIPTION,r.x+18,r.y+121,r.w-66,C(250,252,255,255),vp_tr(wallpaper->label));
            if (f->preferences.wallpaper==i) icon("ui_check",r.x+r.w-40,r.y+104,22);
        }
        {
            VpUiRect r=vp_ui_text_color_row();
            glass(r,f->settings_field==VP_UI_APPEARANCE_TEXT_COLOR_SLOT,false);
            (void)snprintf(color_value,sizeof(color_value),"%s",vp_tr(vp_ui_text_color(f->preferences.text_color)->label));
            text(f,VP_TYPE_DESCRIPTION,r.x+16,r.y+25,400,panel_primary,"Color de texto");
            text(f,VP_TYPE_DESCRIPTION,r.x+440,r.y+25,130,panel_primary,color_value);
        }
        {
            VpUiRect r=vp_ui_wallpaper_motion_row();
            VpUiRect sw={r.x+r.w-66,r.y+7,44,24};
            const char *value=f->preferences.animated?vp_tr("Activado"):vp_tr("Desactivado");
            glass(r,f->settings_field==VP_UI_APPEARANCE_MOTION_SLOT,false);
            text(f,VP_TYPE_DESCRIPTION,r.x+16,r.y+25,400,panel_primary,"Fondo animado");
            text(f,VP_TYPE_DESCRIPTION,sw.x-12-vp_ui_text_width(f->font,VP_TYPE_DESCRIPTION,false,value),
                 r.y+25,110,panel_primary,value);
            toggle(sw,f->preferences.animated);
        }
        return;
    }
    if (section==VP_SETTINGS_LANGUAGE && f->settings_detail) {
        size_t i;
        for (i=0;i<(size_t)VP_LANG_COUNT;i++) {
            VpUiRect r=vp_ui_language_option_rect(i);
            glass(r,f->settings_field==(int)i,false);
            text(f,VP_TYPE_SETTINGS_ROW,r.x+24,r.y+38,r.w-48,panel_primary,vp_language_label(language_options[i]));
        }
        paragraph(f,VP_TYPE_DESCRIPTION,316,370,584,2,panel_muted,vp_tr("Elige el idioma de la interfaz."));
        return;
    }
    if (section==VP_SETTINGS_DOWNLOADS) {
        size_t start=(f->download_selection/4)*4,j;
        if (!f->downloads->count) { settings_empty(f,"ui_download","Todo al día","Agrega un juego desde la biblioteca para descargarlo."); return; }
        for (j=start;j<f->downloads->count && j<start+4;j++) {
            const VpDownloadEntry *e=&f->downloads->entries[j]; VpUiRect r={310,120+(int)(j-start)*76,600,68};
            char status[64]; glass(r,j==f->download_selection,false);
            icon(e->state==VP_DOWNLOAD_COMPLETED?"ui_check":"ui_download",r.x+10,r.y+11,28);
            text(f,VP_TYPE_LIST_TITLE,r.x+48,r.y+24,365,panel_primary,e->item.title);
            (void)snprintf(status,sizeof(status),vp_tr("%s %u%%"),download_label(e->state),e->percent);
            text(f,VP_TYPE_STATUS,r.x+414,r.y+24,174,panel_primary,status);
            if (e->state==VP_DOWNLOAD_FAILED) text(f,VP_TYPE_DESCRIPTION,r.x+48,r.y+49,536,panel_muted,e->error);
            else {
                round_rect(r.x+48,r.y+47,536,4,2,C(238,245,255,60));
                if (e->percent) round_rect(r.x+48,r.y+47,536*fminf(e->percent,100)/100.f,4,2,accent);
            }
        }
        return;
    }
    if (section==VP_SETTINGS_INTEGRATIONS && !f->settings_integration_open) {
        static const char *integrations[]={"RomM","SteamGridDB","Image Service"};
        static const char *symbols[]={"ui_romm","ui_library","ui_server"};
        for (i=0;i<VP_INTEGRATION_COUNT;i++) {
            VpUiRect r=vp_ui_settings_row((size_t)i);
            glass(r,f->settings_integration==i,false); icon(symbols[i],r.x+22,r.y+9,32);
            text(f,VP_TYPE_SETTINGS_ROW,r.x+80,r.y+32,r.w-116,panel_primary,integrations[i]);
            vita2d_draw_line(r.x+r.w-28,r.y+18,r.x+r.w-21,r.y+25,panel_primary);
            vita2d_draw_line(r.x+r.w-21,r.y+25,r.x+r.w-28,r.y+32,panel_primary);
        }
        return;
    }
    if (section==VP_SETTINGS_INTEGRATIONS && f->settings_integration!=VP_INTEGRATION_ROMM) {
        bool images=f->settings_integration==VP_INTEGRATION_IMAGES;
        int count=images?2:3;
        char host[VP_URL];
        const char *configured=f->image_service_host?f->image_service_host:"";
        const char *titles[]={vp_tr(images?"Host":"API key"),vp_tr("Probar conexión"),
                              vp_tr("Sincronizar carátulas")};
        const char *symbols[]={images?"ui_server":"ui_key","ui_sync","ui_folder"};
        const char *values[3];
        (void)snprintf(host,sizeof(host),"%s",configured);
        if (strlen(host)>=6 && !strcmp(host+strlen(host)-6,"/image")) host[strlen(host)-6]=0;
        values[0]=images?(host[0]?host:vp_tr("X para configurar el host")):
            (f->steamgrid_configured?vp_tr("••••••••  ·  X para cambiar"):vp_tr("X para ingresar tu API key"));
        values[1]=images?vp_tr("Verifica /health en tu servicio"):vp_tr("Verifica la API key y la conexión");
        values[2]=vp_tr("Carátulas para juegos de Vita y ROMs de carpetas locales");
        text(f,VP_TYPE_LIST_TITLE,316,99,584,panel_primary,images?"Image Service":"SteamGridDB");
        for (i=0;i<count;i++) {
            VpUiRect r={310,112+i*72,600,62};
            glass(r,f->settings_field==i,false); icon(symbols[i],r.x+12,r.y+13,30);
            text(f,VP_TYPE_LIST_TITLE,r.x+58,r.y+24,528,panel_primary,titles[i]);
            text(f,VP_TYPE_DESCRIPTION,r.x+58,r.y+48,528,panel_primary,values[i]);
        }
        if (!images && f->sync.state != VP_SYNC_IDLE) sync_status(f,350);
        else paragraph(f,VP_TYPE_DESCRIPTION,316,358,584,2,panel_muted,
            connection_label(images?f->image_service_state:f->steamgrid_state,images));
        paragraph(f,VP_TYPE_DESCRIPTION,316,435,584,2,panel_muted,images?
            "Servicio compartido por RomM y SteamGridDB. Las imágenes se guardan en la Vita.":
            "Obtén tu API key en steamgriddb.com/profile/preferences/api. Configura también Image Service.");
        return;
    }
    if (section==VP_SETTINGS_INTEGRATIONS) {
        const char *titles[]={vp_tr("URL del servidor"),vp_tr("Pair code"),
                              vp_tr("Sincronizar ahora"),vp_tr("Sincronizar metadata")};
        const char *symbols[]={"ui_home","ui_key","ui_sync","ui_folder"};
        bool pair_enabled=vp_romm_pair_code_enabled(f->romm_state);
        const char *values[]={f->romm_url[0]?f->romm_url:vp_tr("X para configurar"),
            pair_enabled?(f->pair_code[0]?vp_tr("Código ingresado; Triángulo para canjear"):vp_tr("X para ingresar el código de 8 caracteres")):
            (f->romm_state==VP_ROMM_CONNECTED?vp_tr("Vinculado; no necesitas otro código"):vp_tr("Espera a que termine la comprobación")),
            vp_tr("Actualiza el catálogo en segundo plano"),vp_tr("Descarga y prepara las imágenes")};
        const char *status=vp_tr("Configura la URL y genera un pair code en RomM.");
        text(f,VP_TYPE_LIST_TITLE,316,99,584,panel_primary,"RomM");
        for (i=0;i<4;i++) {
            VpUiRect r={310,112+i*72,600,62}; bool disabled=i==1 && !pair_enabled;
            glass(r,!disabled && f->settings_field==i,false);
            icon(i==1 && f->romm_state==VP_ROMM_CONNECTED?"ui_check":symbols[i],r.x+12,r.y+13,30);
            text(f,VP_TYPE_LIST_TITLE,r.x+58,r.y+24,528,panel_primary,titles[i]);
            text(f,VP_TYPE_DESCRIPTION,r.x+58,r.y+48,528,disabled?panel_muted:panel_primary,values[i]);
        }
        switch (f->romm_state) {
            case VP_ROMM_CONNECTED:status=vp_tr("RomM conectado correctamente.");break;
            case VP_ROMM_CHECKING:status=vp_tr("Comprobando la conexión con RomM...");break;
            case VP_ROMM_INVALID_TOKEN:status=vp_tr("El token ya no funciona. Ingresa un nuevo pair code.");break;
            case VP_ROMM_FORBIDDEN:status=vp_tr("El token no tiene permisos de lectura. Revisa RomM.");break;
            case VP_ROMM_UNREACHABLE:status=vp_tr("No se pudo verificar RomM. Revisa la red y reintenta.");break;
            default:break;
        }
        if (f->sync.state != VP_SYNC_IDLE) sync_status(f,414);
        else paragraph(f,VP_TYPE_DESCRIPTION,316,428,584,2,panel_muted,status);
        return;
    }
    {
        VpUiRect r={310,108,600,360}; char detail[VP_URL+32]; glass(r,false,false);
        icon("ui_info",334,126,36);
        text(f,VP_TYPE_HERO_TITLE,384,155,502,panel_primary,"Acerca de");
        (void)snprintf(detail,sizeof(detail),vp_tr("VitaShelf Launcher · %s"),f->app_version?f->app_version:"—");
        VpUiRect check=vp_ui_update_button();
        text(f,VP_TYPE_LIST_TITLE,334,191,check.x-346,panel_primary,detail);
        bool checking=f->update && f->update->checking;
        glass(check,!checking,false);
        const char *label=vp_tr(checking?"Buscando…":"Buscar actualizaciones");
        int width=vp_ui_text_width(f->font,VP_TYPE_DESCRIPTION,false,label);
        text(f,VP_TYPE_DESCRIPTION,check.x+(check.w-width)/2,check.y+29,check.w,panel_primary,label);
        (void)snprintf(detail,sizeof(detail),vp_tr("Libre: %.1f GiB / %.1f GiB"),f->storage_free/1073741824.,f->storage_total/1073741824.);
        text(f,VP_TYPE_DESCRIPTION,334,224,552,panel_muted,detail);
        text(f,VP_TYPE_DESCRIPTION,334,250,552,panel_muted,"Descargas: ux0:data/vitashelflauncher/downloads/");
        text(f,VP_TYPE_DESCRIPTION,334,276,552,panel_muted,"Imágenes: ux0:data/vitashelflauncher/cache/covers/");
        text(f,VP_TYPE_DESCRIPTION,334,302,552,panel_muted,"PSP ISO: ux0:pspemu/ISO/");
        if (f->romm_state==VP_ROMM_CONNECTED) {
            const char *server=f->romm_url?f->romm_url:"",*scheme=strstr(server,"://"),*end,*at;
            size_t count=0,j;
            if (scheme) server=scheme+3;
            end=server+strcspn(server,"/?#");
            for (at=server;at<end;at++) if (*at=='@') server=at+1;
            icon("ui_romm",334,328,24);
            text(f,VP_TYPE_LIST_TITLE,370,348,516,panel_primary,"RomM");
            (void)snprintf(detail,sizeof(detail),vp_tr("Servidor: %.*s"),(int)(end-server),server);
            text(f,VP_TYPE_DESCRIPTION,334,378,552,panel_muted,detail);
            for (j=0;j<f->app->catalog.count;j++) if (f->app->catalog.items[j].source==VP_SOURCE_ROMM) count++;
            if (f->romm_catalog_available) {
                (void)snprintf(detail,sizeof(detail),vp_tr("Catálogo: %u juegos"),(unsigned)count);
                text(f,VP_TYPE_DESCRIPTION,334,410,552,panel_muted,detail);
            } else text(f,VP_TYPE_DESCRIPTION,334,410,552,panel_muted,vp_tr("Catálogo: Sin sincronizar"));
            (void)snprintf(detail,sizeof(detail),vp_tr("Última sincronización: %s"),
                f->romm_catalog_available && f->romm_last_sync[0]?f->romm_last_sync:vp_tr("Sin datos"));
            text(f,VP_TYPE_DESCRIPTION,334,442,552,panel_muted,detail);
        }
    }
}

/* Reuse the footer's face-button atlas in the library panel. */
static void button(int kind,int x,int y);

static void dpad(int x,int y) {
    const unsigned int edge=C(88,102,126,255),body=C(27,35,49,255),arrow=C(192,204,224,255);
    round_rect(x-13,y-6,26,12,3,edge);
    round_rect(x-6,y-13,12,26,3,edge);
    round_rect(x-12,y-5,24,10,2,body);
    round_rect(x-5,y-12,10,24,2,body);
    vita2d_draw_line(x-2,y-8,x,y-10,arrow); vita2d_draw_line(x,y-10,x+2,y-8,arrow);
    vita2d_draw_line(x-2,y+8,x,y+10,arrow); vita2d_draw_line(x,y+10,x+2,y+8,arrow);
    vita2d_draw_line(x-8,y-2,x-10,y,arrow); vita2d_draw_line(x-10,y,x-8,y+2,arrow);
    vita2d_draw_line(x+8,y-2,x+10,y,arrow); vita2d_draw_line(x+10,y,x+8,y+2,arrow);
}

static void system_button(const VpUiFrame *f,int x,int y,const char *label) {
    vita2d_font *font=f->font->weights[1];
    int width=vita2d_font_text_width(font,10,label);
    round_rect(x-27,y-11,54,22,10,C(88,102,126,255));
    round_rect(x-26,y-10,52,20,9,C(27,35,49,255));
    vita2d_font_draw_text(font,x-width/2,y+4,C(210,221,240,255),10,label);
}

static void state_picture(const VpUiFrame *f,vita2d_texture *image,VpUiRect r) {
    round_rect(r.x,r.y,r.w,r.h,8,C(24,35,54,255));
    if (image) fit(image,r.x,r.y,r.w,r.h,0xffffffffu);
    else text(f,VP_TYPE_DESCRIPTION,r.x+8,r.y+r.h/2+5,r.w-16,C(163,181,207,255),vp_tr("Sin vista previa"));
}

static void render_savestate_modal(const VpUiFrame *f) {
    const VpStateScreen *s=f->states;
    const unsigned int primary=C(243,247,255,255),secondary=C(180,199,225,255);
    char label[VP_TEXT];
    if (!s) return;
    bool saves=s->kind==VP_SYNC_SAVES;
    bool native=s->support.backend==VP_SYNC_BACKEND_DSVITA || s->support.backend==VP_SYNC_BACKEND_AZAHAR;
    bool supported=s->support.backend!=VP_SYNC_BACKEND_NONE && (saves?s->support.saves:s->support.states);
    const char *save_format=s->support.backend==VP_SYNC_BACKEND_AZAHAR?"ZIP":
        s->support.backend==VP_SYNC_BACKEND_DSVITA?".sav":".srm / .sav";
    vita2d_draw_rectangle(0,0,960,544,C(5,11,28,240));
    text(f,VP_TYPE_PAGE_TITLE,64,46,520,primary,vp_tr(saves?"Sincronizar partidas":"Sincronizar estados"));
    for (size_t i=0;i<2;i++) {
        VpUiRect tab=vp_ui_state_tab(i);
        bool selected=i==(saves?0U:1U);
        round_rect(tab.x,tab.y,tab.w,tab.h,10,selected?C(40,66,100,255):C(18,28,48,255));
        text(f,VP_TYPE_SETTINGS_ROW,tab.x+12,tab.y+30,tab.w-24,selected?primary:secondary,
            vp_tr(i?"Estados  R":"L  Partidas"));
    }
    (void)snprintf(label,sizeof(label),"%s",vp_tr("Transferencias manuales"));
    text(f,VP_TYPE_DESCRIPTION,64,74,832,secondary,label);
    if (!supported) {
        paragraph(f,VP_TYPE_SETTINGS_ROW,80,170,800,3,secondary,vp_tr(saves?
            "Este perfil de lanzamiento no admite partidas guardadas.":
            "Este perfil de lanzamiento no admite estados. Puedes usar la pestaña Partidas si está disponible."));
        button(1,804,488); text(f,VP_TYPE_FOOTER,824,493,72,primary,vp_tr("Volver"));
        return;
    }
    {
        VpUiRect r=vp_ui_state_remote(),picture={80,122,140,88};
        const VpRemoteState *remote=s->remote_selected<s->remote.count?&s->remote.states[s->remote_selected]:NULL;
        round_rect(r.x,r.y,r.w,r.h,12,s->row==0?C(40,56,86,255):C(18,28,48,255));
        if (saves) text(f,VP_TYPE_SETTINGS_ROW,80,169,140,secondary,save_format);
        else state_picture(f,f->state_previews[0],picture);
        if (remote) {
            (void)snprintf(label,sizeof(label),vp_tr("RomM — %u de %u%s"),(unsigned)s->remote_selected+1,
                (unsigned)s->remote.count,s->remote.truncated?"+":"");
            text(f,VP_TYPE_DESCRIPTION,240,128,510,secondary,label);
            text(f,VP_TYPE_SETTINGS_ROW,240,159,510,primary,remote->name[0]?remote->name:remote->id);
            (void)snprintf(label,sizeof(label),"%s · %s",remote->updated_at,
                remote->emulator[0]?remote->emulator:vp_tr(native?"Emulador desconocido":"Núcleo desconocido"));
            text(f,VP_TYPE_DESCRIPTION,240,188,510,secondary,label);
            if (remote->missing) text(f,VP_TYPE_DESCRIPTION,240,212,510,C(245,165,151,255),vp_tr("Archivo remoto no disponible"));
            else if (native && !vp_sync_remote_supported(s->support.backend,s->kind,remote,false))
                text(f,VP_TYPE_DESCRIPTION,240,212,510,C(245,165,151,255),vp_tr(saves?
                    "Formato de partida incompatible con este perfil.":"Emulador o formato de estado incompatible."));
            else if (!native && saves && !vp_saves_supported_name(remote->name))
                text(f,VP_TYPE_DESCRIPTION,240,212,510,C(245,165,151,255),vp_tr("Formato no compatible: se requiere .srm o .sav"));
        } else {
            text(f,VP_TYPE_SETTINGS_ROW,240,151,510,primary,"RomM");
            text(f,VP_TYPE_DESCRIPTION,240,186,510,secondary,vp_tr(saves?
                (s->busy?"Cargando partidas…":"No hay partidas remotas"):
                (s->busy?"Cargando estados…":"No hay estados remotos")));
        }
        text(f,VP_TYPE_SETTINGS_ROW,796,169,36,primary,"<");
        text(f,VP_TYPE_SETTINGS_ROW,852,169,36,primary,">");
    }
    text(f,VP_TYPE_PAGE_SUBTITLE,64,260,480,primary,vp_tr(saves?
        "En esta Vita — partida del juego":"En esta Vita — estados"));
    if (native && !saves && s->native.total) {
        (void)snprintf(label,sizeof(label),vp_tr("Página %u de %u"),(unsigned)s->native.page+1,
            (unsigned)((s->native.total+VP_STATE_SLOTS-1)/VP_STATE_SLOTS));
        text(f,VP_TYPE_DESCRIPTION,560,258,220,secondary,label);
        for (size_t i=0;i<2;i++) {
            VpUiRect r=vp_ui_state_page(i);
            bool enabled=i?(s->native.page+1)*VP_STATE_SLOTS<s->native.total:s->native.page>0;
            round_rect(r.x,r.y,r.w,r.h,6,enabled?C(40,66,100,255):C(18,28,48,255));
            text(f,VP_TYPE_SETTINGS_ROW,r.x+16,r.y+24,r.w-20,enabled?primary:secondary,i?">":"<");
        }
    }
    if (saves) {
        VpUiRect r=vp_ui_save_local();
        round_rect(r.x,r.y,r.w,r.h,12,s->row==1?C(40,66,100,255):C(18,28,48,255));
        if (s->row==1) round_rect(r.x+8,r.y+12,3,20,1,C(113,208,255,255));
        text(f,VP_TYPE_SETTINGS_ROW,r.x+20,r.y+32,r.w-40,primary,vp_tr("Partida del juego"));
        text(f,VP_TYPE_DESCRIPTION,r.x+20,r.y+67,r.w-40,secondary,
            s->paths.slot[0][0]?s->paths.slot[0]:vp_tr("Comprobando la ruta de guardado…"));
        text(f,VP_TYPE_DESCRIPTION,r.x+20,r.y+102,r.w-40,secondary,
            !s->ready?vp_tr("Comprobando la ruta de guardado…"):
            s->local[0].exists?s->local[0].updated_at:vp_tr("No hay partida local; guarda dentro del juego primero."));
        text(f,VP_TYPE_DESCRIPTION,r.x+20,r.y+137,r.w-40,secondary,
            vp_tr("Guarda y cierra el juego antes de transferir."));
    }
    for (size_t i=0;!saves && i<vp_state_screen_local_count(s);i++) {
        VpUiRect r=vp_ui_state_slot(i),picture={r.x+12,r.y+38,r.w-24,74};
        round_rect(r.x,r.y,r.w,r.h,12,s->row==i+1?C(40,66,100,255):C(18,28,48,255));
        if (s->row==i+1) round_rect(r.x+8,r.y+12,3,20,1,C(113,208,255,255));
        (void)snprintf(label,sizeof(label),vp_tr("Ranura %u"),native?s->native.slot_number[i]:(unsigned)i);
        text(f,VP_TYPE_SETTINGS_ROW,r.x+20,r.y+27,r.w-32,primary,label);
        state_picture(f,f->state_previews[i+1],picture);
        text(f,VP_TYPE_DESCRIPTION,r.x+12,r.y+137,r.w-24,secondary,
            s->local[i].exists?s->local[i].updated_at:vp_tr("Ranura vacía"));
    }
    if (s->error[0]) text(f,VP_TYPE_DESCRIPTION,64,463,832,C(245,165,151,255),s->error);
    else if (s->busy) text(f,VP_TYPE_DESCRIPTION,64,463,832,secondary,vp_tr("Transfiriendo… Espera a que termine."));
    else if (saves) text(f,VP_TYPE_DESCRIPTION,64,463,832,secondary,vp_tr(native?
        (s->support.backend==VP_SYNC_BACKEND_AZAHAR?"ZIP de la partida: datos, metadatos y datos extra del juego.":
         "Partida .sav sin convertir. El juego y el formato deben coincidir."):
        "Solo SRAM sin comprimir (.srm/.sav). El juego y el formato deben coincidir."));
    else if (native) text(f,VP_TYPE_DESCRIPTION,64,463,832,secondary,
        vp_tr("Guarda y cierra el juego. Usa la misma versión del emulador; no se convierten estados."));
    else if (s->remote.count && s->remote.states[s->remote_selected].emulator[0]) {
        text(f,VP_TYPE_DESCRIPTION,64,463,832,secondary,vp_tr("Usa el mismo núcleo y una versión de estado compatible."));
    }
    dpad(80,488); text(f,VP_TYPE_FOOTER,100,493,76,secondary,vp_tr("Elegir"));
    button(0,216,488); text(f,VP_TYPE_FOOTER,236,493,140,primary,vp_tr(saves?"Descargar partida":"Descargar estado"));
    button(2,410,488); text(f,VP_TYPE_FOOTER,430,493,160,primary,vp_tr(saves?"Subir partida":"Subir estado"));
    button(3,624,488); text(f,VP_TYPE_FOOTER,644,493,120,primary,vp_tr("Actualizar"));
    button(1,804,488); text(f,VP_TYPE_FOOTER,824,493,72,primary,vp_tr("Volver"));
    if (s->confirm!=VP_STATE_OP_NONE) {
        bool pull=s->confirm==VP_STATE_OP_PULL;
        bool overwrite=!pull && vp_state_screen_can_overwrite(s);
        vita2d_draw_rectangle(0,0,960,544,C(0,0,0,190));
        round_rect(196,146,568,244,16,C(18,28,48,255));
        if (saves) (void)snprintf(label,sizeof(label),"%s",vp_tr(pull?"¿Descargar la partida del juego?":"¿Subir la partida del juego?"));
        else (void)snprintf(label,sizeof(label),vp_tr(pull?"¿Descargar en la ranura %u?":"¿Subir la ranura %u?"),
            native?s->native.slot_number[s->row-1]:(unsigned)(s->row-1));
        text(f,VP_TYPE_PAGE_SUBTITLE,220,188,520,primary,label);
        if (overwrite) {
            const VpRemoteState *remote=s->remote_selected<s->remote.count?&s->remote.states[s->remote_selected]:NULL;
            paragraph(f,VP_TYPE_DESCRIPTION,220,220,520,2,secondary,
                vp_tr("Crea una copia nueva o sobrescribe la copia remota seleccionada. Círculo cancela."));
            (void)snprintf(label,sizeof(label),vp_tr("Se sobrescribirá: %s"),
                remote && remote->name[0]?remote->name:(remote?remote->id:""));
            text(f,VP_TYPE_DESCRIPTION,220,282,520,C(245,165,151,255),label);
        } else {
            paragraph(f,VP_TYPE_DESCRIPTION,220,220,520,2,secondary,vp_tr(pull?
                (saves?"Reemplazará la partida local. La copia de RomM no cambiará.":
                "Reemplazará esta ranura local. El estado de RomM no cambiará."):
                "Se creará una nueva copia en RomM. Las copias anteriores no cambiarán."));
            if (native) text(f,VP_TYPE_DESCRIPTION,220,282,520,C(245,165,151,255),vp_tr(saves?
                "Usa el mismo juego y formato. Guarda y cierra el juego primero.":
                "Usa la misma versión del emulador. Cierra el juego primero."));
            else if (saves) text(f,VP_TYPE_DESCRIPTION,220,282,520,C(245,165,151,255),
                vp_tr("Usa el mismo juego y un formato SRAM compatible."));
            else if (pull && s->remote.states[s->remote_selected].emulator[0] &&
                !vp_states_core_matches(s->remote.states[s->remote_selected].emulator,s->paths.core_id))
                text(f,VP_TYPE_DESCRIPTION,220,282,520,C(245,165,151,255),
                    vp_tr("Núcleo distinto: puede que no cargue. ¿Descargar de todos modos?"));
            else if (pull && !s->remote.states[s->remote_selected].emulator[0])
                text(f,VP_TYPE_DESCRIPTION,220,282,520,C(245,165,151,255),vp_tr("Núcleo desconocido: compatibilidad no verificada."));
        }
        for (int accept=0;accept<2;accept++) {
            int x=accept?500:220;
            round_rect(x,310,240,58,10,s->confirm_accept==(bool)accept?C(45,76,114,255):C(25,38,61,255));
            text(f,VP_TYPE_SETTINGS_ROW,x+20,347,200,primary,vp_tr(overwrite?
                (accept?"Sobrescribir":"Nueva copia"):(accept?"Confirmar":"Cancelar")));
        }
    }
}

static void render_library_modal(const VpUiFrame *f) {
    if (f->library_modal==VP_LIBRARY_MODAL_SAVESTATES) { render_savestate_modal(f); return; }
    static const char *actions[]={"Quitar de Favoritos","Añadir a Favoritos","Ocultar juego",
                                  "Mostrar juego","Cerrar"};
    static const char *filters[]={"Ocultar juegos ocultos","Mostrar juegos ocultos",
                                  "Mostrar todos los juegos","Solo juegos descargados","Cerrar"};
    static const char *platforms[]={"Ocultar plataforma","Mostrar plataforma","Cerrar"};
    const VpUiRect card=vp_ui_library_panel(f->library_modal_progress);
    const VpItem *item=f->visible_count && f->app->selected_item<f->app->catalog.count?
        &f->app->catalog.items[f->app->selected_item]:NULL;
    bool arcade=item!=NULL && vp_platform_is_arcade(item->platform);
    bool n3ds=item!=NULL && vp_platform_is_n3ds(item->platform);
    bool choice=arcade||n3ds;
    /* Main computed these rows with the effective per-ROM launch capabilities. */
    bool states=item && f->library_modal_rows>(choice?VP_LIBRARY_ACTIONS_ARCADE_ROWS:VP_LIBRARY_ACTIONS_ROWS);
    const char *title=vp_tr(f->library_modal==VP_LIBRARY_MODAL_ACTIONS?"Acciones del juego":
        f->library_modal==VP_LIBRARY_MODAL_ADD?"Añadir plataforma":
        f->library_modal==VP_LIBRARY_MODAL_FOLDER?"Seleccionar carpeta":
        f->library_modal==VP_LIBRARY_MODAL_REMOVE?"¿Quitar ruta?":
        f->library_modal==VP_LIBRARY_MODAL_CORES?"Núcleo arcade":
        f->library_modal==VP_LIBRARY_MODAL_3DS?"Emulador 3DS":
        f->library_modal==VP_LIBRARY_MODAL_PLATFORM?"Opciones de plataforma":"Filtros de biblioteca");
    const char *close_label=vp_tr((f->library_modal==VP_LIBRARY_MODAL_CORES ||
                                   f->library_modal==VP_LIBRARY_MODAL_3DS)?"Volver":"Cerrar");
    const unsigned int primary=C(243,247,255,255),secondary=C(185,200,226,255);
    const int hint_y=card.y+card.h-38;
    int rows;
    int index;
    vita2d_draw_rectangle(0,0,960,544,C(5,11,28,190));
    round_rect(card.x,card.y,card.w,card.h,20,C(12,19,40,255));
    /* Text coordinates are baselines: leave room above the 30px title glyphs. */
    text(f,VP_TYPE_PAGE_TITLE,card.x+24,card.y+54,card.w-48,primary,title);
    if (f->library_modal==VP_LIBRARY_MODAL_ADD || f->library_modal==VP_LIBRARY_MODAL_FOLDER) {
        bool folder=f->library_modal==VP_LIBRARY_MODAL_FOLDER;
        if (folder) {
            const char *path=*f->folder_path ? f->folder_path : vp_tr("Almacenamiento");
            if (f->picker_first) text(f,VP_TYPE_SETTINGS_ROW,card.x+24,card.y+82,30,primary,"<");
            if (f->picker_first+VP_PICKER_ROWS<(size_t)f->library_modal_rows)
                text(f,VP_TYPE_SETTINGS_ROW,card.x+card.w-40,card.y+82,30,primary,">");
            text(f,VP_TYPE_FOOTER,card.x+60,card.y+82,card.w-120,secondary,path);
        }
        for (size_t i=0;i<VP_PICKER_ROWS && f->picker_first+i<(size_t)f->library_modal_rows;i++) {
            VpUiRect r=vp_ui_picker_row(i,f->library_modal_progress);
            bool selected=f->picker_first+i==f->library_modal_row;
            if (selected) round_rect(r.x,r.y,r.w,r.h,10,C(40,56,86,255));
            vp_ui_text(f->font,VP_TYPE_SETTINGS_ROW,selected,r.x+12,r.y+25,r.w-24,primary,f->picker_names[i]);
        }
        if (!f->library_modal_rows) text(f,VP_TYPE_DESCRIPTION,card.x+28,card.y+130,380,secondary,"Sin carpetas");
        button(0,card.x+26,hint_y);
        text(f,VP_TYPE_FOOTER,card.x+43,hint_y+5,75,secondary,folder?"Abrir":"Elegir");
        if (folder && *f->folder_path) {
            button(3,card.x+128,hint_y);
            text(f,VP_TYPE_FOOTER,card.x+145,hint_y+5,170,secondary,"Usar carpeta");
        }
        button(1,card.x+330,hint_y);
        text(f,VP_TYPE_FOOTER,card.x+348,hint_y+5,86,secondary,"Volver");
        return;
    }
    if ((f->library_modal==VP_LIBRARY_MODAL_PLATFORM || f->library_modal==VP_LIBRARY_MODAL_REMOVE) && f->folder_path)
        text(f,VP_TYPE_FOOTER,card.x+24,card.y+82,card.w-48,secondary,f->folder_path);
    rows=f->library_modal_rows>0?f->library_modal_rows:
        f->library_modal==VP_LIBRARY_MODAL_ACTIONS?(choice?VP_LIBRARY_ACTIONS_ARCADE_ROWS:VP_LIBRARY_ACTIONS_ROWS):
        f->library_modal==VP_LIBRARY_MODAL_PLATFORM?VP_LIBRARY_PLATFORM_ROWS:VP_LIBRARY_FILTERS_ROWS;
    for (index=0;index<rows;index++) {
        VpUiRect r=(f->library_modal==VP_LIBRARY_MODAL_CORES || f->library_modal==VP_LIBRARY_MODAL_3DS)
            ? vp_ui_library_panel_core_row((size_t)index,f->library_modal_progress)
            : vp_ui_library_panel_row((size_t)index,f->library_modal_progress);
        bool selected=(size_t)index==f->library_modal_row;
        const char *label;
        if (f->library_modal==VP_LIBRARY_MODAL_ACTIONS) {
            if (index==0) label=item && item->favorite?actions[0]:actions[1];
            else if (index==1) label=item && item->hidden?actions[3]:actions[2];
            else if (index==2 && arcade) label=vp_tr("Núcleo arcade…");
            else if (index==2 && n3ds) label=vp_tr("Emulador 3DS…");
            else if (states && index==rows-2) label=vp_tr("Partidas y estados…");
            else label=actions[4];
        } else if (f->library_modal==VP_LIBRARY_MODAL_CORES) {
            const VpArcadeCore *core=vp_arcade_core((size_t)index);
            label=core!=NULL?core->label:vp_tr("Automático");
        } else if (f->library_modal==VP_LIBRARY_MODAL_3DS) {
            const Vp3dsEmulator *emulator=vp_3ds_emulator((size_t)index);
            label=emulator!=NULL?emulator->label:vp_tr("Automático");
        } else if (f->library_modal==VP_LIBRARY_MODAL_REMOVE) {
            label=index==0?"Cancelar":"Quitar ruta personalizada";
        } else if (f->library_modal==VP_LIBRARY_MODAL_PLATFORM) {
            const char *platform=f->groups!=NULL && f->app->selected_platform<f->group_count
                ? f->groups[f->app->selected_platform].platform : NULL;
            if (index==0 && platform!=NULL &&
                vp_library_platform_hidden(&f->app->library_filters, platform))
                label=platforms[1];
            else if (index==0) label=platforms[0];
            else if (index==1 && rows>2) label=rows==5?"Cambiar ruta personalizada":"Establecer ruta personalizada";
            else if (index==2 && rows==5) label="Volver a explorar";
            else if (index==3 && rows==5) label="Quitar ruta personalizada";
            else label=platforms[2];
        } else {
            if (index==0) label=f->app->library_filters.show_hidden?filters[0]:filters[1];
            else if (index==1) label=f->app->library_filters.downloaded_only?filters[2]:filters[3];
            else label=filters[4];
        }
        if (selected) {
            round_rect(r.x,r.y,r.w,r.h,12,C(40,56,86,255));
            round_rect(r.x+2,r.y+14,3,r.h-28,1,C(113,208,255,255));
        }
        vp_ui_text(f->font,VP_TYPE_SETTINGS_ROW,selected,r.x+18,r.y+33,r.w-36,primary,vp_tr(label));
    }
    dpad(card.x+36,hint_y);
    text(f,VP_TYPE_FOOTER,card.x+55,hint_y+5,76,secondary,"Elegir");
    button(0,card.x+168,hint_y);
    text(f,VP_TYPE_FOOTER,card.x+186,hint_y+5,88,secondary,"Activar");
    button(1,card.x+306,hint_y);
    text(f,VP_TYPE_FOOTER,card.x+324,hint_y+5,92,secondary,close_label);
}

/* One small atlas preserves smooth colored outlines at the native footer size. */
static void button(int kind,int x,int y) {
    vita2d_texture *texture=asset("ui_buttons");
    if (texture && kind>=0 && kind<4)
        vita2d_draw_texture_tint_part_scale(texture,x-12,y-12,(kind%2)*64,(kind/2)*64,64,64,.375f,.375f,0xffffffffu);
}

static void footer(const VpUiFrame *f) {
    bool roms=f->app->active_screen==VP_SCREEN_LIBRARY && f->app->library_level==VP_LEVEL_ROMS && f->visible_count;
    bool platforms=f->app->active_screen==VP_SCREEN_LIBRARY && f->app->library_level==VP_LEVEL_PLATFORMS;
    bool downloads=f->app->active_screen==VP_SCREEN_SETTINGS && f->settings_detail && f->settings_section==VP_SETTINGS_DOWNLOADS;
    bool connection=f->app->active_screen==VP_SCREEN_SETTINGS && f->settings_detail && f->settings_integration_open && f->settings_integration==VP_INTEGRATION_ROMM && f->settings_section==VP_SETTINGS_INTEGRATIONS;
    const char *action=roms?vp_tr("Descargar"):vp_tr("Abrir");
    bool add_platform=platforms && f->can_add_platform;
    int divider=add_platform?267:341;
    VpUiRect r={24,492,912,42};
    round_rect(r.x-1,r.y-1,r.w+2,r.h+2,22,C(233,244,255,150));
    round_rect(r.x,r.y,r.w,r.h,21,C(194,215,255,120));
    round_rect(43,504,28,19,5,C(225,235,255,210));
    round_rect(80,504,28,19,5,C(225,235,255,210));
    text(f,VP_TYPE_FOOTER,50,519,18,C(26,47,91,255),"L");
    text(f,VP_TYPE_FOOTER,87,519,18,C(26,47,91,255),"R");
    text(f,VP_TYPE_FOOTER,121,518,divider-131,C(20,40,83,255),"Cambiar sección");
    vita2d_draw_line(divider,502,divider,524,C(116,146,206,120));
    if (roms) {
        const VpItem *item=&f->app->catalog.items[f->visible[f->selected_position]];
        if (item->installed) action=vp_tr("Jugar");
        else if (item->source==VP_SOURCE_HOMEBREW) action=vp_tr("Instalar");
    }
    if (downloads) action=vp_tr("Cancelar / Reintentar");
    if (f->app->active_screen==VP_SCREEN_SETTINGS && f->settings_detail && f->settings_section==VP_SETTINGS_ABOUT)
        action=vp_tr(f->update && f->update->checking?"Buscando…":"Buscar actualizaciones");
    if (f->app->active_screen==VP_SCREEN_SETTINGS && f->settings_detail && f->settings_section==VP_SETTINGS_APPEARANCE)
        action=f->settings_field==VP_UI_APPEARANCE_MOTION_SLOT?vp_tr("Activar / Desactivar"):
               f->settings_field==VP_UI_APPEARANCE_TEXT_COLOR_SLOT?vp_tr("Cambiar color"):vp_tr("Aplicar fondo");
    if (f->app->active_screen==VP_SCREEN_SETTINGS && !f->settings_detail) action=vp_tr("Seleccionar");
    if (roms || platforms) {
        int open_x=divider+19;
        int options_x=add_platform?370:575;
        button(0,open_x,513); text(f,VP_TYPE_FOOTER,open_x+17,518,add_platform?52:100,C(12,32,76,255),action);
        if (roms) {
            button(3,490,513); text(f,VP_TYPE_FOOTER,507,518,62,C(12,32,76,255),"Vista");
        }
        button(2,options_x,513); text(f,VP_TYPE_FOOTER,options_x+17,518,add_platform?84:104,C(12,32,76,255),"Opciones");
        if (add_platform) {
            system_button(f,504,513,"START");
            text(f,VP_TYPE_FOOTER,539,518,140,C(12,32,76,255),"Añadir plataforma");
        }
        system_button(f,714,513,"SELECT");
        text(f,VP_TYPE_FOOTER,749,518,62,C(12,32,76,255),"Filtros");
        button(1,828,513); text(f,VP_TYPE_FOOTER,845,518,64,C(12,32,76,255),"Volver");
    } else {
        button(0,366,513); text(f,VP_TYPE_FOOTER,383,518,210,C(12,32,76,255),action);
        button(1,613,513); text(f,VP_TYPE_FOOTER,630,518,64,C(12,32,76,255),"Volver");
        if (f->app->active_screen==VP_SCREEN_LIBRARY) {
            system_button(f,775,513,"SELECT");
            text(f,VP_TYPE_FOOTER,810,518,62,C(12,32,76,255),"Filtros");
        }
        if (downloads) {
            button(2,713,513); text(f,VP_TYPE_FOOTER,730,518,56,C(12,32,76,255),"Quitar");
        }
        if (connection) {
            button(3,815,513); text(f,VP_TYPE_FOOTER,832,518,102,C(12,32,76,255),"Guardar");
        }
    }
}

static void language_selector(const VpUiFrame *f) {
    const VpUiRect panel=vp_ui_language_selector_panel();
    const unsigned int primary=C(243,247,255,255),secondary=C(185,200,226,255);
    const int hint_y=panel.y+panel.h-58;
    size_t i;
    vita2d_draw_rectangle(0,0,960,544,C(5,11,28,190));
    round_rect(panel.x,panel.y,panel.w,panel.h,20,C(12,19,40,255));
    text(f,VP_TYPE_PAGE_TITLE,panel.x+24,panel.y+54,panel.w-48,primary,vp_tr("Elige tu idioma"));
    paragraph(f,VP_TYPE_PAGE_SUBTITLE,panel.x+24,panel.y+84,panel.w-48,1,secondary,
               vp_tr("Selecciona el idioma para continuar."));
    for (i=0;i<(size_t)VP_LANG_COUNT;i++) {
        VpUiRect r=vp_ui_language_selector_option(i);
        bool selected=(int)i==f->language_selector_option;
        if (selected) {
            round_rect(r.x,r.y,r.w,r.h,12,C(40,56,86,255));
            round_rect(r.x+2,r.y+14,3,r.h-28,1,C(113,208,255,255));
        }
        vp_ui_text(f->font,VP_TYPE_SETTINGS_ROW,selected,r.x+18,r.y+33,r.w-36,
                   primary,vp_language_label(language_options[i]));
    }
    dpad(panel.x+36,hint_y);
    text(f,VP_TYPE_FOOTER,panel.x+55,hint_y+5,140,secondary,"Elegir");
    button(0,panel.x+240,hint_y);
    text(f,VP_TYPE_FOOTER,panel.x+258,hint_y+5,panel.w-282,secondary,"Activar");
    if (f->language_selector_error)
        text(f,VP_TYPE_DESCRIPTION,panel.x+24,panel.y+panel.h-24,panel.w-48,C(245,165,151,255),
              vp_tr("No se pudo guardar el idioma"));
}

static void information_popover(const VpUiFrame *f) {
    char rows[VP_UI_INFORMATION_ROWS][VP_TEXT];
    size_t count=vp_ui_information_rows(&f->app->catalog.items[f->information_item],rows);
    VpUiRect r=vp_ui_information_panel(f->information_anchor,count);
    round_rect(r.x+3,r.y+4,r.w,r.h,12,C(0,0,0,100));
    round_rect(r.x,r.y,r.w,r.h,12,C(12,25,52,250));
    if (!count) text(f,VP_TYPE_DESCRIPTION,r.x+14,r.y+30,r.w-28,C(230,238,255,255),"No information available.");
    for (size_t i=0;i<count;i++)
        text(f,VP_TYPE_DESCRIPTION,r.x+14,r.y+30+(int)i*26,r.w-28,C(245,248,255,255),rows[i]);
}

static void update_dialog(const VpUiFrame *f) {
    const VpUpdateView *u = f->update;
    const VpRelease *r = u->release;
    const unsigned white=C(243,247,255,255), blue=C(113,208,255,255), muted=C(185,200,226,255);
    const char *title = vp_tr("Actualización disponible");
    char line[160];
    if (u->state == VP_UPDATE_BUSY) title = vp_tr("Actualizando VitaShelf");
    if (u->state == VP_UPDATE_ERROR) title = vp_tr("No se pudo actualizar VitaShelf");
    if (u->state == VP_UPDATE_SPACE) title = vp_tr("Espacio insuficiente en ux0:");
    vita2d_draw_rectangle(0,0,960,544,C(5,11,28,190));
    round_rect(108,48,744,446,20,C(12,19,40,255));
    text(f,VP_TYPE_PAGE_TITLE,144,101,672,white,title);
    snprintf(line,sizeof(line),"VitaShelf  %s  >  %s      /      %.1f MB",f->app_version,r->tag,r->size/1048576.0);
    text(f,VP_TYPE_PAGE_SUBTITLE,144,137,672,blue,line);
    if (u->state == VP_UPDATE_BUSY) {
        snprintf(line,sizeof(line),"%s   %d%%",u->percent == 100 ? vp_tr("Verificando") : vp_tr("Descargando"),u->percent);
        text(f,VP_TYPE_SETTINGS_ROW,144,243,672,white,line);
        round_rect(144,266,672,12,6,C(40,56,86,255));
        if (u->percent) vita2d_draw_rectangle(144,266,6.72f*u->percent,12,blue);
        text(f,VP_TYPE_DESCRIPTION,144,326,672,muted,vp_tr("VitaShelf se reiniciará automáticamente."));
        return;
    }
    for (int i=0; i<VP_UPDATE_ROWS && u->row+i<r->count; i++)
        text(f,VP_TYPE_DESCRIPTION,144,189+29*i,612,white,r->lines[u->row+i]);
    if (r->count>VP_UPDATE_ROWS) {
        text(f,VP_TYPE_SETTINGS_ROW,782,212,36,u->row ? blue : muted,"▲");
        text(f,VP_TYPE_SETTINGS_ROW,782,336,36,u->row+VP_UPDATE_ROWS<r->count ? blue : muted,"▼");
    }
    for (int i=0; i<2; i++) {
        int x=224+i*272;
        bool selected=i==u->choice;
        const char *label=i ? vp_tr("Omitir") : (u->state==VP_UPDATE_OFFER ? vp_tr("Aceptar") : vp_tr("Reintentar"));
        round_rect(x,406,240,56,12,selected ? blue : C(40,56,86,255));
        vp_ui_text(f->font,VP_TYPE_SETTINGS_ROW,selected,x+78,441,158,selected ? C(12,19,40,255) : white,label);
    }
}

void vp_ui_render(const VpUiFrame *f) {
    unsigned long long now=sceKernelGetProcessTimeWide();
    information_count=0;
    bg=cached_color(f->app->theme.background,C(53,75,124,255),0);
    surface=cached_color(f->app->theme.surface,C(141,169,230,255),1);
    ink=cached_color(f->app->theme.text,C(250,252,255,255),2);
    muted=cached_color(f->app->theme.muted,C(204,220,249,255),3);
    accent=cached_color(f->app->theme.accent,C(79,159,255,255),4);
    resolve_text_colors(f);
    backdrop(f,now); header(f); heading(f);
    if (f->app->active_screen==VP_SCREEN_LIBRARY) {
        if (f->app->library_level==VP_LEVEL_PLATFORMS) {
            if (f->group_count) platforms(f);
            else empty(f,"ui_library","Tu biblioteca te espera","Abre Ajustes / Integraciones / RomM para conectar tu servidor.");
        } else if (f->visible_count) roms(f);
        else empty(f,"ui_folder","No hay juegos en esta consola","Círculo vuelve a la biblioteca.");
    } else if (f->app->active_screen==VP_SCREEN_STORES) stores(f);
    else if (f->app->active_screen==VP_SCREEN_SETTINGS) settings(f);
    footer(f);
    if (f->library_modal!=VP_LIBRARY_MODAL_NONE) render_library_modal(f);
    else if (f->information_open && f->information_item<f->app->catalog.count &&
             f->app->active_screen==VP_SCREEN_LIBRARY && f->app->library_level==VP_LEVEL_ROMS)
        information_popover(f);
    if (f->notice_id != last_notice_id) {
        last_notice_id=f->notice_id;
        (void)snprintf(last_notice,sizeof(last_notice),"%s",f->app->notice); notice_at=now;
    }
    if (last_notice[0]) {
        float age=(float)(now-notice_at)/1000000;
        if (age < 4) {
            unsigned int a=(unsigned int)(235*fmaxf(0,fminf(1,(4-age)*2)));
            round_rect(636,64,296,54,14,C(29,52,104,a));
            paragraph(f,VP_TYPE_DESCRIPTION,648,85,272,2,alpha(C(250,252,255,255),a),last_notice);
        }
    }
    if (f->language_selector_active) language_selector(f);
    if (f->update && f->update->state) update_dialog(f);
}

void vp_ui_shutdown(void) {
    size_t i;
    vita2d_wait_rendering_done(); vp_ui_backdrop_shutdown();
    for (i=0;i<sizeof(assets)/sizeof(assets[0]);i++) {
        if (assets[i].texture) vita2d_free_texture(assets[i].texture);
        assets[i].texture=NULL; assets[i].attempted=false;
    }
    last_notice[0]='\0'; last_notice_id=0;
    memset(&console_motion,0,sizeof(console_motion));
    memset(&carousel_motion,0,sizeof(carousel_motion));
    carousel_touch_scrolling=false;
}
