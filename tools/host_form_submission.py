"""Run the compiled host_form_submission binary against a loopback server."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import subprocess
import sys
import threading
import urllib.parse


class Echo(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        data = self.rfile.read(int(self.headers["Content-Length"])).decode()
        expected = [
            ("extra", "1"), ("user", "alice"), ("password", "test"),
            ("csrf", "fixture"), ("legend", "ok"), ("mark", "on"),
            ("mark", "two"), ("note", "one\r\ntwo"), ("pick", "B"),
            ("which", "second"),
        ]
        if urllib.parse.parse_qsl(data) != expected:
            self.send_error(400, "Unexpected form fields")
            return
        self.send_response(303)
        self.send_header("Location", "/")
        self.send_header("Set-Cookie", "session=ok; Path=/")
        self.end_headers()

    def do_GET(self):
        target = urllib.parse.urlsplit(self.path)
        if target.path != "/" and (
            target.path != "/base/results" or target.fragment or
            urllib.parse.parse_qsl(target.query) != [
                ("extra", "1"), ("user", "alice"), ("password", "test"),
                ("csrf", "fixture"), ("legend", "ok"), ("mark", "on"),
                ("mark", "two"), ("note", "one\r\ntwo"), ("pick", "B"),
                ("which", "a b+я"),
            ]
        ):
            self.send_error(400, "Unexpected GET target")
            return
        self.send_response(200)
        self.end_headers()
        self.wfile.write((self.headers.get("Cookie") or "").encode())


if __name__ == "__main__":
    with ThreadingHTTPServer(("127.0.0.1", 0), Echo) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        subprocess.run(
            [sys.argv[1], f"http://127.0.0.1:{server.server_port}/"],
            check=True,
        )
    print("PASS: POST/303, session, GET fields and submitter overrides")
