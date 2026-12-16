#define _POSIX_C_SOURCE 200809L
#include "savestate_sync.h"
#include "savestate_http.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool failure(VpStateTask *t,const char *message) {
    (void)snprintf(t->error,sizeof(t->error),"%s",message);
    return false;
}

static bool scan_slots(VpStateTask *t) {
    if (t->native.backend==VP_SYNC_BACKEND_DSVITA || t->native.backend==VP_SYNC_BACKEND_AZAHAR)
        return vp_native_scan(&t->native,t->kind,&t->paths,t->local,t->error,sizeof(t->error));
    memset(t->local,0,sizeof(t->local));
    for (size_t i=0;i<(t->kind==VP_SYNC_SAVES?1:VP_STATE_SLOTS);i++)
        if (!vp_state_local_read(t->paths.slot[i],&t->local[i]))
            return failure(t,"Cannot inspect local savestate slots");
    return true;
}

static void local_preview(const VpLocalState *local,char *image,size_t cap) {
    unsigned char header[29]; FILE *file;
    image[0]=0;
    if (!local->preview[0] || !(file=fopen(local->preview,"rb"))) return;
    if (fread(header,1,sizeof(header),file)==sizeof(header) && vp_safe_cover_png(header,sizeof(header)))
        (void)snprintf(image,cap,"%s",local->preview);
    (void)fclose(file);
}

static bool preview(VpStateTask *t,const VpRommConfig *config,const char *staging);

static bool native_task(VpStateTask *t,const VpRommConfig *config,const VpItem *item) {
    VpNativeSave resolved; VpStatePaths paths;
    char url[VP_STATE_PATH],stage[VP_STATE_PATH],prepared[VP_STATE_PATH],name[VP_PATH],image[VP_STATE_PATH];
    char *response=NULL; bool ok=false;
    if (!vp_native_resolve(item,&t->launches,t->dsvita_root,t->azahar_root,t->kind,t->native.page,
        &resolved,&paths,t->error,sizeof(t->error))) return false;
    if (t->operation!=VP_STATE_OP_LIST && (t->slot>=resolved.count ||
        (t->paths.slot[t->slot][0] && strcmp(paths.slot[t->slot],t->paths.slot[t->slot]))))
        return failure(t,"Native snapshot list changed; refresh before transferring");
    t->native=resolved; t->paths=paths;
    if (t->operation==VP_STATE_OP_LIST) {
        if (!scan_slots(t)) return false;
        if (!vp_sync_list_url(t->kind,config->base_url,item->remote_id,url,sizeof(url))) return failure(t,"Invalid native save request");
        response=malloc(VP_FETCH_RESPONSE_SIZE);
        if (!response) return failure(t,"Not enough memory for native save list");
        long status=vp_states_http_json(config,url,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error));
        ok=status>=200 && status<300;
        if (ok && !vp_states_parse(response,item->remote_id,&t->remote)) ok=failure(t,"Invalid native save list response");
        free(response); return ok;
    }
    if (t->operation==VP_STATE_OP_PULL) {
        if (!vp_sync_remote_supported(t->native.backend,t->kind,&t->selected,false))
            return failure(t,"Remote filename or emulator does not match this native save format");
        if (!vp_sync_content_url(t->kind,config->base_url,t->selected.id,url,sizeof(url)) ||
            snprintf(stage,sizeof(stage),"%s.vp-%llu.part",t->paths.slot[t->slot],t->nonce)>=(int)sizeof(stage) ||
            !vp_state_prepare_parent(stage)) return failure(t,"Cannot create native save staging directory");
        size_t limit=t->native.backend==VP_SYNC_BACKEND_AZAHAR && t->kind==VP_SYNC_SAVES?256U*1024U*1024U:64U*1024U*1024U;
        if (!vp_states_http_download(config,url,stage,limit,t->error,sizeof(t->error))) return false;
        if (!vp_native_prepare_download(&t->native,t->kind,stage,t->nonce,&t->native_stage,t->error,sizeof(t->error))) {
            (void)remove(stage); return false;
        }
        if (t->native_stage.count) {
            /* Folder summaries are prepared here, not recursively rescanned by
             * the UI after its bounded rename-only publication. */
            VpNativeSave staged=t->native;
            for (size_t i=0;i<t->native_stage.count;i++) {
                if (!strcmp(t->native_stage.destination[i],t->native.data_directory)) strcpy(staged.data_directory,t->native_stage.directory[i]);
                else strcpy(staged.extdata_directory,t->native_stage.directory[i]);
            }
            if (!vp_native_scan(&staged,t->kind,&t->paths,t->local,t->error,sizeof(t->error))) {
                vp_native_discard(&t->native_stage); vp_native_cleanup(); (void)remove(stage); return false;
            }
        }
        strcpy(t->staging,stage);
        if (t->kind==VP_SYNC_STATES && snprintf(image,sizeof(image),"%s.png",stage)<(int)sizeof(image) && preview(t,config,image))
            strcpy(t->preview_staging,image);
        t->error[0]=0;
        return true;
    }
    if (t->operation==VP_STATE_OP_PUSH) {
        if (!scan_slots(t)) return false;
        if (!t->local[t->slot].exists) return failure(t,"Local native save is empty");
        if (t->overwrite) {
            if (!vp_sync_remote_supported(t->native.backend,t->kind,&t->selected,true) ||
                !vp_sync_update_url(t->kind,config->base_url,t->selected.id,url,sizeof(url)))
                return failure(t,"Cannot overwrite a remote copy from another native save format");
            if (snprintf(name,sizeof(name),"%s",t->selected.name)>=(int)sizeof(name)) return failure(t,"Native save filename is too long");
        } else if (!vp_sync_upload_url(t->kind,config->base_url,item->remote_id,t->paths.core_id,url,sizeof(url)) ||
            !vp_native_upload_name(&t->native,t->kind,item,t->nonce,name,sizeof(name))) return failure(t,"Invalid native save upload");
        if (!vp_native_prepare_upload(&t->native,t->kind,t->paths.slot[t->slot],t->nonce,prepared,sizeof(prepared),t->error,sizeof(t->error))) return false;
        response=malloc(VP_FETCH_RESPONSE_SIZE);
        if (response) {
            image[0]=0;
            if (t->kind==VP_SYNC_STATES) local_preview(&t->local[t->slot],image,sizeof(image));
            if (t->kind==VP_SYNC_SAVES)
                ok=t->overwrite?vp_saves_http_update(config,url,prepared,name,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error)):
                    vp_saves_http_upload(config,url,prepared,name,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error));
            else
                ok=t->overwrite?vp_states_http_update(config,url,prepared,name,image,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error)):
                    vp_states_http_upload(config,url,prepared,name,image,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error));
            free(response);
        } else failure(t,"Not enough memory for native save upload");
        if (strcmp(prepared,t->paths.slot[t->slot])) (void)remove(prepared);
        /* A timeout can mean accepted bytes: never automatically retry mutations. */
        return ok;
    }
    return failure(t,"Invalid native save operation");
}

static void platform_component(const char *platform,char *out,size_t cap) {
    size_t n=0;
    if (!out || !cap) return;
    for (size_t i=0; platform && platform[i] && n+1<cap; i++) {
        unsigned char c=(unsigned char)platform[i];
        if (isalnum(c) || c=='-' || c=='_') out[n++]=(char)tolower(c);
        else if (n && out[n-1]!='_') out[n++]='_';
    }
    while (n && out[n-1]=='_') n--;
    if (!n) (void)snprintf(out,cap,"unknown");
    else out[n]=0;
}

static bool preview(VpStateTask *t,const VpRommConfig *config,const char *staging) {
    char url[VP_STATE_PATH], state_url[VP_STATE_PATH], *segment, *next;
    unsigned char header[29];
    FILE *file;
    bool valid;
    if (!t->selected.screenshot_id[0] ||
        !vp_states_content_url(config->base_url,t->selected.screenshot_id,state_url,sizeof(state_url))) return false;
    segment=strstr(state_url,"/states/");
    /* The appended endpoint is the last occurrence; a proxy prefix can contain it. */
    for (next=segment; next; next=strstr(next+1,"/states/")) segment=next;
    if (!segment || snprintf(url,sizeof(url),"%.*s/screenshots/%s/content",
        (int)(segment-state_url),state_url,t->selected.screenshot_id)>=(int)sizeof(url)) return false;
    if (!vp_states_http_download(config,url,staging,4U*1024U*1024U,t->error,sizeof(t->error))) return false;
    file=fopen(staging,"rb");
    valid=file && fread(header,1,sizeof(header),file)==sizeof(header) && vp_safe_cover_png(header,sizeof(header));
    if (file && fclose(file)) valid=false;
    if (!valid) (void)remove(staging);
    return valid;
}

bool vp_state_task_run(VpStateTask *t,const VpRommConfig *config,const VpItem *item) {
    char url[VP_STATE_PATH], stage[VP_STATE_PATH], name[VP_PATH], image[VP_STATE_PATH];
    char *response=NULL;
    bool ok=false;
    if (!t || !config || !item) return false;
    vp_native_cleanup();
    t->error[0]=0;
    t->staging[0]=t->preview_staging[0]=0;
    if (t->kind!=VP_SYNC_STATES && t->kind!=VP_SYNC_SAVES) return failure(t,"Invalid savestate request");
    VpSyncSupport support=vp_sync_support(item,&t->launches);
    if (support.backend==VP_SYNC_BACKEND_NONE || !(t->kind==VP_SYNC_SAVES?support.saves:support.states))
        return failure(t,"This launch profile does not support the requested sync mode");
    if (support.backend!=VP_SYNC_BACKEND_RETROARCH && t->operation!=VP_STATE_OP_PREVIEW)
        return native_task(t,config,item);
    if (support.backend==VP_SYNC_BACKEND_RETROARCH) {
        memset(&t->native,0,sizeof(t->native)); t->native.backend=VP_SYNC_BACKEND_RETROARCH;
    }
    if (t->operation==VP_STATE_OP_LIST) {
        bool paths_ok=t->kind==VP_SYNC_SAVES?
            vp_save_paths(item,&t->launches,t->retroarch_root,&t->paths,t->error,sizeof(t->error)):
            vp_state_paths(item,&t->launches,t->retroarch_root,&t->paths,t->error,sizeof(t->error));
        if (!paths_ok || !scan_slots(t)) return false;
        if (!vp_sync_list_url(t->kind,config->base_url,item->remote_id,url,sizeof(url)))
            return failure(t,"Invalid savestate request");
        response=malloc(VP_FETCH_RESPONSE_SIZE);
        if (!response) return failure(t,"Not enough memory for savestate list");
        long status=vp_states_http_json(config,url,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error));
        ok=status>=200 && status<300;
        if (ok && !vp_states_parse(response,item->remote_id,&t->remote))
            ok=failure(t,"Invalid savestate list response");
        free(response);
        return ok;
    }
    if (t->operation==VP_STATE_OP_PREVIEW) {
        char platform[64];
        if (t->kind==VP_SYNC_SAVES) return true;
        platform_component(item?item->platform:"",platform,sizeof(platform));
        if (snprintf(stage,sizeof(stage),"ux0:data/vitashelflauncher/cache/rommstate/%s/state-%llu.png",platform,t->nonce)>=(int)sizeof(stage) ||
            !vp_state_prepare_parent(stage)) return failure(t,"Cannot create savestate preview directory");
        if (preview(t,config,stage)) (void)snprintf(t->preview_staging,sizeof(t->preview_staging),"%s",stage);
        /* A missing/unsupported optional picture is not a failed state operation. */
        t->error[0]=0;
        return true;
    }
    if (t->slot>=(t->kind==VP_SYNC_SAVES?1:VP_STATE_SLOTS)) return failure(t,"Invalid savestate slot");
    if (t->operation==VP_STATE_OP_PULL) {
        if (t->selected.missing) return failure(t,"Remote save or state is missing");
        if (t->kind==VP_SYNC_SAVES && !vp_saves_supported_name(t->selected.name))
            return failure(t,"Only raw .srm or .sav files can be pulled as in-game saves");
        /* Core compatibility was already acknowledged in the confirmation dialog. */
        if (!vp_sync_content_url(t->kind,config->base_url,t->selected.id,url,sizeof(url)) ||
            snprintf(stage,sizeof(stage),"%s.vp-%llu.part",t->paths.slot[t->slot],t->nonce)>=(int)sizeof(stage) ||
            !vp_state_prepare_parent(stage)) return failure(t,"Cannot create savestate staging directory");
        if (!vp_states_http_download(config,url,stage,64U*1024U*1024U,t->error,sizeof(t->error))) return false;
        if (t->kind==VP_SYNC_SAVES && !vp_save_file_raw(stage)) {
            (void)remove(stage);
            return failure(t,"Compressed or unreadable saves are not supported; use raw SRAM");
        }
        (void)snprintf(t->staging,sizeof(t->staging),"%s",stage);
        if (t->kind==VP_SYNC_STATES && snprintf(image,sizeof(image),"%s.png",stage)<(int)sizeof(image) && preview(t,config,image))
            (void)snprintf(t->preview_staging,sizeof(t->preview_staging),"%s",image);
        t->error[0]=0;
        return true;
    }
    if (t->operation==VP_STATE_OP_PUSH) {
        VpLocalState local;
        bool update=t->overwrite;
        if (!vp_state_local_read(t->paths.slot[t->slot],&local) || !local.exists)
            return failure(t,"Local savestate slot is empty");
        if (t->kind==VP_SYNC_SAVES && !vp_save_file_raw(t->paths.slot[t->slot]))
            return failure(t,"Compressed or unreadable saves are not supported; use raw SRAM");
        if (update) {
            /* RomM keeps the stored file name and emulator, so only replace a compatible entry. */
            if (t->selected.missing || !t->selected.id[0] || !t->selected.name[0])
                return failure(t,"No remote copy selected to overwrite");
            if (t->kind==VP_SYNC_SAVES && !vp_saves_supported_name(t->selected.name))
                return failure(t,"Only raw .srm or .sav files can overwrite an in-game save");
            if (t->kind==VP_SYNC_STATES && t->selected.emulator[0] &&
                !vp_states_core_matches(t->selected.emulator,t->paths.core_id))
                return failure(t,"Cannot overwrite a state from another core");
            if (!vp_sync_update_url(t->kind,config->base_url,t->selected.id,url,sizeof(url)) ||
                snprintf(name,sizeof(name),"%s",t->selected.name)>=(int)sizeof(name))
                return failure(t,"Invalid savestate request");
        } else if (!vp_sync_upload_url(t->kind,config->base_url,item->remote_id,t->paths.core_id,url,sizeof(url)) ||
            !vp_sync_upload_name(t->kind,item,t->nonce,name,sizeof(name))) return failure(t,"Invalid savestate request");
        /* Screenshots are optional; never make a valid state depend on a bad image. */
        image[0]=0;
        if (t->kind==VP_SYNC_STATES) local_preview(&local,image,sizeof(image));
        response=malloc(VP_FETCH_RESPONSE_SIZE);
        if (!response) return failure(t,"Not enough memory for savestate upload");
        if (t->kind==VP_SYNC_SAVES)
            ok=update?vp_saves_http_update(config,url,t->paths.slot[t->slot],name,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error)):
                       vp_saves_http_upload(config,url,t->paths.slot[t->slot],name,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error));
        else
            ok=update?vp_states_http_update(config,url,t->paths.slot[t->slot],name,image,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error)):
                       vp_states_http_upload(config,url,t->paths.slot[t->slot],name,image,response,VP_FETCH_RESPONSE_SIZE,t->error,sizeof(t->error));
        /* A transfer timeout can mean the server accepted it: never auto-retry. */
        free(response);
        return ok;
    }
    return failure(t,"Invalid savestate operation");
}

bool vp_state_task_commit(VpStateTask *t) {
    char image[VP_STATE_PATH];
    if (t->operation!=VP_STATE_OP_PULL || t->slot>=(t->kind==VP_SYNC_SAVES?1:VP_STATE_SLOTS) || !t->staging[0]) return false;
    if (t->native.backend==VP_SYNC_BACKEND_AZAHAR && t->kind==VP_SYNC_SAVES) {
        if (!vp_native_commit(&t->native_stage,t->error,sizeof(t->error))) return false;
        (void)remove(t->staging); t->staging[0]=0;
        return true;
    }
    bool installed=t->kind==VP_SYNC_SAVES?vp_save_install(t->staging,t->paths.slot[t->slot]):
        vp_state_install(t->staging,t->paths.slot[t->slot]);
    if (!installed)
        return failure(t,"Cannot replace slot; check storage and .vp-recovery backups");
    t->staging[0]=0;
    if (t->preview_staging[0] &&
        snprintf(image,sizeof(image),"%s.png",t->paths.slot[t->slot])<(int)sizeof(image))
        (void)rename(t->preview_staging,image);
    (void)scan_slots(t);
    return true;
}

static bool preview_name(const char *name) {
    return name && strncmp(name,"state-",6)==0 && strstr(name,".png");
}

void vp_state_preview_cache_cleanup(void) {
    const char *root="ux0:data/vitashelflauncher/cache/rommstate";
    DIR *dir=opendir(root);
    struct dirent *entry;
    if (!dir) return;
    while ((entry=readdir(dir))!=NULL) {
        char console[VP_STATE_PATH], path[VP_STATE_PATH];
        DIR *sub;
        struct dirent *file;
        if (entry->d_name[0]=='.') continue;
        if (snprintf(console,sizeof(console),"%s/%s",root,entry->d_name)>=(int)sizeof(console)) continue;
        sub=opendir(console);
        if (!sub) continue;
        while ((file=readdir(sub))!=NULL) {
            if (file->d_name[0]=='.' || !preview_name(file->d_name)) continue;
            if (snprintf(path,sizeof(path),"%s/%s",console,file->d_name)>=(int)sizeof(path)) continue;
            (void)remove(path);
        }
        closedir(sub);
        (void)rmdir(console);
    }
    closedir(dir);
}

void vp_state_task_discard(VpStateTask *t) {
    vp_native_discard(&t->native_stage);
    if (t->staging[0]) (void)remove(t->staging);
    if (t->preview_staging[0]) (void)remove(t->preview_staging);
    t->staging[0]=t->preview_staging[0]=0;
}
