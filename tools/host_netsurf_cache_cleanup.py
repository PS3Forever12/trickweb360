#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the LLCACHE cleaner between two image-bearing documents."""
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import subprocess
import sys
import threading

SVG = b'<svg xmlns="http://www.w3.org/2000/svg" width="12" height="12"><rect width="12" height="12"/></svg>'
DOCUMENT = b'<title>Cache cleanup</title><p><img src="/image.svg?v=1"><img src="/image.svg?v=2"></p>'


def main():
    binary, font_dir = sys.argv[1:3]
    counts = Counter()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            cache = "max-age=300"
            status, body, mime = 200, DOCUMENT, "text/html"
            if self.path.startswith("/image.svg?"):
                cache, body, mime = "max-age=0", SVG, "image/svg+xml"
                if self.headers.get("If-None-Match") == '"test-image"':
                    status, body = 304, b""
                counts[self.path, status] += 1
            self.send_response(status)
            self.send_header("Cache-Control", cache)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("ETag", '"test-image"')
            self.end_headers()
            if body:
                self.wfile.write(body)

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server_thread = threading.Thread(target=server.serve_forever, daemon=True)
        server_thread.start()
        try:
            url = f"http://127.0.0.1:{server.server_port}/"
            result = subprocess.run([binary, url, "/dev/null", "--clean-before-revisit"],
                                    stdout=subprocess.PIPE, text=True, cwd=font_dir,
                                    check=True, timeout=15)
            print(result.stdout, end="")
        finally:
            server.shutdown()
            server_thread.join()

    for path in ("/image.svg?v=1", "/image.svg?v=2"):
        assert counts[path, 200] == 1 and counts[path, 304] >= 1, counts
    revisit = result.stdout.split("L4 visit=2\n", 1)[1]
    assert sum("image.svg status=304" in line for line in revisit.splitlines()
               if line.startswith("netsurf: fetch")) >= 2, revisit
    print("LLCACHE clean: one body download per image, only conditional replies on revisit")


if __name__ == "__main__":
    main()
