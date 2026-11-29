#!/usr/bin/env python3
"""Standalone preview of Birch's HTML UI pages (test-only, never compiled in).

Serves /<page>/... from chromium/ui/web/<page>/ and /<page>/shared/... from
chromium/ui/web/shared/, mirroring birch-ui://. Sends the exact kCsp string read
from engine/cef/ui_scheme.cc at start-up, plus nosniff and no-store. Only
index.html is rewritten: a <script src="__preview/mock.js" defer> goes in
before its first script tag. A mock `birchUI` replays deterministic messages
from states/<page>/<state>.json (see mock.js). Bound to 127.0.0.1.

  python3 -I chromium/tests/preview/serve.py --port 8765
  open http://127.0.0.1:8765/sidebar/index.html?state=overflow  (250x840)
"""
import argparse, json, os, re, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
WEB = os.path.join(ROOT, "ui", "web")
TYPES = {".html": "text/html", ".css": "text/css", ".js": "text/javascript",
         ".svg": "image/svg+xml", ".png": "image/png", ".woff2": "font/woff2"}
NAME = re.compile(r"^[a-z0-9-]+$")


def read_csp():
    text = open(os.path.join(ROOT, "engine", "cef", "ui_scheme.cc"), encoding="utf-8").read()
    body = re.search(r"kCsp\[\]\s*=((?:\s*\"[^\"]*\")+)\s*;", text)
    if not body:
        sys.exit("cannot find kCsp in ui_scheme.cc")
    return "".join(re.findall(r"\"([^\"]*)\"", body.group(1)))


CSP = read_csp()


def states():
    out = {}
    base = os.path.join(HERE, "states")
    for page in sorted(os.listdir(base)):
        folder = os.path.join(base, page)
        if os.path.isdir(folder):
            out[page] = sorted(f[:-5] for f in os.listdir(folder) if f.endswith(".json"))
    return out


class Handler(BaseHTTPRequestHandler):
    server_version = "birch-preview"

    def log_message(self, *args):
        pass

    def send(self, code, body, mime):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", mime + "; charset=utf-8" if mime.startswith("text/") or "javascript" in mime else mime)
        self.send_header("Content-Security-Policy", CSP)
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urlparse(self.path)
        parts = [p for p in url.path.split("/") if p]
        query = parse_qs(url.query)
        if not parts:
            links = []
            for page, names in states().items():
                for name in names:
                    for flag in ("", "&dark=1", "&private=1"):
                        links.append(f'<li><a href="/{page}/index.html?state={name}{flag}">{page} / {name}{flag}</a></li>')
            return self.send(200, "<!doctype html><title>Birch preview</title><ul>" + "".join(links) + "</ul>", "text/html")
        if "__preview" in parts:
            if parts[-1] == "mock.js":
                return self.send(200, open(os.path.join(HERE, "mock.js"), encoding="utf-8").read(), "text/javascript")
            if parts[-1] == "state.js":
                page = (query.get("page") or [""])[0]
                name = (query.get("state") or ["default"])[0]
                if not NAME.match(page) or not NAME.match(name):
                    return self.send(400, "bad name", "text/plain")
                path = os.path.join(HERE, "states", page, name + ".json")
                if not os.path.isfile(path):
                    return self.send(404, "no such state", "text/plain")
                data = json.load(open(path, encoding="utf-8"))
                return self.send(200, "__previewReplay(" + json.dumps(data) + ");", "text/javascript")
            return self.send(404, "not found", "text/plain")
        page, rest = parts[0], parts[1:]
        if not NAME.match(page) or not rest:
            return self.send(404, "not found", "text/plain")
        if rest[0] == "shared":
            path = os.path.join(WEB, "shared", *rest[1:])
        else:
            path = os.path.join(WEB, page, *rest)
        path = os.path.normpath(path)
        ext = os.path.splitext(path)[1]
        if not path.startswith(WEB + os.sep) or ext not in TYPES or not os.path.isfile(path):
            return self.send(404, "not found", "text/plain")
        data = open(path, "rb").read()
        if rest == ["index.html"]:
            html = data.decode("utf-8")
            html = html.replace("<script", '<script src="__preview/mock.js" defer></script>\n<script', 1)
            data = html.encode("utf-8")
        self.send(200, data, TYPES[ext])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8765)
    args = ap.parse_args()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"Birch UI preview: http://127.0.0.1:{args.port}/", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
