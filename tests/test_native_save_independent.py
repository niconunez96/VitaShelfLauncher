"""Independent S1/S2/S4 safety probes; no network or user data."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

API = r'''
#define _POSIX_C_SOURCE 200809L
#include "native_save_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static unsigned moves,fail_at,fail_recovery;
static int move_probe(const char *a,const char *b,void *ctx) {
    (void)ctx; moves++;
    if (moves==fail_at || (fail_recovery && strstr(a,".vp-recovery"))) return -1;
    if (!access(b,F_OK)) return -1;
    return rename(a,b);
}
int main(int argc,char **argv) {
    VpNativeSave n={0}; VpNativeStage stage={0}; VpStatePaths paths={0};
    VpLocalState local[VP_STATE_SLOTS]; char error[VP_TEXT]={0},out[VP_STATE_PATH]={0};
    int ok=0;
    if (argc<4) return 99;
    n.backend=VP_SYNC_BACKEND_AZAHAR; n.title_id=0x0004000000123400ULL; n.extdata_id=0x1234;
    (void)snprintf(n.data_directory,sizeof(n.data_directory),"%s/data",argv[2]);
    (void)snprintf(n.extdata_directory,sizeof(n.extdata_directory),"%s/extra",argv[2]); n.count=1;
    if (!strcmp(argv[1],"upload")) {
        ok=vp_native_prepare_upload(&n,VP_SYNC_SAVES,n.data_directory,1,out,sizeof(out),error,sizeof(error));
        printf("ok=%d error=%s output=%s\n",ok,error,out); return ok?0:1;
    }
    if (!strcmp(argv[1],"download")) {
        ok=vp_native_prepare_download(&n,VP_SYNC_SAVES,argv[3],2,&stage,error,sizeof(error));
        if (ok && argc>4) {
            fail_at=(unsigned)strtoul(argv[4],NULL,10); fail_recovery=argc>5;
            VpStateFileOps ops={move_probe,NULL};
            ok=vp_native_commit_with_ops(&stage,&ops,error,sizeof(error));
        }
        printf("ok=%d error=%s targets=%u moves=%u\n",ok,error,(unsigned)stage.count,moves);
        vp_native_discard(&stage); vp_native_cleanup(); return ok?0:1;
    }
    if (!strcmp(argv[1],"resolve")) {
        VpItem item={0}; VpLaunchConfig c;
        vp_launch_config_init(&c); item.source=VP_SOURCE_ROMM; item.kind=VP_KIND_ROM; item.installed=true;
        strcpy(item.remote_id,"7"); strcpy(item.platform,argc>4?argv[4]:"3ds");
        (void)snprintf(item.launch_target,sizeof(item.launch_target),"%s",argv[3]);
        if (argc>6 && !vp_launch_config_set(&c,"rom.7",argv[6])) return 98;
        VpSyncKind kind=argc>5 && !strcmp(argv[5],"states")?VP_SYNC_STATES:VP_SYNC_SAVES;
        ok=vp_native_resolve(&item,&c,argv[2],argv[2],kind,argc>7?(size_t)strtoul(argv[7],NULL,10):0,&n,&paths,error,sizeof(error));
        printf("ok=%d error=%s backend=%u title=%016llX extra=%016llX page=%u count=%u total=%u slots=%u,%u,%u,%u\n",ok,error,(unsigned)n.backend,n.title_id,n.extdata_id,(unsigned)n.page,(unsigned)n.count,(unsigned)n.total,n.slot_number[0],n.slot_number[1],n.slot_number[2],n.slot_number[3]);
        if (ok) { int scanned=vp_native_scan(&n,kind,&paths,local,error,sizeof(error)); printf("scan=%d exists=%d path=%s error=%s\n",scanned,local[0].exists,paths.slot[0],error); }
        return ok?0:1;
    }
    if (!strcmp(argv[1],"payload")) {
        n.backend=!strcmp(argv[3],"ds")?VP_SYNC_BACKEND_DSVITA:VP_SYNC_BACKEND_AZAHAR;
        VpSyncKind kind=argc>5 && !strcmp(argv[5],"saves")?VP_SYNC_SAVES:VP_SYNC_STATES;
        ok=vp_native_prepare_download(&n,kind,argv[4],2,&stage,error,sizeof(error));
        printf("ok=%d error=%s targets=%u\n",ok,error,(unsigned)stage.count); return ok?0:1;
    }
    return 97;
}
'''
QUEUE = r'''
#define _POSIX_C_SOURCE 200809L
#include "native_save_store.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static void native_at(VpNativeSave *n,const char *root,unsigned i) {
    memset(n,0,sizeof(*n)); n->backend=VP_SYNC_BACKEND_AZAHAR; n->title_id=0x0004000000123400ULL; n->extdata_id=0x1234;
    assert(snprintf(n->data_directory,sizeof(n->data_directory),"%s/%u/data",root,i)<(int)sizeof(n->data_directory));
    assert(snprintf(n->extdata_directory,sizeof(n->extdata_directory),"%s/%u/extra",root,i)<(int)sizeof(n->extdata_directory));
}
int main(int argc,char **argv) {
    VpNativeSave n; VpNativeStage t; char error[VP_TEXT],first[VP_STATE_PATH];
    assert(argc==3);
    for (unsigned i=0;i<32;i++) {
        native_at(&n,argv[1],i);
        assert(vp_native_prepare_download(&n,VP_SYNC_SAVES,argv[2],i+1,&t,error,sizeof(error)));
        if (!i) strcpy(first,t.directory[0]);
        vp_native_discard(&t); assert(!t.count);
    }
    native_at(&n,argv[1],32);
    assert(vp_native_prepare_download(&n,VP_SYNC_SAVES,argv[2],33,&t,error,sizeof(error)));
    assert(!vp_native_commit(&t,error,sizeof(error)));
    vp_native_discard(&t); assert(t.count==2);
    assert(access(n.data_directory,F_OK) && access(n.extdata_directory,F_OK));
    vp_native_cleanup(); assert(access(first,F_OK));
    assert(!access(t.directory[0],F_OK) && !access(t.directory[1],F_OK));
    assert(vp_native_commit(&t,error,sizeof(error)) && !t.count);
    vp_native_cleanup();
    puts("64-entry cleanup saturation refuses promotion; drain preserves unqueued stage; retry succeeds: PASS");
    return 0;
}
'''
GUARDS = r'''
#define main publication_main
#include "publication_probe.c"
#undef main
int main(int argc,char **argv) {
    assert(argc==2); VpStateTask t={0}; VpRommConfig config={0}; VpItem item={0};
    vp_launch_config_init(&t.launches); item.source=VP_SOURCE_ROMM; item.kind=VP_KIND_ROM; item.installed=true;
    strcpy(item.platform,"nds"); strcpy(item.remote_id,"7");
    assert(snprintf(item.launch_target,sizeof(item.launch_target),"%s/Game.nds",argv[1])<(int)sizeof(item.launch_target));
    strcpy(t.dsvita_root,argv[1]); strcpy(config.base_url,"https://fixture.invalid/romm");
    VpSyncSupport support=vp_sync_support(&item,&t.launches); assert(support.backend==VP_SYNC_BACKEND_DSVITA && support.saves && support.states);
    assert(vp_launch_config_set(&t.launches,"rom.7","OTHER"));
    for (unsigned op=VP_STATE_OP_LIST;op<=VP_STATE_OP_PREVIEW;op++) {
        for (unsigned kind=VP_SYNC_STATES;kind<=VP_SYNC_SAVES;kind++) {
            t.operation=(VpStateOperation)op; t.kind=(VpSyncKind)kind;
            assert(!vp_state_task_run(&t,&config,&item) && !requests);
            assert(!strcmp(t.error,"This launch profile does not support the requested sync mode"));
        }
    }
    assert(vp_launch_config_remove(&t.launches,"rom.7"));
    strcpy(t.selected.id,"9"); strcpy(t.selected.name,"remote.sav"); strcpy(t.selected.emulator,"gpsp");
    t.kind=VP_SYNC_STATES;t.operation=VP_STATE_OP_PULL;
    assert(!vp_state_task_run(&t,&config,&item) && !requests);
    assert(!strcmp(t.error,"Remote filename or emulator does not match this native save format"));
    strcpy(item.platform,"3ds"); support=vp_sync_support(&item,&t.launches); assert(support.backend==VP_SYNC_BACKEND_AZAHAR);
    assert(vp_launch_config_set(&t.launches,"rom.7","RETROVITA:app0:/gpsp_libretro.self"));
    support=vp_sync_support(&item,&t.launches); assert(support.backend==VP_SYNC_BACKEND_RETROARCH && support.saves && support.states);
    item.multi_file=true; support=vp_sync_support(&item,&t.launches); assert(!support.saves && !support.states);
    VpStateScreen screen={0}; screen.support=(VpSyncSupport){VP_SYNC_BACKEND_RETROARCH,false,true}; screen.kind=VP_SYNC_SAVES;screen.ready=true;screen.row=1;screen.local[0].exists=true;
    for (unsigned input=VP_STATE_INPUT_CROSS;input<=VP_STATE_INPUT_REFRESH;input++) assert(vp_state_screen_input(&screen,(VpStateInput)input)==VP_STATE_OP_NONE);
    puts("effective profile precedence, all unsupported worker operations, incompatible native origin, unavailable UI modes: PASS");
    return 0;
}
'''
PUBLICATION_PREFIX = r'''
#define _POSIX_C_SOURCE 200809L
#include "savestate_sync.h"
#include "savestate_http.h"
#include "ui_presentation.h"
#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static VpApp app;
static VpStateScreen state_screen;
static struct { VpStateTask states; VpItem item; } background_job;
static VpRommConnection romm_connection;
static VpLibraryModal library_modal;
static bool state_textures_dirty;
static void show_notification(VpApp *a,const char *f,...) { (void)a;(void)f; }
static bool state_job_start(VpStateOperation op) { (void)op;return true; }
static unsigned requests;
long vp_states_http_json(const VpRommConfig *c,const char *u,char *o,size_t n,char *e,size_t en) { (void)c;(void)u;(void)e;(void)en;requests++;(void)snprintf(o,n,"[]");return 200; }
bool vp_states_http_download(const VpRommConfig *c,const char *u,const char *p,size_t n,char *e,size_t en) { (void)c;(void)u;(void)p;(void)n;(void)e;(void)en;requests++;return false; }
#define SAVE_STUB(name) bool name(const VpRommConfig *c,const char *u,const char *s,const char *f,char *o,size_t n,char *e,size_t en) { (void)c;(void)u;(void)s;(void)f;(void)o;(void)n;(void)e;(void)en;requests++;return false; }
#define STATE_STUB(name) bool name(const VpRommConfig *c,const char *u,const char *s,const char *f,const char *p,char *o,size_t n,char *e,size_t en) { (void)c;(void)u;(void)s;(void)f;(void)p;(void)o;(void)n;(void)e;(void)en;requests++;return false; }
SAVE_STUB(vp_saves_http_upload)
SAVE_STUB(vp_saves_http_update)
STATE_STUB(vp_states_http_upload)
STATE_STUB(vp_states_http_update)
'''
PUBLICATION_SUFFIX = r'''

int main(int argc,char **argv) {
    assert(argc==4); VpStateTask *t=&background_job.states;
    library_modal=VP_LIBRARY_MODAL_SAVESTATES;
    app.catalog.count=1; strcpy(app.catalog.items[0].id,"romm:7"); strcpy(background_job.item.id,"romm:7");
    state_screen.kind=t->kind=VP_SYNC_SAVES;
    state_screen.generation=t->generation=3; romm_connection.revision=4;
    state_screen.support=(VpSyncSupport){VP_SYNC_BACKEND_AZAHAR,true,true};
    t->operation=VP_STATE_OP_PULL; t->native.backend=VP_SYNC_BACKEND_AZAHAR;
    t->native.title_id=0x0004000000123400ULL; t->native.extdata_id=0x1234;
    assert(snprintf(t->native.data_directory,sizeof(t->native.data_directory),"%s/data",argv[2])<(int)sizeof(t->native.data_directory));
    assert(snprintf(t->native.extdata_directory,sizeof(t->native.extdata_directory),"%s/extra",argv[2])<(int)sizeof(t->native.extdata_directory));
    assert(vp_native_prepare_download(&t->native,t->kind,argv[3],100,&t->native_stage,t->error,sizeof(t->error)));
    strcpy(t->staging,argv[3]);
    if (!strcmp(argv[1],"item")) strcpy(app.catalog.items[0].id,"romm:8");
    if (!strcmp(argv[1],"generation")) state_screen.generation=5;
    if (!strcmp(argv[1],"revision")) romm_connection.revision=5;
    if (!strcmp(argv[1],"kind")) state_screen.kind=VP_SYNC_STATES;
    if (!strcmp(argv[1],"closed")) library_modal=VP_LIBRARY_MODAL_ACTIONS;
    /* Publication must not re-open or re-extract the ZIP. */
    FILE *f=fopen(argv[3],"wb"); assert(f && fwrite("NOT A ZIP",1,9,f)==9 && !fclose(f));
    state_job_publish(true,4);
    assert(!requests && !t->staging[0]);
    printf("publication %s completed\n",argv[1]);
    vp_native_cleanup();
    return 0;
}
'''
API_CASES = r'''
import hashlib, os, pathlib, struct, subprocess, warnings, zipfile
S = pathlib.Path(os.environ["VP_INDEPENDENT_SCRATCH"])
ROOT = S / "own-fixtures"
ROOT.mkdir(exist_ok=True)
BIN = S / "api_probe"
TITLE = 0x0004000000123400
META = b"\x00" * 16
ERROR = "Invalid or unsafe native ZIP: layout, identity, components, limits or CRC mismatch"

def put(p, data):
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)

def live(root):
    result = {}
    for name in ("data", "extra", "other"):
        d = root / name
        if d.exists():
            for p in sorted(d.rglob("*")):
                if p.is_file():
                    result[str(p.relative_to(root))] = hashlib.sha256(p.read_bytes()).hexdigest()
    return result

def run(args):
    cmd = [str(BIN), *map(str, args)]
    p = subprocess.run(cmd, cwd=S, capture_output=True, text=True)
    print("COMMAND", " ".join(cmd), "EXIT", p.returncode, "STDOUT", repr(p.stdout), "STDERR", repr(p.stderr), flush=True)
    assert p.stderr == ""
    return p

def manifest(data=True, extra=True, title=TITLE):
    return (f"VitaShelf-Azahar-1\nTitle={title:016X}\nExtdata=0000000000001234\nData={int(data)}\nExtra={int(extra)}\n").encode()

def entries(data=True, extra=True):
    out = [("manifest.txt", manifest(data, extra))]
    if data:
        out += [("data/", b""), ("data/00000001/", b""), ("data/00000001.metadata", META), ("data/00000001/progress", b"REMOTE-MAIN")]
    if extra:
        out += [("extra/", b""), ("extra/user/", b""), ("extra/metadata", META), ("extra/user/progress", b"REMOTE-EXTRA")]
    return out

def bundle(path, members):
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_STORED) as z:
            for name, data in members:
                z.writestr(name, data)

def old(root):
    put(root / "data/00000001/progress", b"ORIGINAL-MAIN")
    put(root / "data/00000001.metadata", META)
    put(root / "extra/user/progress", b"ORIGINAL-EXTRA")
    put(root / "extra/metadata", META)
    put(root / "other/progress", b"UNRELATED")

checks = 0
victim = ROOT / "victim"
old(victim)
before = live(victim)

def reject(label, members=None, change=None):
    global checks
    path = ROOT / (label + ".zip")
    bundle(path, entries() if members is None else members)
    if change:
        change(path)
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    p = run(["download", victim, path])
    assert p.returncode == 1 and p.stdout == f"ok=0 error={ERROR} targets=0 moves=0\n", label
    assert live(victim) == before and hashlib.sha256(path.read_bytes()).hexdigest() == digest, label
    assert not list(victim.glob("*.vp-stage-*")), label
    print("SHA256 LIVE AND INPUT UNCHANGED", label, flush=True)
    checks += 1

for name in ("../escaped", "/absolute", "data/00000001/../../escaped", "data//bad", "data/./bad", "data/00000001/ux0:bad", "data/00000001/back\\slash", "data/00000001/PROGRESS", "Data/other", "system/title", "other/progress", "data/00000001/trailing."):
    reject("badpath-" + str(checks), entries() + [(name, b"EVIL")])
reject("duplicate", entries() + [("data/00000001/progress", b"DUP")])
reject("missing-manifest", entries()[1:])
reject("wrong-title", [("manifest.txt", manifest(title=TITLE + 1))] + entries()[1:])
reject("bad-manifest", [("manifest.txt", manifest() + b"ignored=1\n")] + entries()[1:])
reject("missing-main-metadata", [(n,b) for n,b in entries() if n != "data/00000001.metadata"])
reject("short-metadata", [(n,b"bad" if n == "extra/metadata" else b) for n,b in entries()])
reject("implicit-parent", [(n,b) for n,b in entries() if n != "data/00000001/"])
info = zipfile.ZipInfo("data/00000001/link")
info.create_system = 3
info.external_attr = 0o120777 << 16
reject("symlink", entries() + [(info, b"../../other/progress")])

def corrupt(path):
    b = path.read_bytes()
    assert b.count(b"REMOTE-MAIN") == 1
    path.write_bytes(b.replace(b"REMOTE-MAIN", b"CORRUPTMAIN"))
reject("crc", change=corrupt)

def encrypt(path):
    b = bytearray(path.read_bytes())
    for sig, off in ((b"PK\x03\x04",6),(b"PK\x01\x02",8)):
        start=0
        while True:
            at = b.find(sig,start)
            if at < 0: break
            b[at+off] |= 1
            start = at+4
    path.write_bytes(b)
reject("encrypted", change=encrypt)
reject("entry-limit", entries() + [(f"data/00000001/file-{i}",b"") for i in range(1016)])

def huge(path, aggregate=False):
    with zipfile.ZipFile(path, "a", compression=zipfile.ZIP_DEFLATED) as z:
        for i in range(4 if aggregate else 1):
            with z.open(f"data/00000001/huge-{i}","w") as f:
                chunk = b"\x00" * 1048576
                for _ in range(61 if aggregate else 64): f.write(chunk)
                if not aggregate: f.write(b"x")
reject("file-expanded-limit", change=huge)
reject("total-expanded-limit", change=lambda p: huge(p, True))

# Positive boundary: manifest + 8 base entries + 1015 files = 1024 entries.
limit = ROOT / "entry-boundary.zip"
bundle(limit, entries() + [(f"data/00000001/file-{i}",b"") for i in range(1015)])
p=run(["download",victim,limit]); assert p.returncode==0 and live(victim)==before
checks+=1

# Source-generated archive must preserve all bytes and exclude other titles.
source = ROOT / "source"
old(source)
put(source / "extra/boss/job", b"BOSS")
put(source / "extra/icon", b"ICON")
p = run(["upload", source, "unused"]); assert p.returncode==0
archive = source / "data.vp-upload-1.zip"
with zipfile.ZipFile(archive) as z:
    assert z.read("data/00000001/progress") == b"ORIGINAL-MAIN"
    assert z.read("extra/user/progress") == b"ORIGINAL-EXTRA"
    assert z.read("data/00000001.metadata") == META and z.read("extra/metadata") == META
    assert z.read("extra/boss/job") == b"BOSS" and z.read("extra/icon") == b"ICON"
    assert all(not x.startswith("other") for x in z.namelist())
first = ROOT / "first"
p = run(["download", first, archive, 0]); assert p.returncode==0
assert live(first) == {k:v for k,v in live(source).items() if not k.startswith("other/")}
assert not list(first.glob("*.vp-recovery"))
checks+=1

# Missing resolvable extdata is allowed; must not erase an existing remote-omitted target.
mainonly = ROOT / "main-only.zip"
bundle(mainonly, entries(extra=False))
p=run(["download",victim,mainonly,0]); assert p.returncode==0
assert (victim/"extra/user/progress").read_bytes()==b"ORIGINAL-EXTRA"
assert (victim/"data/00000001/progress").read_bytes()==b"REMOTE-MAIN"
checks+=1
old(victim)
# Every backup/promotion failure rolls both targets back, and cleanup cannot erase originals.
good=ROOT/"good.zip"; bundle(good,entries())
for nth in (1,2,3,4):
    p=run(["download",victim,good,nth]); assert p.returncode==1 and live(victim)==before
    assert not list(victim.glob("*.vp-recovery"))
    checks+=1
p=run(["download",victim,good,4,"fail-recovery"]); assert p.returncode==1
assert (victim/"data.vp-recovery/00000001/progress").read_bytes()==b"ORIGINAL-MAIN"
assert (victim/"extra.vp-recovery/user/progress").read_bytes()==b"ORIGINAL-EXTRA"
checks+=1

# Synthetic native identities, real Vita layout, first restore and slot boundaries.
rom = bytearray(0xa00)
rom[0x100:0x104]=b"NCCH"; struct.pack_into("<I",rom,0x104,5)
struct.pack_into("<Q",rom,0x118,TITLE); struct.pack_into("<I",rom,0x180,0x400); rom[0x18f]=4
for offset in (0x3c8,0x400): struct.pack_into("<Q",rom,offset,TITLE)
struct.pack_into("<Q",rom,0x430,0x1234)
rompath=ROOT/"roms/Game.cxi"; put(rompath,rom)
for page, slots, count in ((0,"1,2,3,4",4),(1,"5,6,7,8",4),(2,"9,0,0,0",1),(99,"9,0,0,0",1)):
    p=run(["resolve",ROOT/"azahar",rompath,"3ds","states","AZAHARPSV",page])
    assert p.returncode==0 and f"count={count} total=9 slots={slots}" in p.stdout and "scan=1 exists=0" in p.stdout
    checks+=1
p=run(["resolve",ROOT/"azahar",rompath]); assert p.returncode==0 and "/sdmc/title/00040000/00123400/data" in p.stdout
for label, mutate in (("encrypted",lambda r:r.__setitem__(0x18f,0)),("inconsistent-exheader",lambda r:r.__setitem__(0x400,1)),("ambiguous-extdata",lambda r:(r.__setitem__(0x44f,2),struct.pack_into("<Q",r,0x440,0x1234 | (0x5678 << 20))))):
    altered=bytearray(rom); mutate(altered); rp=ROOT/"roms"/(label+".cxi"); put(rp,altered)
    p=run(["resolve",ROOT/"azahar",rp]); assert p.returncode==0 and "extra=0000000000000000" in p.stdout
    checks+=1
for label, mutate in (("bad-magic",lambda r:r.__setitem__(0x100,0)),("out-of-bounds",lambda r:struct.pack_into("<I",r,0x104,6)),("system-title",lambda r:struct.pack_into("<Q",r,0x118,0x0004001000123400))):
    altered=bytearray(rom); mutate(altered); rp=ROOT/"roms"/(label+".cxi"); put(rp,altered)
    p=run(["resolve",ROOT/"azahar",rp]); assert p.returncode==1
    checks+=1
ndspath=ROOT/"roms/Game.nds"; put(ndspath,b"SYNTHETIC")
ds=b"DSVS\x03\x00\x00\x00\x00\x00\x00X"
for slot in (2,4,7,9,12): put(ROOT/f"roms/savestates/Game-{slot}.sav",ds)
put(ROOT/"roms/savestates/Unrelated-1.sav",b"not a snapshot")
for page, slots, count in ((0,"1,2,4,7",4),(1,"9,12,0,0",2)):
    p=run(["resolve",ROOT/"dsvita",ndspath,"nds","states","DSVITA000",page]); assert p.returncode==0 and f"count={count} total=6 slots={slots}" in p.stdout
    checks+=1
p=run(["resolve",ROOT/"dsvita",ndspath,"nds","saves"]); assert p.returncode==0 and "scan=1 exists=0" in p.stdout
p=run(["resolve",ROOT/"dsvita",ndspath,"nds","saves","OTHER"]); assert p.returncode==1
for label, backend, kind, data, accepted in (("ds-state","ds","states",ds,True),("ds-state-as-save","ds","saves",ds,False),("battery-as-state","ds","states",b"BATTERY",False),("battery","ds","saves",b"BATTERY",True),("cst","az","states",b"CST\x1b"+struct.pack("<Q",TITLE)+b"\0"*245,True),("wrong-cst","az","states",b"CST\x1b"+struct.pack("<Q",TITLE+1)+b"\0"*245,False)):
    path=ROOT/(label+".sav"); put(path,data); h=hashlib.sha256(data).hexdigest()
    p=run(["payload",ROOT,backend,path,kind]); assert p.returncode==(0 if accepted else 1)
    assert hashlib.sha256(path.read_bytes()).hexdigest()==h
    checks+=1
print(f"INDEPENDENT API CHECKS: {checks} PASS")
'''


class NativeSaveIndependentTest(unittest.TestCase):
    def test_native_archive_guards_queue_and_real_publication(self):
        project = Path(os.environ.get("VP_VERIFY_ROOT", Path(__file__).resolve().parents[1]))
        scratch = Path(tempfile.mkdtemp(prefix="native-independent-"))
        print(f"scratch: {scratch}", flush=True)
        env = dict(os.environ, HOME=str(scratch / "home"), TMPDIR=str(scratch / "tmp"),
                   VP_INDEPENDENT_SCRATCH=str(scratch))
        (scratch / "home").mkdir()
        (scratch / "tmp").mkdir()
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "libzip"],
                                        env=env, text=True).split()
        native = ["src/core/vitashelflauncher.c", "src/core/savestates.c",
                  "src/vita/savestate_store.c", "src/vita/native_save_store.c",
                  "src/vita/native_save_archive.c"]
        worker = native + ["src/vita/savestate_sync.c", "src/vita/savestate_session.c",
                           "src/core/i18n.c"]
        main = (project / "src/vita/main.c").read_text()
        start = main.index("static void state_job_publish(bool succeeded,unsigned long revision) {")
        body = main[start:main.index("\n}", start) + 2]
        for name, source, units in (("api_probe", API, native),
                                    ("queue_probe", QUEUE, native),
                                    ("publication_probe", PUBLICATION_PREFIX + body + PUBLICATION_SUFFIX, worker),
                                    ("guards_probe", GUARDS, worker)):
            path = scratch / (name + ".c")
            path.write_text(source)
            command = ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                       "-Iinclude", "-Isrc/vita", "-DVP_NATIVE_VITA_LAYOUT", *units,
                       str(path), *flags, "-pthread", "-o", str(scratch / name)]
            compiled = subprocess.run(command, cwd=project, env=env, capture_output=True, text=True)
            self.assertEqual((compiled.returncode, compiled.stderr), (0, ""))
        runner = scratch / "api_cases.py"
        runner.write_text(API_CASES)
        result = subprocess.run(["python3", str(runner)], cwd=scratch, env=env,
                                capture_output=True, text=True)
        self.assertEqual((result.returncode, result.stderr), (0, ""), result.stdout)
        self.assertTrue(result.stdout.endswith("INDEPENDENT API CHECKS: 51 PASS\n"))
        print("INDEPENDENT API CHECKS: 51 PASS")
        for name, args, expected in (
            ("queue_probe", [scratch / "queue", scratch / "own-fixtures/good.zip"],
             "64-entry cleanup saturation refuses promotion; drain preserves unqueued stage; retry succeeds: PASS\n"),
            ("guards_probe", [scratch / "guards"],
             "effective profile precedence, all unsupported worker operations, incompatible native origin, unavailable UI modes: PASS\n")):
            result = subprocess.run([str(scratch / name), *map(str, args)], cwd=scratch, env=env,
                                    capture_output=True, text=True)
            self.assertEqual((result.returncode, result.stdout, result.stderr), (0, expected, ""))
        archive_bytes = (scratch / "own-fixtures/source/data.vp-upload-1.zip").read_bytes()
        for mode in ("fresh", "item", "generation", "revision", "kind", "closed"):
            root = scratch / ("publication-" + mode)
            root.mkdir()
            originals = {"data/00000001/progress": b"LIVE-MAIN", "data/00000001.metadata": bytes(16),
                         "extra/user/progress": b"LIVE-EXTRA", "extra/metadata": bytes(16)}
            for name, data in originals.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            expected = {name: hashlib.sha256(data).hexdigest() for name, data in originals.items()}
            archive = root / "download.zip"
            archive.write_bytes(archive_bytes)
            result = subprocess.run([str(scratch / "publication_probe"), mode, str(root), str(archive)],
                                    cwd=root, env=env, capture_output=True, text=True)
            self.assertEqual((result.returncode, result.stdout, result.stderr),
                             (0, f"publication {mode} completed\n", ""))
            if mode == "fresh":
                self.assertEqual((root / "data/00000001/progress").read_bytes(), b"ORIGINAL-MAIN")
                self.assertEqual((root / "extra/user/progress").read_bytes(), b"ORIGINAL-EXTRA")
            else:
                actual = {name: hashlib.sha256((root / name).read_bytes()).hexdigest() for name in originals}
                self.assertEqual(actual, expected)
            self.assertFalse(archive.exists())


if __name__ == "__main__":
    unittest.main()
