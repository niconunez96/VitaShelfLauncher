/* Native-sized layout probe using the actual Inter files via Cairo/FreeType.
 * GPU blending, texture caches and device frame timing still need a real Vita. */
#define _POSIX_C_SOURCE 200809L
#include "ui_renderer.h"
#include "ui_backdrop.h"
#include "vita_stores.h"
#include <psp2/io/fcntl.h>
#include <cairo.h>
#include <cairo-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static cairo_t *cr;
static FT_Library freetype;
static unsigned long long clock_us=1000000;
static size_t textures,fonts,drawn;
static bool missing;
static const char *unavailable_asset;
static char last_text[768];
static char frame_text[16384];
static bool checking_panel;
static vita2d_texture *button_atlas;
static struct { int kind; float x,y; } button_draws[32];
static size_t button_draw_count;
static size_t state_dpad_arrows;
static int state_choose_y;
static vita2d_texture *star_texture;
static vita2d_texture *information_texture;
static size_t information_draws;
static bool checking_favorites;
static size_t favorite_heading_draws,favorite_card_draws;
static _Alignas(16) unsigned char pool[1024*1024];
static size_t pool_used;
static int clip_x,clip_y,clip_w,clip_h;
static void source(unsigned int c);

void vita2d_set_clip_rectangle(int x,int y,int xx,int yy) {
    clip_x=x; clip_y=y; clip_w=xx-x; clip_h=yy-y;
}
void vita2d_enable_clipping(void) {
    cairo_save(cr); cairo_rectangle(cr,clip_x,clip_y,clip_w,clip_h); cairo_clip(cr);
}
void vita2d_disable_clipping(void) { cairo_restore(cr); }

void *vita2d_pool_memalign(unsigned int size,unsigned int alignment) {
    size_t start=(pool_used+alignment-1)&~((size_t)alignment-1);
    assert(start+size<=sizeof(pool)); pool_used=start+size; return pool+start;
}
void vita2d_draw_array(int mode,const vita2d_color_vertex *v,size_t count) {
    size_t i;
    assert(mode==SCE_GXM_PRIMITIVE_TRIANGLE_FAN && count>=3);
    source(v[0].color);
    cairo_move_to(cr,v[1].x,v[1].y);
    for (i=2;i<count;i++) cairo_line_to(cr,v[i].x,v[i].y);
    cairo_close_path(cr); cairo_fill(cr);
}

static const char *local(const char *path) { return !strncmp(path,"app0:",5)?path+5:path; }
static void source(unsigned int c) {
    cairo_set_source_rgba(cr,(c&255)/255.,((c>>8)&255)/255.,((c>>16)&255)/255.,(c>>24)/255.);
}
static void clear_canvas(void) {
    cairo_save(cr);
    cairo_set_operator(cr,CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);
}
void vita2d_draw_rectangle(float x,float y,float w,float h,unsigned int c) {
    assert(isfinite(x)&&isfinite(y)&&w>=0&&h>=0);
    source(c); cairo_rectangle(cr,x,y,w,h); cairo_fill(cr);
}
void vita2d_draw_fill_circle(float x,float y,float r,unsigned int c) {
    assert(r>=0); source(c); cairo_arc(cr,x,y,r,0,6.283185307); cairo_fill(cr);
}
void vita2d_draw_line(float x,float y,float xx,float yy,unsigned int c) {
    if (x>=67 && x<=93 && xx>=67 && xx<=93 && y>=475 && y<=501 && yy>=475 && yy<=501)
        state_dpad_arrows++;
    source(c); cairo_set_line_width(cr,1); cairo_move_to(cr,x,y); cairo_line_to(cr,xx,yy); cairo_stroke(cr);
}
static void sync_texture(const vita2d_texture *t) {
    if (t->raw==1) {
        /* CPU upload is RGBA on Vita; Cairo's image surface is native ARGB. */
        unsigned char *bytes=cairo_image_surface_get_data(t->surface);
        int stride=cairo_image_surface_get_stride(t->surface),x,y;
        for (y=0;y<t->h;y++) for (x=0;x<t->w;x++) {
            unsigned char *p=bytes+y*stride+x*4,red=p[0]; p[0]=p[2]; p[2]=red;
        }
        ((vita2d_texture *)t)->raw=2;
        cairo_surface_mark_dirty(t->surface);
    }
}
void vita2d_draw_texture_tint_part_scale(const vita2d_texture *t,float x,float y,float tx,float ty,float w,float h,float sx,float sy,unsigned int tint) {
    assert(t&&t->surface&&sx>0&&sy>0);
    if (t==information_texture) information_draws++;
    if (checking_favorites && t==star_texture) {
        if (y<148) {
            assert(w*sx<=32 && h*sy<=32);
            favorite_heading_draws++;
        } else {
            assert(w*sx<=56 && h*sy<=56);
            favorite_card_draws++;
        }
        assert(tint==0xff66d1ffu); /* #FFD166 in Vita ABGR */
    }
    if (t==button_atlas && w==64 && h==64) {
        assert(button_draw_count<32);
        button_draws[button_draw_count].kind=(int)(tx/64)+(int)(ty/64)*2;
        button_draws[button_draw_count].x=x+w*sx/2;
        button_draws[button_draw_count++].y=y+h*sy/2;
    }
    sync_texture(t);
    cairo_save(cr); cairo_rectangle(cr,x,y,w*sx,h*sy); cairo_clip(cr);
    cairo_translate(cr,x,y); cairo_scale(cr,sx,sy);
    if (t==star_texture) {
        source(tint);
        cairo_mask_surface(cr,t->surface,-tx,-ty);
    } else {
        cairo_set_source_surface(cr,t->surface,-tx,-ty);
        cairo_paint_with_alpha(cr,(tint>>24)/255.);
    }
    cairo_restore(cr);
}
void vita2d_draw_texture_tint_scale(const vita2d_texture *t,float x,float y,float sx,float sy,unsigned int tint) {
    vita2d_draw_texture_tint_part_scale(t,x,y,0,0,(float)t->w,(float)t->h,sx,sy,tint);
}
unsigned int vita2d_texture_get_width(const vita2d_texture *t) { return (unsigned)t->w; }
unsigned int vita2d_texture_get_height(const vita2d_texture *t) { return (unsigned)t->h; }
vita2d_texture *vita2d_load_PNG_file(const char *path) {
    vita2d_texture *t;
    if (missing) return NULL;
    t=calloc(1,sizeof(*t)); assert(t);
    t->surface=cairo_image_surface_create_from_png(local(path));
    if (cairo_surface_status(t->surface)!=CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(t->surface); free(t); return NULL; }
    t->w=cairo_image_surface_get_width(t->surface); t->h=cairo_image_surface_get_height(t->surface);
    if (strstr(path,"ui_buttons.png")) button_atlas=t;
    if (strstr(path,"ui_star.png")) star_texture=t;
    if (strstr(path,"ui_info.png")) information_texture=t;
    textures++; return t;
}
vita2d_texture *vita2d_create_empty_texture(unsigned int w,unsigned int h) {
    vita2d_texture *t=calloc(1,sizeof(*t)); assert(t);
    t->surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,(int)w,(int)h);
    t->w=(int)w; t->h=(int)h; t->raw=1; textures++; return t;
}
unsigned int vita2d_texture_get_stride(const vita2d_texture *t) { return (unsigned)cairo_image_surface_get_stride(t->surface); }
void *vita2d_texture_get_datap(const vita2d_texture *t) { return cairo_image_surface_get_data(t->surface); }
void vita2d_texture_set_filters(vita2d_texture *t,int a,int b) { (void)t;(void)a;(void)b; }
void vita2d_free_texture(vita2d_texture *t) { cairo_surface_destroy(t->surface); free(t); textures--; }
void vita2d_wait_rendering_done(void) {}
SceUID sceIoOpen(const char *path,int flags,int mode) {
    (void)mode;
    return missing || (unavailable_asset && strstr(path,unavailable_asset))?-1:open(local(path),flags);
}
unsigned long long sceKernelGetProcessTimeWide(void) { clock_us+=16667; return clock_us; }
vita2d_font *vita2d_load_font_file(const char *path) {
    FT_Face face;
    vita2d_font *font=calloc(1,sizeof(*font)); assert(font);
    if (FT_New_Face(freetype,local(path),0,&face)) { free(font); return NULL; }
    font->face=face; font->cairo_face=cairo_ft_font_face_create_for_ft_face(face,0);
    fonts++; return font;
}
void vita2d_free_font(vita2d_font *font) {
    cairo_font_face_destroy(font->cairo_face); FT_Done_Face(font->face); free(font); fonts--;
}
int vita2d_font_text_width(vita2d_font *font,unsigned int size,const char *s) {
    cairo_text_extents_t extents;
    cairo_set_font_face(cr,font->cairo_face); cairo_set_font_size(cr,size);
    cairo_text_extents(cr,s,&extents); assert(cairo_status(cr)==CAIRO_STATUS_SUCCESS);
    return (int)ceil(extents.x_advance);
}
int vita2d_font_draw_text(vita2d_font *font,int x,int y,unsigned int color,unsigned int size,const char *s) {
    int width=vita2d_font_text_width(font,size,s);
    if (!strcmp(s,"Elegir") || !strcmp(s,"Choose")) state_choose_y=y;
    assert((size>=16 && size<=30) || (size==10 && (!strcmp(s,"SELECT") || !strcmp(s,"START"))));
    if (!(x>=0 && y>=0 && x+width<=960 && y<=544)) {
        fprintf(stderr,"Text overflow x=%d y=%d width=%d: %s\n",x,y,width,s); abort();
    }
    if (checking_panel && (!strcmp(s,"Acciones del juego") || !strcmp(s,"Filtros de biblioteca"))) {
        VpUiRect panel=vp_ui_library_panel(1.f);
        cairo_text_extents_t extents;
        cairo_text_extents(cr,s,&extents);
        assert(x>=panel.x+24 && y+extents.y_bearing>=panel.y+24);
        assert(y+extents.y_bearing+extents.height<vp_ui_library_panel_row(0,1.f).y-16);
    }
    source(color); cairo_move_to(cr,x,y); cairo_show_text(cr,s);
    assert(cairo_status(cr)==CAIRO_STATUS_SUCCESS);
    (void)snprintf(last_text,sizeof(last_text),"%s",s);
    assert(strlen(frame_text)+strlen(s)+2<sizeof(frame_text));
    strcat(frame_text,s); strcat(frame_text,"\n");
    drawn++; return width;
}

static void settle(VpUiFrame *frame) {
    size_t i;
    for (i=0;i<45;i++) {
        struct timespec pause={0,2000000};
        pool_used=0; frame_text[0]='\0'; button_draw_count=0;
        state_dpad_arrows=0; state_choose_y=-1;
        favorite_heading_draws=favorite_card_draws=0;
        information_draws=0;
        vp_ui_prepare(frame); clear_canvas(); vp_ui_render(frame); nanosleep(&pause,NULL);
    }
}

static unsigned int image_pixel(const unsigned char *bytes,int stride,int x,int y) {
    unsigned int value;
    memcpy(&value,bytes+y*stride+x*4,sizeof(value));
    return value;
}

static int brightness(unsigned int pixel) {
    return (int)(pixel&255)+(int)((pixel>>8)&255)+(int)((pixel>>16)&255);
}

static void check_console_material(VpUiFrame *frame,VpApp *app,cairo_surface_t *canvas,const char *directory) {
    int stride=cairo_image_surface_get_stride(canvas),x,y;
    size_t i,bytes=(size_t)stride*544;
    unsigned char *snapshot=malloc(bytes),*current;
    VpUiRect first=vp_ui_console_tile(0);
    VpUiConsoleMotion motion={0};
    VpUiRect focused;
    assert(snapshot);
    app->active_screen=VP_SCREEN_LIBRARY;
    app->library_level=VP_LEVEL_PLATFORMS;
    frame->group_count=VP_UI_CONSOLE_PAGE;
    app->selected_platform=0;
    vp_ui_console_motion_update(&motion,0,VP_UI_CONSOLE_PAGE,0,0);
    focused=vp_ui_console_motion_tile(&motion,0);
    vp_ui_load_theme("ui_motion_ms=0\nui_wallpaper_alpha=0\n");
    strcpy(app->theme.background,"#000000");
    settle(frame); cairo_surface_flush(canvas);
    memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
    strcpy(app->theme.background,"#ffffff");
    settle(frame); cairo_surface_flush(canvas);
    current=cairo_image_surface_get_data(canvas);
    /* Opposite wallpapers must not change any card body pixel, including the lifted card.
     * The ten-pixel inset excludes only the intentionally illuminated perimeter. */
    for (i=0;i<VP_UI_CONSOLE_PAGE;i++) {
        VpUiRect r=vp_ui_console_motion_tile(&motion,i);
        for (y=10;y<r.h-10;y++) for (x=10;x<r.w-10;x++)
            assert(image_pixel(snapshot,stride,r.x+x,r.y+y)==image_pixel(current,stride,r.x+x,r.y+y));
    }
    /* Compare the exterior outline on the same backdrop, including asset fallbacks. */
    app->selected_platform=1;
    strcpy(app->theme.background,"#000000");
    settle(frame); cairo_surface_flush(canvas);
    {
        int contrast=0;
        for (y=-2;y<=1;y++) {
            int lit=brightness(image_pixel(snapshot,stride,focused.x+focused.w/2,focused.y+y));
            int unlit=brightness(image_pixel(current,stride,focused.x+focused.w/2,focused.y+y));
            if (lit-unlit>contrast) contrast=lit-unlit;
        }
        assert(contrast>100);
    }
    if (!missing && (!unavailable_asset || strcmp(unavailable_asset,"console_surface.png"))) {
        int lit=brightness(image_pixel(current,stride,first.x+20,first.y+16));
        int dark=brightness(image_pixel(current,stride,first.x+116,first.y+146));
        assert(lit>dark+30 && dark<200);
    }
    if (directory) {
        char path[1024];
        (void)snprintf(path,sizeof(path),"%s/console-%s.png",directory,missing?"fallback":"material");
        assert(!cairo_surface_write_to_png(canvas,path));
    }
    free(snapshot);
}

static void check_carousel_motion(VpUiFrame *frame,VpApp *app,cairo_surface_t *canvas,const char *directory) {
    int stride=cairo_image_surface_get_stride(canvas),x,y,changed=0;
    size_t bytes=(size_t)stride*544;
    unsigned char *snapshot=malloc(bytes),*current;
    size_t saved_item=app->selected_item;
    VpLibraryLevel saved_level=app->library_level;
    VpView saved_view=app->active_view;
    bool saved_animated=frame->preferences.animated;
    assert(snapshot);
    app->active_screen=VP_SCREEN_LIBRARY; app->library_level=VP_LEVEL_ROMS; app->active_view=VP_VIEW_CAROUSEL;
    frame->preferences.animated=false;
    strcpy(app->theme.background,"#000000");
    vp_ui_load_theme("ui_motion_ms=0\nui_wallpaper_alpha=0\n");
    app->selected_item=0; settle(frame); cairo_surface_flush(canvas);
    memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
    vp_ui_load_theme("ui_motion_ms=180\nui_wallpaper_alpha=0\n");
    app->selected_item=1;
    pool_used=0; frame_text[0]='\0'; vp_ui_prepare(frame); clear_canvas(); vp_ui_render(frame);
    cairo_surface_flush(canvas);
    current=cairo_image_surface_get_data(canvas);
    for (y=130;y<410;y++) for (x=200;x<760;x++)
        if (image_pixel(snapshot,stride,x,y)!=image_pixel(current,stride,x,y)) changed++;
    assert(changed>2000);
    if (directory) {
        char path[1024];
        (void)snprintf(path,sizeof(path),"%s/carousel-motion.png",directory);
        assert(!cairo_surface_write_to_png(canvas,path));
    }
    settle(frame); cairo_surface_flush(canvas);
    memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
    vp_ui_load_theme("ui_motion_ms=0\nui_wallpaper_alpha=0\n");
    pool_used=0; frame_text[0]='\0'; vp_ui_prepare(frame); clear_canvas(); vp_ui_render(frame);
    cairo_surface_flush(canvas);
    current=cairo_image_surface_get_data(canvas);
    for (y=130;y<410;y++) for (x=200;x<760;x++)
        assert(image_pixel(snapshot,stride,x,y)==image_pixel(current,stride,x,y));
    free(snapshot);
    app->selected_item=saved_item; app->library_level=saved_level; app->active_view=saved_view;
    frame->preferences.animated=saved_animated;
}

static void check_favorites_icon(VpUiFrame *frame,VpApp *app,cairo_surface_t *canvas,const char *directory) {
    VpPlatformGroup favorite={0};
    const VpPlatformGroup *saved_groups=frame->groups;
    size_t saved_count=frame->group_count;
    (void)snprintf(favorite.platform,sizeof(favorite.platform),"%s",VP_FAVORITES_PLATFORM);
    (void)snprintf(favorite.display,sizeof(favorite.display),"%s",VP_FAVORITES_DISPLAY);
    favorite.count=1;
    frame->groups=&favorite; frame->group_count=1;
    app->active_screen=VP_SCREEN_LIBRARY; app->library_level=VP_LEVEL_PLATFORMS;
    app->selected_platform=0;
    checking_favorites=true; settle(frame); checking_favorites=false;
    assert(favorite_heading_draws==1 && favorite_card_draws==1);
    if (directory) {
        char path[1024];
        (void)snprintf(path,sizeof(path),"%s/favorites-subtle.png",directory);
        assert(!cairo_surface_write_to_png(canvas,path));
    }
    frame->groups=saved_groups; frame->group_count=saved_count;
}

static void check_library_controls(VpUiFrame *frame,VpApp *app,cairo_surface_t *canvas,const char *directory) {
    char saved_platform[VP_TEXT];
    app->active_screen=VP_SCREEN_LIBRARY; app->library_level=VP_LEVEL_PLATFORMS;
    frame->library_modal=VP_LIBRARY_MODAL_NONE;
    settle(frame);
    assert(strstr(frame_text,"SELECT\nFiltros\n"));
    assert(strstr(frame_text,"Opciones\n") && !strstr(frame_text,"Vista\n"));
    frame->library_modal=VP_LIBRARY_MODAL_FILTERS; frame->library_modal_progress=1.f;
    checking_panel=true; settle(frame); checking_panel=false;
    assert(strstr(frame_text,"Filtros de biblioteca\n") && strstr(frame_text,"Mostrar juegos ocultos\n"));
    frame->library_modal=VP_LIBRARY_MODAL_PLATFORM; frame->library_modal_progress=1.f;
    checking_panel=true; settle(frame); checking_panel=false;
    assert(strstr(frame_text,"Opciones de plataforma\n") && strstr(frame_text,"Ocultar plataforma\n"));
    assert(vp_library_platform_set_hidden(&app->library_filters,
                                          frame->groups[app->selected_platform].platform));
    settle(frame);
    assert(strstr(frame_text,"Mostrar plataforma\n"));
    assert(vp_library_platform_clear_hidden(&app->library_filters,
                                            frame->groups[app->selected_platform].platform));
    frame->library_modal=VP_LIBRARY_MODAL_NONE;
    app->library_level=VP_LEVEL_ROMS;
    app->active_view=VP_VIEW_GRID; app->selected_item=0;
    strcpy(saved_platform,app->catalog.items[app->selected_item].platform);
    strcpy(app->catalog.items[app->selected_item].platform,"arcade");
    frame->library_modal=VP_LIBRARY_MODAL_NONE;
    settle(frame);
    assert(strstr(frame_text,"SELECT\nFiltros\n"));
    assert(strstr(frame_text,"Vista\n")<strstr(frame_text,"Opciones\n"));
    assert(strstr(frame_text,"Opciones\n")<strstr(frame_text,"SELECT\n"));
    {
        const char *jugar,*vista,*opciones,*filtros,*volver;
        bool cross=false;
        int cross_x=-1;
        for (size_t i=0;i<button_draw_count;i++)
            if (button_draws[i].y==513 && button_draws[i].kind==0) { cross=true; cross_x=(int)button_draws[i].x; }
        assert(cross && cross_x==360);
        jugar=strstr(frame_text,"Jugar\n"); vista=strstr(frame_text,"Vista\n");
        opciones=strstr(frame_text,"Opciones\n"); filtros=strstr(frame_text,"Filtros\n");
        volver=strstr(frame_text,"Volver\n");
        assert(jugar && vista && opciones && filtros && volver);
        assert(jugar<vista && vista<opciones && opciones<filtros && filtros<volver);
        app->catalog.items[app->selected_item].installed=false;
        settle(frame);
        assert(strstr(frame_text,"Descargar\n"));
        app->catalog.items[app->selected_item].installed=true;
    }
    for (int modal=VP_LIBRARY_MODAL_ACTIONS;modal<=VP_LIBRARY_MODAL_CORES;modal++) {
        VpUiRect panel=vp_ui_library_panel(1.f);
        frame->library_modal=(VpLibraryModal)modal; frame->library_modal_progress=1.f;
        frame->library_modal_rows=modal==VP_LIBRARY_MODAL_ACTIONS?VP_LIBRARY_ACTIONS_ARCADE_ROWS:
            modal==VP_LIBRARY_MODAL_CORES?(int)vp_arcade_core_count():VP_LIBRARY_FILTERS_ROWS;
        checking_panel=true; settle(frame); checking_panel=false;
        assert(strstr(frame_text,"Elegir\n") && strstr(frame_text,"Activar\n"));
        assert(strstr(frame_text,modal==VP_LIBRARY_MODAL_CORES?"Volver\n":"Cerrar\n"));
        assert(!strstr(frame_text,"Arriba / Abajo"));
        if (modal==VP_LIBRARY_MODAL_ACTIONS)
            assert(strstr(frame_text,"Núcleo arcade…\n"));
        if (modal==VP_LIBRARY_MODAL_CORES)
            assert(strstr(frame_text,"Núcleo arcade\n") && strstr(frame_text,"Automático\n") &&
                   strstr(frame_text,"MAME 2000\n") && strstr(frame_text,"MAME 2003 Plus\n"));
        bool cross=false,circle=false;
        for (size_t i=0;i<button_draw_count;i++) {
            if (button_draws[i].y>=panel.y+panel.h-60 && button_draws[i].y<panel.y+panel.h-12) {
                if (button_draws[i].kind==0) cross=true;
                if (button_draws[i].kind==1) circle=true;
            }
        }
        assert(cross && circle);
        if (directory) {
            char path[1024];
            const char *name=modal==VP_LIBRARY_MODAL_ACTIONS?"library-arcade-actions":
                modal==VP_LIBRARY_MODAL_CORES?"library-arcade-cores":"library-filters";
            (void)snprintf(path,sizeof(path),"%s/%s.png",directory,name);
            assert(!cairo_surface_write_to_png(canvas,path));
        }
    }
    frame->library_modal=VP_LIBRARY_MODAL_ACTIONS;
    for (int supported=0;supported<2;supported++) {
        frame->library_modal_rows=VP_LIBRARY_ACTIONS_ARCADE_ROWS+supported;
        settle(frame);
        assert((strstr(frame_text,"Partidas y estados…\n")!=NULL)==(bool)supported);
    }
    strcpy(app->catalog.items[app->selected_item].platform,saved_platform);
    frame->library_modal_rows=0;
    frame->library_modal=VP_LIBRARY_MODAL_NONE;
}

static void check_savestate_modal(VpUiFrame *frame,cairo_surface_t *canvas,const char *directory) {
    static VpStateScreen screen;
    screen.support=(VpSyncSupport){VP_SYNC_BACKEND_RETROARCH,true,true};
    screen.ready=true; screen.row=1; screen.remote.count=1;
    strcpy(screen.paths.core_name,"gpSP");
    strcpy(screen.paths.core_id,"gpsp");
    strcpy(screen.remote.states[0].name,"Game-20261130.state");
    strcpy(screen.remote.states[0].emulator,"gpsp");
    strcpy(screen.remote.states[0].updated_at,"2026-11-30T12:34:00Z");
    screen.local[0].exists=true;
    strcpy(screen.local[0].updated_at,"2026-11-30 12:34:00");
    frame->library_modal=VP_LIBRARY_MODAL_SAVESTATES; frame->states=&screen;
    settle(frame);
    assert(strstr(frame_text,"Sincronizar estados\n") && strstr(frame_text,"RomM — 1 de 1\n"));
    assert(strstr(frame_text,"Ranura 0\n") && strstr(frame_text,"Ranura 3\n") && strstr(frame_text,"Ranura vacía\n"));
    assert(strstr(frame_text,"Subir estado\n") && strstr(frame_text,"Descargar estado\n"));
    assert(strstr(frame_text,"L  Partidas\n") && strstr(frame_text,"Estados  R\n"));
    assert(state_dpad_arrows==8 && state_choose_y==493);
    assert(!strstr(frame_text,"Cruceta: elegir ranura.") && !strstr(frame_text,"D-pad: choose slot."));
    for (int kind=0;kind<4;kind++) {
        const int expected_x[]={216,804,410,624};
        bool found=false;
        for (size_t i=0;i<button_draw_count;i++)
            if (button_draws[i].kind==kind && button_draws[i].x==expected_x[kind] && button_draws[i].y==488) found=true;
        assert(found);
    }
    if (directory) {
        char path[1024]; (void)snprintf(path,sizeof(path),"%s/savestate-sync.png",directory);
        assert(!cairo_surface_write_to_png(canvas,path));
    }
    for (int operation=0;operation<2;operation++) {
        screen.confirm=operation?VP_STATE_OP_PUSH:VP_STATE_OP_PULL;
        settle(frame);
        assert(strstr(frame_text,operation?"Nueva copia\n":"Confirmar\n"));
        assert(strstr(frame_text,operation?"Sobrescribir\n":"Cancelar\n"));
        assert(strstr(frame_text,operation?"Se sobrescribirá: Game-20261130.state\n":"¿Descargar en la ranura 0?\n"));
        assert(strstr(frame_text,operation?"¿Subir la ranura 0?\n":"¿Descargar en la ranura 0?\n"));
        if (directory) {
            char path[1024]; (void)snprintf(path,sizeof(path),"%s/savestate-%s-confirm.png",directory,operation?"push":"pull");
            assert(!cairo_surface_write_to_png(canvas,path));
        }
    }
    screen.kind=VP_SYNC_SAVES; screen.confirm=VP_STATE_OP_NONE;
    strcpy(screen.remote.states[0].name,"Game-20261130.srm");
    strcpy(screen.paths.slot[0],"ux0:data/retroarch/savefiles/Game.srm");
    settle(frame);
    assert(strstr(frame_text,"Partida del juego\n") && strstr(frame_text,"Subir partida\n"));
    assert(strstr(frame_text,"Descargar partida\n") && !strstr(frame_text,"Ranura 3\n"));
    assert(!strstr(frame_text,"Sin vista previa\n"));
    assert(strstr(frame_text,"En esta Vita — partida del juego\n"));
    assert(strstr(frame_text,"Guarda y cierra el juego antes de transferir.\n"));
    assert(!strstr(frame_text,"partida de RetroArch") && !strstr(frame_text,"cierra RetroArch"));
    if (directory) {
        char path[1024]; (void)snprintf(path,sizeof(path),"%s/save-sync.png",directory);
        assert(!cairo_surface_write_to_png(canvas,path));
    }
    for (int operation=0;operation<2;operation++) {
        screen.confirm=operation?VP_STATE_OP_PUSH:VP_STATE_OP_PULL;
        settle(frame);
        assert(strstr(frame_text,operation?"¿Subir la partida del juego?\n":"¿Descargar la partida del juego?\n"));
        assert(strstr(frame_text,operation?"Nueva copia\n":"Confirmar\n"));
        assert(strstr(frame_text,operation?"Sobrescribir\n":"Cancelar\n"));
        assert(strstr(frame_text,operation?"Se sobrescribirá: Game-20261130.srm\n":"¿Descargar la partida del juego?\n"));
        if (directory) {
            char path[1024]; (void)snprintf(path,sizeof(path),"%s/save-%s-confirm.png",directory,operation?"push":"pull");
            assert(!cairo_surface_write_to_png(canvas,path));
        }
    }
    screen.confirm=VP_STATE_OP_NONE;
    screen.support=(VpSyncSupport){VP_SYNC_BACKEND_AZAHAR,true,true};
    screen.native.backend=VP_SYNC_BACKEND_AZAHAR;
    strcpy(screen.paths.slot[0],"fixture/title/data/00000001");
    strcpy(screen.remote.states[0].name,"Game.zip");
    strcpy(screen.remote.states[0].emulator,"azahar");
    settle(frame);
    assert(strstr(frame_text,"ZIP\n") && !strstr(frame_text,"SRAM") && !strstr(frame_text,".srm"));
    assert(!strstr(frame_text,"RetroArch"));
    screen.kind=VP_SYNC_STATES;
    screen.native.page=1; screen.native.count=2; screen.native.total=6;
    screen.native.slot_number[0]=8; screen.native.slot_number[1]=12;
    strcpy(screen.remote.states[0].name,"Game.cst");
    strcpy(screen.remote.states[0].emulator,"dsvita");
    settle(frame);
    assert(strstr(frame_text,"Página 2 de 2\n"));
    assert(strstr(frame_text,"Ranura 8\n") && strstr(frame_text,"Ranura 12\n"));
    assert(!strstr(frame_text,"Ranura 0\n") && !strstr(frame_text,"Ranura 3\n"));
    assert(strstr(frame_text,"Emulador o formato de estado incompatible.\n"));
    screen.support.states=false;
    settle(frame);
    assert(strstr(frame_text,"no admite estados"));
    assert(!strstr(frame_text,"Descargar estado\n") && !strstr(frame_text,"Actualizar\n"));
    assert(!strstr(frame_text,"Ranura 8\n") && !strstr(frame_text,"RetroArch"));
    frame->states=NULL; frame->library_modal=VP_LIBRARY_MODAL_NONE;
}

static void check_hidden_cards(VpUiFrame *frame,VpApp *app,cairo_surface_t *canvas,const char *directory) {
    const VpView views[]={VP_VIEW_GRID,VP_VIEW_LIST,VP_VIEW_CAROUSEL};
    const char *names[]={"grid","list","carousel"};
    int stride=cairo_image_surface_get_stride(canvas);
    size_t bytes=(size_t)stride*544;
    unsigned char *snapshot=malloc(bytes);
    assert(snapshot);
    app->active_screen=VP_SCREEN_LIBRARY; app->library_level=VP_LEVEL_ROMS;
    app->selected_item=0;
    frame->preferences.animated=false; frame->grid_scroll=frame->list_scroll=0;
    frame->touch_scrolling=false;
    vp_ui_load_theme("ui_motion_ms=0\nui_wallpaper_alpha=0\n");
    for (size_t view=0;view<3;view++) {
        VpUiRect card;
        app->active_view=views[view];
        if (views[view]==VP_VIEW_GRID) card=vp_ui_scrolled_grid_tile(0,0);
        else if (views[view]==VP_VIEW_LIST) card=(VpUiRect){382,160,212,262};
        else {
            VpUiCarouselMotion motion={0};
            vp_ui_carousel_motion_update(&motion,0,frame->visible_count,0,0);
            card=vp_ui_carousel_motion_tile(&motion,0);
        }
        app->catalog.items[0].hidden=false;
        settle(frame); cairo_surface_flush(canvas);
        memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
        app->catalog.items[0].hidden=true;
        settle(frame); cairo_surface_flush(canvas);
        assert(!strstr(frame_text,"Oculto\n"));
        const unsigned char *current=cairo_image_surface_get_data(canvas);
        int dimmed=0;
        /* Away from the focus outline, badges and the centered icon. */
        for (int y=card.y+card.h/4;y<card.y+card.h*3/4;y++)
            for (int x=card.x+12;x<card.x+card.w/4;x++)
                if (brightness(image_pixel(snapshot,stride,x,y))>
                    brightness(image_pixel(current,stride,x,y))+20) dimmed++;
        assert(dimmed>100);
        int cx=card.x+card.w/2,cy=card.y+card.h/2;
        /* The slash must cross the actual card center, not replace a corner badge. */
        assert(brightness(image_pixel(current,stride,cx,cy))>400);
        assert(app->selected_item==0 && app->catalog.items[0].hidden);
        if (directory) {
            char path[1024];
            (void)snprintf(path,sizeof(path),"%s/hidden-%s.png",directory,names[view]);
            assert(!cairo_surface_write_to_png(canvas,path));
        }
        app->catalog.items[0].hidden=false;
        settle(frame); cairo_surface_flush(canvas);
        assert(!memcmp(snapshot,cairo_image_surface_get_data(canvas),bytes));
        {
            VpUiRect button=vp_ui_information_icon(card),anchor;
            assert(vp_ui_touch_information(button.x+16,button.y+16,&anchor)==0);
            assert(!memcmp(&button,&anchor,sizeof(button)));
            assert(vp_ui_touch_information(card.x+10,card.y+card.h/2,&anchor)==-1);
            app->catalog.items[0].has_size=true; app->catalog.items[0].size_bytes=3000000;
            strcpy(app->catalog.items[0].genres,"Adventure");
            frame->information_open=true; frame->information_item=0; frame->information_anchor=button;
            settle(frame);
            assert(strstr(frame_text,"Size: 3 MB\n") && strstr(frame_text,"Genre: Adventure\n"));
            assert(!strstr(frame_text,"Hours played"));
            frame->information_open=false; settle(frame);
            assert(!strstr(frame_text,"Size: 3 MB\n"));
            app->catalog.items[0].has_size=false; app->catalog.items[0].genres[0]='\0';
        }
    }
    free(snapshot);
}

static void check_touch_scroll(VpUiFrame *frame,VpApp *app,cairo_surface_t *canvas) {
    int stride=cairo_image_surface_get_stride(canvas),x,y,changed=0;
    size_t bytes=(size_t)stride*544;
    unsigned char *snapshot=malloc(bytes),*current;
    assert(snapshot);
    app->active_screen=VP_SCREEN_LIBRARY; app->library_level=VP_LEVEL_ROMS;
    app->active_view=VP_VIEW_LIST; app->selected_item=0;
    frame->preferences.animated=false;
    frame->touch_scrolling=false; frame->list_scroll=0;
    vp_ui_load_theme("ui_motion_ms=0\nui_wallpaper_alpha=0\n");
    settle(frame); cairo_surface_flush(canvas);
    memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
    frame->touch_scrolling=true; frame->list_scroll=2.5f;
    settle(frame); cairo_surface_flush(canvas);
    current=cairo_image_surface_get_data(canvas);
    for (y=148;y<480;y++) for (x=370;x<936;x++)
        assert(image_pixel(snapshot,stride,x,y)==image_pixel(current,stride,x,y));
    for (y=166;y<440;y++) for (x=48;x<356;x++)
        if (image_pixel(snapshot,stride,x,y)!=image_pixel(current,stride,x,y)) changed++;
    assert(changed>500 && app->selected_item==0);
    assert(strstr(frame_text,"Resident Evil\n")); /* rows beyond the old page are rendered */

    app->active_view=VP_VIEW_GRID; frame->touch_scrolling=false; frame->grid_scroll=0;
    settle(frame); cairo_surface_flush(canvas);
    memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
    frame->touch_scrolling=true; frame->grid_scroll=.5f;
    settle(frame); cairo_surface_flush(canvas);
    current=cairo_image_surface_get_data(canvas); changed=0;
    for (y=0;y<544;y++) for (x=0;x<960;x++) {
        bool different=image_pixel(snapshot,stride,x,y)!=image_pixel(current,stride,x,y);
        if (y<148 || y>=480) assert(!different);
        else if (different) changed++;
    }
    assert(changed>500 && app->selected_item==0);
    /* A selected card in the entering bottom row must still be clipped. */
    app->selected_item=10; frame->grid_scroll=.25f;
    settle(frame);
    app->selected_item=0;
    frame->grid_scroll=0;

    app->active_view=VP_VIEW_CAROUSEL; frame->carousel_base=5; frame->touch_scroll=5.25f;
    settle(frame);
    assert(fabsf(vp_ui_scroll_origin(VP_LEVEL_ROMS)-5.25f)<.001f && app->selected_item==0);
    /* Signed preview bases must paint identically after handing back a wrapped selection. */
    for (int direction=0;direction<2;direction++) {
        app->selected_item=direction?11:0;
        frame->selected_position=app->selected_item;
        frame->touch_scrolling=true;
        frame->carousel_base=direction?-1:12;
        frame->touch_scroll=(float)frame->carousel_base;
        settle(frame); cairo_surface_flush(canvas);
        memcpy(snapshot,cairo_image_surface_get_data(canvas),bytes);
        frame->touch_scrolling=false;
        settle(frame); cairo_surface_flush(canvas);
        current=cairo_image_surface_get_data(canvas);
        for (y=148;y<410;y++) for (x=0;x<960;x++)
            assert(image_pixel(snapshot,stride,x,y)==image_pixel(current,stride,x,y));
    }
    app->selected_item=0;
    frame->selected_position=0;
    frame->touch_scrolling=false; frame->list_scroll=0;
    free(snapshot);
}

int main(int argc,char **argv) {
    static VpApp app,before;
    static VpDownloadQueue queue;
    static VpPlatformGroup groups[64];
    static size_t visible[12];
    static VpStoreList stores_preview;
    VpUiFonts typefaces;
    VpUiFrame frame={0};
    vita2d_texture *covers[10]={0};
    cairo_surface_t *canvas=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,960,544);
    const char *slugs[]={"arcade","dreamcast","gba","nds","gamecube","psx","psp","3ds","ps2","snes","genesis","wii"};
    const char *titles[]={"Bloody Roar II","Castlevania: Symphony of the Night","Crash Bandicoot","Gran Turismo","Metal Gear Solid",
        "Resident Evil","Silent Hill","Dino Crisis","Tomb Raider","Ridge Racer","A game with a very long title and accents: aventura fantástica","Another game"};
    const char *cases[]={"platforms","carousel","list","grid","settings","integrations","downloads","downloads-empty","romm","about","about-disconnected","about-never-synced","store","empty","last-page","platforms-arcade","platforms-gba","platforms-last","appearance-dark","appearance-violet","appearance-waves","appearance-light-blue","appearance-text-dark",
        "steamgrid-unconfigured","steamgrid-connected","steamgrid-invalid-key","steamgrid-progress","image-service-connected","image-service-unreachable",
        "stores-populated","stores-scrolled"};
    size_t c,i;
    cr=cairo_create(canvas); assert(!FT_Init_FreeType(&freetype)); assert(vp_ui_fonts_load(&typefaces));
    assert(vp_ui_backdrop_init());
    vp_app_init(&app);
    assert(vp_theme_load(&app.theme,"name=VitaShelf Launcher Blueglass\nbackground=#354b7c\nsurface=#8da9e6\naccent=#4f9fff\ntext=#fafcff\nmuted=#ccdff9\n"));
    for (i=0;i<12;i++) {
        VpItem item={0};
        (void)snprintf(item.id,sizeof(item.id),"romm:%u",(unsigned)i);
        (void)snprintf(item.title,sizeof(item.title),"%s",titles[i]);
        (void)snprintf(item.platform,sizeof(item.platform),"psx");
        (void)snprintf(item.platform_display,sizeof(item.platform_display),"PlayStation");
        (void)snprintf(item.description,sizeof(item.description),"Bloody Roar is back with this sequel. Among the new and improved features are several new characters, new stages and enhanced 3D graphics.");
        item.source=i<6?VP_SOURCE_ROMM:VP_SOURCE_LOCAL;
        item.installed=i%2==0; item.favorite=i==0; vp_catalog_add(&app.catalog,&item); visible[i]=i;
    }
    for (i=0;i<12;i++) {
        (void)snprintf(groups[i].platform,sizeof(groups[i].platform),"%s",slugs[i]);
        (void)snprintf(groups[i].display,sizeof(groups[i].display),"%s",slugs[i]); groups[i].count=8;
    }
    stores_preview.count=8;
    for (i=0;i<stores_preview.count;i++) {
        stores_preview.items[i].catalog_index=i;
        stores_preview.items[i].definition=vp_known_store(i);
    }
    queue.count=6;
    for (i=0;i<queue.count;i++) { queue.entries[i].item=app.catalog.items[i]; queue.entries[i].state=(VpDownloadState)(i%6); queue.entries[i].percent=(unsigned)i*20; }
    frame.app=&app; frame.font=&typefaces; frame.groups=groups; frame.group_count=12;
    frame.visible=visible; frame.visible_count=12; frame.downloads=&queue;
    frame.active_theme="default"; frame.romm_url="https://romm.example.test"; frame.pair_code="";
    frame.preferences=(VpUiPreferences)VP_UI_PREFERENCES_DEFAULT;
    frame.app_version="01.00"; frame.romm_catalog_available=true;
    (void)snprintf(frame.romm_last_sync,sizeof(frame.romm_last_sync),"21/11/2026 18:24");
    frame.storage_free=12ULL*1073741824; frame.storage_total=32ULL*1073741824;
    (void)snprintf(frame.date,sizeof(frame.date),"19 Nov"); (void)snprintf(frame.time,sizeof(frame.time),"18:24");
    frame.battery_percent=92;
    frame.can_add_platform=true;
    if (argc>2) for (i=0;i<10;i++) {
        char path[1024]; (void)snprintf(path,sizeof(path),"%s/%u.png",argv[2],(unsigned)i);
        covers[i]=vita2d_load_PNG_file(path);
    }
    {
        char long_text[1600]; memset(long_text,'W',sizeof(long_text)-1); long_text[sizeof(long_text)-1]='\0';
        vp_ui_text(&typefaces,VP_TYPE_HERO_TITLE,false,10,40,108,0xffffffffu,long_text);
        assert(vita2d_font_text_width(typefaces.weights[3],26,last_text)<=108 && strstr(last_text,"..."));
        vp_ui_text(&typefaces,VP_TYPE_GRID_TITLE,false,0,40,1,0xffffffffu,"é日本語"); assert(!last_text[0]);
        vp_ui_text(&typefaces,VP_TYPE_GRID_TITLE,false,0,40,90,0xffffffffu,"Pokémon — edición fantástica");
        assert(vp_ui_text_width(&typefaces,VP_TYPE_GRID_TITLE,false,last_text)<=90);
        vp_ui_text(&typefaces,VP_TYPE_GRID_TITLE,false,0,40,400,0xffffffffu,"A truncated UTF-8 title \xc3");
        assert(strstr(last_text,"...")!=NULL);
        vp_ui_text(&typefaces,VP_TYPE_GRID_TITLE,false,0,40,400,0xffffffffu,"A title\nwith an unexpected line break");
        assert(strchr(last_text,'\n')==NULL);
    }
    /* Cold library entry must show a glyph before visiting Settings, including
     * an identifiable fallback when the information PNG cannot be loaded. */
    app.library_level=VP_LEVEL_ROMS;
    for (int absent=0;absent<2;absent++) for (int view=0;view<3;view++) {
        VpUiRect card,button,anchor;
        vp_ui_shutdown(); information_texture=NULL;
        assert(vp_ui_backdrop_init());
        unavailable_asset=absent?"ui_info.png":NULL;
        app.active_view=(VpView)view;
        settle(&frame);
        card=view==VP_VIEW_GRID?vp_ui_scrolled_grid_tile(0,0):
            view==VP_VIEW_LIST?(VpUiRect){382,160,212,262}:vp_ui_carousel_tile(0);
        button=vp_ui_information_icon(card);
        assert(vp_ui_touch_information(button.x+button.w/2,button.y+button.h/2,&anchor)==0);
        if (!absent) assert(information_texture && information_draws>0);
        else {
            cairo_surface_flush(canvas);
            assert(!information_texture && brightness(image_pixel(cairo_image_surface_get_data(canvas),
                cairo_image_surface_get_stride(canvas),button.x+button.w/2,button.y+13))>650);
        }
    }
    vp_ui_shutdown(); information_texture=NULL; unavailable_asset=NULL;
    assert(vp_ui_backdrop_init());
    app.active_view=VP_VIEW_GRID;
    app.library_level=VP_LEVEL_PLATFORMS;
    check_favorites_icon(&frame,&app,canvas,argc>1?argv[1]:NULL);
    check_library_controls(&frame,&app,canvas,argc>1?argv[1]:NULL);
    for (c=0;c<sizeof(cases)/sizeof(cases[0]);c++) {
        app.active_screen=VP_SCREEN_LIBRARY; app.library_level=VP_LEVEL_PLATFORMS; app.selected_platform=5; app.selected_item=0;
        frame.group_count=12; frame.visible_count=12; frame.settings_detail=false; frame.settings_integration_open=false; queue.count=6;
        frame.romm_catalog_available=true;
        frame.grid_scroll=0;
        frame.settings_integration=VP_INTEGRATION_ROMM;
        frame.sync=(VpUiSyncStatus){0};
        if (c>=1 && c<=3) { app.library_level=VP_LEVEL_ROMS; app.active_view=c==1?VP_VIEW_CAROUSEL:(c==2?VP_VIEW_LIST:VP_VIEW_GRID); }
        if (c>=4 && c<=11) {
            app.active_screen=VP_SCREEN_SETTINGS; frame.settings_detail=c!=4;
            frame.settings_section=c>=9?VP_SETTINGS_ABOUT:(c==6 || c==7?VP_SETTINGS_DOWNLOADS:VP_SETTINGS_INTEGRATIONS);
            frame.settings_integration_open=c==8;
        }
        if (c==7) queue.count=0;
        if (c==11) frame.romm_catalog_available=false;
        if (c==12) app.active_screen=VP_SCREEN_STORES;
        if (c==13) frame.group_count=0;
        if (c==14) { app.library_level=VP_LEVEL_ROMS; app.active_view=VP_VIEW_GRID; app.selected_item=11; frame.grid_scroll=1; }
        if (c>=15) app.selected_platform=c==15?0:(c==16?2:11);
        if (c>=18 && c<=21) {
            app.active_screen=VP_SCREEN_SETTINGS; frame.settings_detail=true;
            frame.settings_section=VP_SETTINGS_APPEARANCE; frame.settings_field=(int)c-18;
            frame.preferences.wallpaper=(int)c-18; frame.preferences.animated=c!=21;
            if (c==21) frame.settings_field=VP_UI_APPEARANCE_MOTION_SLOT;
        }
        if (c==22) {
            app.active_screen=VP_SCREEN_SETTINGS; frame.settings_detail=true;
            frame.settings_section=VP_SETTINGS_APPEARANCE; frame.settings_field=VP_UI_APPEARANCE_TEXT_COLOR_SLOT;
            frame.preferences.wallpaper=3; frame.preferences.text_color=VP_UI_TEXT_COLOR_DARK; frame.preferences.animated=true;
        }
        if (c>=23 && c<=28) {
            app.active_screen=VP_SCREEN_SETTINGS; frame.settings_detail=true;
            frame.settings_section=VP_SETTINGS_INTEGRATIONS; frame.settings_integration_open=true;
            frame.settings_integration=c>=27?VP_INTEGRATION_IMAGES:VP_INTEGRATION_STEAMGRID;
            frame.settings_field=1; frame.steamgrid_configured=c!=23;
            frame.steamgrid_state=c==23?VP_CONNECTION_UNCONFIGURED:(c==25?VP_CONNECTION_INVALID_KEY:VP_CONNECTION_CONNECTED);
            frame.image_service_host="https://images.example.test/image";
            frame.image_service_state=c==28?VP_CONNECTION_UNREACHABLE:VP_CONNECTION_CONNECTED;
            if (c==26) frame.sync=(VpUiSyncStatus){.state=VP_SYNC_RUNNING,.operation=VP_SYNC_STEAMGRID,
                .stage=VP_SYNC_PROCESSING,.processed=3,.total=8,.ready=2,.missing=1};
        }
        (void)snprintf(app.active_platform,sizeof(app.active_platform),"psx");
        if (c>=29) {
            app.active_screen=VP_SCREEN_STORES;
            frame.stores=&stores_preview;
            frame.store_selection=c==30?7:0;
            frame.store_scroll=c==30?2.f:0.f;
        }
        frame.romm_state=c==10?VP_ROMM_UNCONFIGURED:VP_ROMM_CONNECTED;
        for (i=0;i<VP_UI_GRID_WINDOW;i++) frame.covers[i]=covers[i%10];
        frame.selected_cover=covers[app.selected_item%10];
        if (app.active_view==VP_VIEW_CAROUSEL)
            for (i=0;i<2*VP_UI_CAROUSEL_REACH+1;i++) frame.covers[i]=covers[i%10];
        checking_favorites=c>=1 && c<=3;
        before=app; settle(&frame); assert(!memcmp(&app,&before,sizeof(app)));
        if (checking_favorites) assert(favorite_card_draws==1);
        checking_favorites=false;
        if (c==4) {
            const char *integrations=strstr(frame_text,"Integraciones\n"),*downloads=strstr(frame_text,"Descargas\n"),*about=strstr(frame_text,"Acerca de\n");
            assert(integrations && downloads && about && integrations<downloads && downloads<about);
            assert(!strstr(frame_text,"General\n") && !strstr(frame_text,"Interfaz\n") && !strstr(frame_text,"Almacenamiento\n"));
        }
        if (c==5) assert(strstr(frame_text,"RomM\n") && strstr(frame_text,"SteamGridDB\n") && strstr(frame_text,"Image Service\n") && !strstr(frame_text,"Pair code\n"));
        if (c==8) assert(strstr(frame_text,"URL del servidor\n") && strstr(frame_text,"Pair code\n") && strstr(frame_text,"Guardar\n"));
        if (c==7) assert(strstr(frame_text,"Todo al día\n"));
        if (c>=18 && c<=22) {
            for (i=0;i<VP_UI_WALLPAPER_COUNT;i++) assert(strstr(frame_text,vp_ui_wallpaper((int)i)->label));
            assert(strstr(frame_text,"Color de texto\n"));
            assert(strstr(frame_text,"Fondo animado\n"));
            assert(strstr(frame_text,c==21?"Desactivado\n":"Activado\n"));
            assert(strstr(frame_text,c==22?"Oscuro\n":"Blanco\n"));
            assert(strstr(frame_text,c==21?"Activar / Desactivar\n":c==22?"Cambiar color\n":"Aplicar fondo\n"));
        }
        if (c>=23 && c<=28) {
            assert(strstr(frame_text,"Probar conexión\n") && !strstr(frame_text,"Guardar\n"));
            if (c<27) assert(strstr(frame_text,"API key\n") && strstr(frame_text,"Sincronizar carátulas\n") && !strstr(frame_text,"Host\n"));
            else assert(strstr(frame_text,"Host\n") && !strstr(frame_text,"API key\n") && !strstr(frame_text,"Sincronizar carátulas\n"));
            if (c==25) assert(strstr(frame_text,"API key inválida"));
            if (c==26) assert(strstr(frame_text,"37% (3/8)") && strstr(frame_text,"1 sin coincidencia"));
            if (c==28) assert(strstr(frame_text,"No se pudo conectar"));
        }
        if (c>=29) {
            assert(strstr(frame_text,"8 tiendas instaladas\n"));
            assert(strstr(frame_text,c==30?"8 / 8\n":"1 / 8\n"));
            if (c==29) assert(strstr(frame_text,"PS Vita Alive\n") && !strstr(frame_text,"VPKMirror\n"));
            else assert(!strstr(frame_text,"PS Vita Alive\n") && strstr(frame_text,"VPKMirror\n"));
        }
        if (c>=9 && c<=11) {
            assert(strstr(frame_text,"VitaShelf Launcher · 01.00\n"));
            assert(strstr(frame_text,"Libre: 12.0 GiB / 32.0 GiB\n"));
            assert(strstr(frame_text,"Descargas: ux0:data/vitashelflauncher/downloads/\n"));
            assert(strstr(frame_text,"Imágenes: ux0:data/vitashelflauncher/cache/covers/\n"));
            assert(strstr(frame_text,"PSP ISO: ux0:pspemu/ISO/\n"));
            if (c==10) assert(!strstr(frame_text,"Servidor:") && !strstr(frame_text,"Catálogo:") && !strstr(frame_text,"Última sincronización:"));
            else {
                assert(strstr(frame_text,"Servidor: romm.example.test\n"));
                if (c==11) {
                    assert(strstr(frame_text,"Catálogo: Sin sincronizar\n"));
                    assert(strstr(frame_text,"Última sincronización: Sin datos\n"));
                } else {
                    assert(strstr(frame_text,"Catálogo: 6 juegos\n"));
                    assert(strstr(frame_text,"Última sincronización: 21/11/2026 18:24\n"));
                }
            }
        }
        if (argc>1) { char path[1024]; (void)snprintf(path,sizeof(path),"%s/%s.png",argv[1],cases[c]); assert(!cairo_surface_write_to_png(canvas,path)); }
    }
    check_hidden_cards(&frame,&app,canvas,argc>1?argv[1]:NULL);
    check_savestate_modal(&frame,canvas,argc>1?argv[1]:NULL);
    check_carousel_motion(&frame,&app,canvas,argc>1?argv[1]:NULL);
    check_touch_scroll(&frame,&app,canvas);
    check_console_material(&frame,&app,canvas,argc>1?argv[1]:NULL);
    vp_ui_shutdown();
    unavailable_asset="console_focus.png";
    check_console_material(&frame,&app,canvas,NULL); vp_ui_shutdown();
    unavailable_asset="console_surface.png";
    check_console_material(&frame,&app,canvas,NULL); vp_ui_shutdown();
    unavailable_asset=NULL; missing=true;
    check_console_material(&frame,&app,canvas,argc>1?argv[1]:NULL); vp_ui_shutdown();
    for (i=0;i<10;i++) if (covers[i]) vita2d_free_texture(covers[i]);
    vp_ui_fonts_free(&typefaces);
    assert(!textures && !fonts && drawn>0);
    cairo_destroy(cr); cairo_surface_destroy(canvas); FT_Done_FreeType(freetype);
    puts("Blueglass renderer: 31 states, separate integrations, masked keys, progress, wallpapers, carousel motion, console materials, Inter metrics and cleanup passed");
    return 0;
}
