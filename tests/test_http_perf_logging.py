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
        for signature in ("static bool post_transform(", "static bool transform_image("):
            function = body(backend, signature)
            self.assertIn("log_http_perf(", function, signature)
            self.assertIn("CURLINFO_TOTAL_TIME", function, signature)
            self.assertIn("CURLINFO_CONNECT_TIME", function, signature)
            self.assertIn("CURLINFO_APPCONNECT_TIME", function, signature)


if __name__ == "__main__":
    unittest.main()
