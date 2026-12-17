"""Exercise the Vita diagnostic sink and HTTP paths with host doubles."""
from pathlib import Path
import subprocess
import tempfile
import unittest
import re

from test_vita_t2_concurrency_probe import body

ROOT = Path(__file__).resolve().parents[1]


class ImageServiceLoggingTest(unittest.TestCase):
    def test_transport_records_are_persistent_and_secret_free(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        auth = (ROOT / "src/vita/image_service.c").read_text()
        header = (ROOT / "src/vita/vita_backend.h").read_text()
        start = header.index("typedef enum {")
        end = header.index("} VpImageLogStage;", start) + len("} VpImageLogStage;")
        diagnostics_start = backend.index("typedef struct {\n    unsigned long request;")
        diagnostics_end = backend.index("} ImageTransferDiagnostics;", diagnostics_start) + len("} ImageTransferDiagnostics;")
        functions = "\n".join((
            body(backend, "void vp_vita_log_image_event("),
            body(backend, "static const char *tls_error_reason("),
            body(backend, "void vp_vita_log_tls_details("),
            body(backend, "static void record_raw_tls_text("),
            body(backend, "static bool record_tls_clienthello("),
            body(backend, "static int tls_debug("),
            body(backend, "CURLcode vp_vita_configure_debug_tls_version("),
            body(backend, "CURLcode vp_vita_enable_tls_trace("),
            body(backend, "void vp_vita_log_tls_transport("),
            body(backend, "static long probe_http("),
            body(auth, "static bool post_json("),
            body(backend, "static int image_transfer_tls_debug("),
            body(backend, "static void start_image_transfer_diagnostics("),
            body(backend, "static void log_image_transfer_diagnostics("),
            body(backend, "static size_t image_upload_read("),
            body(backend, "static size_t image_download_write("),
            body(backend, "static void log_image_request_perf("),
            body(backend, "static bool post_transform("),
            body(backend, "static bool stage_image("),
        ))
        code = r'''
        #include <assert.h>
        #include <stdbool.h>
        #include <stdio.h>
        #include <string.h>
        #include <stdlib.h>
        #include <stdarg.h>
        #include <stdint.h>
        #define LIBCURL_VERSION_NUM 0x080a00
        #define VP_TEXT 192
        #define VP_URL 2048
        #define VP_COVER_SOURCE_LIMIT (8U * 1024U * 1024U)
        #define CURL_ERROR_SIZE 256
        #define CURLVERSION_NOW 0
        typedef int CURL;
        typedef int CURLcode;
        typedef struct { bool raw_text; bool clienthello_captured; } VpTlsTrace;
        typedef enum { CURLINFO_TEXT, CURLINFO_HEADER_IN, CURLINFO_HEADER_OUT,
                       CURLINFO_DATA_IN, CURLINFO_DATA_OUT, CURLINFO_SSL_DATA_IN,
                       CURLINFO_SSL_DATA_OUT } curl_infotype;
        typedef int (*DebugFn)(CURL *, curl_infotype, char *, size_t, void *);
        static DebugFn debug_callback;
        static void *debug_context;
        static long verbose;
        static int trace_setup_result;
        #define CURL_SSLVERSION_TLSv1_2 6
        #define CURL_SSLVERSION_MAX_TLSv1_2 (6 << 16)
        static long tls_version;
        static int tls12_enabled, version_result, performs;
        static int errorbuffer_setup_result, debugdata_result, trust_options, shared_inits, transform_probe;
        enum { CURLE_OK, CURLE_FAILED_INIT, CURLE_OUT_OF_MEMORY,
               CURLE_PEER_FAILED_VERIFICATION = 60 };
        struct curl_slist { int unused; };
        typedef struct { char *buffer; size_t capacity, used; bool truncated; } ResponseBuffer;
        typedef struct { bool tls_debug; bool tls12; bool http_debug; } VpRommConfig;
        typedef struct { char body[2048]; size_t used; bool truncated;
                         char retry_after[64]; long status; } ImageAuthResponse;
        static CURL handle;
        static struct curl_slist list;
        static int result, init_failed, headers_failed, legacy_logs, deny_log;
        static int verify_peer, verify_host;
        static long http_status;
        static FILE *capture;
        static FILE *raw_capture;
        static FILE *hello_capture;
        static int raw_enabled;
        static char *error_buffer;
        static const char *error_detail = "";
        static int rng_ready = 1;
        static int RAND_status(void) { return rng_ready; }
        typedef long long curl_off_t;
        typedef struct { int fd; } DownloadFile;
        typedef struct { int fd; size_t used, limit; bool exceeded; } LimitedDownloadFile;
        typedef struct { long long st_size; } SceIoStat;
        typedef struct { long status; char retry_after[64], content_type[128];
                         bool server_timing_present; double server_stage_ms, server_process_ms; } TransformUploadResult;
        /*DIAGNOSTICS*/
        static uint64_t sceKernelGetSystemTimeWide(void) {static uint64_t ticks;return ++ticks;}
        enum { SCE_O_RDONLY = 1, SCE_O_WRONLY = 2, SCE_O_CREAT = 4, SCE_O_TRUNC = 8 };
        static int closes, removals, getinfo_failure;
        static bool source_probe;
        static void *write_context;
        static char transfer_url[VP_URL * 3];
        static bool make_parent_dirs(const char *path) { (void)path; return true; }
        static bool vp_url_escape(const char *url, char *out, size_t capacity) {
            return snprintf(out, capacity, "%s", url) < (int)capacity;
        }
        static int sceIoOpen(const char *p, int flags, int mode) { (void)p; (void)flags; (void)mode; return 1; }
        static int sceIoClose(int fd) { (void)fd; closes++; return 0; }
        static int sceIoRemove(const char *p) { (void)p; removals++; return 0; }
        static int transform_header_write;
        static size_t file_read(char *d,size_t s,size_t n,void *ctx) {(void)d;(void)ctx;return s*n;}
        static size_t limited_file_write(char *d,size_t s,size_t n,void *ctx) {
            LimitedDownloadFile *out=ctx;(void)d;out->used+=s*n;return s*n;
        }
        static void log_http_perf(const VpRommConfig *c, const char *s, CURLcode r,
                                  long status, double t, double ct, double at, unsigned long long b) {
            (void)c; (void)s; (void)r; (void)status; (void)t; (void)ct; (void)at; (void)b;
        }
        typedef struct { const char *version; const char *ssl_version; } curl_version_info_data;
        static curl_version_info_data versions = {"8.0-test", "OpenSSL/3.0-test"};
        static curl_version_info_data *curl_version_info(int age) { (void)age; return &versions; }
        static unsigned long native_first_error, native_last_error;
        static int native_errors_enabled = 1, native_peeks, native_callback_active, peeks_before_log;
        static unsigned long ERR_peek_error(void) { native_peeks++; return native_first_error; }
        static unsigned long ERR_peek_last_error(void) { native_peeks++; return native_last_error; }
        static const char *ERR_reason_error_string(unsigned long code) {
            if (code == 0x2006c041UL) return "malloc failure";
            if (code == 0x0b084009UL) return "PEM lib";
            return code == 0x0A000102UL ? "unsupported protocol" : NULL;
        }
        /*OPTIONS*/
        static int sceIoMkdir(const char *p, int mode) { (void)p; (void)mode; return 0; }
        static FILE *log_open(const char *p, const char *mode) {
            if (native_callback_active && peeks_before_log < 0) peeks_before_log = native_peeks;
            if (strcmp(p, "ux0:data/vitashelflauncher/tls-clienthello.log") == 0) {
                assert(strcmp(mode, "a") == 0);
                return deny_log ? NULL : hello_capture;
            }
            if (strcmp(p, "ux0:data/vitashelflauncher/tls-debug.log") == 0) {
                assert(strcmp(mode, "ab") == 0);
                return deny_log ? NULL : raw_capture;
            }
            assert(strcmp(p, "ux0:data/vitashelflauncher/network.log") == 0);
            assert(strcmp(mode, "a") == 0);
            return deny_log ? NULL : capture;
        }
        static int log_close(FILE *f) { return fflush(f); }
        static const char *curl_easy_strerror(CURLcode c) {
            return c == 60 ? "SSL peer certificate cannot be authenticated" : "curl status";
        }
        static CURL *curl_easy_init(void) {
            debug_callback = NULL; debug_context = NULL; verbose = 0; tls_version = 0;
            error_buffer = NULL;
            write_context = NULL;
            return init_failed ? NULL : &handle;
        }
        static CURL *vp_vita_easy_init_shared(void) { shared_inits++; return curl_easy_init(); }
        static void *http_connection_share = &handle;
        static struct curl_slist *curl_slist_append(struct curl_slist *h, const char *v) {
            (void)h; (void)v; return headers_failed ? NULL : &list;
        }
        static void curl_easy_cleanup(CURL *c) { (void)c; }
        static void curl_slist_free_all(struct curl_slist *h) { (void)h; }
        static CURLcode curl_easy_perform(CURL *c) {
            (void)c;
            performs++;
            if (error_buffer) snprintf(error_buffer, CURL_ERROR_SIZE, "%s", error_detail);
            if (source_probe && result == 0 && http_status == 200)
                ((ImageTransferDiagnostics *)write_context)->output->used = 8;
            if (transform_probe && verbose && debug_callback) {
                char ca[] = "  CAfile: vs0:data/external/cert/CA_LIST.cer\n";
                char error[] = "error adding trust anchors secret-token private-host";
                char arbitrary[] = "private-host secret-token";
                long end;
                assert(debug_callback(NULL, CURLINFO_TEXT, ca, sizeof(ca)-1, debug_context) == 0);
                if (result == 77) {
                    native_first_error = native_errors_enabled ? 0x2006c041UL : 0;
                    native_last_error = native_errors_enabled ? 0x0b084009UL : 0;
                    native_peeks = 0; peeks_before_log = -1; native_callback_active = 1;
                    assert(debug_callback(NULL, CURLINFO_TEXT, error, sizeof(error)-1, debug_context) == 0);
                    assert(native_first_error == (native_errors_enabled ? 0x2006c041UL : 0));
                    assert(native_last_error == (native_errors_enabled ? 0x0b084009UL : 0));
                    assert(peeks_before_log == 2);
                    native_callback_active = 0;
                    /* Model curl's ERR_pop_to_mark before easy_perform returns. */
                    native_first_error = native_last_error = 0;
                }
                end = ftell(capture);
                assert(debug_callback(NULL, CURLINFO_TEXT, arbitrary, sizeof(arbitrary)-1, debug_context) == 0);
                for (int kind = CURLINFO_HEADER_IN; kind <= CURLINFO_SSL_DATA_OUT; kind++)
                    assert(debug_callback(NULL, (curl_infotype)kind, error, sizeof(error)-1, debug_context) == 0);
                assert(ftell(capture) == end && ftell(raw_capture) == 0 && ftell(hello_capture) == 0);
            }
            if (verbose && debug_callback && result == 35) {
                char line[] = "OpenSSL SSL_connect: SSL_ERROR_SYSCALL in connection to secret-host";
                assert(debug_callback(c, CURLINFO_TEXT, line, sizeof(line)-1, debug_context) == 0);
                assert(debug_callback(c, CURLINFO_HEADER_OUT, line, sizeof(line)-1, debug_context) == 0);
                assert(debug_callback(c, CURLINFO_DATA_IN, line, sizeof(line)-1, debug_context) == 0);
            }
            return result;
        }
        static int curl_easy_setopt(CURL *c, int option, ...) {
            va_list args; (void)c;
            va_start(args, option);
            if (option == CURLOPT_CAINFO || option == CURLOPT_CAPATH) trust_options++;
            if (option == CURLOPT_WRITEDATA) write_context = va_arg(args, void *);
            if (option == CURLOPT_ERRORBUFFER) {
                char *buffer = va_arg(args, char *);
                if (errorbuffer_setup_result == 0) error_buffer = buffer;
                va_end(args); return errorbuffer_setup_result;
            }
            if (option == CURLOPT_SSLVERSION) {
                long version = va_arg(args, long);
                if (version_result == 0) tls_version = version;
                va_end(args); return version_result;
            }
            if (option == CURLOPT_DEBUGFUNCTION) {
                DebugFn callback = va_arg(args, DebugFn);
                if (trace_setup_result == 0) debug_callback = callback;
                va_end(args); return trace_setup_result;
            }
            if (option == CURLOPT_DEBUGDATA) {
                void *context = va_arg(args, void *);
                if (debugdata_result == 0) debug_context = context;
                va_end(args); return debugdata_result;
            }
            if (option == CURLOPT_VERBOSE) {
                verbose = va_arg(args, long);
                assert(debug_callback != NULL);
            }
            if (option == CURLOPT_SSL_VERIFYPEER) verify_peer = (int)va_arg(args, long);
            if (option == CURLOPT_SSL_VERIFYHOST) verify_host = (int)va_arg(args, long);
            va_end(args);
            return 0;
        }
        #define CURLINFO_RESPONSE_CODE 0
        #define CURLINFO_OS_ERRNO 1
        #define CURLINFO_SSL_VERIFYRESULT 2
        #define CURLINFO_SIZE_UPLOAD_T 3
        #define CURLINFO_CAINFO 4
        #define CURLINFO_CAPATH 5
        #define CURLINFO_TOTAL_TIME 6
        #define CURLINFO_CONNECT_TIME 7
        #define CURLINFO_APPCONNECT_TIME 8
        #define CURLINFO_NAMELOOKUP_TIME 9
        #define CURLINFO_PRETRANSFER_TIME 10
        #define CURLINFO_STARTTRANSFER_TIME 11
        #define CURLINFO_NUM_CONNECTS 12
        #define CURLINFO_REDIRECT_COUNT 13
        #define CURLINFO_SIZE_DOWNLOAD_T 14
        #define CURLINFO_POSTTRANSFER_TIME_T 15
        static CURLcode curl_easy_getinfo(CURL *curl, int option, void *destination) {
            (void)curl;
            if (getinfo_failure) return 48;
            switch (option) {
                case CURLINFO_RESPONSE_CODE: *(long *)destination = http_status; break;
                case CURLINFO_OS_ERRNO: *(long *)destination = 54L; break;
                case CURLINFO_SSL_VERIFYRESULT: *(long *)destination = result == 60 ? 20L : 0L; break;
                case CURLINFO_SIZE_UPLOAD_T: *(curl_off_t *)destination = result || source_probe ? 0 : 8; break;
                case CURLINFO_CAINFO: *(char **)destination = "vs0:data/external/cert/CA_LIST.cer"; break;
                case CURLINFO_CAPATH: *(char **)destination = NULL; break;
                case CURLINFO_NUM_CONNECTS: *(long *)destination=1;break;
                case CURLINFO_REDIRECT_COUNT: *(long *)destination=0;break;
                case CURLINFO_SIZE_DOWNLOAD_T: *(curl_off_t *)destination=8;break;
                case CURLINFO_POSTTRANSFER_TIME_T: *(curl_off_t *)destination=200000;break;
                default: *(double *)destination = 0.5; break;
            }
            return 0;
        }
        static int response_write, auth_body_write, auth_header_write;
        static bool valid_bearer_token(const char *t) { (void)t; return true; }
        static void vp_vita_set_error(const char *message) { (void)message; }
        static void set_last_error(CURLcode r, long s, const char *b, bool t) {
            (void)r; (void)s; (void)b; (void)t;
        }
        static void record_http_failure(const char *u, CURLcode r, long s,
                                        const char *b, bool t) {
            (void)u; (void)r; (void)s; (void)b; (void)t; legacy_logs++;
        }
        /*ENUM*/
        #define fopen log_open
        #define fclose log_close
        /*FUNCTIONS*/
        #undef fopen
        #undef fclose
        static long run_probe(const char *url, const char *token, char *response,
                              size_t capacity, bool diagnostics) {
            VpRommConfig options = { .tls_debug=raw_enabled != 0, .tls12=tls12_enabled != 0 };
            return /*PROBE_CALL*/;
        }
        static bool run_post(const char *url, const char *payload, ImageAuthResponse *response,
                             VpImageLogStage stage) {
            return /*POST_CALL*/;
        }
        int main(void) {
            char response[128], logs[32768];
            ImageAuthResponse auth;
            size_t n;
            capture = tmpfile(); assert(capture != NULL);
            raw_capture = tmpfile(); assert(raw_capture != NULL);
            hello_capture = tmpfile(); assert(hello_capture != NULL);
            assert(ERR_peek_error() == 0 && ERR_peek_last_error() == 0);
            {
                SceIoStat source = {8};
                TransformUploadResult upload;
                VpRommConfig config = {true, true, true};
                int before;
                (void)http_connection_share;
                transform_probe = 1;
                http_status = 200;
                assert(post_transform("https://private-host/batch?secret", &source,
                                      "secret-token", "output", true, &config, &upload,
                                      "input", "multipart/form-data; boundary=test", 1024));
                assert(verify_peer == 1 && verify_host == 2);
                assert(tls_version == 0 && trust_options == 0 && shared_inits == 1);
                assert(verbose == 1 && debug_callback != NULL);
                result = 77; http_status = 0;
                error_detail = "error adding trust anchors: private-host secret-token";
                assert(!post_transform("secret-url", &source, "secret-token", "output", true,
                                       &config, &upload, "input", "multipart/form-data", 1024));
                assert(closes == 4 && removals == 1 && legacy_logs == 0);
                assert(tls_version == 0 && trust_options == 0);
                assert(native_first_error == 0 && native_last_error == 0);
                result = 60;
                error_detail = "unable to get local issuer certificate secret-token";
                assert(!post_transform("secret-url", &source, "secret-token", "output", true,
                                       &config, &upload, "input", "image/png", 1024));
                getinfo_failure = 1; result = 77; native_errors_enabled = 0;
                assert(!post_transform("secret-url", &source, "secret-token", "output", true,
                                       &config, &upload, "input", "image/png", 1024));
                getinfo_failure = 0; native_errors_enabled = 1;
                result = 0; http_status = 200;
                before = performs;
                trace_setup_result = 48;
                assert(post_transform("secret-url", &source, "secret-token", "output", true,
                                      &config, &upload, "input", "image/png", 1024));
                assert(performs == before + 1 && verbose == 0);
                trace_setup_result = 0; debugdata_result = 48;
                assert(post_transform("secret-url", &source, "secret-token", "output", true,
                                      &config, &upload, "input", "image/png", 1024));
                assert(verbose == 0);
                debugdata_result = 0; errorbuffer_setup_result = 48; deny_log = 1;
                result = 77; http_status = 0;
                assert(!post_transform("secret-url", &source, "secret-token", "output", true,
                                       &config, &upload, "input", "image/png", 1024));
                deny_log = 0; errorbuffer_setup_result = 0;
                assert(tls_version == 0 && trust_options == 0 && shared_inits == 7);
                rewind(capture); n = fread(logs, 1, sizeof(logs)-1, capture); logs[n] = 0;
                assert(strstr(logs, "stage=transform-start request=1 batch=1 input_bytes=8") != NULL);
                assert(strstr(logs, "stage=transform-result request=1 curl=0 http=200") != NULL);
                assert(strstr(logs, "stage=transform-result request=2 curl=77 http=0") != NULL);
                assert(strstr(logs, "stage=transform-trace request=1 tls_trace=ca-file-vita-system") != NULL);
                assert(strstr(logs, "stage=transform-trace request=2 tls_trace=error adding trust anchors") != NULL);
                assert(strstr(logs, "stage=transform-native-error request=2 openssl_first_error=2006c041 "
                                   "openssl_last_error=0b084009 first_error_present=1 last_error_present=1 "
                                   "first_reason=malloc failure last_reason=PEM lib\n") != NULL);
                assert(strstr(logs, "stage=transform-native-error request=4 openssl_first_error=00000000 "
                                   "openssl_last_error=00000000 first_error_present=0 last_error_present=0 "
                                   "first_reason=unavailable last_reason=unavailable\n") != NULL);
                assert(strstr(logs, "stage=transform-native-error request=1 ") == NULL);
                assert(strstr(logs, "stage=transform-native-error request=3 ") == NULL);
                assert(strstr(logs, "input_bytes=8 sent_bytes=0 upload_info_result=0") != NULL);
                assert(strstr(logs, "verify_result=20 verify_info_result=0") != NULL);
                assert(strstr(logs, "verify_result=-1 verify_info_result=48") != NULL);
                assert(strstr(logs, "default_cafile=vita-system cainfo_result=0") != NULL);
                assert(strstr(logs, "tls_detail=error adding trust anchors") != NULL);
                assert(strstr(logs, "trust=libcurl-default tls_policy=main-default") != NULL);
                assert(strstr(logs, "trace_result=48") != NULL);
                assert(strstr(logs, "secret") == NULL && strstr(logs, "private-host") == NULL);
                assert(fseek(capture, 0, SEEK_END) == 0);
                error_detail = "";
                transform_probe = 0;
                result = 0;
            }
            {
                VpRommConfig config = {true, true, true};
                int before, old_closes = closes, old_removals = removals;
                source_probe = true; transform_probe = 1;
                http_status = 200;
                assert(stage_image("https://private-host/image?secret-token", "secret-token", "output", &config));
                assert(verbose == 1 && debug_callback != NULL && verify_peer == 1 && verify_host == 2);
                assert(tls_version == 0 && trust_options == 0);
                result = 77; http_status = 0;
                error_detail = "error adding trust anchors private-host secret-token";
                assert(!stage_image("https://private-host/image?secret-token", "secret-token", "output", &config));
                assert(native_first_error == 0 && native_last_error == 0);
                assert(legacy_logs == 0 && closes == old_closes+2 && removals == old_removals+1);
                trace_setup_result = 48; result = 0; http_status = 200; before = performs;
                assert(stage_image("secret-url", "secret-token", "output", &config));
                assert(performs == before+1 && verbose == 0);
                trace_setup_result = 0;
                rewind(capture); n = fread(logs, 1, sizeof(logs)-1, capture); logs[n] = 0;
                assert(strstr(logs, "stage=source-start request=1 ") != NULL);
                assert(strstr(logs, "stage=source-result request=1 curl=0 http=200") != NULL);
                assert(strstr(logs, "stage=source-result request=2 curl=77 http=0") != NULL);
                assert(strstr(logs, "stage=source-native-error request=2 openssl_first_error=2006c041") != NULL);
                assert(strstr(logs, "stage=source-trace request=2 tls_trace=error adding trust anchors") != NULL);
                assert(strstr(logs, "secret") == NULL && strstr(logs, "private-host") == NULL);
                assert(fseek(capture, 0, SEEK_END) == 0);
                source_probe = false; transform_probe = 0; error_detail = "";
            }
            http_status = 200;
            for (int enabled = 0; enabled <= 1; enabled++) {
                tls12_enabled = enabled;
                for (int failure = 0; failure <= 1; failure++) {
                    int expected = !(enabled && failure);
                    int before = performs;
                    version_result = failure ? 43 : 0;
                    assert(probe_http("https://local/health", NULL, response,
                                      sizeof(response), false) == (expected ? 200 : 0));
                    assert(performs == before + expected);
                    before = performs;
                    assert(post_json("https://local/session", "{}", &auth,
                                     VP_IMAGE_LOG_SESSION) == expected);
                    assert(performs == before + expected);
                    assert(verify_peer == 1 && verify_host == 2);
                }
            }
            tls12_enabled = 0; version_result = 0;
            assert(probe_http("https://local/health", NULL, response,
                              sizeof(response), false) == 200);
            assert(tls_version == 0);
            vp_vita_log_image_event(VP_IMAGE_LOG_HEALTH_START, 0, 0, false);
            vp_vita_log_image_event(VP_IMAGE_LOG_HEALTH_FAILED, 0, 0, false);
            http_status = 200;
            assert(probe_http("https://private-host/health?secret", "secret-token",
                              response, sizeof(response), false) == 200);
            assert(post_json("https://private-host/v1/challenge", "secret-proof", &auth,
                             VP_IMAGE_LOG_CHALLENGE));
            assert(verify_peer == 1 && verify_host == 2);
            result = 60; http_status = 0;
            error_detail = "secret-host secret-token error:0A000102:SSL routines::unsupported protocol";
            assert(probe_http("https://private-host/health", NULL,
                              response, sizeof(response), false) == 0);
            assert(!post_json("https://private-host/v1/session", "secret-proof", &auth,
                              VP_IMAGE_LOG_SESSION));
            error_detail = "OpenSSL SSL_connect: SSL_ERROR_SYSCALL in connection to secret-host";
            result = 35;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            assert(verbose == 1 && debug_callback != NULL);
            {
                char raw[] = "secret-token secret-host";
                char trace[] = "OpenSSL SSL_connect: SSL_ERROR_ZERO_RETURN secret-token";
                long before = ftell(capture);
                assert(tls_debug(NULL, CURLINFO_TEXT, raw, sizeof(raw)-1, NULL) == 0);
                for (int kind = CURLINFO_HEADER_IN; kind <= CURLINFO_SSL_DATA_OUT; kind++)
                    assert(tls_debug(NULL, (curl_infotype)kind, trace, sizeof(trace)-1, NULL) == 0);
                assert(ftell(capture) == before);
                assert(tls_debug(NULL, CURLINFO_TEXT, trace, sizeof(trace)-1, NULL) == 0);
                before = ftell(capture);
                assert(tls_debug(NULL, CURLINFO_TEXT, trace, 0, NULL) == 0);
                assert(tls_debug(NULL, CURLINFO_TEXT, NULL, 123, NULL) == 0);
                assert(ftell(capture) == before);
            }
            trace_setup_result = 48;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            assert(verbose == 0 && debug_callback == NULL);
            trace_setup_result = 0;
            tls12_enabled = 1;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            assert(tls_version == (CURL_SSLVERSION_TLSv1_2 | CURL_SSLVERSION_MAX_TLSv1_2));
            assert(verify_peer == 1 && verify_host == 2);
            version_result = 43;
            {
                int before = performs;
                assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
                assert(performs == before && tls_version == 0);
            }
            version_result = 0;
            tls12_enabled = 0;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            assert(tls_version == 0);
            vp_vita_log_tls_details("secret-token\nerror:0123456789abcdef:secret-proof", 1, 0);
            vp_vita_log_tls_details(NULL, 1, 0);
            versions.version = NULL; versions.ssl_version = NULL;
            vp_vita_log_tls_details("secret-token\nerror:short:secret-proof", 1, 0);
            deny_log = 1;
            vp_vita_log_tls_details("secret-token", 1, 0);
            deny_log = 0;
            error_detail = "Insufficient randomness";
            rng_ready = 0;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            rng_ready = 1;
            vp_vita_log_tls_details("TLS connect error: error:00000000:lib(0)::reason(0)", 1, 0);
            result = 0; http_status = 401;
            assert(post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            init_failed = 1;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            assert(probe_http("secret-url", NULL, response, sizeof(response), false) == 0);
            init_failed = 0; headers_failed = 1;
            assert(!post_json("secret-url", "secret-proof", &auth, VP_IMAGE_LOG_SESSION));
            headers_failed = 0; http_status = 200;
            assert(probe_http("secret-url", NULL, response, sizeof(response), true) == 200);
            assert(verbose == 0 && debug_callback == NULL);
            assert(legacy_logs == 1);
            assert(ftell(raw_capture) == 0);
            {
                char text[] = "TLS debug: private-host secret-raw-detail\n";
                char headers[] = "Authorization: Bearer secret-token";
                char raw[1024];
                long before;
                VpTlsTrace raw_option = { true, false };
                raw_enabled = 1;
                assert(tls_debug(NULL, CURLINFO_TEXT, text, sizeof(text)-1, &raw_option) == 0);
                before = ftell(raw_capture);
                assert(before > 0);
                for (int kind = CURLINFO_HEADER_IN; kind <= CURLINFO_SSL_DATA_OUT; kind++)
                    assert(tls_debug(NULL, (curl_infotype)kind, headers, sizeof(headers)-1, &raw_option) == 0);
                assert(ftell(raw_capture) == before);
                raw_enabled = 0;
                raw_option.raw_text = false;
                assert(tls_debug(NULL, CURLINFO_TEXT, headers, sizeof(headers)-1, &raw_option) == 0);
                assert(ftell(raw_capture) == before);
                rewind(raw_capture);
                n = fread(raw, 1, sizeof(raw)-1, raw_capture); raw[n] = 0;
                assert(strstr(raw, "private-host secret-raw-detail") != NULL);
                assert(strstr(raw, "Authorization") == NULL);
                assert(strstr(raw, "secret-token") == NULL);
            }
            {
                unsigned char hello[47] = {1, 0, 0, 43, 3, 3};
                char dump[512];
                VpTlsTrace trace = { false, false };
                long end;
                hello[40] = 2; hello[41] = 0xc0; hello[42] = 0x2b; hello[43] = 1;
                assert(tls_debug(NULL, CURLINFO_SSL_DATA_OUT, (char *)hello, sizeof(hello), &trace) == 0);
                assert(ftell(hello_capture) == 0 && !trace.clienthello_captured);
                trace.raw_text = true;
                for (int kind = CURLINFO_TEXT; kind < CURLINFO_SSL_DATA_OUT; kind++)
                    assert(tls_debug(NULL, (curl_infotype)kind, (char *)hello, sizeof(hello), &trace) == 0);
                assert(ftell(hello_capture) == 0);
                for (size_t size = 0; size < sizeof(hello); size++)
                    assert(!record_tls_clienthello(hello, size));
                assert(!record_tls_clienthello(NULL, sizeof(hello)));
                assert(!record_tls_clienthello(hello, 16385));
                deny_log = 1;
                assert(!record_tls_clienthello(hello, sizeof(hello)));
                deny_log = 0;
                assert(tls_debug(NULL, CURLINFO_SSL_DATA_OUT, (char *)hello, sizeof(hello), &trace) == 0);
                assert(trace.clienthello_captured);
                end = ftell(hello_capture); assert(end > 0);
                assert(tls_debug(NULL, CURLINFO_SSL_DATA_OUT, (char *)hello, sizeof(hello), &trace) == 0);
                assert(ftell(hello_capture) == end);
                rewind(hello_capture);
                n = fread(dump, 1, sizeof(dump)-1, hello_capture); dump[n] = 0;
                assert(strstr(dump, "[tls-clienthello bytes=47]\n01 00 00 2b 03 03") != NULL);
                assert(strstr(dump, "c0 2b 01") != NULL);
                {
                    const size_t offsets[] = {0, 1, 4, 38, 39, 40, 43, 45, 46};
                    const unsigned char values[] = {2, 1, 4, 33, 1, 1, 0, 1, 1};
                    for (size_t i = 0; i < sizeof(offsets)/sizeof(offsets[0]); i++) {
                        unsigned char saved = hello[offsets[i]];
                        hello[offsets[i]] = values[i];
                        assert(!record_tls_clienthello(hello, sizeof(hello)));
                        assert(ftell(hello_capture) == end);
                        hello[offsets[i]] = saved;
                    }
                }
                trace = (VpTlsTrace){true, false};
                assert(tls_debug(NULL, CURLINFO_SSL_DATA_OUT, (char *)hello, sizeof(hello), &trace) == 0);
                assert(trace.clienthello_captured && ftell(hello_capture) == end * 2);
            }
            rewind(capture); n = fread(logs, 1, sizeof(logs)-1, capture); logs[n] = 0;
            assert(strstr(logs, "stage=service-http curl=0") != NULL);
            assert(strstr(logs, "stage=health-start\n") != NULL);
            assert(strstr(logs, "stage=health-failed\n") != NULL);
            assert(strstr(logs, "stage=health-failed curl=") == NULL);
            assert(strstr(logs, "stage=challenge curl=0") != NULL);
            assert(strstr(logs, "stage=session curl=60") != NULL);
            assert(strstr(logs, "http=401") != NULL);
            assert(strstr(logs, "SSL peer certificate") != NULL);
            assert(strstr(logs, "curl_version=8.0-test ssl_version=OpenSSL/3.0-test") != NULL);
            assert(strstr(logs, "openssl_error=0a000102 openssl_error_present=1 reason=unsupported protocol") != NULL);
            assert(strstr(logs, "tls_detail=SSL_ERROR_SYSCALL") != NULL);
            assert(strstr(logs, "tls_trace=SSL_ERROR_SYSCALL\n") != NULL);
            assert(strstr(logs, "tls_trace=SSL_ERROR_ZERO_RETURN\n") != NULL);
            assert(strstr(logs, "os_errno=54 os_errno_result=0 trace_result=0") != NULL);
            assert(strstr(logs, "os_errno=54 os_errno_result=0 trace_result=48") != NULL);
            assert(strstr(logs, "tls_policy=tls1.2-only setup_result=0") != NULL);
            assert(strstr(logs, "tls_policy=tls1.2-only setup_result=43") != NULL);
            assert(strstr(logs, "tls_detail=Insufficient randomness") != NULL);
            assert(strstr(logs, "errorbuffer_nonempty=1 errorbuffer_result=0 rng_ready=0") != NULL);
            assert(strstr(logs, "errorbuffer_nonempty=0 errorbuffer_result=0 rng_ready=1") != NULL);
            assert(strstr(logs, "tls_detail=TLS connect error openssl_error=00000000 openssl_error_present=1") != NULL);
            assert(strstr(logs, "openssl_error=00000000 openssl_error_present=0 reason=unavailable") != NULL);
            assert(strstr(logs, "curl_version=unavailable ssl_version=unavailable") != NULL);
            assert(strstr(logs, "secret") == NULL);
            assert(strstr(logs, "private-host") == NULL);
            fclose(capture);
            fclose(raw_capture);
            fclose(hello_capture);
            return 0;
        }
        '''.replace("probe_http(", "run_probe(").replace("post_json(", "run_post(")
        code = code.replace("/*ENUM*/", header[start:end]).replace("/*FUNCTIONS*/", functions)
        code = code.replace("/*DIAGNOSTICS*/", backend[diagnostics_start:diagnostics_end])
        code = code.replace("/*PROBE_CALL*/", "probe_http(url, token, response, capacity, diagnostics, &options)")
        code = code.replace("/*POST_CALL*/", "post_json(url, payload, response, stage, raw_enabled != 0, tls12_enabled != 0)")
        self.assertNotIn(".enabled", backend)
        options = sorted(set(re.findall(r"CURLOPT_[A-Z0-9_]+", functions)) |
                         {"CURLOPT_CAINFO", "CURLOPT_CAPATH"})
        code = code.replace("/*OPTIONS*/", "enum { " + ", ".join(options) + " };")
        with tempfile.TemporaryDirectory(prefix="vitashelf-log-test-") as directory:
            source = Path(directory) / "probe.c"
            binary = Path(directory) / "probe"
            source.write_text(code)
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-pedantic", str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
