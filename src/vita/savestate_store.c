#define _POSIX_C_SOURCE 200809L
#include "savestate_store.h"
#include "native_save_internal.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

typedef struct {
    char directory[VP_STATE_PATH];
    char config_directory[VP_STATE_PATH];
    bool by_core, by_directory, in_content, overrides;
    bool save, compressed;
} Settings;

static bool copy(char *out,size_t cap,const char *s) {
    size_t n=strlen(s);
    if (n>=cap) return false;
    memcpy(out,s,n+1); return true;
}
static bool join(char *out,size_t cap,const char *a,const char *b) {
    size_t n=strlen(a); int written;
    written=snprintf(out,cap,"%s%s%s",a,n && a[n-1]=='/'?"":"/",b);
    return written>=0 && (size_t)written<cap;
}
/* Absolute host paths and Vita device paths only. Dot components, controls and
 * symlinks are not acceptable inputs to a writer or override-file reader. */
static bool absolute(const char *path) {
    const char *p,*part;
    if (!path || !*path || strlen(path)>=VP_STATE_PATH) return false;
    p=path;
    if (*p=='/') p++;
    else {
        static const char *devices[]={"ux0:","uma0:","ur0:","imc0:","xmc0:"};
        size_t i;
        for (i=0;i<sizeof(devices)/sizeof(devices[0]);i++)
            if (!strncmp(p,devices[i],strlen(devices[i]))) break;
        if (i==sizeof(devices)/sizeof(devices[0])) return false;
        p+=strlen(devices[i]); if (*p=='/') p++;
    }
    part=p;
    for (;;) {
        unsigned char c=(unsigned char)*p;
        if (c && (c<32 || c==127 || c=='\\' || c==':')) return false;
        if (!c || c=='/') {
            size_t n=(size_t)(p-part);
            if ((n==1 && part[0]=='.') || (n==2 && part[0]=='.' && part[1]=='.')) return false;
            if (!n && c) return false;
            if (!c) break;
            part=p+1;
        }
        p++;
    }
    return true;
}
static bool no_links(const char *path) {
    char prefix[VP_STATE_PATH]; size_t i,n=strlen(path); struct stat st;
    if (n>=sizeof(prefix)) return false;
    for (i=1;i<=n;i++) if (i==n || path[i]=='/') {
        memcpy(prefix,path,i); prefix[i]=0;
        if (!lstat(prefix,&st)) {
            if (S_ISLNK(st.st_mode) || (i<n && !S_ISDIR(st.st_mode))) return false;
        } else if (errno!=ENOENT) return false;
    }
    return true;
}
bool vp_native_safe_path(const char *path) {
    return absolute(path) && no_links(path);
}
static char *trim(char *s) {
    char *end;
    while (isspace((unsigned char)*s)) s++;
    end=s+strlen(s);
    while (end>s && isspace((unsigned char)end[-1])) *--end=0;
    return s;
}

bool vp_state_prepare_parent(const char *path) {
    char directory[VP_STATE_PATH];
    size_t n;
    if (!absolute(path) || !no_links(path) || !copy(directory,sizeof(directory),path)) return false;
    n=strlen(directory);
    for (size_t i=1;i<n;i++) if (directory[i]=='/') {
        struct stat st;
        directory[i]=0;
        if (stat(directory,&st)) {
            if (errno!=ENOENT || mkdir(directory,0777)) return false;
        } else if (!S_ISDIR(st.st_mode)) return false;
        directory[i]='/';
    }
    return true;
}
static bool boolean(const char *s,bool *out) {
    if (!strcmp(s,"true")) *out=true;
    else if (!strcmp(s,"false")) *out=false;
    else return false;
    return true;
}
static bool setting(Settings *s,const char *key,const char *v,const char *root) {
    if (!strcmp(key,s->save?"savefile_directory":"savestate_directory")) {
        if (!*v || !strcmp(v,"default")) return join(s->directory,sizeof(s->directory),root,s->save?"savefiles":"states");
        return absolute(v) && no_links(v) && copy(s->directory,sizeof(s->directory),v);
    }
    if (!strcmp(key,"rgui_config_directory")) {
        if (!*v || !strcmp(v,"default")) return join(s->config_directory,sizeof(s->config_directory),root,"config");
        return absolute(v) && no_links(v) && copy(s->config_directory,sizeof(s->config_directory),v);
    }
    if (!strcmp(key,s->save?"sort_savefiles_enable":"sort_savestates_enable")) return boolean(v,&s->by_core);
    if (!strcmp(key,s->save?"sort_savefiles_by_content_enable":"sort_savestates_by_content_enable")) return boolean(v,&s->by_directory);
    if (!strcmp(key,s->save?"savefiles_in_content_dir":"savestates_in_content_dir")) return boolean(v,&s->in_content);
    if (s->save && !strcmp(key,"save_file_compression")) return boolean(v,&s->compressed);
    if (!strcmp(key,"auto_overrides_enable")) return boolean(v,&s->overrides);
    /* These change which configuration/content is in effect; do not guess. */
    if (!strcmp(key,"appendconfig")) return !*v || !strcmp(v,"default");
    return true;
}
static bool load(Settings *settings,const char *path,const char *root) {
    char line[4096]; FILE *f; struct stat st; bool ok=true;
    if (!no_links(path)) return false;
    if (lstat(path,&st)) return errno==ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_size>256*1024) return false;
    f=fopen(path,"rb"); if (!f) return false;
    while (fgets(line,sizeof(line),f)) {
        char *key,*eq,*v,*end;
        if (!strchr(line,'\n') && !feof(f)) { ok=false; break; }
        key=trim(line);
        if (!strncmp(key,"#include",8)) { ok=false; break; }
        if (!*key || *key=='#' || *key==';') continue;
        eq=strchr(key,'='); if (!eq) { ok=false; break; }
        *eq=0; key=trim(key); v=trim(eq+1);
        if (!*key) { ok=false; break; }
        if (*v=='"') {
            v++; end=strchr(v,'"');
            if (!end) { ok=false; break; }
            *end++=0; end=trim(end);
            if (*end && *end!='#') { ok=false; break; }
            if (strchr(v,'\\')) { ok=false; break; }
        } else {
            end=strchr(v,'#'); if (end) *end=0;
            v=trim(v);
        }
        if (!setting(settings,key,v,root)) { ok=false; break; }
    }
    if (ferror(f)) ok=false;
    if (fclose(f)) ok=false;
    return ok;
}
static bool fail(VpStatePaths *out,char *error,size_t cap,const char *message) {
    if (out) memset(out,0,sizeof(*out));
    if (error && cap) (void)snprintf(error,cap,"%s",message);
    return false;
}
static bool paths(bool save,const VpItem *item,const VpLaunchConfig *config,const char *root,
                     VpStatePaths *out,char *error,size_t cap) {
    const VpLaunchProfile *profile=NULL;
    char key[VP_TEXT], content[VP_STATE_PATH], parent[VP_STATE_PATH], stem[VP_PATH];
    char path[VP_STATE_PATH], config_path[VP_STATE_PATH], directory[VP_STATE_PATH];
    char file[VP_STATE_PATH]; const char *name,*dot,*parent_name;
    Settings s={0}; VpStatePaths result={0}; size_t n,i;
    if (error && cap) error[0]=0;
    if (out) memset(out,0,sizeof(*out));
    if (!out || !item || !config || item->source!=VP_SOURCE_ROMM || !item->installed ||
        item->kind!=VP_KIND_ROM || item->multi_file)
        return fail(out,error,cap,save?"Saves require an installed single-content RomM ROM.":"Savestates require an installed single-content RomM ROM.");
    if (vp_rom_launch_key(item,key,sizeof(key))) profile=vp_launch_config_find(config,key);
    if (!profile) profile=vp_launch_config_find(config,item->platform);
    if (!profile && vp_platform_is_arcade(item->platform)) profile=vp_launch_config_find(config,"arcade");
    if (!profile || strcmp(profile->titleid,"RETROVITA"))
        return fail(out,error,cap,"Select a RetroArch Vita launch profile for this ROM.");
    if (!vp_states_core_info(profile->core,result.core_id,sizeof(result.core_id),result.core_name,sizeof(result.core_name)))
        return fail(out,error,cap,"Select a recognized bundled RetroArch core; its state directory is unknown.");
    if (save && (!strcmp(result.core_id,"pcsx_rearmed") || vp_platform_is_arcade(item->platform) ||
        !strncmp(result.core_id,"mame",4) || !strncmp(result.core_id,"fb",2)))
        return fail(out,error,cap,"Only single-file RetroArch SRAM saves are supported; memory cards and arcade saves are excluded.");
    if (!absolute(root) || !no_links(root) || !absolute(item->launch_target) ||
        !no_links(item->launch_target) || !copy(content,sizeof(content),item->launch_target))
        return fail(out,error,cap,"Use absolute, non-symlink RetroArch and ROM paths without dot components.");
    name=strrchr(content,'/');
    if (!name || !name[1] || !copy(parent,sizeof(parent),content))
        return fail(out,error,cap,"The installed ROM must have an unambiguous content directory.");
    n=(size_t)(name-content); parent[n]=0; name++;
    parent_name=strrchr(parent,'/'); parent_name=parent_name?parent_name+1:parent;
    if (!*parent_name || strchr(parent_name,':'))
        return fail(out,error,cap,"Move the ROM into a named content directory.");
    dot=strrchr(name,'.'); n=dot?(size_t)(dot-name):strlen(name);
    if (!n || n>=sizeof(stem) || !dot || !strcmp(dot,".m3u") || !strcmp(dot,".cue") || !strcmp(dot,".gdi") || !strcmp(dot,".ccd"))
        return fail(out,error,cap,"Playlist and multi-disc content is not supported for savestate sync.");
    memcpy(stem,name,n); stem[n]=0;
    s.save=save;
    /* RetroArch defaults save-file core sorting on. Keep legacy States behavior. */
    s.by_core=save;
    if (!join(s.directory,sizeof(s.directory),root,save?"savefiles":"states") ||
        !join(s.config_directory,sizeof(s.config_directory),root,"config") ||
        !join(path,sizeof(path),root,"retroarch.cfg"))
        return fail(out,error,cap,"RetroArch configuration path is too long.");
    s.overrides=true;
    if (!load(&s,path,root)) return fail(out,error,cap,save?"Cannot resolve retroarch.cfg; check save directory settings.":"Cannot resolve retroarch.cfg; check paths, includes and state directory settings.");
    if (s.overrides) {
        if (!join(config_path,sizeof(config_path),s.config_directory,result.core_name))
            return fail(out,error,cap,"RetroArch override directory is too long.");
        for (i=0;i<3;i++) {
            const char *base=i==0?result.core_name:i==1?parent_name:stem;
            int written=snprintf(file,sizeof(file),"%s.cfg",base);
            if (written<0 || (size_t)written>=sizeof(file) || !join(path,sizeof(path),config_path,file) || !load(&s,path,root))
                return fail(out,error,cap,"Cannot resolve a RetroArch core/content override; fix its state directory settings.");
        }
    }
    if (save && s.compressed) return fail(out,error,cap,"Disable RetroArch save file compression before syncing raw saves.");
    if (s.in_content) {
        if (!copy(directory,sizeof(directory),parent)) return fail(out,error,cap,"Content directory is too long.");
    } else {
        if (!copy(directory,sizeof(directory),s.directory)) return fail(out,error,cap,"State directory is too long.");
    }
    /* RetroArch applies content sorting before core sorting, even when the
     * initial directory was selected with savestates_in_content_dir. */
    if (s.by_directory) {
        if (!join(path,sizeof(path),directory,parent_name) || !copy(directory,sizeof(directory),path))
            return fail(out,error,cap,"Content state directory is too long.");
    }
    if (s.by_core) {
        if (!join(path,sizeof(path),directory,result.core_name) || !copy(directory,sizeof(directory),path))
            return fail(out,error,cap,"Core state directory is too long.");
    }
    if (!absolute(directory) || !no_links(directory)) return fail(out,error,cap,"State directory is unsafe or inaccessible.");
    for (i=0;i<(save?1:VP_STATE_SLOTS);i++) {
        int written;
        if (!i) written=snprintf(file,sizeof(file),"%s.%s",stem,save?"srm":"state");
        /* The target formatter can emit literal "zu" for %zu, aliasing slots. */
        else written=snprintf(file,sizeof(file),"%s.state%u",stem,(unsigned)i);
        if (written<0 || (size_t)written>=sizeof(file) || !join(result.slot[i],sizeof(result.slot[i]),directory,file) || !no_links(result.slot[i]))
            return fail(out,error,cap,"Savestate slot path is too long, unsafe or inaccessible.");
    }
    *out=result; return true;
}
bool vp_state_paths(const VpItem *item,const VpLaunchConfig *config,const char *root,
                     VpStatePaths *out,char *error,size_t cap) {
    return paths(false,item,config,root,out,error,cap);
}
bool vp_save_paths(const VpItem *item,const VpLaunchConfig *config,const char *root,
                    VpStatePaths *out,char *error,size_t cap) {
    return paths(true,item,config,root,out,error,cap);
}

bool vp_save_file_raw(const char *path) {
    unsigned char header[8]; struct stat st; size_t n; bool ok;
    if (!path || !no_links(path) || lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    n=fread(header,1,sizeof(header),f); ok=!ferror(f);
    if (fclose(f)) ok=false;
    /* Reject known containers, not a promise that arbitrary raw bytes match a ROM. */
    return ok && !(n>=6 && !memcmp(header,"#RZIPv",6)) &&
        !(n>=4 && (!memcmp(header,"DSVS",4) || !memcmp(header,"CST\033",4))) &&
        !(n>=4 && !memcmp(header,"PK\003\004",4)) &&
        !(n>=2 && header[0]==0x1f && header[1]==0x8b);
}

bool vp_state_local_read(const char *path,VpLocalState *out) {
    struct stat st; struct tm *tm; char preview[VP_STATE_PATH];
    VpLocalState result={0}; int written;
    if (!out) return false;
    memset(out,0,sizeof(*out));
    if (!path || !*path || strlen(path)>=VP_STATE_PATH) return false;
    if (lstat(path,&st)) return errno==ENOENT;
    if (!S_ISREG(st.st_mode)) return false;
    if (!st.st_size) return true;
    if (st.st_size<0) return false;
    tm=localtime(&st.st_mtime);
    if (!tm || !strftime(result.updated_at,sizeof(result.updated_at),"%Y-%m-%d %H:%M:%S",tm)) return false;
    result.exists=true; result.size=(unsigned long long)st.st_size;
    written=snprintf(preview,sizeof(preview),"%s.png",path);
    if (written<0 || (size_t)written>=sizeof(preview)) return false;
    if (!lstat(preview,&st)) {
        if (S_ISREG(st.st_mode) && st.st_size>0) (void)copy(result.preview,sizeof(result.preview),preview);
    } else if (errno!=ENOENT) return false;
    *out=result; return true;
}

static int move(const VpStateFileOps *ops,const char *from,const char *to) {
    return ops?ops->rename_file(from,to,ops->context):rename(from,to);
}
typedef struct {
    const char *path;
    char recovery[VP_STATE_PATH+32];
    bool exists, moved;
} Backup;
static bool inspect(Backup *b) {
    struct stat st; int n=snprintf(b->recovery,sizeof(b->recovery),"%s.vp-recovery",b->path);
    if (n<0 || (size_t)n>=sizeof(b->recovery)) return false;
    if (!lstat(b->recovery,&st) || errno!=ENOENT) return false;
    if (!lstat(b->path,&st)) { b->exists=true; return S_ISREG(st.st_mode); }
    return errno==ENOENT;
}
static bool backup(Backup *b,const VpStateFileOps *ops) {
    if (!b->exists) return true;
    /* inspect() already refused an existing recovery file. The caller owns all
     * slot access until completion. Leave the rename target absent: Vita-style
     * filesystems need not support POSIX replacement of an existing target. */
    if (move(ops,b->path,b->recovery)) return false;
    b->moved=true; return true;
}
static void rollback(Backup *b,const VpStateFileOps *ops) {
    if (b->moved) (void)move(ops,b->recovery,b->path);
}
static bool install(const char *staging,const char *destination,const VpStateFileOps *ops,bool with_preview) {
    struct stat stage,old; char preview[VP_STATE_PATH]; Backup state={0},image={0}; int n;
    if (!staging || !destination || !*staging || !*destination ||
        strlen(staging)>=VP_STATE_PATH || strlen(destination)>=VP_STATE_PATH ||
        (ops && !ops->rename_file) || !strcmp(staging,destination)) return false;
    if (lstat(staging,&stage) || !S_ISREG(stage.st_mode) || stage.st_size<=0) return false;
    n=snprintf(preview,sizeof(preview),"%s.png",destination);
    if (n<0 || (size_t)n>=sizeof(preview) || !strcmp(staging,preview)) return false;
    state.path=destination; image.path=preview;
    if (!inspect(&state) || (with_preview && !inspect(&image)) || !strcmp(staging,state.recovery) ||
        (with_preview && !strcmp(staging,image.recovery))) return false;
    if (state.exists && (!lstat(destination,&old) && old.st_dev==stage.st_dev && old.st_ino==stage.st_ino)) return false;
    if (image.exists && (!lstat(preview,&old) && old.st_dev==stage.st_dev && old.st_ino==stage.st_ino)) return false;
    if (!backup(&state,ops)) return false;
    if (with_preview && !backup(&image,ops)) { rollback(&state,ops); return false; }
    if (move(ops,staging,destination)) { rollback(&image,ops); rollback(&state,ops); return false; }
    /* Promotion committed. Failed cleanup leaves a discoverable recovery file;
     * it must not turn a successful replacement into a reported failed transfer. */
    if (image.moved) (void)remove(image.recovery);
    if (state.moved) (void)remove(state.recovery);
    return true;
}
bool vp_state_install_with_ops(const char *staging,const char *destination,const VpStateFileOps *ops) {
    return install(staging,destination,ops,true);
}
bool vp_save_install_with_ops(const char *staging,const char *destination,const VpStateFileOps *ops) {
    return vp_save_file_raw(staging) && install(staging,destination,ops,false);
}
bool vp_state_install(const char *staging,const char *destination) {
    return vp_state_install_with_ops(staging,destination,NULL);
}
bool vp_save_install(const char *staging,const char *destination) {
    return vp_save_install_with_ops(staging,destination,NULL);
}
