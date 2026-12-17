"""Exercise file-backed batch grouping, fallback and publication without networking."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_vita_t2_concurrency_probe import body

ROOT = Path(__file__).resolve().parents[1]


class BatchTransportTests(unittest.TestCase):
    def test_official_session_and_legacy_single_credentials(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        functions = "\n".join(body(backend, signature) for signature in (
            "static bool valid_bearer_token(", "static bool batch_stage(",
            "static bool batch_post_file(", "static void batch_retry(",
            "static bool batch_cancelled(", "static uint64_t batch_clock_us(",
            "void vp_vita_transform_images(",
        ))
        code = r'''
#include "vita_backend.h"
#include "image_service.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef long long SceOff;
typedef struct { SceOff st_size; } SceIoStat;
typedef VpBatchHttpResult TransformUploadResult;
static bool official=true,ensure_ok=true;
static uint64_t sceKernelGetSystemTimeWide(void) {static uint64_t ticks;return ++ticks;}
static void log_image_phase(const VpRommConfig *config,const char *phase,uint64_t started,bool ok) {
    (void)config;(void)phase;(void)started;(void)ok;
}
static int posts,invalidates,waits,ensures;
static int cache_resets,stages,resets_before_run;
static bool phase_run,staging_fails,post_fails,cancel_after_post,post_active;
static long statuses[3]={401,429,200};
static char transform_url[VP_URL+128], expected[VP_TEXT+64];
static bool valid_bearer_token(const char *token);
static void reset_transform_connection_cache(bool before_upload) {
    assert(!post_active && (!phase_run || stages==2));
    assert(!phase_run || cache_resets==resets_before_run+(before_upload?0:1));
    cache_resets++;
}
static bool cancelled(void *context) {(void)context;return cancel_after_post && posts>0;}
static bool stage_image(const char *url,const char *token,const char *destination,const VpRommConfig *config) {
    (void)url;(void)token;(void)config;
    assert(cache_resets==resets_before_run);
    stages++;
    if(staging_fails)return false;
    FILE *file=fopen(destination,"wb");assert(file);
    fputs("source",file);return fclose(file)==0;
}
bool vp_image_session_active(void) {return official;}
bool vp_image_session_ensure(const char *url) {(void)url;ensures++;return ensure_ok;}
bool vp_image_session_token(char *out,size_t capacity) {snprintf(out,capacity,"session");return true;}
void vp_image_session_invalidate(void) {invalidates++;}
bool vp_image_session_wait_retry_after(const char *value) {assert(!strcmp(value,"2"));waits++;return true;}
static int sceIoGetstat(const char *path,SceIoStat *stat) {(void)path;stat->st_size=8;return 0;}
static bool post_transform(const char *url,const SceIoStat *stat,const char *auth,const char *destination,
                           bool no_redirect,const VpRommConfig *config,TransformUploadResult *result,
                           const char *source,const char *type,size_t limit) {
    (void)url;(void)stat;(void)destination;(void)config;(void)source;
    post_active=true;
    assert(no_redirect);
    if(phase_run) {
        assert(stages==2 && cache_resets==resets_before_run+1);
        assert(!strcmp(type,"application/octet-stream") && !strstr(url,"/batch"));
        assert(!strcmp(auth,posts==0?"Authorization: Bearer first":"Authorization: Bearer second"));
    } else assert(!strcmp(auth,official?"Authorization: Bearer session":expected));
    assert(limit==(!strncmp(type,"multipart/",10)?VP_IMAGE_BATCH_RESPONSE_MAX:VP_IMAGE_BATCH_OUTPUT_MAX));
    memset(result,0,sizeof(*result));result->status=statuses[posts++];strcpy(result->retry_after,"2");
    if(post_fails)result->status=0;
    post_active=false;
    return result->status==200;
}
/*FUNCTIONS*/
int main(void) {
    VpRommConfig config={0};VpVitaImageBatch batch={.config=&config,.cancelled=cancelled,.official_upload=true};VpBatchHttpResult result;
    (void)reset_transform_connection_cache;
    assert(batch_post_file("https://host/image?width=256&height=320&mode=contain","romm-secret","application/octet-stream",
                           "source","response",&result,&batch));
    assert(posts==3 && ensures==3 && invalidates==1 && waits==1);
    assert(cache_resets==1);
    ensure_ok=false;posts=0;
    assert(!batch_post_file("https://host/image?width=256&height=320&mode=contain","romm-secret","application/octet-stream",
                            "source","response",&result,&batch) && posts==0);
    official=false;batch.official_upload=false;
    char token[VP_TEXT];memset(token,'a',sizeof(token)-1);token[sizeof(token)-1]=0;
    snprintf(expected,sizeof(expected),"Authorization: Bearer %s",token);statuses[0]=200;
    assert(batch_post_file("https://host/image?width=256&height=320&mode=contain",token,"application/octet-stream",
                           "source","response",&result,&batch) && posts==1);
    posts=0;assert(!batch_post_file("https://host/image","bad\r\ntoken","application/octet-stream",
                                    "source","response",&result,&batch) && posts==0);
    assert(cache_resets==1);
    VpImageTransform images[2]={{"https://source/a","first","a.png",false,false},
                               {"https://source/b","second","b.png",false,false}};
    phase_run=true;statuses[0]=statuses[1]=200;
    for(int run=0;run<3;run++) {
        posts=stages=0;resets_before_run=cache_resets;
        vp_vita_transform_images(images,2,"https://host/image",&batch);
        assert(stages==2 && posts==2 && cache_resets==resets_before_run+2);
    }
    post_fails=true;posts=stages=0;resets_before_run=cache_resets;
    vp_vita_transform_images(images,2,"https://host/image",&batch);
    assert(posts==2 && cache_resets==resets_before_run+2);
    post_fails=false;cancel_after_post=true;posts=stages=0;resets_before_run=cache_resets;
    vp_vita_transform_images(images,2,"https://host/image",&batch);
    assert(posts==1 && cache_resets==resets_before_run+2);
    cancel_after_post=false;
    staging_fails=true;posts=stages=0;resets_before_run=cache_resets;
    vp_vita_transform_images(images,2,"https://host/image",&batch);
    assert(stages==2 && posts==0 && cache_resets==resets_before_run);
    vp_vita_transform_images(images,0,"https://host/image",&batch);
    assert(cache_resets==resets_before_run);
    phase_run=false;staging_fails=false;official=true;ensure_ok=true;
    posts=stages=0;resets_before_run=cache_resets;
    vp_vita_transform_images(images,2,"https://host/image",&batch);
    assert(stages==2 && posts==2 && cache_resets==resets_before_run+2);
    assert(batch.transport.metrics.prepare_us==0);
    puts("Session credentials and symmetric cache boundaries across success/failure/cancellation: PASS");
}
'''.replace("/*FUNCTIONS*/", functions)
        with tempfile.TemporaryDirectory(prefix="vitashelf-batch-auth-") as tmp:
            binary = Path(tmp) / "auth"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Iinclude",
                            "-Isrc/vita", "-x", "c", "-", "src/core/vitashelflauncher.c",
                            "src/core/image_batch.c", "src/vita/image_batch_transport.c", "-o", str(binary)],
                            cwd=ROOT, input=code, text=True, check=True)
            subprocess.run([str(binary)], cwd=tmp, check=True)

    def test_vita_multipart_uses_supported_integer_formats(self):
        source = (ROOT / "src/core/image_batch.c").read_text()
        writer = body(source, "bool vp_image_batch_write(")
        # Vita newlib's printf emits literal "zu" and misreads later arguments.
        self.assertNotIn("%zu", writer)
        self.assertIn('boundary,(unsigned)i,', writer)

    def test_portable_framing(self):
        with tempfile.TemporaryDirectory(prefix="vitashelf-framing-") as tmp:
            binary = Path(tmp) / "framing"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Iinclude",
                            "src/core/image_batch.c", "tests/test_image_batch.c", "-o", str(binary)],
                           cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=tmp, check=True)

    def test_grouping_partial_results_and_cached_fallback(self):
        code = r'''
#include "image_batch_transport.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int stages, posts, singles, mode, cancelled;
static bool cancel(void *ctx) {(void)ctx;return cancelled!=0;}
static const unsigned char png[29]={137,'P','N','G',13,10,26,10,0,0,0,13,'I','H','D','R',0,0,1,0,0,0,1,64,8,6,0,0,0};
static bool stage(const VpImageTransform *image,const char *path,void *ctx) {
    FILE *f=fopen(path,"wb"); (void)image;(void)ctx;stages++;
    assert(f);fputs("original",f);return fclose(f)==0;
}
static bool post(const char *url,const char *token,const char *type,const char *upload,
                 const char *output,VpBatchHttpResult *r,void *ctx) {
    FILE *f; char request[4096]={0};size_t bytes; int parts=0; (void)token;(void)type;(void)ctx;
    assert((f=fopen(upload,"rb")));assert(fgetc(f)!=EOF);fclose(f);
    memset(r,0,sizeof(*r));
    if (!strstr(url,"/batch")) {singles++;r->status=200;f=fopen(output,"wb");assert(f);
        fwrite(png,1,sizeof(png),f);fclose(f);return true;}
    posts++;
    if(mode==1){r->status=404;return true;}
    if(mode>=400){r->status=mode;return true;}
    f=fopen(upload,"rb");assert(f);bytes=fread(request,1,sizeof(request)-1,f);fclose(f);assert(bytes>0);
    for(char *p=request;(p=strstr(p,"Content-Disposition:"));p++)parts++;
    assert(parts>0 && parts<=6);
    r->status=200;strcpy(r->content_type,"multipart/mixed; boundary=b");
    f=fopen(output,"wb");assert(f);
    for(int i=0;i<parts;i++) {
        int bad=mode==0 && (i==1 || parts==1);
        fprintf(f,"--b\r\nX-Image-ID: %d\r\nX-Image-Status: %d\r\nContent-Type: %s\r\nContent-Length: %d\r\n\r\n",
                i,bad?400:200,bad?"text/plain":"image/png",bad?3:29);
        if(bad)fputs("err",f);else fwrite(png,1,sizeof(png),f);
        fputs("\r\n",f);
    }
    if(mode!=3)fputs("--b--\r\n",f);
    fclose(f);return true;
}
int main(void) {
    VpImageBatchTransport state={0};
    VpImageBatchIO io={.stage=stage,.post=post,.cancelled=cancel};
    VpImageTransform images[2]={{"https://romm/a","token","a.png",false,false},
                                {"https://romm/b","token","b.png",true,false}};
    vp_image_batch_run(images,2,"https://host/prefix/image",&state,&io);
    assert(stages==2 && posts==2 && singles==0);
    assert(images[0].ready && !images[1].ready);
    mode=1;posts=stages=0;
    vp_image_batch_run(images,2,"https://host/prefix/image",&state,&io);
    assert(stages==2 && posts==1 && singles==2 && images[0].ready && images[1].ready);
    vp_image_batch_run(images,2,"https://host/prefix/image",&state,&io);
    assert(posts==1 && stages==4 && singles==4);
    state.unsupported=false;mode=2;posts=singles=0;
    images[1].bearer_token="";
    vp_image_batch_run(images,2,"https://host/image",&state,&io);
    assert(posts==2 && singles==0 && images[0].ready && images[1].ready);
    VpImageTransform six[6];char paths[6][16];
    for(size_t i=0;i<6;i++) {
        snprintf(paths[i],sizeof(paths[i]),"image%zu.png",i);
        six[i]=(VpImageTransform){"https://cdn/source","",paths[i],i%2!=0,false};
    }
    posts=stages=0;
    vp_image_batch_run(six,6,"https://host/image",&state,&io);
    assert(posts==1 && stages==6);
    for(size_t i=0;i<6;i++)assert(six[i].ready);
    FILE *kept=fopen("a.png","wb");assert(kept);fputs("kept",kept);fclose(kept);
    mode=3;posts=0;
    vp_image_batch_run(images,2,"https://host/image",&state,&io);
    assert(posts==2 && !images[0].ready && !images[1].ready);
    kept=fopen("a.png","rb");assert(kept && fgetc(kept)=='k');fclose(kept);
    for(mode=400;mode<=429;mode++) if(mode==400 || mode==401 || mode==413 || mode==429) {
        posts=0;vp_image_batch_run(images,2,"https://host/image",&state,&io);
        assert(posts==2 && singles==0 && !state.unsupported);
    }
    for(mode=405;mode<=501;mode+=96) {
        state.unsupported=false;posts=singles=0;
        vp_image_batch_run(images,2,"https://host/image",&state,&io);
        assert(posts==1 && singles==2 && state.unsupported && images[0].ready && images[1].ready);
    }
    cancelled=1;posts=stages=0;
    vp_image_batch_run(images,2,"https://host/image",&state,&io);
    assert(posts==0 && stages==0 && !images[0].ready && !images[1].ready);
    assert(!fopen("a.png.source","rb") && !fopen("a.png.batch","rb") && !fopen("a.png.response","rb"));
    puts("Batch transport partial success, staged fallback and unsupported caching: PASS");
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-batch-") as tmp:
            binary = Path(tmp) / "transport"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                            "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/image_batch.c",
                            "src/vita/image_batch_transport.c", "src/core/vitashelflauncher.c", "-o", str(binary)],
                           cwd=ROOT, input=code, text=True, check=True)
            subprocess.run([str(binary)], cwd=tmp, check=True)

    def test_direct_uploads_preserve_bytes_auth_mapping_and_partial_success(self):
        code = r'''
#include "image_batch_transport.h"
#include <assert.h>
#include <string.h>
static int posts,stages,scenario;
static unsigned char png[30]={137,'P','N','G',13,10,26,10,0,0,0,13,'I','H','D','R',0,0,1,0,0,0,1,64,8,6,0,0,0,0};
static uint64_t ticks;
static uint64_t clock_us(void *ctx) {(void)ctx;return ticks+=100;}
static bool cancelled(void *ctx) {(void)ctx;return scenario==4 && posts==2;}
static bool stage(const VpImageTransform *image,const char *path,void *ctx) {
    (void)ctx;assert(posts==0);
    int index=stages++;
    assert(image->source_url[0]=='0'+index);
    assert(!strcmp(image->bearer_token?image->bearer_token:"",scenario==6 || index%2==0?"source-secret":""));
    if(scenario==1 && index==1)return false;
    FILE *file=fopen(path,"wb");assert(file);
    assert(fprintf(file,"original-%d",index)>0);fclose(file);return true;
}
static bool post(const char *url,const char *token,const char *type,const char *upload,
                 const char *output,VpBatchHttpResult *r,void *ctx) {
    (void)ctx;assert(stages==6);
    unsigned index=99;int consumed=0;
    assert(sscanf(upload,"image%u.png.source%n",&index,&consumed)==1 && !upload[consumed] && index<6);
    assert(!strcmp(token?token:"",scenario==6 || index%2==0?"source-secret":""));
    assert(!strcmp(type,"application/octet-stream") && !strstr(url,"/batch"));
    assert(strstr(url,index%2?"width=480&height=272&mode=cover":"width=256&height=320&mode=contain"));
    assert(!fopen("image0.png.batch","rb"));
    char original[32]={0},expected[32];FILE *in=fopen(upload,"rb");assert(in);
    assert(fread(original,1,sizeof(original)-1,in)>0);fclose(in);
    snprintf(expected,sizeof(expected),"original-%u",index);assert(!strcmp(original,expected));
    posts++;
    memset(r,0,sizeof(*r));
    if(scenario==2 && index==2) {r->status=100;return false;}
    if(scenario==5 && index==2) {r->status=404;return true;}
    FILE *file=fopen(output,"wb");assert(file);
    if(scenario==3 && index==2)fputs("invalid image",file);
    else {png[29]=(unsigned char)index;fwrite(png,1,sizeof(png),file);}
    fclose(file);r->status=200;return true;
}
int main(void) {
    VpImageBatchTransport state={0};
    VpImageBatchIO io={.stage=stage,.post=post,.clock_us=clock_us,.cancelled=cancelled,.single_only=true};
    VpImageTransform images[6];char paths[6][16];
    const char *urls[]={"0/source","1/source","2/source","3/source","4/source","5/source"};
    for(unsigned i=0;i<6;i++) {
        snprintf(paths[i],sizeof(paths[i]),"image%u.png",i);
        images[i]=(VpImageTransform){urls[i],i%2?NULL:"source-secret",paths[i],i%2!=0,false};
    }
    for(scenario=0;scenario<=6;scenario++) {
        posts=stages=0;
        for(int i=0;i<6;i++) {
            images[i].bearer_token=scenario==6 || i%2==0?"source-secret":NULL;
            FILE *old=fopen(paths[i],"wb");assert(old);fputs("kept",old);fclose(old);
        }
        vp_image_batch_run(images,6,"https://host/image",&state,&io);
        assert(posts==(scenario==1?5:scenario==4?2:6));
        assert(state.metrics.posts==(size_t)posts);
        assert(state.metrics.parts==(size_t)posts);
        assert(state.metrics.staged==(scenario==1?5U:6U));
        assert(state.metrics.prepare_us==0 && !state.unsupported);
        assert(state.metrics.ready==(scenario==0 || scenario==6?6U:scenario==4?1U:5U));
        assert(state.metrics.stage_us>0 && state.metrics.publish_us>0);
        for(int i=0;i<6;i++) {
            bool ready=!(scenario==1 && i==1) && !(scenario>=2 && scenario<=5 && i==2) && !(scenario==4 && i>=1);
            assert(images[i].ready==ready);
            FILE *file=fopen(paths[i],"rb");assert(file);
            if(images[i].ready) {
                assert(!fseek(file,29,SEEK_SET));assert(fgetc(file)==i);
            } else assert(fgetc(file)=='k');
            fclose(file);
            char path[80];snprintf(path,sizeof(path),"%s.source",paths[i]);assert(!fopen(path,"rb"));
            snprintf(path,sizeof(path),"%s.validated",paths[i]);assert(!fopen(path,"rb"));
        }
        assert(!fopen("image0.png.batch","rb") && !fopen("image0.png.response","rb"));
    }
}
'''
        with tempfile.TemporaryDirectory(prefix="vitashelf-mixed-batch-") as tmp:
            binary = Path(tmp) / "mixed"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                            "-Iinclude", "-Isrc/vita", "-x", "c", "-", "src/core/image_batch.c",
                            "src/vita/image_batch_transport.c", "src/core/vitashelflauncher.c", "-o", str(binary)],
                           cwd=ROOT, input=code, text=True, check=True)
            subprocess.run([str(binary)], cwd=tmp, check=True)


if __name__ == "__main__":
    unittest.main()
