#include "savestates.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void invalid(const char *json) {
    VpStateList list;
    memset(&list, 0xff, sizeof(list));
    assert(!vp_states_parse(json, "7", &list));
    assert(list.count == 0 && !list.truncated && !list.states[0].id[0]);
}

static void capabilities(void) {
    VpItem item={0}; VpLaunchConfig config; VpSyncSupport support;
    VpRemoteState remote={0};
    vp_launch_config_init(&config);
    item.source=VP_SOURCE_ROMM; item.kind=VP_KIND_ROM; item.installed=true;
    strcpy(item.remote_id,"7"); strcpy(item.platform,"nds");
    support=vp_sync_support(&item,&config);
    assert(support.backend==VP_SYNC_BACKEND_DSVITA && support.saves && support.states);
    strcpy(item.platform,"n3ds"); support=vp_sync_support(&item,&config);
    assert(support.backend==VP_SYNC_BACKEND_AZAHAR && support.saves && support.states);
    assert(vp_launch_config_set(&config,"rom.7","AZAHMH4UB"));
    assert(vp_sync_support(&item,&config).backend==VP_SYNC_BACKEND_AZAHAR);
    assert(vp_launch_config_set(&config,"rom.7","DSVITA000"));
    assert(vp_sync_support(&item,&config).backend==VP_SYNC_BACKEND_NONE);
    strcpy(item.platform,"nds"); assert(vp_sync_support(&item,&config).states);
    assert(vp_launch_config_set(&config,"rom.7","OTHER"));
    assert(!vp_sync_support(&item,&config).saves);
    assert(vp_launch_config_remove(&config,"rom.7"));
    item.multi_file=true; assert(!vp_sync_support(&item,&config).states);
    item.multi_file=false; item.installed=false; assert(!vp_sync_support(&item,&config).saves);
    item.installed=true; strcpy(item.platform,"psp"); assert(!vp_sync_support(&item,&config).states);
    strcpy(item.platform,"gba"); support=vp_sync_support(&item,&config);
    assert(support.backend==VP_SYNC_BACKEND_RETROARCH && support.saves && support.states);
    strcpy(item.platform,"psx"); support=vp_sync_support(&item,&config);
    assert(support.states && !support.saves);
    strcpy(item.platform,"cps3"); support=vp_sync_support(&item,&config);
    assert(support.states && !support.saves);
    assert(!vp_states_core_matches("dsvita","dsvita"));
    strcpy(remote.name,"Game.sav"); strcpy(remote.emulator,"dsvita");
    assert(vp_sync_remote_supported(VP_SYNC_BACKEND_DSVITA,VP_SYNC_STATES,&remote,true));
    strcpy(remote.emulator,"gpsp");
    assert(!vp_sync_remote_supported(VP_SYNC_BACKEND_DSVITA,VP_SYNC_STATES,&remote,true));
    remote.emulator[0]=0;
    assert(!vp_sync_remote_supported(VP_SYNC_BACKEND_DSVITA,VP_SYNC_STATES,&remote,false));
    assert(!vp_sync_remote_supported(VP_SYNC_BACKEND_DSVITA,VP_SYNC_STATES,&remote,true));
    strcpy(remote.name,"Game.cst"); strcpy(remote.emulator,"Azahar");
    assert(vp_sync_remote_supported(VP_SYNC_BACKEND_AZAHAR,VP_SYNC_STATES,&remote,true));
    strcpy(remote.name,"Game.zip");
    assert(vp_sync_remote_supported(VP_SYNC_BACKEND_AZAHAR,VP_SYNC_SAVES,&remote,true));
    assert(!vp_sync_remote_supported(VP_SYNC_BACKEND_RETROARCH,VP_SYNC_SAVES,&remote,false));
    strcpy(remote.name,"../Game.zip");
    assert(!vp_sync_remote_supported(VP_SYNC_BACKEND_AZAHAR,VP_SYNC_SAVES,&remote,false));
}

int main(void) {
    capabilities();
    VpStateList list;
    VpItem item = {0};
    char url[1024], name[VP_TEXT], many[16000], truncated[1024];
    size_t i, used;
    const char *valid = "[{\"id\":2,\"rom_id\":7,\"file_name\":\"Caf\\u00e9 \\ud83c\\udfae\","
        "\"updated_at\":\"2026-01-01T10:00:00+02:00\",\"emulator\":null,\"screenshot\":null,"
        "\"extra\":{\"id\":99,\"name\":\"bait \\\"id\\\":1\"}},"
        "{\"id\":3,\"rom_id\":7,\"updated_at\":\"2026-01-01T09:00:00Z\","
        "\"emulator\":\"gpSP\",\"screenshot\":{\"id\":12,\"download_url\":\"https://evil/x\"}},"
        "{\"id\":4,\"rom_id\":70,\"updated_at\":\"2026-01-02T00:00:00Z\"}]";
    assert(vp_states_parse(valid, "7", &list));
    assert(list.count == 2 && !list.truncated && !strcmp(list.states[0].id,"3"));
    assert(!strcmp(list.states[0].screenshot_id,"12") && !strcmp(list.states[0].emulator,"gpSP"));
    assert(!strcmp(list.states[1].name,"Caf\xc3\xa9 \xf0\x9f\x8e\xae"));
    assert(!list.states[1].emulator[0] && !list.states[1].screenshot_id[0]);
    assert(vp_states_parse(valid,"8",&list) && list.count == 0);
    assert(vp_states_parse("[{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\",\"missing_from_fs\":true}]","7",&list));
    assert(list.states[0].missing);
    for (i=0; i<strlen(valid); i++) {
        memcpy(truncated,valid,i); truncated[i]=0; invalid(truncated);
    }
    invalid("{}"); invalid("[null]"); invalid("[{},]"); invalid("[] trailing");
    invalid("[{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-02-30T00:00:00Z\"}]");
    invalid("[{\"id\":\"../1\",\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\"}]");
    invalid("[{\"nested\":{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\"}}]");
    invalid("[{\"id\":1,\"id\":2,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\"}]");
    invalid("[{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\",\"screenshot\":{\"nested\":{\"id\":8}}}]");
    invalid("[{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\",\"x\":\"\\ud800\"}]");
    invalid("[{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\",\"x\":01}]");
    invalid("[{\"id\":1,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:00Z\",\"emulator\":false}]");
    used=(size_t)snprintf(many,sizeof(many),"[");
    for (i=0;i<40;i++) used+=(size_t)snprintf(many+used,sizeof(many)-used,
        "%s{\"id\":%zu,\"rom_id\":7,\"updated_at\":\"2026-01-01T00:00:%02zuZ\"}",i?",":"",i+1,i);
    (void)snprintf(many+used,sizeof(many)-used,"]");
    assert(vp_states_parse(many,"7",&list) && list.count==32 && list.truncated);
    assert(!strcmp(list.states[0].id,"40") && !strcmp(list.states[31].id,"9"));
    assert(vp_states_list_url("https://host/romm/","7",url,sizeof(url)));
    assert(!strcmp(url,"https://host/romm/api/states?rom_id=7"));
    assert(vp_states_content_url("https://host/romm/api","12",url,sizeof(url)));
    assert(!strcmp(url,"https://host/romm/api/states/12/content"));
    assert(vp_states_upload_url("http://localhost:8080","7","Snes9x 2005+%",url,sizeof(url)));
    assert(!strcmp(url,"http://localhost:8080/api/states?rom_id=7&emulator=Snes9x%202005%2B%25"));
    assert(!vp_states_list_url("https://u@host","7",url,sizeof(url)));
    assert(!vp_states_list_url("https://host/?x=1","7",url,sizeof(url)));
    assert(!vp_states_list_url("https://host/#x","7",url,sizeof(url)));
    assert(!vp_states_list_url("https://host\n","7",url,sizeof(url)));
    assert(!vp_states_list_url("file:///tmp","7",url,sizeof(url)));
    assert(!vp_states_content_url("https://host","https://evil",url,sizeof(url)));
    assert(!vp_states_list_url("https://host","1&rom_id=2",url,sizeof(url)));
    assert(!vp_states_list_url("https://host","7",url,8));
    assert(vp_states_core_matches("Snes9x 2005","snes9x2005"));
    assert(vp_states_core_matches("gpSP","gpsp"));
    assert(!vp_states_core_matches("Snes9x 2005 Plus","snes9x2005"));
    assert(!vp_states_core_matches("","gpsp"));
    assert(!vp_states_core_matches("RetroArch","gpsp"));
    strcpy(item.launch_target,"ux0:data/roms/A Game.zip");
    strcpy(item.title,"../../Untrusted title");
    assert(vp_states_upload_name(&item,123,name,sizeof(name)));
    assert(!strcmp(name,"A_Game-123.state"));
    assert(vp_states_upload_name(&item,124,url,sizeof(url)) && strcmp(name,url));
    assert(!vp_states_upload_name(&item,123,name,4));
    assert(vp_sync_list_url(VP_SYNC_SAVES,"https://host/team/states/romm/api","7",url,sizeof(url)));
    assert(!strcmp(url,"https://host/team/states/romm/api/saves?rom_id=7"));
    assert(vp_sync_content_url(VP_SYNC_SAVES,"https://host/romm","12",url,sizeof(url)));
    assert(!strcmp(url,"https://host/romm/api/saves/12/content"));
    assert(vp_sync_upload_url(VP_SYNC_SAVES,"https://host/romm","7","mGBA",url,sizeof(url)));
    assert(!strcmp(url,"https://host/romm/api/saves?rom_id=7&emulator=mGBA"));
    assert(vp_sync_update_url(VP_SYNC_STATES,"https://host/team/states/romm/api/","9",url,sizeof(url)));
    assert(!strcmp(url,"https://host/team/states/romm/api/states/9"));
    assert(vp_sync_update_url(VP_SYNC_SAVES,"https://host/romm","12",url,sizeof(url)));
    assert(!strcmp(url,"https://host/romm/api/saves/12"));
    assert(!vp_sync_update_url(VP_SYNC_STATES,"https://host","../9",url,sizeof(url)) && !url[0]);
    assert(!vp_sync_update_url(VP_SYNC_STATES,"https://host","9",url,8) && !url[0]);
    assert(!vp_sync_update_url(VP_SYNC_STATES,"https://u@host","9",url,sizeof(url)) && !url[0]);
    assert(vp_sync_upload_name(VP_SYNC_SAVES,&item,123,name,sizeof(name)));
    assert(!strcmp(name,"A_Game-123.srm"));
    assert(vp_saves_supported_name("Game.SRM") && vp_saves_supported_name("Game.sav"));
    assert(!vp_saves_supported_name("Game.state") && !vp_saves_supported_name("Game.srm.zip"));
    assert(!vp_saves_supported_name("") && !vp_saves_supported_name("../Game.srm"));
    if (vp_states_list_url("https://:","7",url,sizeof(url)) ||
        vp_states_list_url("https://host:bad","7",url,sizeof(url)) ||
        vp_states_list_url("https://host:65536","7",url,sizeof(url)) ||
        vp_states_list_url("https://host/a\"b","7",url,sizeof(url))) {
        fputs("invalid URL authority/path accepted\n",stderr); return 1;
    }
    puts("savestates: ok");
    return 0;
}
