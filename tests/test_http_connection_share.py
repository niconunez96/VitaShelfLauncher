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
        ))
        code = r'''
        #include <assert.h>
        #include <stdarg.h>
        #include <stdbool.h>
        #include <stdio.h>
        typedef struct { int id; } CURL;
        typedef struct { int id; } CURLSH;
        typedef int CURLcode;
        typedef int CURLSHcode;
        #define CURLSHOPT_SHARE 1
        #define CURL_LOCK_DATA_CONNECT 3
        #define CURLOPT_SHARE 100
        #define CURLSHE_OK 0
        static int share_creates, share_cleanups, share_option_sets;
        static int handles_created, share_applies;
        static CURLSH *http_connection_share;
        static CURLSH test_share = { 7 };
        static CURL first_handle = { 21 }, second_handle = { 22 }, third_handle = { 23 };
        static CURLSH *curl_share_init(void) { share_creates++; return &test_share; }
        static CURLSHcode curl_share_setopt(CURLSH *share, int option, ...) {
            va_list args;
            long value;
            assert(share == &test_share);
            assert(option == CURLSHOPT_SHARE);
            va_start(args, option);
            value = va_arg(args, int);
            va_end(args);
            assert(value == CURL_LOCK_DATA_CONNECT);
            share_option_sets++;
            return CURLSHE_OK;
        }
        static CURLSHcode curl_share_cleanup(CURLSH *share) {
            assert(share == &test_share);
            share_cleanups++;
            return CURLSHE_OK;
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
            assert(value == &test_share);
            share_applies++;
            return 0;
        }
        /*FUNCTIONS*/
        int main(void) {
            CURL *first, *second, *after_cleanup;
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
