"""Verify opt-in HTTP performance logging for Vita cover transforms."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_vita_t2_concurrency_probe import body

ROOT = Path(__file__).resolve().parents[1]


class HttpPerfLoggingTest(unittest.TestCase):
    def test_config_key_defaults_off_and_is_persisted(self):
        header = (ROOT / "include/vitashelflauncher.h").read_text()
        main = (ROOT / "src/vita/main.c").read_text()
        load = body(main, "static void load_providers(")
        save = body(main, "static bool save_romm_config(void)")
        self.assertIn("bool http_debug;", header)
        self.assertIn("romm_config.http_debug = false;", load)
        self.assertIn('strcmp(line, "http_debug") == 0', load)
        self.assertIn('http_debug=%d\\n', save)

    def test_perf_records_are_gated_timed_and_secret_free(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        functions = "\n".join((
            body(backend, "static void log_http_perf("),
            body(backend, "void vp_vita_log_sync_start("),
            body(backend, "void vp_vita_log_sync_end("),
        ))
        code = r'''
        #include <assert.h>
        #include <stdbool.h>
        #include <stdio.h>
        #include <string.h>
        typedef int CURLcode;
        typedef struct { int id; } CURLSH;
        static CURLSH *http_connection_share;
        typedef struct { bool http_debug; } VpRommConfig;
        static int sceIoMkdir(const char *path, int mode) { (void)path; (void)mode; return 0; }
        #define fopen perf_fopen
        #define fclose perf_fclose
        static FILE *capture;
        static FILE *perf_fopen(const char *path, const char *mode) {
            assert(strcmp(path, "ux0:data/vitashelflauncher/network.log") == 0);
            assert(strcmp(mode, "a") == 0);
            return capture;
        }
        static int perf_fclose(FILE *f) { return fflush(f); }
        /*FUNCTIONS*/
        #undef fopen
        #undef fclose
        int main(void) {
            char logs[8192];
            size_t n;
            VpRommConfig off = { false }, on = { true };
            capture = tmpfile(); assert(capture != NULL);
            http_connection_share = NULL;
            log_http_perf(NULL, "source", 0, 200, 1.0, 0.0, 0.0, 10);
            log_http_perf(&off, "source", 0, 200, 1.0, 0.0, 0.0, 10);
            vp_vita_log_sync_start(&off);
            vp_vita_log_sync_end(&off, 1000, 2, 2, 0);
            assert(ftell(capture) == 0);
            log_http_perf(&on, "source", 0, 200, 1.25, 0.0, 0.0, 10);
            log_http_perf(&on, "transform", 0, 200, 0.45, 0.210, 0.180, 20);
            http_connection_share = (CURLSH *)1;
            log_http_perf(&on, "source", 60, 0, 1.30, 0.000, 0.000, 0);
            vp_vita_log_sync_start(&on);
            vp_vita_log_sync_end(&on, 2500000ULL, 12, 11, 1);
            rewind(capture); n = fread(logs, 1, sizeof(logs)-1, capture); logs[n] = 0;
            assert(strstr(logs, "event=http-perf stage=source seq=1 shared=0 reused=1 total_ms=1250.000") != NULL);
            assert(strstr(logs, "event=http-perf stage=transform seq=2 shared=0 reused=0 total_ms=450.000") != NULL);
            assert(strstr(logs, "connect_ms=210.000 tls_ms=180.000 bytes=20 curl=0 http=200") != NULL);
            assert(strstr(logs, "bytes=10 curl=0 http=200") != NULL);
            assert(strstr(logs, "stage=source seq=3 shared=1 reused=1 total_ms=1300.000") != NULL);
            assert(strstr(logs, "bytes=0 curl=60 http=0") != NULL);
            assert(strstr(logs, "event=http-perf stage=sync-start\n") != NULL);
            assert(strstr(logs, "stage=sync-end elapsed_ms=2500.000 total=12 ready=11 failed=1") != NULL);
            assert(strstr(logs, "secret") == NULL);
            assert(strstr(logs, "http://") == NULL);
            fclose(capture);
            return 0;
        }
        '''.replace("/*FUNCTIONS*/", functions)
        with tempfile.TemporaryDirectory(prefix="vitashelf-perf-test-") as directory:
            source = Path(directory) / "perf.c"
            binary = Path(directory) / "perf"
            source.write_text(code)
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-pedantic", str(source), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_transform_paths_record_request_timing(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        for signature in ("static bool post_transform(", "static bool stage_image("):
            function = body(backend, signature)
            self.assertIn("log_http_perf(", function, signature)
            self.assertIn("CURLINFO_TOTAL_TIME", function, signature)
            self.assertIn("CURLINFO_CONNECT_TIME", function, signature)
            self.assertIn("CURLINFO_APPCONNECT_TIME", function, signature)

    def test_request_phases_distinguish_upload_body_io_and_unavailable_timings(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        start = backend.index("typedef struct {\n    unsigned long request;")
        end = backend.index("} ImageTransferDiagnostics;", start) + len("} ImageTransferDiagnostics;")
        functions = "\n".join(body(backend, signature) for signature in (
            "static size_t image_upload_read(", "static size_t image_download_write(",
            "static void log_image_request_perf(", "static void capture_transform_server_timing(",
        ))
        code = r'''
#include "image_batch_transport.h"
#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
typedef int CURL;
typedef int CURLcode;
typedef long long curl_off_t;
typedef VpBatchHttpResult TransformUploadResult;
#define CURL_ERROR_SIZE 256
#define CURLE_OK 0
enum { CURLINFO_NAMELOOKUP_TIME,CURLINFO_CONNECT_TIME,CURLINFO_APPCONNECT_TIME,
       CURLINFO_PRETRANSFER_TIME,CURLINFO_STARTTRANSFER_TIME,CURLINFO_TOTAL_TIME,
       CURLINFO_NUM_CONNECTS,CURLINFO_REDIRECT_COUNT,CURLINFO_SIZE_UPLOAD_T,
       CURLINFO_SIZE_DOWNLOAD_T,CURLINFO_POSTTRANSFER_TIME_T };
typedef struct {int fd;} DownloadFile;
typedef struct {int fd;size_t used,limit;bool exceeded;} LimitedDownloadFile;
/*DIAGNOSTICS*/
static uint64_t ticks;
static uint64_t sceKernelGetSystemTimeWide(void) {return ticks;}
static size_t file_read(char *data,size_t size,size_t count,void *ctx) {
    assert(((DownloadFile *)ctx)->fd==1);(void)data;ticks+=2000;return size*count;
}
static size_t limited_file_write(char *data,size_t size,size_t count,void *ctx) {
    LimitedDownloadFile *out=ctx;assert(out->fd==2);(void)data;
    ticks+=4000;out->used+=size*count;return size*count;
}
static bool unavailable;
static long redirects;
static int queries;
static CURLcode curl_easy_getinfo(CURL *curl,int option,void *out) {
    (void)curl;queries++;
    if(unavailable)return 48;
    switch(option) {
        case CURLINFO_NAMELOOKUP_TIME: *(double *)out=.05;break;
        case CURLINFO_CONNECT_TIME: *(double *)out=.1;break;
        case CURLINFO_APPCONNECT_TIME: *(double *)out=.2;break;
        case CURLINFO_PRETRANSFER_TIME: *(double *)out=.25;break;
        case CURLINFO_STARTTRANSFER_TIME: *(double *)out=.3;break;
        case CURLINFO_TOTAL_TIME: *(double *)out=2;break;
        case CURLINFO_NUM_CONNECTS: *(long *)out=0;break;
        case CURLINFO_REDIRECT_COUNT: *(long *)out=redirects;break;
        case CURLINFO_SIZE_UPLOAD_T: *(curl_off_t *)out=100;break;
        case CURLINFO_SIZE_DOWNLOAD_T: *(curl_off_t *)out=300;break;
        case CURLINFO_POSTTRANSFER_TIME_T: *(curl_off_t *)out=600000;break;
        default: assert(0);
    }
    return CURLE_OK;
}
static FILE *capture;
static FILE *log_open(const char *path,const char *mode) {
    assert(!strcmp(path,"ux0:data/vitashelflauncher/network.log") && !strcmp(mode,"a"));return capture;
}
static int log_close(FILE *file) {return fflush(file);}
#define fopen log_open
#define fclose log_close
/*FUNCTIONS*/
#undef fopen
#undef fclose
int main(void) {
    VpRommConfig config={.http_debug=true};
    DownloadFile upload={1};LimitedDownloadFile output={2,0,1000,false};
    ImageTransferDiagnostics d={.timed=true,.started_us=1000000,.upload=&upload,.output=&output};
    TransformUploadResult server={0};char data[10]={0},logs[16384];size_t n;
    capture=tmpfile();assert(capture);
    ticks=1200000;assert(image_upload_read(data,1,10,&d)==10 && d.read_us==2000);
    ticks=1800000;assert(image_download_write(data,1,10,&d)==10);
    ticks=1900000;assert(image_download_write(data,1,10,&d)==10);
    assert(d.first_body_us==1800000 && d.write_us==8000 && output.used==20);
    d.timed=false;log_image_request_perf(NULL,&d,&config,0,200,NULL);assert(!queries && !ftell(capture));
    image_download_write(data,1,1,&d);assert(d.write_us==8000 && d.first_body_us==1800000);
    d.timed=true;config.http_debug=false;
    log_image_request_perf(NULL,&d,&config,0,200,NULL);assert(!queries && !ftell(capture));
    config.http_debug=true;
    const char *invalid[]={"Server-Timing: stage;dur=nan, process;dur=1\r\n",
        "Server-Timing: stage;dur=-1, process;dur=1\r\n",
        "Server-Timing: stage;dur=1, process;dur=999999\r\n",
        "Server-Timing: stage;dur=1, process;dur=2 secret-token\r\n"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        capture_transform_server_timing(invalid[i],&server);assert(!server.server_timing_present);
    }
    capture_transform_server_timing("Server-Timing: stage;dur=400.000, process;dur=60.000\r\n",&server);
    assert(server.server_timing_present && server.server_stage_ms==400 && server.server_process_ms==60);
    log_image_request_perf(NULL,&d,&config,0,200,&server);
    redirects=1;d.request=2;log_image_request_perf(NULL,&d,&config,0,200,NULL);
    unavailable=true;d.request=3;log_image_request_perf(NULL,&d,&config,77,0,NULL);
    d.first_body_us=0;d.request=4;log_image_request_perf(NULL,&d,&config,77,0,NULL);
    rewind(capture);n=fread(logs,1,sizeof(logs)-1,capture);logs[n]=0;
    assert(strstr(logs,"new_connections=0 redirects=0 sent_bytes=100 received_bytes=300"));
    assert(strstr(logs,"dns_done_ms=50.000 tcp_done_ms=100.000 tls_done_ms=200.000 ready_ms=250.000"));
    assert(strstr(logs,"first_response_ms=300.000 first_body_ms=800.000 total_ms=2000.000"));
    assert(strstr(logs,"read_io_ms=2.000 write_io_ms=8.000 server_stage_ms=400.000 server_process_ms=60.000"));
#if LIBCURL_VERSION_NUM >= 0x080a00
    assert(strstr(logs,"upload_done_ms=600.000"));
    assert(strstr(logs,"post_upload_wait_ms=200.000 receive_ms=1200.000"));
#else
    assert(strstr(logs,"upload_done_ms=-1000.000"));
    assert(strstr(logs,"post_upload_wait_ms=-1000.000 receive_ms=1200.000"));
#endif
    assert(strstr(logs,"request=2 curl=0 http=200 new_connections=0 redirects=1"));
    assert(strstr(logs,"post_upload_wait_ms=-1000.000 receive_ms=-1000.000"));
    assert(strstr(logs,"request=3 curl=77 http=0 new_connections=-1 redirects=-1 sent_bytes=-1 received_bytes=-1"));
    assert(strstr(logs,"first_body_ms=-1000.000"));
    assert(!strstr(logs,"secret") && !strstr(logs,"http://"));fclose(capture);
}
'''.replace("/*DIAGNOSTICS*/", backend[start:end]).replace("/*FUNCTIONS*/", functions)
        with tempfile.TemporaryDirectory(prefix="vitashelf-phase-test-") as tmp:
            binary = Path(tmp) / "phases"
            for version in ("0x080a00", "0x080900"):
                subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                                "-Iinclude", "-Isrc/vita", "-DLIBCURL_VERSION_NUM=" + version,
                                "-x", "c", "-", "-o", str(binary)],
                               cwd=ROOT, input=code, text=True, check=True)
                subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
