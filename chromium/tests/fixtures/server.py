#!/usr/bin/env python3
"""Local fixture server for the Aureo Chromium edition tests (from the wave-1
CEF prototype).

Serves fixtures/pages, dynamic storage/download/ad-test responses and the
CI-generated media files on 127.0.0.1 only: one plain HTTP port and one HTTPS
port with a deliberately untrusted, self-signed certificate. Every request is
logged as a JSON line (scheme, host, path) so tests can prove which requests
reached it.
"""
import base64
import socket
import argparse
import json
import os
import ssl
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))
PAGES = os.path.join(HERE, "pages")
def solid_png(rgb, size=16):
    """A small solid PNG for the site-icon fixtures (BIRCH_TEST=favicons)."""
    import struct, zlib
    row = b"\x00" + bytes(rgb) * size
    raw = zlib.compress(row * size)
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", raw) + chunk(b"IEND", b""))


ICON_PNG = solid_png((30, 140, 90))
GIF = (b"GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff!\xf9\x04"
       b"\x01\x00\x00\x00\x00,\x00\x00\x00\x00\x01\x00\x01\x00\x00\x02\x02D\x01\x00;")
MEDIA_TYPES = {".mp4": "video/mp4", ".m4a": "audio/mp4", ".webm": "video/webm",
               ".weba": "audio/webm", ".ogg": "audio/ogg"}
LOCK = threading.Lock()
ARGS = None


def log_request(scheme, host, path, extra=None):
    entry = {"scheme": scheme, "host": host, "path": path}
    entry.update(extra or {})
    with LOCK:
        with open(ARGS.log, "a", encoding="utf-8") as f:
            f.write(json.dumps(entry) + "\n")


# Every high-entropy client hint, listed in Accept-CH by /identity.html.
ACCEPT_CH = ", ".join(
    "Sec-CH-UA-" + h for h in ("Platform-Version", "Arch", "Bitness", "Model", "Full-Version",
                               "Full-Version-List", "WoW64", "Form-Factors"))


def identity_headers(handler):
    """The identity headers one request carried (User-Agent and every Sec-CH-*)."""
    return {k.lower(): v for k, v in handler.headers.items()
            if k.lower() == "user-agent" or k.lower().startswith("sec-ch-")}


FIXED = set()  # keys /flaky answers for


class Handler(BaseHTTPRequestHandler):
    scheme = "http"
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # keep CI output short
        pass

    def send(self, status, body, ctype="text/html; charset=utf-8", headers=None):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def handle(self):
        try:
            super().handle()
        except (ConnectionError, TimeoutError):
            pass  # the browser closed the connection; nothing to report

    def do_HEAD(self):
        self.do_GET()

    def form(self, method, body=b""):
        """/form (BIRCH_TEST=new_page): logs the request as it came; answers
        with the identity page, or with one that has no title (?plain)."""
        url = urlsplit(self.path)
        log_request(self.scheme, (self.headers.get("Host") or "").split(":")[0], url.path, {
            "method": method, "query": url.query, "headers": identity_headers(self),
            "type": self.headers.get("Content-Type") or "", "body": body[:4000].decode("latin-1"),
            "origin": self.headers.get("Origin") or "", "site": self.headers.get("Sec-Fetch-Site") or ""})
        if url.query == "plain":
            return self.send(200, b"<!doctype html><p>no title")
        with open(os.path.join(PAGES, "identity.html"), "rb") as f:
            return self.send(200, f.read(), headers={"Cache-Control": "no-store", "Accept-CH": ACCEPT_CH})

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if urlsplit(self.path).path == "/form":
            return self.form("POST", body)
        return self.send_error(501)

    def do_GET(self):
        if urlsplit(self.path).path == "/form":
            return self.form("GET")
        url = urlsplit(self.path)
        path, query = url.path, parse_qs(url.query)
        host = (self.headers.get("Host") or "").split(":")[0]
        if path.startswith("/identity"):
            # BIRCH_TEST=identity: log the request's identity headers too
            # (only for these paths), and echo them for the fetch endpoints.
            seen = identity_headers(self)
            log_request(self.scheme, host, path, {"query": url.query, "headers": seen})
            if path in ("/identity-fetch", "/identity-third"):
                return self.send(200, json.dumps(seen).encode(), "application/json", {
                    "Access-Control-Allow-Origin": "*", "Cache-Control": "no-store"})
        elif path == "/suggest":
            has_cookie = any(k.lower() == "cookie" for k in self.headers.keys())
            log_request(self.scheme, host, path, {"query": url.query, "has_cookie": has_cookie})
            sq = query.get("q", [""])[0]
            if sq.startswith("slow"):
                time.sleep(0.6)
            payload = json.dumps([sq, [f"{sq} alpha", f"{sq} beta", f"{sq} gamma"]]).encode()
            return self.send(200, payload, "application/json; charset=utf-8", {"Cache-Control": "no-store"})
        else:
            log_request(self.scheme, host, path)
        q = lambda k: "".join(c for c in query.get(k, [""])[0] if c.isalnum())[:40]

        if path == "/reload-check":
            bypass = "no-cache" in self.headers.get("Cache-Control", "").lower().split(", ")
            title = "cache bypassed" if bypass else "initial load"
            return self.send(200, f"<title>{title}</title>".encode(),
                             headers={"Cache-Control": "public, max-age=3600"})
        if path == "/storage":
            role, nonce = q("role"), q("nonce")
            body = (f"<!doctype html><title>storage {role}</title>"
                    f"<script src='/cacheable.js?role={role}&nonce={nonce}'></script>"
                    f"<script>localStorage.setItem('birch{role}','{nonce}');</script>"
                    f"<p>storage fixture</p>").encode()
            return self.send(200, body, headers={
                "Set-Cookie": f"birch{role}_{nonce}=1; Max-Age=3600; Path=/; SameSite=Lax",
                "Cache-Control": "no-store"})
        if path == "/cacheable.js":
            return self.send(200, f"window.__birch_cache='{q('role')}';".encode(),
                             "text/javascript", {"Cache-Control": "public, max-age=3600"})
        if path.startswith("/download/"):
            name = "".join(c for c in path[len("/download/"):] if c.isalnum() or c in ".-_")
            return self.send(200, b"BIRCH-DOWNLOAD-TEST\n" * 64, "application/octet-stream",
                             {"Content-Disposition": f'attachment; filename="{name}"'})
        if path.startswith("/slowdownload/"):
            # BIRCH_TEST=library: 10 chunks of 20,000 bytes, 0.45 s apart, so a
            # download is visibly in progress (known size) for about 4 s.
            name = "".join(c for c in path[len("/slowdownload/"):] if c.isalnum() or c in ".-_")
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(10 * 20000))
            self.send_header("Content-Disposition", f'attachment; filename="{name}"')
            self.end_headers()
            if self.command != "HEAD":
                for _ in range(10):
                    self.wfile.write(b"x" * 20000)
                    self.wfile.flush()
                    time.sleep(0.45)
            return
        if path == "/flaky":
            # BIRCH_TEST=errorpage: no answer at all until /flaky-fix is asked for.
            if q("key") not in FIXED:
                self.close_connection = True
                self.connection.shutdown(socket.SHUT_RDWR)
                return
            return self.send(200, b"<!doctype html><title>back</title><p id=ok>WORKS-AGAIN</p>",
                             headers={"Cache-Control": "no-store"})
        if path == "/flaky-fix":
            FIXED.add(q("key"))
            return self.send(200, b"ok", "text/plain", {"Access-Control-Allow-Origin": "*"})
        if path.startswith("/auth"):
            # BIRCH_TEST=signin: HTTP Basic, for the fixture's own made-up person.
            good = "Basic " + base64.b64encode(b"wren:nest-fixture").decode()
            if self.headers.get("Authorization") != good:
                return self.send(401, b"<!doctype html><title>no</title><p id=no>NOT-SIGNED-IN</p>", headers={
                    "WWW-Authenticate": 'Basic realm="Bird <b>table</b>"', "Cache-Control": "no-store"})
            return self.send(200, b"<!doctype html><title>in</title><p id=ok>SIGNED-IN</p>",
                             headers={"Cache-Control": "no-store"})
        if path == "/tls/secret.html":
            return self.send(200, b"<!doctype html><p>BADCERT-CONTENT</p>")
        if path in ("/pagead/js/adsbygoogle.js", "/beacon.js"):
            return self.send(200, b"/* fixture script */", "text/javascript")
        if path == "/icon.png":
            return self.send(200, ICON_PNG, "image/png", {"Cache-Control": "no-store"})
        if path == "/icon-redirect":
            # Site icons follow only same-origin redirects: this one leaves.
            return self.send(302, b"", "text/plain", {
                "Location": f"http://elsewhere.birch.test:{ARGS.http_port}/icon.png"})
        if path == "/collect":
            return self.send(200, GIF, "image/gif")
        if path.startswith("/media/"):
            return self.media(os.path.basename(path))
        name = os.path.basename(path) or "page1.html"
        file = os.path.join(PAGES, name)
        if path == "/" + name and os.path.isfile(file):
            extra = {"Cache-Control": "no-store"}
            if name == "identity.html":
                extra["Accept-CH"] = ACCEPT_CH
            with open(file, "rb") as f:
                return self.send(200, f.read(), headers=extra)
        return self.send(404, b"not found", "text/plain")

    def media(self, name):
        file = os.path.join(ARGS.media, name)
        if not ARGS.media or not os.path.isfile(file):
            return self.send(404, b"no media", "text/plain")
        with open(file, "rb") as f:
            data = f.read()
        ctype = MEDIA_TYPES.get(os.path.splitext(name)[1], "application/octet-stream")
        rng = self.headers.get("Range")
        if rng and rng.startswith("bytes="):
            start_s, _, end_s = rng[6:].partition("-")
            start = int(start_s or 0)
            end = min(int(end_s) if end_s else len(data) - 1, len(data) - 1)
            part = data[start:end + 1]
            return self.send(206, part, ctype, {
                "Content-Range": f"bytes {start}-{end}/{len(data)}", "Accept-Ranges": "bytes"})
        return self.send(200, data, ctype, {"Accept-Ranges": "bytes"})


class TlsHandler(Handler):
    scheme = "https"


def main():
    global ARGS
    p = argparse.ArgumentParser()
    p.add_argument("--http-port", type=int, required=True)
    p.add_argument("--https-port", type=int, required=True)
    p.add_argument("--cert", required=True)
    p.add_argument("--key", required=True)
    p.add_argument("--media", default="")
    # A second https site, with a certificate Aureo trusts in that run, that
    # ends the connection unless the visitor shows one too (BIRCH_TEST=clientcert).
    p.add_argument("--client-port", type=int, default=0)
    p.add_argument("--client-cert", default="")
    p.add_argument("--client-key", default="")
    p.add_argument("--client-ca", default="")
    p.add_argument("--log", required=True)
    ARGS = p.parse_args()
    http = ThreadingHTTPServer(("127.0.0.1", ARGS.http_port), Handler)
    https = ThreadingHTTPServer(("127.0.0.1", ARGS.https_port), TlsHandler)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(ARGS.cert, ARGS.key)
    https.socket = ctx.wrap_socket(https.socket, server_side=True)
    threading.Thread(target=https.serve_forever, daemon=True).start()
    if ARGS.client_port:
        card = ThreadingHTTPServer(("127.0.0.1", ARGS.client_port), TlsHandler)
        cctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        cctx.load_cert_chain(ARGS.client_cert, ARGS.client_key)
        cctx.load_verify_locations(ARGS.client_ca)
        cctx.verify_mode = ssl.CERT_REQUIRED
        card.socket = cctx.wrap_socket(card.socket, server_side=True)
        threading.Thread(target=card.serve_forever, daemon=True).start()
    print("fixtures: ready", flush=True)
    http.serve_forever()


if __name__ == "__main__":
    main()
