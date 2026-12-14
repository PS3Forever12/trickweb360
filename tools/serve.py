#!/usr/bin/env python3
# Локальный сервер для замеров открытия страниц.
# Короткие адреса /wiki и /wiki2 отдают 302 на реальные страницы,
# остальное — обычная раздача папки web.
import http.server
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "web")
REDIRECTS = {
    "/wiki": "https://en.wikipedia.org/wiki/Xbox_360",
    "/wiki2": "https://en.wikipedia.org/wiki/AMD",
}


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=ROOT, **kwargs)

    flaky_seen = 0

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/flaky":
            # Первый запрос рвём без ответа — проверка повторов в транспорте.
            type(self).flaky_seen += 1
            if type(self).flaky_seen == 1:
                self.close_connection = True
                try:
                    self.connection.close()
                except OSError:
                    pass
                return
            body = (b"<!doctype html><html><head><meta charset=\"utf-8\">"
                    b"<title>flaky ok</title></head><body><h1>Second attempt</h1>"
                    b"<p>Retry works.</p></body></html>")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        target = REDIRECTS.get(path)
        if target:
            self.send_response(302)
            self.send_header("Location", target)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        super().do_GET()

    def log_message(self, fmt, *args):
        sys.stderr.write("%s - - [%s] %s\n" % (
            self.address_string(), self.log_date_time_string(), fmt % args))


class Server(http.server.ThreadingHTTPServer):
    allow_reuse_address = True


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    with Server(("0.0.0.0", port), Handler) as httpd:
        print("serving %s on 0.0.0.0:%d" % (ROOT, port), flush=True)
        httpd.serve_forever()
