#!/usr/bin/env python3
"""Static server for web streaming-pck tests.

Adds the two things a browser needs that python's http.server lacks:
  * COOP/COEP headers  -> enables SharedArrayBuffer (required by threads=yes,
    which proxy_to_pthread depends on).
  * HTTP Range support + CORS -> lets a same-or-cross-origin .pck be streamed
    by FileAccessHTTP's synchronous XHR.

Usage:
    python3 tools/serve_web_test.py [PORT] [DIR]
Serve the exported web build dir (containing index.html + the .pck) and open
http://localhost:PORT/ in a cross-origin-isolated capable browser.
"""
import os
import re
import sys
from http.server import HTTPServer, SimpleHTTPRequestHandler

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
ROOT = sys.argv[2] if len(sys.argv) > 2 else "."


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        # Cross-origin isolation (SharedArrayBuffer / pthreads).
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cross-Origin-Resource-Policy", "cross-origin")
        # CORS + range visibility for FileAccessHTTP.
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Expose-Headers", "Content-Range, Accept-Ranges, Content-Length")
        self.send_header("Accept-Ranges", "bytes")
        super().end_headers()

    def do_GET(self):
        rng = self.headers.get("Range")
        path = self.translate_path(self.path)
        if rng and os.path.isfile(path):
            return self._serve_range(path, rng)
        return super().do_GET()

    def _serve_range(self, path, rng):
        size = os.path.getsize(path)
        m = re.match(r"bytes=(\d+)-(\d*)", rng)
        if not m:
            self.send_response(416)
            self.end_headers()
            return
        start = int(m.group(1))
        end = int(m.group(2)) if m.group(2) else size - 1
        end = min(end, size - 1)
        if start > end:
            self.send_response(416)
            self.end_headers()
            return
        length = end - start + 1
        print(f"RANGE {self.path} {start}-{end} ({length} bytes)", flush=True)
        self.send_response(206)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
        self.send_header("Content-Length", str(length))
        self.end_headers()
        with open(path, "rb") as f:
            f.seek(start)
            self.wfile.write(f.read(length))


os.chdir(ROOT)
print(f"serving {os.path.abspath(ROOT)} on http://localhost:{PORT}/ (COOP/COEP + Range + CORS)")
HTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
