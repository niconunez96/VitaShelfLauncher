"""Verify Vita image requests reuse one libcurl connection cache."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_vita_t2_concurrency_probe import body

ROOT = Path(__file__).resolve().parents[1]


class HttpConnectionShareTest(unittest.TestCase):
    def test_share_created_once_and_applied_to_each_request_handle(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        functions = "\n".join((
            body(backend, "void vp_vita_http_share_init("),
            body(backend, "void vp_vita_http_share_cleanup("),
            body(backend, "static CURL *vp_vita_easy_init_shared("),
            body(backend, "static void reset_transform_connection_cache("),
        ))
        code = r'''
        #include <assert.h>
        #include <stdarg.h>
        #include <stdbool.h>
        #include <stdio.h>
        #include <string.h>
        typedef struct { int id; } CURL;
        typedef struct { int id; } CURLSH;
        typedef int CURLcode;
        typedef int CURLSHcode;
        #define CURLSHOPT_SHARE 1
        #define CURL_LOCK_DATA_CONNECT 3
        #define CURLOPT_SHARE 100
        #define CURLSHE_OK 0
        #define CURLSHE_IN_USE 2
        static int share_creates, share_cleanups, share_option_sets;
        static int handles_created, share_applies;
        static int cleanup_result, share_option_result, deny_log;
        static bool share_init_failed, share_live;
        static FILE *capture;
        static CURLSH *http_connection_share;
        static CURLSH test_share = { 7 };
        static CURL first_handle = { 21 }, second_handle = { 22 }, third_handle = { 23 };
        static CURLSH *curl_share_init(void) {
            share_creates++;
            if (share_init_failed) return NULL;
            share_live = true;
            return &test_share;
        }
        static CURLSHcode curl_share_setopt(CURLSH *share, int option, ...) {
            va_list args;
            long value;
            assert(share == &test_share && share_live);
            assert(option == CURLSHOPT_SHARE);
            va_start(args, option);
            value = va_arg(args, int);
            va_end(args);
            assert(value == CURL_LOCK_DATA_CONNECT);
            share_option_sets++;
            return share_option_result;
        }
        static CURLSHcode curl_share_cleanup(CURLSH *share) {
            assert(share == &test_share && share_live);
            share_cleanups++;
            if (cleanup_result == CURLSHE_OK) share_live = false;
            return cleanup_result;
        }
        static CURL *curl_easy_init(void) {
            handles_created++;
            if (handles_created == 1) return &first_handle;
            if (handles_created == 2) return &second_handle;
            return &third_handle;
        }
        static CURLcode curl_easy_setopt(CURL *handle, int option, ...) {
            va_list args;
            CURLSH *value;
            (void)handle;
            assert(option == CURLOPT_SHARE);
            va_start(args, option);
            value = va_arg(args, CURLSH *);
            va_end(args);
            assert(value == &test_share && share_live);
            share_applies++;
            return 0;
        }
        static int sceIoMkdir(const char *path, int mode) { (void)path; (void)mode; return 0; }
        static FILE *log_open(const char *path, const char *mode) {
            assert(!strcmp(path, "ux0:data/vitashelflauncher/network.log") && !strcmp(mode, "a"));
            return deny_log ? NULL : capture;
        }
        static int log_close(FILE *file) { return fflush(file); }
        #define fopen log_open
        #define fclose log_close
        /*FUNCTIONS*/
        #undef fopen
        #undef fclose
        int main(void) {
            CURL *first, *second, *after_cleanup;
            int creates, cleanups, applies;
            char logs[4096];
            size_t size;
            capture = tmpfile(); assert(capture != NULL);
            vp_vita_http_share_init();
            vp_vita_http_share_init();
            assert(share_creates == 1);
            assert(share_option_sets == 1);
            first = vp_vita_easy_init_shared();
            second = vp_vita_easy_init_shared();
            assert(first != NULL && second != NULL && first != second);
            assert(handles_created == 2);
            assert(share_applies == 2);
            vp_vita_http_share_cleanup();
            assert(share_cleanups == 1);
            after_cleanup = vp_vita_easy_init_shared();
            assert(after_cleanup != NULL);
            assert(share_applies == 2);
            vp_vita_http_share_init();
            assert(share_creates == 2);
            first = vp_vita_easy_init_shared();
            assert(first != NULL);
            assert(share_applies == 3);
            vp_vita_http_share_cleanup();
            vp_vita_http_share_init();
            creates = share_creates; cleanups = share_cleanups;
            reset_transform_connection_cache(true);
            assert(share_creates == creates + 1 && share_cleanups == cleanups + 1);
            assert(http_connection_share == &test_share && share_live);
            cleanup_result = CURLSHE_IN_USE;
            creates = share_creates;
            reset_transform_connection_cache(false);
            assert(share_creates == creates && http_connection_share == &test_share && share_live);
            applies = share_applies;
            assert(vp_vita_easy_init_shared() != NULL && share_applies == applies + 1);
            cleanup_result = CURLSHE_OK; share_init_failed = true;
            reset_transform_connection_cache(true);
            assert(http_connection_share == NULL && !share_live);
            applies = share_applies;
            assert(vp_vita_easy_init_shared() != NULL && share_applies == applies);
            share_init_failed = false;
            vp_vita_http_share_init();
            share_option_result = 1; cleanups = share_cleanups;
            reset_transform_connection_cache(true);
            assert(share_cleanups == cleanups + 2 && http_connection_share == NULL && !share_live);
            share_option_result = 0;
            creates = share_creates; cleanups = share_cleanups;
            reset_transform_connection_cache(false);
            assert(share_creates == creates && share_cleanups == cleanups && http_connection_share == NULL);
            vp_vita_http_share_init();
            deny_log = 1;
            reset_transform_connection_cache(false);
            assert(http_connection_share == &test_share && share_live);
            deny_log = 0;
            rewind(capture); size = fread(logs, 1, sizeof(logs)-1, capture); logs[size] = 0;
            assert(strstr(logs, "stage=transform-cache-reset phase=source-to-upload cache_before=1 cleanup_attempted=1 "
                               "cleanup_result=0 released=1 cache_after=1\n") != NULL);
            assert(strstr(logs, "stage=transform-cache-reset phase=upload-to-source cache_before=1") != NULL);
            assert(strstr(logs, "cleanup_result=2 released=0 cache_after=1\n") != NULL);
            assert(strstr(logs, "cleanup_result=0 released=1 cache_after=0\n") != NULL);
            assert(strstr(logs, "cache_before=0 cleanup_attempted=0 cleanup_result=-1 released=0 cache_after=0\n") != NULL);
            vp_vita_http_share_cleanup();
            fclose(capture);
            puts("connection share: PASS");
            return 0;
        }
        '''
        code = code.replace("/*FUNCTIONS*/", functions)
        self._compile_and_run(code)

    def test_image_transform_uses_shared_handles(self):
        backend = (ROOT / "src/vita/vita_backend.c").read_text()
        for signature in ("static bool post_transform(", "static bool stage_image("):
            function = body(backend, signature)
            self.assertIn("vp_vita_easy_init_shared()", function, signature)
            self.assertNotIn("curl_easy_init()", function, signature)
            self.assertIn("log_http_perf(", function, signature)
        self.assertIn("stage_image(", body(backend, "static bool transform_image("))
        self.assertIn("stage_image(", body(backend, "static bool batch_stage("))
        self.assertIn("post_transform(", body(backend, "static bool batch_post_file("))

    def _compile_and_run(self, code):
        with tempfile.TemporaryDirectory(prefix="vitashelf-share-test-") as directory:
            source = Path(directory) / "share.c"
            binary = Path(directory) / "share"
            source.write_text(code)
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-pedantic", str(source), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
