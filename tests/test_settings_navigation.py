"""Exercise the Vita controller handler with host queues and isolated UI stubs."""
import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


class SettingsNavigationTests(unittest.TestCase):
    def test_first_run_gate_persists_choice_and_blocks_other_input(self):
        source = (ROOT / "src/vita/main.c").read_text()

        def body(signature):
            start = source.index(signature)
            return source[start:source.index("\n}", start) + 2]

        prefix = r'''
#include "vitashelflauncher.h"
#include "ui_presentation.h"
#include "integrations.h"
#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum { SCE_CTRL_UP=1, SCE_CTRL_DOWN=2, SCE_CTRL_CROSS=4, SCE_CTRL_START=64,
       VP_UI_SOUND_NAVIGATION, VP_UI_SOUND_ENTER };
#define VP_CONFIG_PATH "config.ini"
static VpApp app;
static VpRommConfig romm_config;
static VpHomebrewConfig homebrew_config;
static VpLaunchConfig launch_config;
static char retroarch_root[512]="ux0:data/retroarch";
static char dsvita_root[512]="ux0:data/dsvita",azahar_root[512]="ux0:data/azahar";
static char steamgrid_api_key[VP_TEXT];
static char active_theme[VP_TEXT]="default";
static VpUiPreferences ui_preferences=VP_UI_PREFERENCES_DEFAULT;
static bool language_selector_active = true;
static bool language_selector_error = false;
static int language_selector_option;
static bool save_ok=true;
static int saves,enter_sounds;
static void vp_ui_audio_play(int sound) { if (sound==VP_UI_SOUND_ENTER) enter_sounds++; }
static void load_theme_file(VpApp *value,const char *path) { (void)path; value->active_view=VP_VIEW_GRID; }
static int sceIoRename(const char *from,const char *to) { return rename(from,to); }
static bool save_romm_config(void) {
    FILE *file=fopen(VP_CONFIG_PATH ".tmp","w");
    saves++;
    if (file==NULL || !save_ok) { if (file) (void)fclose(file); return false; }
    (void)fprintf(file,"language=%s\n",vp_language_code(vp_language_current()));
    (void)fclose(file);
    return sceIoRename(VP_CONFIG_PATH ".tmp",VP_CONFIG_PATH)==0;
}
'''
        suffix = r'''
int main(void) {
    FILE *file=fopen(VP_CONFIG_PATH,"w");
    char saved[4096];
    size_t length;
    assert(file);
    fputs("romm_url=\nromm_token=\nlanguage=zz\n",file);
    assert(!fclose(file));
    vp_launch_config_init(&launch_config);
    vp_language_set(VP_LANG_EN);
    load_providers(&app);
    assert(vp_language_current()==VP_LANG_NONE);
    assert(language_selector_active);
    assert(language_selector_option==0 && !language_selector_error);
    assert(handle_language_selector_input(&app,SCE_CTRL_START));
    assert(language_selector_option==0 && saves==0 && enter_sounds==0);
    assert(handle_language_selector_input(&app,SCE_CTRL_DOWN));
    assert(language_selector_option==1);
    assert(handle_language_selector_input(&app,SCE_CTRL_UP));
    assert(language_selector_option==0);
    save_ok=false;
    assert(handle_language_selector_input(&app,SCE_CTRL_CROSS));
    assert(language_selector_active && language_selector_error);
    assert(vp_language_current()==VP_LANG_NONE && saves==1 && enter_sounds==0);
    save_ok=true;
    assert(handle_language_selector_input(&app,SCE_CTRL_CROSS));
    assert(!language_selector_active && !language_selector_error);
    assert(vp_language_current()==VP_LANG_ES && saves==2 && enter_sounds==1);
    file=fopen(VP_CONFIG_PATH,"r"); assert(file);
    length=fread(saved,1,sizeof(saved)-1,file); fclose(file);
    saved[length]='\0';
    assert(strstr(saved,"language=es\n"));
    assert(!handle_language_selector_input(&app,SCE_CTRL_CROSS));
    assert(saves==2 && enter_sounds==1);
    puts("First-run language gate, failure retry and persisted choice: PASS");
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-language-gate-") as temporary:
            probe = pathlib.Path(temporary) / "gate"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Iinclude", "-Isrc/vita",
                 "-x", "c", "-", "src/core/vitashelflauncher.c", "src/vita/ui_presentation.c",
                 "src/core/i18n.c", "src/core/integrations.c", "-lm", "-o", str(probe)],
                 cwd=ROOT, input=prefix + body("static void trim(") + body("static void load_providers(")
                 + body("static bool handle_language_selector_input(")
                 + suffix, text=True, check=True,
            )
            subprocess.run([str(probe)], cwd=temporary, check=True, timeout=5)

    def test_integration_input_saves_immediately_and_rolls_back(self):
        source = (ROOT / "src/vita/main.c").read_text()

        def body(signature):
            start = source.index(signature)
            return source[start:source.index("\n}", start) + 2]

        prefix = r'''
#include "vitashelflauncher.h"
#include "integrations.h"
#include "ui_presentation.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint16_t SceWChar16;
typedef struct { int button; } SceImeDialogResult;
enum { SCE_COMMON_DIALOG_STATUS_FINISHED=1, SCE_IME_DIALOG_BUTTON_ENTER=1 };
static bool settings_ime_active,save_ok=true,romm_check_pending;
static int settings_integration,settings_field,saves;
static unsigned long integration_revision;
static SceWChar16 settings_ime_buffer[VP_URL];
static char steamgrid_api_key[VP_TEXT],romm_pair_code[VP_TEXT];
static VpRommConfig romm_config;
static VpRommConnection romm_connection;
static VpConnectionState steamgrid_state,image_service_state;
static bool save_romm_config(void) { saves++; return save_ok; }
static int sceImeDialogGetStatus(void) { return SCE_COMMON_DIALOG_STATUS_FINISHED; }
static int sceImeDialogGetResult(SceImeDialogResult *result) { result->button=SCE_IME_DIALOG_BUTTON_ENTER; return 0; }
static int sceImeDialogTerm(void) { return 0; }
static void show_notification(VpApp *app,const char *format,...) { (void)app;(void)format; }
'''
        suffix = r'''
static void enter(VpApp *app,const char *value) {
    size_t i;
    for (i=0;value[i];i++) settings_ime_buffer[i]=(unsigned char)value[i];
    settings_ime_buffer[i]=0; settings_ime_active=true;
    settings_finish_ime(app);
    assert(!settings_ime_active && !settings_ime_buffer[0]);
}
int main(void) {
    static VpApp app;
    settings_integration=VP_INTEGRATION_STEAMGRID;
    enter(&app,"first-key");
    assert(!strcmp(steamgrid_api_key,"first-key") && saves==1 && integration_revision==1);
    assert(steamgrid_state==VP_CONNECTION_NOT_CHECKED);
    save_ok=false;
    enter(&app,"replacement-key");
    assert(!strcmp(steamgrid_api_key,"first-key") && saves==2 && integration_revision==1);
    save_ok=true;
    settings_integration=VP_INTEGRATION_IMAGES;
    enter(&app,"images.example:8090");
    assert(!strcmp(romm_config.image_proxy_url,"http://images.example:8090/image") && saves==3);
    enter(&app,"file:///tmp/image");
    assert(!strcmp(romm_config.image_proxy_url,"http://images.example:8090/image") && saves==3);
    enter(&app,"https://images.example/prefix/");
    assert(!strcmp(romm_config.image_proxy_url,"https://images.example/prefix/image") && saves==4);
    settings_integration=VP_INTEGRATION_STEAMGRID;
    enter(&app,"");
    assert(!steamgrid_api_key[0] && steamgrid_state==VP_CONNECTION_UNCONFIGURED && saves==5);
    puts("Independent integration input, host normalization, immediate save and rollback: PASS");
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-integration-input-") as temporary:
            probe = pathlib.Path(temporary) / "input"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Iinclude", "-Isrc/vita",
                 "-x", "c", "-", "src/core/vitashelflauncher.c", "src/core/integrations.c", "-o", str(probe)],
                cwd=ROOT, input=prefix + body("static void trim(") + body("static void settings_wide_to_text(")
                + body("static void settings_finish_ime(") + suffix, text=True, check=True,
            )
            subprocess.run([str(probe)], check=True, timeout=5)

    def test_romm_setup_preserves_image_service_and_persistence(self):
        source = (ROOT / "src/vita/main.c").read_text()

        def body(signature):
            start = source.index(signature)
            return source[start:source.index("\n}", start) + 2]

        globals_start = source.index("static char image_install_id[")
        globals_end = source.index("static bool image_check_pending;", globals_start)
        prefix = r'''
#include "vitashelflauncher.h"
#include "integrations.h"
#include "ui_presentation.h"
#include "i18n.h"
#include "image_service_auth.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define VP_CONFIG_PATH "config.ini"
typedef uint16_t SceWChar16;
typedef struct { int button; } SceImeDialogResult;
enum { SCE_COMMON_DIALOG_STATUS_FINISHED=1, SCE_IME_DIALOG_BUTTON_ENTER=1 };
static VpApp app;
static VpRommConfig romm_config;
static VpRommConnection romm_connection;
static VpHomebrewConfig homebrew_config;
static VpLaunchConfig launch_config;
static VpUiPreferences ui_preferences=VP_UI_PREFERENCES_DEFAULT;
static VpConnectionState steamgrid_state,image_service_state;
static char active_theme[VP_TEXT]="default",steamgrid_api_key[VP_TEXT],romm_pair_code[VP_TEXT];
static char retroarch_root[512]="ux0:data/retroarch";
static char dsvita_root[512]="ux0:data/dsvita",azahar_root[512]="ux0:data/azahar";
static bool language_selector_active,language_selector_error,settings_ime_active,romm_check_pending;
static int settings_integration=VP_INTEGRATION_ROMM,settings_field;
static unsigned long integration_revision;
static SceWChar16 settings_ime_buffer[VP_URL];
static char session_url[VP_URL],notification[VP_TEXT];
static bool fail_rename;
static int ime_button=SCE_IME_DIALOG_BUTTON_ENTER;
static int sceIoMkdir(const char *path,int mode) { (void)path; (void)mode; return 0; }
static int sceIoRemove(const char *path) { return remove(path); }
static int sceIoRename(const char *from,const char *to) {
    if (fail_rename && !strcmp(from,VP_CONFIG_PATH ".tmp")) return -1;
    return rename(from,to);
}
static int sceImeDialogGetStatus(void) { return SCE_COMMON_DIALOG_STATUS_FINISHED; }
static int sceImeDialogGetResult(SceImeDialogResult *result) { result->button=ime_button; return 0; }
static int sceImeDialogTerm(void) { return 0; }
static void show_notification(VpApp *value,const char *format,...) {
    (void)value;
    (void)snprintf(notification,sizeof(notification),"%s",format);
}
static void load_theme_file(VpApp *value,const char *path) { (void)path; value->active_view=VP_VIEW_GRID; }
static bool vp_image_session_configure(const char *url,bool debug,bool tls12) {
    (void)debug; (void)tls12;
    (void)snprintf(session_url,sizeof(session_url),"%s",url?url:"");
    return url!=NULL;
}
'''
        suffix = r'''
static void enter_url(const char *url) {
    size_t i;
    for (i=0;url[i];i++) settings_ime_buffer[i]=(unsigned char)url[i];
    settings_ime_buffer[i]=0;
    settings_ime_active=true;
    settings_finish_ime(&app);
    assert(!settings_ime_active && !settings_ime_buffer[0]);
}
static uint64_t saved_hash(void) {
    FILE *file=fopen(VP_CONFIG_PATH,"rb"); assert(file);
    uint64_t hash=UINT64_C(14695981039346656037);
    int value;
    while ((value=fgetc(file))!=EOF) { hash^=(unsigned char)value; hash*=UINT64_C(1099511628211); }
    assert(!ferror(file) && !fclose(file));
    return hash;
}
static void reject_edit(int integration,const char *text,bool fail,int button,const char *notice) {
    uint64_t before=saved_hash();
    VpRommConfig config=romm_config;
    char previous_key[VP_TEXT],previous_session[VP_URL];
    unsigned long revision=integration_revision;
    VpConnectionState images=image_service_state,steamgrid=steamgrid_state;
    strcpy(previous_key,steamgrid_api_key); strcpy(previous_session,session_url);
    settings_integration=integration; fail_rename=fail; ime_button=button; notification[0]=0;
    enter_url(text);
    fail_rename=false; ime_button=SCE_IME_DIALOG_BUTTON_ENTER;
    assert(saved_hash()==before);
    assert(!strcmp(config.base_url,romm_config.base_url) && !strcmp(config.token,romm_config.token));
    assert(!strcmp(config.image_proxy_url,romm_config.image_proxy_url));
    assert(config.tls_debug==romm_config.tls_debug && config.tls12==romm_config.tls12 &&
           config.http_debug==romm_config.http_debug);
    assert(!strcmp(previous_key,steamgrid_api_key) && !strcmp(previous_session,session_url));
    assert(integration_revision==revision && images==image_service_state && steamgrid==steamgrid_state);
    assert(!strcmp(notification,notice));
}
int main(int argc,char **argv) {
    char expected_image[VP_URL],saved[4096],expected_line[VP_URL+32];
    assert(argc==3);
    if (strcmp(argv[1],"fresh")) {
        FILE *file=fopen(VP_CONFIG_PATH,"w"); assert(file);
        fprintf(file,"romm_url=%s\nimage_proxy_url=%s\nlanguage=en\n",
                !strcmp(argv[1],"legacy")?"http://old-romm.example:8080":"",argv[2]);
        assert(!fclose(file));
    }
    vp_launch_config_init(&launch_config);
    load_providers(&app);
    (void)snprintf(expected_image,sizeof(expected_image),"%s",
                   !strcmp(argv[1],"fresh") || !strcmp(argv[1],"saved-default")?
                   vp_image_auth_official_url():argv[2]);
    assert(!strcmp(romm_config.image_proxy_url,expected_image));
    /* First-run language selection can save the default before RomM setup. */
    if (!strcmp(argv[1],"saved-default")) assert(save_romm_config());
    for (int change=0;change<2;change++) {
        const char *url=change?"http://other-romm.example:8080":"http://romm.example:8080";
        strcpy(romm_config.token,"test-fixture");
        strcpy(romm_pair_code,"PAIR1234");
        image_service_state=VP_CONNECTION_CONNECTED;
        enter_url(url);
        assert(!strcmp(romm_config.base_url,url));
        assert(!strcmp(romm_config.image_proxy_url,expected_image));
        assert(!strcmp(session_url,expected_image));
        assert(!strcmp(romm_config.token,"test-fixture") && !romm_pair_code[0] && romm_check_pending);
        assert(romm_connection.state==VP_ROMM_CHECKING);
        assert(integration_revision==(expected_image[0]?0UL:(unsigned long)(change+1)));
        assert(image_service_state==(expected_image[0]?VP_CONNECTION_CONNECTED:VP_CONNECTION_NOT_CHECKED));
        assert(save_romm_config());
        FILE *file=fopen(VP_CONFIG_PATH,"r"); assert(file);
        size_t length=fread(saved,1,sizeof(saved)-1,file); assert(!fclose(file));
        saved[length]=0;
        (void)snprintf(expected_line,sizeof(expected_line),"image_proxy_url=%s\n",expected_image);
        assert(strstr(saved,expected_line));
        memset(&romm_config,0,sizeof(romm_config));
        load_providers(&app);
        assert(!strcmp(romm_config.base_url,url));
        assert(!strcmp(romm_config.image_proxy_url,expected_image));
    }
    /* The shared auth-enabled handler must retain explicit edits and real save rollback. */
    const char *invalid="Valor inválido; usa un host HTTP(S) para Image Service";
    const char *failed="No se pudo guardar la configuración";
    reject_edit(VP_INTEGRATION_IMAGES,"https://replacement.example",true,1,failed);
    reject_edit(VP_INTEGRATION_IMAGES,"",true,1,failed);
    reject_edit(VP_INTEGRATION_IMAGES,"file:///tmp/image",false,1,invalid);
    reject_edit(VP_INTEGRATION_IMAGES,"https://cancelled.example",false,0,"");
    settings_integration=VP_INTEGRATION_IMAGES;
    enter_url(" images.example:8090/prefix/ ");
    assert(!strcmp(romm_config.image_proxy_url,"http://images.example:8090/prefix/image"));
    assert(!strcmp(session_url,romm_config.image_proxy_url));
    enter_url("");
    assert(!romm_config.image_proxy_url[0] && image_service_state==VP_CONNECTION_UNCONFIGURED);
    settings_integration=VP_INTEGRATION_STEAMGRID;
    enter_url(" first-key ");
    assert(!strcmp(steamgrid_api_key,"first-key") && steamgrid_state==VP_CONNECTION_NOT_CHECKED);
    reject_edit(VP_INTEGRATION_STEAMGRID,"replacement-key",true,1,failed);
    reject_edit(VP_INTEGRATION_STEAMGRID,"bad\nkey",false,1,invalid);
    settings_integration=VP_INTEGRATION_STEAMGRID;
    enter_url("");
    assert(!steamgrid_api_key[0] && steamgrid_state==VP_CONNECTION_UNCONFIGURED);
    puts("RomM setup preserves the image endpoint in memory, session configuration and saved config: PASS");
    return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-romm-image-config-") as temporary:
            probe = pathlib.Path(temporary) / "setup"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/vitashelflauncher.c",
                 "src/core/integrations.c", "src/core/image_service_auth.c",
                 "src/vita/ui_presentation.c", "src/core/i18n.c", "-lm", "-o", str(probe)],
                cwd=ROOT, input=prefix + source[globals_start:globals_end] + body("static void trim(")
                + body("static void load_providers(") + body("static bool save_romm_config(")
                + body("static void settings_wide_to_text(") + body("static void settings_finish_ime(")
                + suffix, text=True, check=True,
            )
            for mode, image_url in (("fresh", ""), ("saved-default", ""),
                                    ("custom", "http://images.example:8090/image"), ("legacy", "")):
                with self.subTest(mode=mode):
                    scenario = pathlib.Path(temporary) / mode
                    scenario.mkdir()
                    subprocess.run([str(probe), mode, image_url], cwd=scenario, check=True, timeout=5)

    def test_appearance_round_trip_preserves_connections_and_failed_save(self):
        source = (ROOT / "src/vita/main.c").read_text()

        def body(signature):
            start = source.index(signature)
            return source[start:source.index("\n}", start) + 2]

        prefix = r'''
#include "vitashelflauncher.h"
#include "ui_presentation.h"
#include "integrations.h"
#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define VP_CONFIG_PATH "config.ini"
static VpRommConfig romm_config;
static VpHomebrewConfig homebrew_config;
static VpLaunchConfig launch_config;
static char retroarch_root[512]="ux0:data/retroarch";
static char dsvita_root[512]="ux0:data/dsvita",azahar_root[512]="ux0:data/azahar";
static char steamgrid_api_key[VP_TEXT];
static VpUiPreferences ui_preferences=VP_UI_PREFERENCES_DEFAULT;
static VpApp app;
static bool language_selector_active = true;
static bool language_selector_error = false;
static char active_theme[VP_TEXT]="default";
static void load_theme_file(VpApp *app,const char *path) { (void)path; app->active_view=VP_VIEW_GRID; }
static int sceIoMkdir(const char *path,int mode) { (void)path; (void)mode; return 0; }
static int sceIoRemove(const char *path) { return remove(path); }
static int sceIoRename(const char *from,const char *to) { return rename(from,to); }
'''
        suffix = r'''
int main(void) {
    char saved[4096],after[4096];
    FILE *file=fopen(VP_CONFIG_PATH,"w");
    assert(file);
    fputs("romm_url=http://127.0.0.1:1\nromm_token=test-fixture\n"
          "image_proxy_url=http://127.0.0.1:2/image\nhomebrew_catalog=http://127.0.0.1:3/catalog\n"
           "steamgriddb_api_key=steamgrid-fixture\nactive_theme=default\nactive_view=list\nlaunch_psx=RETROVITA:pcsx_rearmed\n"
             "launch_rom.42=RETROVITA:app0:/mame2000_libretro.self\n"
               "tls_debug=1\ntls12=0\nhttp_debug=1\nlanguage=en\nretroarch_root=uma0:data/retroarch\n"
               "dsvita_root=uma0:data/dsvita\nazahar_root=uma0:data/azahar\n",file);

    assert(!fclose(file));
    vp_launch_config_init(&launch_config);
    load_providers(&app);
    assert(romm_config.tls_debug && !romm_config.tls12 && romm_config.http_debug);
    assert(vp_language_current()==VP_LANG_EN);
    assert(app.active_view==VP_VIEW_LIST); /* user view wins over the theme default */
    assert(!strcmp(retroarch_root,"uma0:data/retroarch"));
    assert(!strcmp(dsvita_root,"uma0:data/dsvita") && !strcmp(azahar_root,"uma0:data/azahar"));
    assert(ui_preferences.wallpaper==0 && ui_preferences.text_color==VP_UI_TEXT_COLOR_WHITE && ui_preferences.animated);
    assert(vp_ui_preferences_set(&ui_preferences,"ui_wallpaper","violet"));
    assert(vp_ui_preferences_set(&ui_preferences,"ui_text_color","dark"));
    assert(vp_ui_preferences_set(&ui_preferences,"ui_wallpaper_animated","0"));
    vp_language_set(VP_LANG_ES);
    assert(save_romm_config());
    memset(steamgrid_api_key,0,sizeof(steamgrid_api_key));
    memset(&romm_config,0,sizeof(romm_config));
    memset(&homebrew_config,0,sizeof(homebrew_config));
    vp_launch_config_init(&launch_config);
    ui_preferences=(VpUiPreferences)VP_UI_PREFERENCES_DEFAULT;
    app.active_view=VP_VIEW_GRID;
    load_providers(&app);
    assert(vp_language_current()==VP_LANG_ES && !language_selector_active);
    assert(app.active_view==VP_VIEW_LIST);
    assert(ui_preferences.wallpaper==1 && ui_preferences.text_color==VP_UI_TEXT_COLOR_DARK && !ui_preferences.animated);
    assert(!strcmp(romm_config.token,"test-fixture"));
    assert(!strcmp(steamgrid_api_key,"steamgrid-fixture"));
    assert(!strcmp(retroarch_root,"uma0:data/retroarch"));
    assert(!strcmp(dsvita_root,"uma0:data/dsvita") && !strcmp(azahar_root,"uma0:data/azahar"));
    assert(!strcmp(romm_config.image_proxy_url,"http://127.0.0.1:2/image"));
    assert(!strcmp(homebrew_config.catalog_url,"http://127.0.0.1:3/catalog"));
    const VpLaunchProfile *profile=vp_launch_config_find(&launch_config,"psx");
    assert(profile && !strcmp(profile->titleid,"RETROVITA") && !strcmp(profile->core,"pcsx_rearmed"));
    profile=vp_launch_config_find(&launch_config,"rom.42");
    assert(profile && !strcmp(profile->titleid,"RETROVITA") &&
           !strcmp(profile->core,"app0:/mame2000_libretro.self"));
    app.active_view=VP_VIEW_CAROUSEL;
    assert(save_romm_config()); /* RomM saves keep the appearance selection. */
    file=fopen(VP_CONFIG_PATH,"r"); assert(file);
    size_t length=fread(saved,1,sizeof(saved)-1,file); fclose(file);
    saved[length]='\0';
    assert(strstr(saved,"active_view=carousel\n"));
    assert(strstr(saved,"launch_rom.42=RETROVITA:app0:/mame2000_libretro.self\n"));
    assert(strstr(saved,"tls_debug=1\n"));
    assert(strstr(saved,"tls12=0\n"));
    assert(strstr(saved,"http_debug=1\n"));
    assert(strstr(saved,"language=es\n"));
    assert(strstr(saved,"ui_wallpaper=violet\n"));
    assert(strstr(saved,"ui_text_color=dark\n"));
    assert(!symlink("/dev/full",VP_CONFIG_PATH ".tmp"));
    assert(!save_romm_config());
    file=fopen(VP_CONFIG_PATH,"r"); assert(file);
    assert(fread(after,1,sizeof(after),file)==length); fclose(file);
    assert(!memcmp(saved,after,length));
    assert(access(VP_CONFIG_PATH ".tmp",F_OK)!=0);
    assert(!rename(VP_CONFIG_PATH,VP_CONFIG_PATH ".bak")); /* interrupted save leaves no config */
    memset(&romm_config,0,sizeof(romm_config));
    vp_launch_config_init(&launch_config);
    load_providers(&app);
    assert(!strcmp(romm_config.token,"test-fixture"));
    assert(app.active_view==VP_VIEW_CAROUSEL && ui_preferences.wallpaper==1 && ui_preferences.text_color==VP_UI_TEXT_COLOR_DARK);
    assert(romm_config.tls_debug && !romm_config.tls12);
    assert(access(VP_CONFIG_PATH ".bak",F_OK)!=0);
    file=fopen(VP_CONFIG_PATH,"w"); assert(file);
    fputs("active_theme=default\nlanguage=zz\n",file); assert(!fclose(file));
    vp_language_set(VP_LANG_EN);
    load_providers(&app);
    assert(!romm_config.tls_debug && !romm_config.tls12);
    assert(vp_language_current()==VP_LANG_NONE && language_selector_active);
    for (int debug=0; debug<2; debug++) for (int tls12=0; tls12<2; tls12++) {
        file=fopen(VP_CONFIG_PATH,"w"); assert(file);
        fprintf(file,"tls_debug = %d\ntls12 = %d\n",debug,tls12); assert(!fclose(file));
        load_providers(&app);
        assert(romm_config.tls_debug==debug && romm_config.tls12==tls12);
        assert(save_romm_config());
        romm_config.tls_debug=false; romm_config.tls12=false;
        load_providers(&app);
        assert(romm_config.tls_debug==debug && romm_config.tls12==tls12);
    }
    file=fopen(VP_CONFIG_PATH,"w"); assert(file);
    fputs("tls_debug=yes\ntls12=2\nhttp_debug=yes\n",file); assert(!fclose(file));
    load_providers(&app);
    assert(!romm_config.tls_debug && !romm_config.tls12 && !romm_config.http_debug);
    romm_config.tls_debug=true; romm_config.tls12=true;
    assert(!remove(VP_CONFIG_PATH));
    load_providers(&app);
    assert(!romm_config.tls_debug && !romm_config.tls12);
    puts("View and appearance persistence, backup recovery and failed-save recovery: PASS");
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-preferences-") as temporary:
            probe = pathlib.Path(temporary) / "preferences"
            subprocess.run(
                ["cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/vitashelflauncher.c",
                 "src/vita/ui_presentation.c", "src/core/integrations.c", "src/core/i18n.c", "-lm", "-o", str(probe)],
                cwd=ROOT, input=prefix + body("static void trim(") + body("static void load_providers(")
                + body("static bool save_romm_config(") + suffix, text=True, check=True,
            )
            subprocess.run([str(probe)], cwd=temporary, check=True, timeout=5)

    def test_sections_nested_romm_back_and_download_actions(self):
        source = (ROOT / "src/vita/main.c").read_text()
        start = source.index("static void handle_settings_input(")
        end = source.index("\ntypedef struct", start)
        handler = source[start:end]
        touch_start = source.index("static unsigned int touch_navigation_pressed(")
        touch = source[touch_start:source.index("\nstatic int touch_coordinate_x(", touch_start)]
        prefix = r'''
#include "vitashelflauncher.h"
#include "ui_presentation.h"
#include "vita_stores.h"
#include "i18n.h"
#include "savestate_sync.h"
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
enum { SCE_CTRL_UP=1, SCE_CTRL_DOWN=2, SCE_CTRL_CROSS=4, SCE_CTRL_CIRCLE=8,
       SCE_CTRL_SQUARE=16, SCE_CTRL_TRIANGLE=32, SCE_CTRL_LEFT=64, SCE_CTRL_RIGHT=128,
       SCE_CTRL_SELECT=256, SCE_CTRL_LTRIGGER=1024, SCE_CTRL_RTRIGGER=2048 };
enum { VP_UI_SOUND_NAVIGATION, VP_UI_SOUND_ENTER, VP_UI_SOUND_BACK, VP_UI_SOUND_TAB,
       VP_JOB_DOWNLOAD_ROM, VP_JOB_PAIR_AND_SYNC, VP_JOB_CHECK_STEAMGRID, VP_JOB_CHECK_IMAGES,
       VP_JOB_SYNC_PROVIDERS, VP_JOB_SYNC_COVERS, VP_JOB_SYNC_STEAMGRID };
static int settings_section, settings_field, checks, syncs;
static int settings_integration, last_job, artwork_syncs;
static size_t download_selection;
static bool settings_detail_active, settings_integration_active;
static bool settings_ime_active;
static VpApp app;
static size_t platform_group_count,visible_count_cache,visible_indexes[256];
static size_t list_start,grid_start;
static VpStoreList store_list;
static size_t store_selection, store_start;
static VpLibraryModal library_modal=VP_LIBRARY_MODAL_NONE;
static VpStateScreen state_screen;
static size_t library_modal_row;
enum { SCE_CTRL_START=8192 };
static size_t missing_count=1;
static size_t picker_first(void) { return library_modal_row/VP_PICKER_ROWS*VP_PICKER_ROWS; }
static float panel_progress=1.f;
static float library_modal_progress(void) { return panel_progress; }
static int library_modal_rows(void) {
    return library_modal==VP_LIBRARY_MODAL_NONE?0:
        library_modal==VP_LIBRARY_MODAL_CORES?(int)vp_arcade_core_count():VP_LIBRARY_ACTIONS_ROWS;
}
static VpUiConsoleMotion console_motion;
static int vp_ui_touch_platform(int x,int y) { return vp_ui_console_motion_touch(&console_motion,x,y); }
static bool information_open;
static size_t information_item;
static VpUiRect information_anchor;
static int vp_ui_touch_information(int x,int y,VpUiRect *anchor) {
    *anchor=(VpUiRect){556,166,32,32};
    return x>=556 && x<588 && y>=166 && y<198 ? 2 : -1;
}
static VpUiPreferences ui_preferences=VP_UI_PREFERENCES_DEFAULT;
static bool save_ok=true;
static int saves;
static char notice_text[VP_TEXT];
static bool language_selector_active;
static int language_selector_option;
static char romm_pair_code[VP_TEXT];
static VpRommConnection romm_connection;
static VpDownloadQueue download_queue;
static struct {
    pthread_mutex_t mutex;
    bool active, cancel_requested, pause_requested;
    int kind;
    VpItem item;
} background_job = {.mutex=PTHREAD_MUTEX_INITIALIZER};
static void vp_ui_audio_play(int sound) { (void)sound; }
static void refresh_catalog_view_cache(VpApp *value) { (void)value; }
static void request_romm_check(void) { checks++; }
#include "updater.h"
static VpUpdateView update;
static void vp_test_check(VpUpdateView *view) { view->checking=true; }
#define vp_update_check vp_test_check
static void show_notification(VpApp *app, const char *format, ...) {
    va_list args;
    (void)app;
    va_start(args,format);
    (void)vsnprintf(notice_text,sizeof(notice_text),format,args);
    va_end(args);
}
static const char *sync_job_title(int kind) { (void)kind; return "Sync"; }
static bool request_user_job(VpApp *app, int kind) {
    (void)app; (void)kind; last_job=kind; return true;
}
static bool start_next_download(void) { return false; }
static bool sync_romm_catalog(VpApp *app) { (void)app; syncs++; return true; }
static bool sync_cover_metadata(VpApp *app) { (void)app; return true; }
static bool sync_steamgrid_artwork(VpApp *app) { (void)app; artwork_syncs++; return true; }
static bool settings_start_ime(void) { return true; }
static bool save_romm_config(void) { saves++; return save_ok; }
static void request_romm_pairing(VpApp *app) { (void)app;last_job=VP_JOB_PAIR_AND_SYNC; }
'''
        suffix = r'''
int main(void) {
    language_selector_active=true;
    VpUiRect gate_option=vp_ui_language_selector_option(1);
    assert(touch_navigation_pressed(gate_option.x+1,gate_option.y+1)==SCE_CTRL_CROSS);
    assert(language_selector_option==1);
    assert(touch_navigation_pressed(gate_option.x,gate_option.y)==SCE_CTRL_CROSS);
    assert(touch_navigation_pressed(gate_option.x+gate_option.w-1,gate_option.y+gate_option.h-1)==SCE_CTRL_CROSS);
    assert(touch_navigation_pressed(gate_option.x+gate_option.w,gate_option.y)==0);
    assert(touch_navigation_pressed(gate_option.x,gate_option.y+gate_option.h)==0);
    assert(touch_navigation_pressed(800,gate_option.y+1)==0); /* old overflowing hitbox */
    assert(touch_navigation_pressed(100,200)==0); /* gate ignores unrelated taps */
    language_selector_active=false;
    app.active_screen=VP_SCREEN_SETTINGS;
    handle_settings_input(&app,SCE_CTRL_UP);
    assert(settings_section==VP_SETTINGS_INTEGRATIONS);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_detail_active && !settings_integration_active && checks==0);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==0);
    assert(settings_integration==VP_INTEGRATION_STEAMGRID);
    handle_settings_input(&app,SCE_CTRL_UP);
    handle_settings_input(&app,SCE_CTRL_TRIANGLE);
    assert(syncs==0 && !settings_integration_active);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_integration_active && checks==1);
    romm_connection.state=VP_ROMM_INVALID_TOKEN;
    strcpy(romm_pair_code,"PAIR1234");
    handle_settings_input(&app,SCE_CTRL_TRIANGLE);
    assert(last_job==VP_JOB_PAIR_AND_SYNC);
    romm_connection.state=VP_ROMM_CHECKING;
    handle_settings_input(&app,SCE_CTRL_TRIANGLE);
    assert(last_job==VP_JOB_PAIR_AND_SYNC && syncs==0);
    romm_pair_code[0]='\0';
    handle_settings_input(&app,SCE_CTRL_DOWN);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==2);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(syncs==1);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    assert(settings_detail_active && !settings_integration_active);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_integration_active && settings_integration==VP_INTEGRATION_STEAMGRID && last_job==VP_JOB_PAIR_AND_SYNC);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_field==1 && last_job==VP_JOB_CHECK_STEAMGRID);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(artwork_syncs==1 && settings_field==2);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==0);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_integration==VP_INTEGRATION_IMAGES && last_job==VP_JOB_CHECK_STEAMGRID);
    handle_settings_input(&app,SCE_CTRL_UP);
    assert(settings_field==1);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(last_job==VP_JOB_CHECK_IMAGES && checks==1);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    assert(!settings_detail_active);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_section==VP_SETTINGS_DOWNLOADS);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    download_queue.count=1;
    strcpy(download_queue.entries[0].item.id,"romm:1");
    download_queue.entries[0].state=VP_DOWNLOAD_PAUSED;
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(download_queue.entries[0].state==VP_DOWNLOAD_PENDING);
    handle_settings_input(&app,SCE_CTRL_SQUARE);
    assert(download_queue.count==0);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_section==VP_SETTINGS_APPEARANCE);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_detail_active && settings_field==0);
    handle_settings_input(&app,SCE_CTRL_RIGHT);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(ui_preferences.wallpaper==1 && saves==1);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==3);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(ui_preferences.wallpaper==3 && saves==2);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==VP_UI_APPEARANCE_TEXT_COLOR_SLOT);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(ui_preferences.text_color==VP_UI_TEXT_COLOR_LIGHT && saves==3);
    handle_settings_input(&app,SCE_CTRL_LEFT);
    assert(ui_preferences.text_color==VP_UI_TEXT_COLOR_WHITE && saves==4);
    save_ok=false;
    handle_settings_input(&app,SCE_CTRL_RIGHT);
    assert(ui_preferences.text_color==VP_UI_TEXT_COLOR_WHITE && saves==5);
    save_ok=true;
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==VP_UI_APPEARANCE_MOTION_SLOT);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(!ui_preferences.animated && saves==6);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==0);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_field==3);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_section==VP_SETTINGS_LANGUAGE);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(settings_detail_active && settings_field==0);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_field==1);
    save_ok=false;
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(vp_language_current()==VP_LANG_NONE && saves==7);
    assert(strstr(notice_text,"No se pudo guardar el idioma"));
    save_ok=true;
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(vp_language_current()==VP_LANG_EN && saves==8);
    VpUiRect language_option=vp_ui_language_option_rect(0);
    handle_settings_input(&app,touch_navigation_pressed(language_option.x+1,language_option.y+1));
    assert(settings_field==0 && vp_language_current()==VP_LANG_ES && saves==9);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_DOWN);
    assert(settings_section==VP_SETTINGS_ABOUT);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    handle_settings_input(&app,SCE_CTRL_TRIANGLE);
    assert(settings_detail_active && !settings_integration_active && syncs==1 && checks==1);
    assert(!update.checking);
    handle_settings_input(&app,SCE_CTRL_CROSS);
    assert(update.checking);
    update.checking=false;
    VpUiRect check=vp_ui_update_button();
    assert(!touch_navigation_pressed(check.x+check.w,check.y));
    handle_settings_input(&app,touch_navigation_pressed(check.x,check.y));
    assert(update.checking);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    assert(!settings_detail_active);
    app.active_screen=VP_SCREEN_SETTINGS;
    settings_section=VP_SETTINGS_INTEGRATIONS;
    handle_settings_input(&app,SCE_CTRL_CROSS);
    VpUiRect integration_row=vp_ui_settings_row(VP_INTEGRATION_STEAMGRID);
    handle_settings_input(&app,touch_navigation_pressed(integration_row.x+1,integration_row.y+1));
    assert(settings_integration==VP_INTEGRATION_STEAMGRID && settings_integration_active);
    assert(last_job==VP_JOB_CHECK_IMAGES); /* entering section must not auto-check */
    handle_settings_input(&app,touch_navigation_pressed(400,200));
    assert(settings_field==1 && last_job==VP_JOB_CHECK_STEAMGRID);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    integration_row=vp_ui_settings_row(VP_INTEGRATION_IMAGES);
    handle_settings_input(&app,touch_navigation_pressed(integration_row.x+1,integration_row.y+1));
    assert(settings_integration==VP_INTEGRATION_IMAGES && last_job==VP_JOB_CHECK_STEAMGRID);
    assert(touch_navigation_pressed(400,270)==0); /* no third row on the image page */
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    handle_settings_input(&app,SCE_CTRL_CIRCLE);
    VpUiRect row=vp_ui_settings_row(VP_SETTINGS_APPEARANCE);
    handle_settings_input(&app,touch_navigation_pressed(row.x+1,row.y+1));
    assert(settings_detail_active && settings_section==VP_SETTINGS_APPEARANCE);
    for (int i=0;i<VP_UI_WALLPAPER_COUNT;i++) {
        VpUiRect tile=vp_ui_wallpaper_tile((size_t)i);
        handle_settings_input(&app,touch_navigation_pressed(tile.x+1,tile.y+1));
        assert(ui_preferences.wallpaper==i && settings_field==i);
        assert(touch_navigation_pressed(tile.x+tile.w,tile.y)==0);
        assert(settings_field==i);
    }
    row=vp_ui_text_color_row();
    int text_color=ui_preferences.text_color;
    handle_settings_input(&app,touch_navigation_pressed(row.x+1,row.y+1));
    assert(ui_preferences.text_color==(text_color+1)%VP_UI_TEXT_COLOR_COUNT);
    row=vp_ui_wallpaper_motion_row();
    bool animated=ui_preferences.animated;
    handle_settings_input(&app,touch_navigation_pressed(row.x+1,row.y+1));
    assert(ui_preferences.animated!=animated);
    handle_settings_input(&app,touch_navigation_pressed(630,513));
    assert(!settings_detail_active);
    app.active_screen=VP_SCREEN_LIBRARY;
    app.library_level=VP_LEVEL_PLATFORMS;
    assert(touch_navigation_pressed(714,513)==SCE_CTRL_SELECT);
    assert(touch_navigation_pressed(760,513)==SCE_CTRL_SELECT);
    assert(touch_navigation_pressed(620,513)==SCE_CTRL_SQUARE);
    assert(touch_navigation_pressed(366,513)==SCE_CTRL_CROSS);
    assert(touch_navigation_pressed(850,513)==SCE_CTRL_CIRCLE);
    app.selected_platform=6; platform_group_count=12;
    vp_ui_console_motion_update(&console_motion,6,12,1000000,180);
    row=vp_ui_console_motion_tile(&console_motion,6);
    assert(touch_navigation_pressed(row.x+row.w/2,row.y)==SCE_CTRL_CROSS);
    row=vp_ui_console_motion_tile(&console_motion,8);
    assert(touch_navigation_pressed(row.x+row.w/2,row.y+row.h/2)==0);
    assert(app.selected_platform==8); /* animated hit returns an absolute index, not a slot */
    vp_ui_console_motion_update(&console_motion,8,12,1100000,180);
    vp_ui_console_motion_update(&console_motion,8,12,1190000,180);
    row=vp_ui_console_motion_tile(&console_motion,6);
    assert(touch_navigation_pressed(row.x+row.w/2,row.y+row.h/2)==0);
    assert(app.selected_platform==6);
    app.library_level=VP_LEVEL_ROMS; app.active_view=VP_VIEW_LIST;
    app.catalog.count=3; app.installation_armed=true;
    assert(touch_navigation_pressed(570,180)==0 && information_open && information_item==2);
    assert(!app.installation_armed && information_anchor.x==556);
    assert(touch_navigation_pressed(366,513)==0 && !information_open); /* consumes outside tap */
    assert(library_modal_progress()==1.f);
    assert(touch_navigation_pressed(366,513)==SCE_CTRL_CROSS); /* explicit bottom-bar action */
    assert(touch_navigation_pressed(490,513)==SCE_CTRL_TRIANGLE);
    assert(touch_navigation_pressed(575,513)==SCE_CTRL_SQUARE);
    assert(touch_navigation_pressed(714,513)==SCE_CTRL_SELECT);
    assert(touch_navigation_pressed(750,513)==SCE_CTRL_SELECT);
    assert(touch_navigation_pressed(810,513)==SCE_CTRL_CIRCLE);
    assert(touch_navigation_pressed(828,513)==SCE_CTRL_CIRCLE);
    assert(touch_navigation_pressed(905,513)==0);
    library_modal=VP_LIBRARY_MODAL_ACTIONS;
    for (int step=2;step<=4;step++) {
        panel_progress=(float)step/4;
        row=vp_ui_library_panel_row(1,panel_progress);
        assert(touch_navigation_pressed(row.x+4,row.y+4)==SCE_CTRL_CROSS);
        assert(library_modal_row==1);
    }
    row=vp_ui_library_panel(1.f);
    assert(touch_navigation_pressed(row.x+306,row.y+row.h-38)==SCE_CTRL_CIRCLE);
    library_modal=VP_LIBRARY_MODAL_NONE;
    visible_count_cache=8; list_start=5;
    for (size_t i=0;i<8;i++) visible_indexes[i]=20+i;
    app.selected_item=25;
    row=vp_ui_list_row(0);
    assert(touch_navigation_pressed(row.x+10,row.y+10)==0 && app.selected_item==25);
    row=vp_ui_list_row(1);
    assert(touch_navigation_pressed(row.x+10,row.y+10)==0 && app.selected_item==26);
    row=vp_ui_list_row(4);
    assert(touch_navigation_pressed(row.x+10,row.y+10)==0 && app.selected_item==26);
    app.active_view=VP_VIEW_GRID; visible_count_cache=12; grid_start=1;
    for (size_t i=0;i<12;i++) visible_indexes[i]=30+i;
    app.selected_item=35;
    row=vp_ui_tile(0);
    assert(touch_navigation_pressed(row.x+10,row.y+10)==0 && app.selected_item==35);
    row=vp_ui_tile(6);
    assert(touch_navigation_pressed(row.x+10,row.y+10)==0 && app.selected_item==41);
    app.active_view=VP_VIEW_CAROUSEL;
    assert(touch_navigation_pressed(480,250)==0); /* selected cover never activates */
    assert(touch_navigation_pressed(260,250)==SCE_CTRL_LEFT);
    assert(touch_navigation_pressed(650,250)==SCE_CTRL_RIGHT);
    row=vp_ui_tile(7);
    assert(touch_navigation_pressed(row.x+10,row.y+10)==0 && app.selected_item==41);
    puts("Settings controller/touch navigation, appearance, nested RomM and download actions: PASS");
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-settings-") as temporary:
            probe = pathlib.Path(temporary) / "navigation"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/vitashelflauncher.c",
                  "src/vita/ui_presentation.c", "src/vita/savestate_session.c", "src/core/savestates.c",
                  "src/core/i18n.c", "-lm", "-pthread", "-o", str(probe)],
                cwd=ROOT, input=prefix + handler + touch + suffix, text=True, check=True,
            )
            subprocess.run([str(probe)], check=True, timeout=5)

    def test_select_filters_from_platforms_and_roms(self):
        source = (ROOT / "src/vita/main.c").read_text()
        start = source.index("if (app.library_level != VP_LEVEL_ROMS)", source.index("int main(void)"))
        end = source.index("\n                if (pressed & SCE_CTRL_CIRCLE)", start)
        shortcuts = source[start:end]
        prefix = r'''
#include "vitashelflauncher.h"
#include "ui_presentation.h"
#include <assert.h>
#include <stdio.h>
enum { SCE_CTRL_TRIANGLE=32, SCE_CTRL_SQUARE=16, SCE_CTRL_SELECT=256, VP_UI_SOUND_ENTER=1 };
enum { SCE_CTRL_START=512 };
static size_t missing_count=1;
static VpApp app;
static unsigned int pressed;
static VpLibraryModal modal;
static size_t visible_count_cache=1;
static int saves;
static bool save_romm_config(void) { saves++; return true; }
static void show_notification(VpApp *value,const char *format,...) { (void)value; (void)format; }
static const char *library_platform_slug(void) {
    return app.library_level==VP_LEVEL_PLATFORMS ? "snes" : NULL;
}
static void open_library_modal(VpLibraryModal value) { modal=value; }
static void vp_ui_audio_play(int sound) { (void)sound; }
static void apply_shortcuts(void) {
'''
        suffix = r'''
}
int main(void) {
    vp_app_init(&app);
    VpView original=app.active_view;
    pressed=SCE_CTRL_START; apply_shortcuts();
    assert(modal==VP_LIBRARY_MODAL_ADD && pressed==0);
    missing_count=0; modal=VP_LIBRARY_MODAL_NONE;
    pressed=SCE_CTRL_START; apply_shortcuts();
    assert(modal==VP_LIBRARY_MODAL_NONE);
    pressed=SCE_CTRL_SELECT; apply_shortcuts();
    assert(modal==VP_LIBRARY_MODAL_FILTERS && pressed==0);
    assert(app.library_level==VP_LEVEL_PLATFORMS && app.active_view==original && saves==0);
    modal=VP_LIBRARY_MODAL_NONE;     pressed=SCE_CTRL_TRIANGLE; apply_shortcuts();
    assert(modal==VP_LIBRARY_MODAL_NONE && app.active_view==original && saves==0);
    pressed=SCE_CTRL_SQUARE; apply_shortcuts();
    assert(modal==VP_LIBRARY_MODAL_PLATFORM && pressed==0);
    app.library_level=VP_LEVEL_ROMS;
    pressed=SCE_CTRL_SELECT; apply_shortcuts();
    assert(modal==VP_LIBRARY_MODAL_FILTERS && pressed==0 && saves==0);
    pressed=SCE_CTRL_TRIANGLE; apply_shortcuts();
    assert(app.active_view!=original && saves==1);
    puts("Select opens shared filters at both library levels; Triangle remains ROM-only: PASS");
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-library-shortcuts-") as temporary:
            probe = pathlib.Path(temporary) / "shortcuts"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/vitashelflauncher.c", "-lm", "-o", str(probe)],
                cwd=ROOT, input=prefix + shortcuts + suffix, text=True, check=True,
            )
            subprocess.run([str(probe)], check=True, timeout=5)

    def test_triangle_view_change_saves_and_rolls_back(self):
        source = (ROOT / "src/vita/main.c").read_text()
        start = source.index("if (pressed & SCE_CTRL_TRIANGLE) {", source.index("int main(void)"))
        end = source.index("\n                if (pressed & SCE_CTRL_SELECT)", start)
        toggle = source[start:end]
        prefix = r'''
#include "vitashelflauncher.h"
#include <assert.h>
#include <stdio.h>
enum { SCE_CTRL_TRIANGLE=32 };
static VpApp app;
static unsigned int pressed;
static bool save_ok=true;
static int saves,notices;
static void show_notification(VpApp *value,const char *format,...) { (void)value; (void)format; notices++; }
static bool save_romm_config(void) { saves++; return save_ok; }
static void apply_view_toggle(void) {
'''
        suffix = r'''
}
int main(void) {
    vp_app_init(&app);
    pressed=SCE_CTRL_TRIANGLE;
    apply_view_toggle();
    assert(app.active_view==VP_VIEW_LIST && saves==1 && notices==0);
    pressed=0; saves=0;
    apply_view_toggle();
    assert(app.active_view==VP_VIEW_LIST && saves==0 && notices==0);
    save_ok=false; pressed=SCE_CTRL_TRIANGLE; saves=0;
    apply_view_toggle();
    assert(app.active_view==VP_VIEW_LIST && saves==1 && notices==1);
    puts("Triangle view toggle save and rollback: PASS");
    return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-view-toggle-") as temporary:
            probe = pathlib.Path(temporary) / "toggle"
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-Iinclude", "-x", "c", "-", "src/core/vitashelflauncher.c", "-lm", "-o", str(probe)],
                cwd=ROOT, input=prefix + toggle + suffix, text=True, check=True,
            )
            subprocess.run([str(probe)], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()
