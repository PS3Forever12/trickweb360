"""Serve the TrickWeb360 app test on two HTTP origins."""
import argparse
import contextlib
import json
import re
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit


APP = """
import { label } from 'shared';
import { suffix } from 'pkg/suffix.js';
const stage = id => document.getElementById(id);
const pass = (id, label) => { stage(id).textContent = 'PASS: ' + label; };
(async () => {
    if (label !== 'cross-origin module' || suffix !== 'scoped')
        throw new Error('module mapping');
    pass('modules', 'external module, scope, prefix and module CORS');
    for (const [specifier, message] of [
        ['blocked', 'null mapping'],
        ['no-cors', 'module CORS'],
        ['bad-mime', 'module MIME'],
        ['pkg/../escape.js', 'package path'],
    ]) {
        let rejected = false;
        try { await import(specifier); } catch { rejected = true; }
        if (!rejected) throw new Error(message + ' accepted');
    }
    const dynamic = await import('dynamic');
    if (dynamic.value !== 115 || !dynamic.url.endsWith('/redirected/dynamic.js'))
        throw new Error('dynamic import after redirect');
    pass('dynamic', 'dynamic import and refusal checks');
    const response = await fetch('/api');
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const data = await response.json();
    if (data.padding.length !== 330000 || data.label !== 'Updated by Fetch')
        throw new Error('incomplete Fetch response');
    pass('fetch', '330 KB JSON response');
    const output = document.createElement('strong');
    output.id = 'created';
    output.textContent = data.label;
    stage('content').appendChild(output);
    if (document.querySelector('#created') !== output) throw new Error('DOM insertion');
    pass('dom', 'generated DOM');
    const link = stage('native');
    link.addEventListener('click', event => {
        event.preventDefault();
        pass('click', 'native A click and canceled navigation');
        stage('status').textContent = 'PASS';
    });
    pass('ready', 'press A on the link below');
    stage('status').textContent = 'READY';
})().catch(error => { stage('status').textContent = 'FAIL: ' + error.message; });
"""


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        path = urlsplit(self.path).path
        if path == "/" and not self.server.cross_origin:
            origin = self.headers.get("Host", "")
            hostname = origin.rsplit(":", 1)[0]
            if not re.fullmatch(r"[a-zA-Z0-9.-]+", hostname):
                self.send_error(400)
                return
            cross = f"http://{hostname}:{self.server.partner_port}"
            import_map = {
                "imports": {
                    "shared": cross + "/shared.js",
                    "pkg/": "/packages/",
                    "dynamic": "/dynamic.js",
                    "blocked": None,
                    "no-cors": cross + "/no-cors.js",
                    "bad-mime": cross + "/bad-mime.js",
                    "/app/main.js": "/wrong-entry.js",
                },
                "scopes": {"/app/": {"pkg/": "/scoped/"}},
            }
            self.reply(
                "text/html",
                "<!doctype html><meta charset=utf-8>"
                "<title>TrickWeb360 app test</title>"
                "<style>body{margin:28px;font:22px sans-serif}a{display:inline-block;padding:12px;background:#d9ecff}</style>"
                "<h1>TrickWeb360 app test</h1><p id=status>pending</p>"
                "<p id=modules>Waiting: module startup</p><p id=dynamic>Waiting: dynamic import</p>"
                "<p id=fetch>Waiting: Fetch</p><p id=dom>Waiting: DOM</p><div id=content></div>"
                "<p id=ready></p><p id=click>Waiting: A click</p>"
                "<a href='/unexpected-navigation' id=native>Press A here</a>"
                f'<script type="importmap">{json.dumps(import_map)}</script>'
                '<script type="module" src="/app/main.js"></script>'
                '<script type="application/json">' + json.dumps("x" * 52000) + '</script>',
            )
        elif self.server.cross_origin:
            if path in {"/shared.js", "/no-cors.js", "/bad-mime.js"}:
                self.reply(
                    "text/plain" if path == "/bad-mime.js" else "text/javascript",
                    "export const label = 'cross-origin module';",
                    cors=path != "/no-cors.js",
                )
            else:
                self.send_error(404)
        else:
            resources = {
                "/app/main.js": APP,
                "/scoped/suffix.js": "export const suffix = 'scoped';",
                "/packages/suffix.js": "export const suffix = 'global';",
                "/redirected/dynamic.js": "export {value} from './value.js'; export const url = import.meta.url;",
                "/redirected/value.js": "export const value = 115;",
                "/escape.js": "export const escaped = true;",
            }
            if path == "/dynamic.js":
                self.send_response(302)
                self.send_header("Location", "/redirected/dynamic.js")
                self.end_headers()
            elif path in resources:
                self.reply("text/javascript", resources[path])
            elif path == "/api":
                self.reply("application/json", json.dumps({"label": "Updated by Fetch", "padding": "x" * 330000}))
            else:
                self.send_error(404)

    def reply(self, mime, body, cors=False):
        data = body.encode()
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        if cors:
            self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--module-port", type=int, default=8766)
    parser.add_argument("--self-test", type=Path, help="Run the compiled host_module_app binary")
    args = parser.parse_args()
    with contextlib.ExitStack() as stack:
        app, modules = [
            stack.enter_context(ThreadingHTTPServer((args.bind, 0 if args.self_test else port), Fixture))
            for port in (args.port, args.module_port)
        ]
        for server, cross in ((app, False), (modules, True)):
            server.cross_origin = cross
            server.partner_port = modules.server_port
            threading.Thread(target=server.serve_forever, daemon=True).start()
            stack.callback(server.shutdown)
        if args.self_test:
            subprocess.run([str(args.self_test.resolve()), f"http://127.0.0.1:{app.server_port}/"], check=True)
        else:
            print(f"On Xbox open site:js:http://<LAN-IP>:{app.server_port}/", flush=True)
            print(f"Allow both TCP ports {app.server_port} and {modules.server_port} on the LAN.", flush=True)
            try:
                while True:
                    time.sleep(3600)
            except KeyboardInterrupt:
                pass


if __name__ == "__main__":
    main()
