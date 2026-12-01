"""Run: python3 tests/test_savestate_http.py (host cc + pkg-config libcurl).

Only loopback HTTP is used. TemporaryDirectory owns all binaries and fixture files
under TMPDIR and removes them on completion; no Vita SDK or RomM is used.
"""
from email import policy
from email.parser import BytesParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import threading
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
STATE = bytes(range(256)) * 257


def png():
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(b"\0\0\0\0\xff"))
            + chunk(b"IEND", b""))


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def reply(self, post=False):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length) if post else b""
        if len(body) != length:
            return  # Aborted uploads must never become completed remote entries.
        self.server.requests.append((self.command, self.path, self.headers, body))
        mode = self.path.split("case=")[-1] if "case=" in self.path else "ok"
        status = {"auth": 401, "server": 500, "redirect": 302,
                  "metadata": 422}.get(mode, 200)
        data = b'{"id":17}' if post else b'[{"id":17}]'
        if "/content" in self.path:
            data = STATE
        if mode == "empty":
            data = b""
        elif mode == "large":
            data = b"x" * 1024
        elif mode == "invalid":
            data = b"not json"
        elif mode == "whitespace":
            data = b" \t\r\n"
        elif mode == "nul":
            data = b'{"id":17}\0{}'
        if self.server.response_override is not None:
            data = self.server.response_override
        self.send_response(status)
        if mode == "redirect":
            self.send_header("Location", self.server.origin + "/outside")
        self.send_header("Content-Length", str(len(data) + (1 if mode == "partial" else 0)))
        self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def do_GET(self):
        self.reply()

    def do_POST(self):
        self.reply(post=True)

    def do_PUT(self):
        self.reply(post=True)


class SavestateHttpTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="states-http-")
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.directory = Path(cls.temporary.name)
        print(f"scratch (auto-cleaned): {cls.directory}", flush=True)
        cls.binary = cls.directory / "probe"
        flags = shlex.split(subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "libcurl"], text=True))
        command = ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                   "-Iinclude", "-Isrc/vita", "tests/test_savestate_http.c",
                   "src/vita/savestate_http.c", "-o", str(cls.binary), *flags]
        command += ["-Wl,--wrap=" + name for name in
                    ("fread", "fwrite", "ferror", "fflush", "fclose")]
        subprocess.run(command, cwd=ROOT, check=True)
        cls.server = ThreadingHTTPServer(("127.0.0.1", 0), Fixture)
        cls.server.daemon_threads = True
        cls.server.origin = f"http://127.0.0.1:{cls.server.server_port}"
        cls.server.requests = []
        thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        thread.start()
        cls.addClassCleanup(cls.server.server_close)
        cls.addClassCleanup(cls.server.shutdown)
        cls.source = cls.directory / "private-source.state"
        cls.source.write_bytes(STATE)
        cls.preview = cls.directory / "private-preview.png"
        cls.preview.write_bytes(png())

    def setUp(self):
        self.server.requests.clear()
        self.server.response_override = None
        self.base = self.server.origin + "/romm"
        self.url = self.base + "/api/states?rom_id=42"
        self.staging = self.directory / (self._testMethodName + ".part")

    def run_api(self, operation="json", *, url=None, base=None, token="fixture-token",
                source=None, filename="backup-20261130.state", preview="-",
                limit=len(STATE), capacity=256, fault="none", expected):
        args = [str(self.binary), operation, self.base if base is None else base,
                self.url if url is None else url, token, str(self.staging),
                str(self.source if source is None else source), filename, str(preview),
                str(limit), str(capacity), fault]
        before_paths = set(self.directory.iterdir())
        result = subprocess.run(args, capture_output=True, text=True, timeout=10,
                                cwd=self.directory)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        self.assertEqual(result.stdout, expected)
        self.assertNotIn("fixture-token", result.stdout)
        self.assertNotIn("private-source", result.stdout)
        self.assertNotIn(self.server.origin, result.stdout)
        self.assertEqual(self.source.read_bytes(), STATE)
        self.assertEqual(self.preview.read_bytes(), png())
        self.assertLessEqual(set(self.directory.iterdir()) - before_paths, {self.staging})

    def test_list_bearer_path_and_subpath(self):
        for base in (self.base, self.base + "/"):
            self.run_api(base=base, expected='200\n[{"id":17}]\n\n')
        self.assertEqual(len(self.server.requests), 2)
        for method, path, headers, body in self.server.requests:
            self.assertEqual((method, path, body), ("GET", "/romm/api/states?rom_id=42", b""))
            self.assertEqual(headers["Authorization"], "Bearer fixture-token")

    def test_json_http_failures_not_retried_or_redirected(self):
        for case, status in (("auth", 401), ("server", 500), ("redirect", 302)):
            self.run_api(url=self.url + "&case=" + case,
                         expected=f'{status}\n[{{"id":17}}]\nSavestate server rejected request\n')
        self.assertEqual(len(self.server.requests), 3)

    def test_json_truncation_and_transport_clear_response(self):
        for case, message in (("large", "Savestate response is too large"),
                              ("partial", "Savestate transfer failed")):
            self.run_api(url=self.url + "&case=" + case, expected=f"0\n\n{message}\n")
        self.run_api(capacity=11, expected='0\n\nSavestate response is too large\n')
        self.run_api(capacity=12, expected='200\n[{"id":17}]\n\n')
        self.run_api(capacity=0, expected='0\n\nInvalid savestate request\n')

    def test_untrusted_urls_and_token_rejected_without_requests(self):
        for url in ("file:///etc/hosts", self.server.origin + "/romm-other/api/states",
                    self.server.origin + "/api/states", self.url + "#fragment",
                    self.url + "\r\nInjected: yes", self.url.replace("127.0.0.1", "localhost"),
                    self.url.replace("http://", "http://user:pass@"),
                    self.url.replace("http://", "http://:pass@"),
                    self.url.replace("http://", "http://@"),
                    self.url.replace(str(self.server.server_port), str(self.server.server_port + 1)),
                    self.base + "/../outside", self.base + "/%2e%2e/outside",
                    self.base + "/%252e%252e/outside", self.base + "/%2f../outside",
                    self.base + "/\\../outside", "https" + self.url[4:]):
            with self.subTest(url=url):
                for operation in ("json", "download", "upload", "update", "update-save"):
                    self.run_api(operation, url=url, expected="0\n\nInvalid savestate request\n")
                self.assertFalse(self.staging.exists())
        for token in ("bad\rheader", "bad\nheader", "bad\x01header"):
            for operation in ("json", "download", "upload", "update", "update-save"):
                self.run_api(operation, token=token, expected="0\n\nInvalid savestate request\n")
            self.assertFalse(self.staging.exists())
        for base in (self.base + "?query=1", self.base + "#frag",
                     self.base.replace("http://", "http://user@")):
            self.run_api(base=base, expected="0\n\nInvalid savestate request\n")
        self.assertEqual(self.server.requests, [])

    def test_empty_token_root_prefix_and_empty_list_body(self):
        self.server.response_override = b""
        self.run_api(base=self.server.origin, token="", expected="200\n\n\n")
        self.assertIsNone(self.server.requests[0][2].get("Authorization"))

    def test_download_success_preserves_bytes(self):
        self.run_api("download", url=self.base + "/api/states/17/content",
                     expected="1\n\n\n")
        self.assertEqual(self.staging.read_bytes(), STATE)

    def test_encoded_timestamp_space_stays_inside_preview_path(self):
        url = self.base + "/assets/content/state%202026-11-30.png"
        self.run_api("download", url=url, expected="1\n\n\n")
        self.assertEqual(self.staging.read_bytes(), STATE)
        self.assertEqual(self.server.requests[0][1], "/romm/assets/content/state%202026-11-30.png")

    def test_download_failure_removes_only_new_staging(self):
        url = self.base + "/api/states/17/content"
        for case, message in (("empty", "Savestate download is empty"),
                              ("partial", "Savestate transfer failed"),
                              ("auth", "Savestate server rejected request"),
                              ("server", "Savestate server rejected request"),
                              ("redirect", "Savestate server rejected request")):
            self.run_api("download", url=url + "?case=" + case,
                         expected=f"0\n\n{message}\n")
            self.assertFalse(self.staging.exists())
        self.run_api("download", url=url, limit=len(STATE)-1,
                     expected="0\n\nSavestate download is too large\n")
        self.assertFalse(self.staging.exists())
        for fault in ("write", "flush", "close"):
            self.run_api("download", url=url, fault=fault,
                         expected="0\n\nCould not write savestate staging file\n")
            self.assertFalse(self.staging.exists())

    def test_existing_staging_never_truncated(self):
        self.staging.write_bytes(b"existing user state")
        for case in ("ok", "large", "partial", "empty", "auth"):
            self.run_api("download", url=self.base + "/api/states/17/content?case=" + case,
                         expected="0\n\nCould not create savestate staging file\n")
            self.assertEqual(self.staging.read_bytes(), b"existing user state")
        self.assertEqual(self.server.requests, [])

    def test_upload_multipart_filename_bytes_and_optional_preview(self):
        for preview in ("-", self.preview):
            self.run_api("upload", url=self.url + "&emulator=snes9x", preview=preview,
                         expected='1\n{"id":17}\n\n')
            method, path, headers, body = self.server.requests[-1]
            self.assertEqual((method, path), ("POST", "/romm/api/states?rom_id=42&emulator=snes9x"))
            self.assertEqual(headers["Authorization"], "Bearer fixture-token")
            mime = BytesParser(policy=policy.default).parsebytes(
                b"Content-Type: " + headers["Content-Type"].encode() + b"\r\n\r\n" + body)
            parts = list(mime.iter_parts())
            self.assertEqual(len(parts), 1 if preview == "-" else 2)
            self.assertEqual(parts[0].get_param("name", header="content-disposition"), "stateFile")
            self.assertEqual(parts[0].get_filename(), "backup-20261130.state")
            self.assertEqual(parts[0].get_content_type(), "application/octet-stream")
            self.assertEqual(parts[0].get_payload(decode=True), STATE)
            self.assertNotIn(b"private-source", body)
            self.assertNotIn(b"private-preview", body)
            if preview != "-":
                self.assertEqual(parts[1].get_param("name", header="content-disposition"), "screenshotFile")
                self.assertEqual(parts[1].get_filename(), "backup-20261130.png")
                self.assertEqual(parts[1].get_content_type(), "image/png")
                self.assertEqual(parts[1].get_payload(decode=True), png())

    def test_invalid_upload_inputs_leave_remote_untouched(self):
        empty = self.directory / "empty"
        empty.touch()
        large = self.directory / "large"
        with large.open("wb") as stream:
            stream.truncate(64 * 1024 * 1024 + 1)
        for source in (self.directory / "missing", empty, large, self.directory):
            self.run_api("upload", source=source,
                         expected="0\n\nInvalid savestate upload file\n")
        for filename in ("", "../state", "a\\state", 'a"state', "a\rstate", "a\x7fstate"):
            self.run_api("upload", filename=filename,
                         expected="0\n\nInvalid savestate request\n")
        oversized_preview = self.directory / "oversized-preview"
        with oversized_preview.open("wb") as stream:
            stream.truncate(4 * 1024 * 1024 + 1)
        signature_only = self.directory / "signature-only.png"
        signature_only.write_bytes(png()[:33])
        for preview in (empty, oversized_preview, signature_only, self.source,
                        self.directory / "missing"):
            self.run_api("upload", preview=preview,
                         expected="0\n\nInvalid savestate preview\n")
        self.assertEqual(self.server.requests, [])

    def test_update_multipart_replaces_selected_id_and_preserves_remote_stem(self):
        for operation, resource, filename, field, preview in (
                ("update", "states", "existing.state", "stateFile", self.preview),
                ("update-save", "saves", "existing.sav", "saveFile", "-")):
            with self.subTest(operation=operation):
                self.run_api(operation, url=f"{self.base}/api/{resource}/17",
                             filename=filename, preview=preview, expected='1\n{"id":17}\n\n')
                method, path, headers, body = self.server.requests[-1]
                self.assertEqual((method, path), ("PUT", f"/romm/api/{resource}/17"))
                self.assertEqual(headers["Authorization"], "Bearer fixture-token")
                mime = BytesParser(policy=policy.default).parsebytes(
                    b"Content-Type: " + headers["Content-Type"].encode() + b"\r\n\r\n" + body)
                parts = list(mime.iter_parts())
                self.assertEqual(len(parts), 2 if preview != "-" else 1)
                self.assertEqual(parts[0].get_param("name", header="content-disposition"), field)
                self.assertEqual(parts[0].get_filename(), filename)
                self.assertEqual(parts[0].get_payload(decode=True), STATE)
                if preview != "-":
                    self.assertEqual(parts[1].get_param("name", header="content-disposition"), "screenshotFile")
                    self.assertEqual(parts[1].get_filename(), "existing.png")
                    self.assertEqual(parts[1].get_payload(decode=True), png())
        self.assertEqual(len(self.server.requests), 2)

    def test_update_failure_is_not_retried_or_redirected(self):
        for operation, resource in (("update", "states"), ("update-save", "saves")):
            for case, message in (("auth", "Savestate server rejected request"),
                                  ("server", "Savestate server rejected request"),
                                  ("redirect", "Savestate server rejected request"),
                                  ("partial", "Savestate transfer failed")):
                before = len(self.server.requests)
                self.run_api(operation, url=f"{self.base}/api/{resource}/17?case={case}",
                             expected=f"0\n\n{message}\n")
                self.assertEqual(len(self.server.requests), before + 1)

    def test_save_multipart_uses_savefile_and_preserves_bytes(self):
        self.run_api("upload-save", url=self.base + "/api/saves?rom_id=42&emulator=gpsp",
                     filename="backup-20261130.srm", expected='1\n{"id":17}\n\n')
        method, path, headers, body = self.server.requests[-1]
        self.assertEqual((method, path), ("POST", "/romm/api/saves?rom_id=42&emulator=gpsp"))
        self.assertEqual(headers["Authorization"], "Bearer fixture-token")
        mime = BytesParser(policy=policy.default).parsebytes(
            b"Content-Type: " + headers["Content-Type"].encode() + b"\r\n\r\n" + body)
        parts = list(mime.iter_parts())
        self.assertEqual(len(parts), 1)
        self.assertEqual(parts[0].get_param("name", header="content-disposition"), "saveFile")
        self.assertEqual(parts[0].get_filename(), "backup-20261130.srm")
        self.assertEqual(parts[0].get_payload(decode=True), STATE)
        self.assertNotIn(b"private-source", body)

    def test_save_download_and_failed_upload_have_no_retry(self):
        self.run_api("download", url=self.base + "/api/saves/17/content", expected="1\n\n\n")
        self.assertEqual(self.staging.read_bytes(), STATE)
        before = len(self.server.requests)
        self.run_api("upload-save", url=self.base + "/api/saves?rom_id=42&case=auth",
                     filename="backup.srm", expected="0\n\nSavestate server rejected request\n")
        self.assertEqual(len(self.server.requests), before + 1)

    def test_upload_rejections_and_bad_responses_not_retried(self):
        for case, message in (("auth", "Savestate server rejected request"),
                              ("server", "Savestate server rejected request"),
                              ("redirect", "Savestate server rejected request"),
                              ("metadata", "Savestate server rejected request"),
                              ("empty", "Invalid savestate upload response"),
                              ("invalid", "Invalid savestate upload response"),
                              ("whitespace", "Invalid savestate upload response"),
                              ("nul", "Invalid savestate upload response"),
                              ("large", "Savestate response is too large"),
                              ("partial", "Savestate transfer failed")):
            before = len(self.server.requests)
            self.run_api("upload", url=self.url + "&case=" + case,
                         expected=f"0\n\n{message}\n")
            self.assertEqual(len(self.server.requests), before + 1)

    def test_upload_read_error_and_premature_eof_abort(self):
        for fault in ("read", "eof"):
            self.run_api("upload", fault=fault,
                         expected="0\n\nCould not read savestate upload file\n")
        self.run_api("upload", preview=self.preview, fault="preview-read",
                     expected="0\n\nCould not read savestate upload file\n")
        self.assertEqual(self.server.requests, [])

    def test_upload_json_syntax_and_nesting_are_bounded(self):
        for data in (b'{"a":[null,true,false,-1.25e+2,"\\u0041\\\\\\\""]}',
                     b'[]', b'{}', b'"ok"', b'0'):
            self.server.response_override = data
            self.run_api("upload", expected="1\n" + data.decode() + "\n\n")
        for data in (b'{', b'[1,]', b'{"a":}', b'01', b'1.', b'1e', b'truefalse',
                     b'"\\u00"', b'"\\x"', b'"\x01"', b'{} trailing',
                     b'[' * 18 + b'0' + b']' * 18):
            self.server.response_override = data
            before = len(self.server.requests)
            self.run_api("upload", expected="0\n\nInvalid savestate upload response\n")
            self.assertEqual(len(self.server.requests), before + 1)


if __name__ == "__main__":
    unittest.main(verbosity=2)
