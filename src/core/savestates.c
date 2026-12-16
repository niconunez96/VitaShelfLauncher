#include "savestates.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This parser consumes the entire response, including unknown values. It never
 * searches for a key inside a string or nested object. Limits also bound work. */
typedef struct { const unsigned char *p; unsigned depth; } Json;
typedef struct { int64_t seconds; unsigned fraction; } StateTime;

static void ws(Json *j) {
    while (*j->p==' ' || *j->p=='\n' || *j->p=='\r' || *j->p=='\t') j->p++;
}
static bool take(Json *j, char c) {
    ws(j);
    if (*j->p != (unsigned char)c) return false;
    j->p++; return true;
}
static int hex(unsigned char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}
static bool hex4(Json *j, unsigned *n) {
    unsigned i; *n=0;
    for (i=0;i<4;i++) {
        int h=hex(*j->p);
        if (h<0) return false;
        *n=(*n<<4)|(unsigned)h; j->p++;
    }
    return true;
}
/* Non-strict capture is for keys: a long unknown key is still valid JSON. */
static bool string(Json *j, char *out, size_t cap, bool strict) {
    size_t used=0; bool fits=true;
    if (!take(j,'"')) return false;
    while (*j->p && *j->p!='"') {
        unsigned cp=*j->p++, n=1, k; unsigned char bytes[4];
        if (cp<32) return false;
        if (cp=='\\') {
            unsigned c=*j->p++;
            if (!c) return false;
            if (c=='u') {
                if (!hex4(j,&cp)) return false;
                if (cp>=0xd800 && cp<=0xdbff) {
                    unsigned low;
                    if (*j->p!='\\') return false;
                    j->p++;
                    if (*j->p!='u') return false;
                    j->p++;
                    if (!hex4(j,&low) || low<0xdc00 || low>0xdfff) return false;
                    cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);
                } else if (cp>=0xdc00 && cp<=0xdfff) return false;
            } else {
                switch (c) {
                    case '"': case '\\': case '/': cp=c; break;
                    case 'b': cp=8; break; case 'f': cp=12; break;
                    case 'n': cp=10; break; case 'r': cp=13; break;
                    case 't': cp=9; break; default: return false;
                }
            }
        } else if (cp>=128) {
            unsigned min;
            if (cp>=0xc2 && cp<=0xdf) { n=2; cp&=31; min=128; }
            else if (cp>=0xe0 && cp<=0xef) { n=3; cp&=15; min=2048; }
            else if (cp>=0xf0 && cp<=0xf4) { n=4; cp&=7; min=65536; }
            else return false;
            for (k=1;k<n;k++) {
                unsigned c=*j->p;
                if ((c&0xc0)!=0x80) return false;
                j->p++; cp=(cp<<6)|(c&63);
            }
            if (cp<min || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff)) return false;
        }
        if (cp<128) { n=1; bytes[0]=(unsigned char)cp; }
        else if (cp<2048) { n=2; bytes[0]=(unsigned char)(0xc0|(cp>>6)); bytes[1]=(unsigned char)(0x80|(cp&63)); }
        else if (cp<65536) { n=3; bytes[0]=(unsigned char)(0xe0|(cp>>12)); bytes[1]=(unsigned char)(0x80|((cp>>6)&63)); bytes[2]=(unsigned char)(0x80|(cp&63)); }
        else { n=4; bytes[0]=(unsigned char)(0xf0|(cp>>18)); bytes[1]=(unsigned char)(0x80|((cp>>12)&63)); bytes[2]=(unsigned char)(0x80|((cp>>6)&63)); bytes[3]=(unsigned char)(0x80|(cp&63)); }
        if (out) {
            if (cp<32 || used+n>=cap) fits=false;
            if (fits) memcpy(out+used,bytes,n);
        }
        used+=n;
    }
    if (*j->p!='"') return false;
    j->p++;
    if (out && cap) out[fits?used:0]=0;
    return !strict || fits;
}
static bool literal(Json *j, const char *s) {
    ws(j);
    while (*s) { if (*j->p!=(unsigned char)*s++) return false; j->p++; }
    return true;
}
static bool number(Json *j) {
    ws(j);
    if (*j->p=='-') j->p++;
    if (*j->p=='0') j->p++;
    else {
        if (*j->p<'1' || *j->p>'9') return false;
        do { j->p++; } while (*j->p>='0' && *j->p<='9');
    }
    if (*j->p=='.') {
        j->p++;
        if (!isdigit(*j->p)) return false;
        while (isdigit(*j->p)) j->p++;
    }
    if (*j->p=='e' || *j->p=='E') {
        j->p++;
        if (*j->p=='+' || *j->p=='-') j->p++;
        if (!isdigit(*j->p)) return false;
        while (isdigit(*j->p)) j->p++;
    }
    return true;
}
static bool value(Json *j) {
    unsigned char open, close;
    ws(j); open=*j->p;
    if (open=='"') return string(j,NULL,0,false);
    if (open=='t') return literal(j,"true");
    if (open=='f') return literal(j,"false");
    if (open=='n') return literal(j,"null");
    if (open!='{' && open!='[') return number(j);
    if (++j->depth>32) return false;
    close=open=='{'?'}':']'; j->p++;
    ws(j);
    if (*j->p!=close) for (;;) {
        if (open=='{' && (!string(j,NULL,0,false) || !take(j,':'))) return false;
        if (!value(j)) return false;
        ws(j);
        if (*j->p!=',') break;
        j->p++;
    }
    if (!take(j,(char)close)) return false;
    j->depth--; return true;
}
static bool decimal(const char *s) {
    size_t i, n;
    if (!s || !(n=strlen(s)) || n>=32 || (n>1 && *s=='0')) return false;
    for (i=0;i<n;i++) if (s[i]<'0' || s[i]>'9') return false;
    return true;
}
static bool id(Json *j, char *out) {
    const unsigned char *start; size_t n;
    ws(j);
    if (*j->p=='"') return string(j,out,32,true) && decimal(out);
    start=j->p;
    while (*j->p>='0' && *j->p<='9') j->p++;
    n=(size_t)(j->p-start);
    if (!n || n>=32) return false;
    memcpy(out,start,n); out[n]=0;
    return decimal(out);
}
static int digits(const char *s, unsigned n) {
    unsigned i; int v=0;
    for (i=0;i<n;i++) { if (s[i]<'0' || s[i]>'9') return -1; v=v*10+s[i]-'0'; }
    return v;
}
static bool timestamp(const char *s, StateTime *out) {
    static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    int y,m,d,h,min,sec, leap, tz=0, sign=1, th,tm, year;
    unsigned frac=0, count=0; int64_t total=0;
    size_t len=strlen(s); const char *p;
    if (len<19 || len>=40) return false;
    y=digits(s,4); m=digits(s+5,2); d=digits(s+8,2);
    h=digits(s+11,2); min=digits(s+14,2); sec=digits(s+17,2);
    leap=y%4==0 && (y%100!=0 || y%400==0);
    if (y<1 || m<1 || m>12 || d<1 || d>days[m-1]+(m==2 && leap) ||
        h<0 || h>23 || min<0 || min>59 || sec<0 || sec>59 ||
        s[4]!='-' || s[7]!='-' || (s[10]!='T' && s[10]!=' ') || s[13]!=':' || s[16]!=':') return false;
    p=s+19;
    if (*p=='.') {
        p++;
        while (*p>='0' && *p<='9') {
            if (++count>9) return false;
            frac=frac*10+(unsigned)(*p++-'0');
        }
        if (!count) return false;
        while (count++<9) frac*=10;
    }
    if (*p=='Z') p++;
    else if (*p=='+' || *p=='-') {
        sign=*p++=='+'?1:-1;
        if (strlen(p)!=5 || p[2]!=':') return false;
        th=digits(p,2); tm=digits(p+3,2);
        if (th<0 || th>23 || tm<0 || tm>59) return false;
        tz=sign*(th*3600+tm*60); p+=5;
    }
    if (*p) return false;
    year=y-1;
    total=(int64_t)year*365+year/4-year/100+year/400;
    for (year=1;year<m;year++) total+=days[year-1]+(year==2 && leap);
    total+=d-1;
    out->seconds=total*86400+h*3600+min*60+sec-tz; out->fraction=frac;
    return true;
}
static bool screenshot(Json *j, char *out) {
    bool seen=false;
    ws(j);
    if (*j->p=='n') return literal(j,"null");
    if (!take(j,'{')) return false;
    ws(j);
    if (*j->p!='}') for (;;) {
        char key[64];
        if (!string(j,key,sizeof(key),false) || !take(j,':')) return false;
        if (!strcmp(key,"id")) { if (seen || !id(j,out)) return false; seen=true; }
        else if (!value(j)) return false;
        ws(j); if (*j->p!=',') break; j->p++;
    }
    return take(j,'}') && seen;
}
static bool item(Json *j, VpRemoteState *state, char *rom) {
    unsigned seen=0; StateTime time;
    if (!take(j,'{')) return false;
    ws(j);
    if (*j->p!='}') for (;;) {
        char key[64]; unsigned bit=0;
        if (!string(j,key,sizeof(key),false) || !take(j,':')) return false;
        if (!strcmp(key,"id")) bit=1;
        else if (!strcmp(key,"rom_id")) bit=2;
        else if (!strcmp(key,"updated_at")) bit=4;
        else if (!strcmp(key,"file_name") || !strcmp(key,"name")) bit=8;
        else if (!strcmp(key,"emulator")) bit=16;
        else if (!strcmp(key,"screenshot")) bit=32;
        else if (!strcmp(key,"missing_from_fs") || !strcmp(key,"is_missing") || !strcmp(key,"missing")) bit=64;
        if (bit && (seen&bit)) return false;
        seen|=bit; ws(j);
        switch (bit) {
            case 1: if (!id(j,state->id)) return false; break;
            case 2: if (!id(j,rom)) return false; break;
            case 4: if (!string(j,state->updated_at,sizeof(state->updated_at),true) || !timestamp(state->updated_at,&time)) return false; break;
            case 8: if (!string(j,state->name,sizeof(state->name),true)) return false; break;
            case 16:
                if (*j->p=='n') { if (!literal(j,"null")) return false; }
                else if (!string(j,state->emulator,sizeof(state->emulator),true)) return false;
                break;
            case 32: if (!screenshot(j,state->screenshot_id)) return false; break;
            case 64:
                if (*j->p=='t') { if (!literal(j,"true")) return false; state->missing=true; }
                else if (!literal(j,"false")) return false;
                break;
            default: if (!value(j)) return false;
        }
        ws(j); if (*j->p!=',') break; j->p++;
    }
    return take(j,'}') && (seen&7)==7;
}
static bool newer(const VpRemoteState *a, const VpRemoteState *b) {
    StateTime x,y;
    (void)timestamp(a->updated_at,&x); (void)timestamp(b->updated_at,&y);
    if (x.seconds!=y.seconds) return x.seconds>y.seconds;
    return x.fraction>y.fraction;
}
bool vp_states_parse(const char *json, const char *rom_id, VpStateList *out) {
    Json j; size_t n;
    if (!out) return false;
    memset(out,0,sizeof(*out));
    if (!json || !decimal(rom_id)) return false;
    for (n=0;n<=VP_FETCH_RESPONSE_SIZE && json[n];n++) {}
    if (n>VP_FETCH_RESPONSE_SIZE) return false;
    j.p=(const unsigned char *)json; j.depth=0;
    if (!take(&j,'[')) return false;
    ws(&j);
    if (*j.p!=']') for (;;) {
        VpRemoteState state={0}; char rom[32]; size_t pos, count;
        if (!item(&j,&state,rom)) goto fail;
        if (!strcmp(rom,rom_id)) {
            count=out->count;
            for (pos=0;pos<count && !newer(&state,&out->states[pos]);pos++) {}
            if (count==VP_STATE_MAX_REMOTE) out->truncated=true;
            else out->count++;
            if (pos<VP_STATE_MAX_REMOTE) {
                size_t end=out->count-1;
                if (end>pos) memmove(out->states+pos+1,out->states+pos,(end-pos)*sizeof(state));
                out->states[pos]=state;
            }
        }
        ws(&j); if (*j.p!=',') break; j.p++;
    }
    if (!take(&j,']')) goto fail;
    ws(&j); if (*j.p) goto fail;
    return true;
fail:
    memset(out,0,sizeof(*out)); return false;
}

static bool ascii_alnum(unsigned char c) {
    return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9');
}
static bool ipv6(const char *p,const char *end) {
    unsigned groups=0; bool compressed=false;
    if (p<end && *p==':') {
        if (end-p<2 || p[1]!=':') return false;
        compressed=true; p+=2;
    }
    while (p<end) {
        unsigned digits_count=0;
        while (p<end && hex((unsigned char)*p)>=0) { digits_count++; p++; }
        if (!digits_count || digits_count>4 || ++groups>8) return false;
        if (p==end) break;
        if (*p++!=':') return false;
        if (p<end && *p==':') {
            if (compressed) return false;
            compressed=true; p++;
        } else if (p==end) return false;
    }
    return compressed?groups<8:groups==8;
}
static bool authority_valid(const char *p,const char *end) {
    const char *host_end,*label;
    if (p==end) return false;
    if (*p=='[') {
        host_end=p+1;
        while (host_end<end && *host_end!=']') host_end++;
        if (host_end==end || !ipv6(p+1,host_end)) return false;
        p=host_end+1;
    } else {
        host_end=p;
        while (host_end<end && *host_end!=':') host_end++;
        if (host_end==p || host_end-p>253) return false;
        label=p;
        while (p<host_end) {
            if (*p=='.') {
                if (p==label || p-label>63 || p[-1]=='-') return false;
                label=p+1;
            } else if (!ascii_alnum((unsigned char)*p) && *p!='-') return false;
            else if (p==label && *p=='-') return false;
            p++;
        }
        if ((p>label && (p-label>63 || p[-1]=='-'))) return false;
    }
    if (p<end) {
        unsigned port=0;
        if (*p++!=':' || p==end) return false;
        while (p<end) {
            if (*p<'0' || *p>'9') return false;
            port=port*10+(unsigned)(*p++-'0');
            if (port>65535) return false;
        }
        if (!port) return false;
    }
    return true;
}
static bool base(const char *s, char *out, size_t cap) {
    const char *authority, *path, *p; size_t n;
    if (!s) return false;
    if (!strncmp(s,"https://",8)) authority=s+8;
    else if (!strncmp(s,"http://",7)) authority=s+7;
    else return false;
    path=strchr(authority,'/'); if (!path) path=s+strlen(s);
    if (!authority_valid(authority,path)) return false;
    for (p=path;*p;p++) {
        unsigned char c=(unsigned char)*p;
        if (!ascii_alnum(c) && !strchr("/-._~:!$&'()*+,;=",c)) return false;
        if (c=='/' && (p[1]=='.') && (p[2]=='/' || p[2]==0 || (p[2]=='.' && (p[3]=='/' || p[3]==0)))) return false;
    }
    n=strlen(s); while (n && s[n-1]=='/') n--;
    if (n+5>=cap) return false;
    memcpy(out,s,n); out[n]=0;
    if (n<4 || strcmp(out+n-4,"/api")) memcpy(out+n,"/api",5);
    return true;
}
static bool url(VpSyncKind kind, const char *base_url, const char *value_id, const char *core,
                bool content, char *dest, size_t cap) {
    char prefix[VP_STATE_PATH], encoded[64*3+1]; size_t used=0,i; int n;
    static const char h[]="0123456789ABCDEF";
    if (!dest || !cap) return false;
    dest[0]=0;
    if ((kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES) ||
        !decimal(value_id) || !base(base_url,prefix,sizeof(prefix))) return false;
    if (core) {
        if (!*core || strlen(core)>=64) return false;
        for (i=0;core[i];i++) {
            unsigned char c=(unsigned char)core[i];
            if (c<32 || c==127) return false;
            if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-' || c=='_' || c=='.' || c=='~') encoded[used++]=(char)c;
            else { encoded[used++]='%'; encoded[used++]=h[c>>4]; encoded[used++]=h[c&15]; }
        }
    }
    encoded[used]=0;
    const char *resource=kind==VP_SYNC_SAVES?"saves":"states";
    if (content) n=snprintf(dest,cap,"%s/%s/%s/content",prefix,resource,value_id);
    else n=snprintf(dest,cap,"%s/%s?rom_id=%s%s%s",prefix,resource,value_id,core?"&emulator=":"",encoded);
    if (n<0 || (size_t)n>=cap) { dest[0]=0; return false; }
    return true;
}
bool vp_sync_list_url(VpSyncKind kind,const char *s,const char *rom,char *out,size_t cap) { return url(kind,s,rom,NULL,false,out,cap); }
bool vp_sync_content_url(VpSyncKind kind,const char *s,const char *state,char *out,size_t cap) { return url(kind,s,state,NULL,true,out,cap); }
bool vp_sync_upload_url(VpSyncKind kind,const char *s,const char *rom,const char *core,char *out,size_t cap) {
    if (!core) { if (out && cap) out[0]=0; return false; }
    return url(kind,s,rom,core,false,out,cap);
}
bool vp_sync_update_url(VpSyncKind kind,const char *base_url,const char *id,char *dest,size_t cap) {
    char prefix[VP_STATE_PATH];
    const char *resource;
    int n;
    if (!dest || !cap) return false;
    dest[0]=0;
    if ((kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES) || !decimal(id) ||
        !base(base_url,prefix,sizeof(prefix))) return false;
    resource=kind==VP_SYNC_SAVES?"saves":"states";
    n=snprintf(dest,cap,"%s/%s/%s",prefix,resource,id);
    if (n<0 || (size_t)n>=cap) { dest[0]=0; return false; }
    return true;
}
bool vp_states_list_url(const char *s,const char *rom,char *out,size_t cap) { return vp_sync_list_url(VP_SYNC_STATES,s,rom,out,cap); }
bool vp_states_content_url(const char *s,const char *id,char *out,size_t cap) { return vp_sync_content_url(VP_SYNC_STATES,s,id,out,cap); }
bool vp_states_upload_url(const char *s,const char *rom,const char *core,char *out,size_t cap) { return vp_sync_upload_url(VP_SYNC_STATES,s,rom,core,out,cap); }

typedef struct { const char *id, *name, *alias; } Core;
static const Core cores[]={
    {"snes9x","Snes9x",NULL}, {"snes9x2010","Snes9x 2010",NULL},
    {"mgba","mGBA",NULL},
    {"snes9x2005","Snes9x 2005",NULL}, {"snes9x2005_plus","Snes9x 2005 Plus",NULL},
    {"fceumm","FCEUmm",NULL}, {"gpsp","gpSP",NULL}, {"gambatte","Gambatte",NULL},
    {"genesis_plus_gx","Genesis Plus GX",NULL}, {"pcsx_rearmed","PCSX-ReARMed",NULL},
    {"mednafen_pce_fast","Beetle PCE Fast",NULL}, {"stella2014","Stella 2014",NULL},
    {"mednafen_wswan","Beetle Cygne",NULL}, {"fbneo","FinalBurn Neo","FBNeo"},
    {"fbalpha","FB Alpha",NULL}, {"fbalpha2012","FB Alpha 2012",NULL},
    {"fbalpha2012_cps1","FB Alpha 2012 CPS-1",NULL},
    {"fbalpha2012_cps2","FB Alpha 2012 CPS-2",NULL},
    {"fbalpha2012_neogeo","FB Alpha 2012 Neo Geo",NULL},
    {"mame2000","MAME 2000",NULL}, {"mame2003","MAME 2003",NULL},
    {"mame2003plus","MAME 2003-Plus",NULL}
};
static bool equal(const char *a,const char *b) {
    if (!a || !b) return false;
    while (*a && *b) { if (tolower((unsigned char)*a++)!=tolower((unsigned char)*b++)) return false; }
    return *a==*b;
}
static const Core *core_find(const char *value) {
    size_t i; char file[96];
    if (!value || !*value) return NULL;
    if (!strncmp(value,"app0:/",6)) value+=6;
    for (i=0;i<sizeof(cores)/sizeof(cores[0]);i++) {
        (void)snprintf(file,sizeof(file),"%s_libretro.self",cores[i].id);
        if (equal(value,cores[i].id) || equal(value,cores[i].name) ||
            equal(value,cores[i].alias) || equal(value,file)) return &cores[i];
    }
    return NULL;
}
bool vp_states_core_info(const char *value,char *id_out,size_t id_cap,char *name,size_t name_cap) {
    const Core *c=core_find(value);
    if (id_out && id_cap) id_out[0]=0;
    if (name && name_cap) name[0]=0;
    if (!c || !id_out || !name || strlen(c->id)>=id_cap || strlen(c->name)>=name_cap) return false;
    strcpy(id_out,c->id); strcpy(name,c->name); return true;
}
bool vp_states_core_matches(const char *remote,const char *local) {
    const Core *a=core_find(remote), *b=core_find(local);
    return a && b && a==b;
}
bool vp_saves_supported_name(const char *name) {
    const char *dot;
    if (!name || !*name || strchr(name,'/') || strchr(name,'\\')) return false;
    dot=strrchr(name,'.');
    return dot && dot!=name && (equal(dot,".srm") || equal(dot,".sav"));
}
VpSyncSupport vp_sync_support(const VpItem *item,const VpLaunchConfig *config) {
    VpSyncSupport out={0}; const VpLaunchProfile *profile=NULL;
    char key[VP_TEXT]; const Core *core;
    if (!item || !config || item->source!=VP_SOURCE_ROMM || item->kind!=VP_KIND_ROM ||
        !item->installed || item->multi_file) return out;
    if (vp_rom_launch_key(item,key,sizeof(key))) profile=vp_launch_config_find(config,key);
    if (!profile) profile=vp_launch_config_find(config,item->platform);
    if (!profile && vp_platform_is_arcade(item->platform)) profile=vp_launch_config_find(config,"arcade");
    if (!profile) return out;
    if (!strcmp(profile->titleid,"DSVITA000") && vp_platform_is_nds(item->platform))
        out.backend=VP_SYNC_BACKEND_DSVITA;
    else if (!strcmp(profile->titleid,"AZAHARPSV") &&
        (equal(item->platform,"3ds") || equal(item->platform,"n3ds") ||
         equal(item->platform,"nintendo-3ds") || equal(item->platform,"nintendo 3ds")))
        out.backend=VP_SYNC_BACKEND_AZAHAR;
    else if (!strcmp(profile->titleid,"RETROVITA") && (core=core_find(profile->core))) {
        out.backend=VP_SYNC_BACKEND_RETROARCH; out.states=true;
        out.saves=strcmp(core->id,"pcsx_rearmed") && !vp_platform_is_arcade(item->platform) &&
            strncmp(core->id,"mame",4) && strncmp(core->id,"fb",2);
        return out;
    }
    out.saves=out.states=out.backend!=VP_SYNC_BACKEND_NONE;
    return out;
}

bool vp_sync_remote_supported(VpSyncBackend backend,VpSyncKind kind,
                              const VpRemoteState *remote,bool overwrite) {
    const char *dot,*identity;
    if (!remote || remote->missing || (kind!=VP_SYNC_SAVES && kind!=VP_SYNC_STATES)) return false;
    if (backend==VP_SYNC_BACKEND_RETROARCH)
        return kind==VP_SYNC_STATES || vp_saves_supported_name(remote->name);
    if (backend!=VP_SYNC_BACKEND_DSVITA && backend!=VP_SYNC_BACKEND_AZAHAR) return false;
    if (!remote->name[0] || strchr(remote->name,'/') || strchr(remote->name,'\\') ||
        strchr(remote->name,':') || !(dot=strrchr(remote->name,'.')) || dot==remote->name) return false;
    identity=backend==VP_SYNC_BACKEND_DSVITA?"dsvita":"azahar";
    if (kind==VP_SYNC_STATES) {
        if (!equal(dot,backend==VP_SYNC_BACKEND_DSVITA?".sav":".cst")) return false;
        /* Native snapshots require explicit origin metadata as well as payload
         * validation; a .sav extension alone also describes battery saves. */
        return equal(remote->emulator,identity);
    }
    if (backend==VP_SYNC_BACKEND_DSVITA) return vp_saves_supported_name(remote->name);
    return equal(dot,".zip") && (!overwrite || equal(remote->emulator,identity));
}
bool vp_sync_upload_name(VpSyncKind kind,const VpItem *item,unsigned long long nonce,char *dest,size_t cap) {
    char stem[VP_PATH]; const char *s,*dot; size_t i,n; int written;
    if (!dest || !cap) return false;
    dest[0]=0;
    if (kind!=VP_SYNC_STATES && kind!=VP_SYNC_SAVES) return false;
    if (!item || !(s=strrchr(item->launch_target,'/')) || !*++s) return false;
    dot=strrchr(s,'.'); n=dot?(size_t)(dot-s):strlen(s);
    if (!n || n>=sizeof(stem)) return false;
    for (i=0;i<n;i++) {
        unsigned char c=(unsigned char)s[i];
        stem[i]=((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-')?(char)c:'_';
    }
    stem[n]=0;
    written=snprintf(dest,cap,"%s-%llu.%s",stem,nonce,kind==VP_SYNC_SAVES?"srm":"state");
    if (written<0 || (size_t)written>=cap) { dest[0]=0; return false; }
    return true;
}
bool vp_states_upload_name(const VpItem *item,unsigned long long nonce,char *dest,size_t cap) {
    return vp_sync_upload_name(VP_SYNC_STATES,item,nonce,dest,cap);
}
