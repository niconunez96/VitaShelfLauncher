"""Throttled loopback uploads: direct files complete where their aggregate times out."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import shlex
import subprocess
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
PNG_HEADER = bytes([137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13,
                    73, 72, 68, 82, 0, 0, 1, 0, 0, 0, 1, 64, 8, 6, 0, 0, 0])


class ImageReceiver(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_args):
        pass

    def do_POST(self):
        request = {"path": self.path, "peer": self.client_address,
                   "type": self.headers.get("Content-Type"),
                   "expect": self.headers.get("Expect"), "finished": threading.Event()}
        self.server.requests.append(request)
        remaining = int(self.headers["Content-Length"])
        chunks = []
        while remaining:
            chunk = self.rfile.read(min(4096, remaining))
            if not chunk:
                break
            chunks.append(chunk)
            remaining -= len(chunk)
        request["body"] = b"".join(chunks)
        request["complete"] = remaining == 0
        request["finished"].set()
        if remaining:
            self.close_connection = True
            return
        marker = request["body"][:1]
        data = PNG_HEADER + marker
        self.send_response(200)
        self.send_header("Content-Type", "image/png")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            pass


class DirectImageHttpTests(unittest.TestCase):
    def test_single_images_reuse_connection_and_complete_under_the_same_deadline(self):
        flags = shlex.split(subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "libcurl"], text=True))
        with tempfile.TemporaryDirectory(prefix="vitashelf-single-http-") as tmp:
            binary = Path(tmp) / "single"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                            "-Iinclude", "-Isrc/vita", "tests/test_image_single_http.c",
                            "src/vita/image_batch_transport.c", "src/core/image_batch.c",
                            "src/core/vitashelflauncher.c", "-o", str(binary), *flags],
                           cwd=ROOT, check=True)
            server = ThreadingHTTPServer(("127.0.0.1", 0), ImageReceiver)
            server.daemon_threads = True
            server.requests = []
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                url = f"http://127.0.0.1:{server.server_port}/image"
                for mode in ("batch", "single"):
                    subprocess.run([str(binary), url, mode], cwd=tmp, check=True, timeout=20)
                self.assertEqual(len(server.requests), 3)
                for request in server.requests:
                    self.assertTrue(request["finished"].wait(2))
                    self.assertEqual(request["expect"], "100-continue")
                batch, first, second = server.requests
                self.assertEqual(batch["path"], "/v1/images/batch")
                self.assertFalse(batch["complete"])
                for request, marker, options in (
                        (first, b"A", "width=256&height=320&mode=contain"),
                        (second, b"B", "width=480&height=272&mode=cover")):
                    self.assertEqual(request["path"], "/image?" + options)
                    self.assertEqual(request["type"], "application/octet-stream")
                    self.assertEqual(request["body"], marker * 262144)
                    self.assertTrue(request["complete"])
                self.assertEqual(first["peer"], second["peer"])
            finally:
                server.shutdown()
                server.server_close()
                thread.join(timeout=2)


if __name__ == "__main__":
    unittest.main()
