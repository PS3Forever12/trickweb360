#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Integration checks for NetSurf L4 over the project's curl transport."""
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import subprocess
import sys
import threading
import time

request_count = Counter()
document = b"<!doctype html><meta charset=utf-8><title>L4</title><p>Cache and cookies</p>"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def send(self, status, body=b"", **headers):
        self.send_response(status)
        for key, value in headers.items():
            self.send_header(key.replace("_", "-"), value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if body:
            self.wfile.write(body)

    def do_GET(self):
        request_count[self.path] += 1
        if self.path == "/redirect":
            self.send(302, Location="/document", Set_Cookie="visit=l4; Path=/", Cache_Control="max-age=300")
        elif self.path == "/document" and self.headers.get("Cookie") != "visit=l4":
            self.send(403)
        elif self.path == "/no-store":
            assert self.headers.get("If-None-Match") is None
            self.send(200, document, Content_Type="text/html", Cache_Control="no-store, max-age=300", ETag='"private"')
        elif self.path == "/query?v=1":
            if self.headers.get("If-None-Match") == '"query"':
                self.send(304, ETag='"query"')
            else:
                self.send(200, document, Content_Type="text/html", ETag='"query"')
        elif self.path == "/validate" and self.headers.get("If-None-Match") == '"test"':
            self.send(304, ETag='"test"')
        elif self.path == "/validate":
            self.send(200, document, Content_Type="text/html", Cache_Control="no-cache", ETag='"test"')
        elif self.path == "/cancel" and request_count[self.path] == 1:
            time.sleep(2)
            try:
                self.send(200, document, Content_Type="text/html", Cache_Control="max-age=300")
            except (BrokenPipeError, ConnectionResetError):
                pass
        else:
            self.send(200, document, Content_Type="text/html", Cache_Control="max-age=300")


def main():
    exe, font_dir = sys.argv[1:3]
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()

        def run(path, *args):
            url = f"http://127.0.0.1:{server.server_port}{path}"
            result = subprocess.run([exe, url, "/dev/null", *args], cwd=font_dir,
                                    capture_output=True, text=True, timeout=8, check=True)
            print(result.stdout, end="")
            assert f"L4 document visit=2 bytes={len(document)}" in result.stdout
            return result.stdout

        run("/redirect")
        # A redirect itself can be refetched. The fresh target stays in llcache.
        assert request_count["/document"] == 1, request_count
        assert request_count["/redirect"] in (1, 2), request_count
        assert "status=304" in run("/validate"), request_count
        assert request_count["/validate"] == 2, request_count
        assert "llcache: disk_allowed=1" in run("/no-store", "--cache-policy")
        assert request_count["/no-store"] == 2, request_count
        query = run("/query?v=1", "--cache-policy")
        assert "llcache: disk_allowed=0" in query and "status=304" in query, request_count
        assert request_count["/query?v=1"] == 2, request_count
        assert "L4 cancelled visit=1" in run("/cancel", "--cancel")
        assert request_count["/cancel"] == 2, request_count
        # Sample the same process after every completed warm navigation.
        url = f"http://127.0.0.1:{server.server_port}/repeat"
        with subprocess.Popen([exe, url, "/dev/null", "--repeat"], cwd=font_dir,
                              stdout=subprocess.PIPE, text=True) as process:
            rss = []
            for line in process.stdout:
                if line.startswith("L4 document"):
                    with open(f"/proc/{process.pid}/status", encoding="ascii") as status:
                        for field in status:
                            if field.startswith("VmRSS:"):
                                rss.append(int(field.split()[1]))
                                break
            assert process.wait(timeout=8) == 0
        assert request_count["/repeat"] == 1, request_count
        assert len(rss) >= 20 and max(rss[4:]) - min(rss[4:]) <= 1024, rss
        print(f"NetSurf HTTP: warm RSS {rss[4]}–{max(rss[4:])} KiB across {len(rss)} samples")
        server.shutdown()
        thread.join()
    print("NetSurf HTTP: redirect, cookies, llcache reuse, 304 and cancellation OK")


if __name__ == "__main__":
    main()
