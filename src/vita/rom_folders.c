#define _POSIX_C_SOURCE 200809L
#include "rom_folders.h"
#include "vita_titles.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define SETTINGS "ux0:data/vitashelflauncher/folders.ini"
static const char *const mounts[]={"ux0:","uma0:","imc0:","xmc0:","grw0:",NULL};

static bool valid_path(int system, const char *path) {
    if (system<0 || system>=VP_FOLDER_SYSTEMS || strlen(path)>=VP_PATH) return false;
    if (!*path) return true;
    if (vp_platform_is_psp(vp_folder_systems[system].slug)) return !strcmp(path,VP_PSP_FOLDER);
    for (int i=0;mounts[i];i++) {
        size_t len=strlen(mounts[i]);
        if (strncmp(path,mounts[i],len)) continue;
        const char *p=path+len;
        if (strpbrk(p,":\\\r\n")) return false;
        while (*p) {
            size_t n=strcspn(p,"/");
            if (!n || (n==1 && *p=='.') || (n==2 && !strncmp(p,"..",2))) return false;
            p+=n;
            if (*p && !*++p) return false;
        }
        return true;
    }
    return false;
}

void vp_folders_load(VpFolders *folders) {
    char line[VP_PATH+32];
    memset(folders,0,sizeof(*folders));
    FILE *f=fopen(SETTINGS,"rb");
    if (!f) f=fopen(SETTINGS ".bak","rb");
    if (!f) return;
    while (fgets(line,sizeof(line),f)) {
        char *path=strchr(line,'=');
        if (!path || !strchr(line,'\n')) continue;
        *path++=0;
        path[strcspn(path,"\r\n")]=0;
        int i=vp_folder_system(line);
        if (valid_path(i,path)) strcpy(folders->paths[i],path);
    }
    fclose(f);
}

bool vp_folder_set(VpFolders *folders, int system, const char *path) {
    if (!valid_path(system,path)) return false;
    FILE *f=fopen(SETTINGS ".part","wb");
    if (!f) return false;
    bool ok=true;
    for (int i=0;i<VP_FOLDER_SYSTEMS;i++) {
        const char *value=i==system ? path : folders->paths[i];
        if (*value && fprintf(f,"%s=%s\n",vp_folder_systems[i].slug,value)<0) ok=false;
    }
    if (fclose(f) || !ok) return false;
    struct stat st;
    if (!stat(SETTINGS,&st)) {
        remove(SETTINGS ".bak");
        if (rename(SETTINGS,SETTINGS ".bak")) return false;
    }
    if (rename(SETTINGS ".part",SETTINGS)) {
        rename(SETTINGS ".bak",SETTINGS);
        return false;
    }
    remove(SETTINGS ".bak");
    strcpy(folders->paths[system],path);
    return true;
}

static bool child(char *out, const char *path, const char *name) {
    return !strpbrk(name,"/:\\\r\n") &&
        snprintf(out,VP_PATH,"%s%s%s",path,path[strlen(path)-1]==':' ? "" : "/",name)<VP_PATH;
}

static int compare_names(const void *a, const void *b) { return strcasecmp(a,b); }

bool vp_browser_open(VpBrowser *b, const char *path) {
    DIR *dir=*path ? opendir(path) : NULL;
    if (*path && !dir) return false;
    b->count=0;
    b->partial=false;
    strcpy(b->path,path);
    if (!dir) {
        for (int i=0;mounts[i];i++) {
            dir=opendir(mounts[i]);
            if (!dir) continue;
            closedir(dir);
            strcpy(b->names[b->count++],mounts[i]);
        }
        return true;
    }
    for (;;) {
        char full[VP_PATH];
        struct stat st;
        errno=0;
        struct dirent *e=readdir(dir);
        if (!e) { if (errno) b->partial=true; break; }
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        if (!child(full,path,e->d_name) || lstat(full,&st)) { b->partial=true; continue; }
        if (!S_ISDIR(st.st_mode)) continue;
        if (b->count==VP_FOLDER_LIMIT) { b->partial=true; break; }
        strcpy(b->names[b->count++],e->d_name);
    }
    closedir(dir);
    qsort(b->names,b->count,VP_PATH,compare_names);
    return true;
}

bool vp_browser_step(VpBrowser *b, int row) {
    char path[VP_PATH];
    if (row<0) {
        if (!*b->path) return false;
        strcpy(path,b->path);
        char *end=strrchr(path,'/');
        if (end) *end=0;
        else if (path[strlen(path)-1]==':') path[0]=0;
        else strchr(path,':')[1]=0;
    } else if ((size_t)row>=b->count) return false;
    else if (!*b->path) strcpy(path,b->names[row]);
    else if (!child(path,b->path,b->names[row])) return false;
    return vp_browser_open(b,path);
}

static bool add_rom(VpCatalog *out, int system, const char *name, const char *path) {
    VpItem item={0};
    const VpFolderSystem *s=&vp_folder_systems[system];
    if (strlen(name)>=sizeof(item.fs_name)) return false;
    unsigned long long hash=14695981039346656037ULL;
    for (const unsigned char *p=(const unsigned char *)path;*p;p++) hash=(hash ^ *p)*1099511628211ULL;
    snprintf(item.id,sizeof(item.id),"folder:%s:%016llx",s->slug,hash);
    strcpy(item.platform,s->slug);
    strcpy(item.platform_display,s->display);
    strcpy(item.launch_target,path);
    strcpy(item.fs_name,name);
    strcpy(item.title,name);
    *strrchr(item.title,'.')=0;
    item.source=VP_SOURCE_FOLDER;
    item.kind=VP_KIND_ROM;
    item.installed=true;
    return vp_catalog_add(out,&item)!=NULL;
}

static size_t walk(VpCatalog *out, int system, const char *path, int depth, bool *partial) {
    DIR *dir=depth<=16 ? opendir(path) : NULL;
    size_t omitted=0;
    if (!dir) { *partial=true; return 0; }
    for (;;) {
        char full[VP_PATH];
        struct stat st;
        errno=0;
        struct dirent *e=readdir(dir);
        if (!e) { if (errno) *partial=true; break; }
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        if (!child(full,path,e->d_name) || lstat(full,&st)) { *partial=true; continue; }
        if (S_ISDIR(st.st_mode)) {
            /* The Adrenaline boot request accepts only direct ISO children. */
            if (!vp_platform_is_psp(vp_folder_systems[system].slug))
                omitted+=walk(out,system,full,depth+1,partial);
        } else if (S_ISREG(st.st_mode) && vp_folder_accepts(system,e->d_name) &&
                   !add_rom(out,system,e->d_name,full)) omitted++;
    }
    closedir(dir);
    return omitted;
}

size_t vp_folders_scan(const VpFolders *folders, VpCatalog *out, bool *partial) {
    size_t omitted=0;
    *partial=false;
    vp_catalog_init(out);
    for (int i=0;i<VP_FOLDER_SYSTEMS;i++) if (*folders->paths[i]) {
        out->configured[i]=true;
        omitted+=walk(out,i,folders->paths[i],0,partial);
    }
    return omitted;
}

size_t vp_folders_publish(VpCatalog *catalog, VpCatalog *scan) {
    memcpy(catalog->configured,scan->configured,sizeof(catalog->configured));
    for (size_t i=0;i<scan->count;i++) {
        VpItem *item=&scan->items[i];
        int system=vp_folder_system(item->platform);
        for (size_t j=0;j<catalog->count;j++) {
            const VpItem *remote=&catalog->items[j];
            if (remote->source!=VP_SOURCE_ROMM || vp_folder_system(remote->platform)!=system) continue;
            strcpy(item->platform,remote->platform);
            if (remote->installed && !strcasecmp(remote->launch_target,item->launch_target)) {
                /* Keep the RomM entry and its metadata for the same physical file. */
                item->source=VP_SOURCE_ROMM;
                break;
            }
        }
    }
    return vp_catalog_replace_source(catalog,scan,VP_SOURCE_FOLDER);
}
