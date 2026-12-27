#!/usr/bin/env python3
"""Committed-address regression (spec S6, SORREL_ADDRTEST): a page may never wear an address that hasn't loaded.

Serves the fixture on two loopback names (the page on localhost, the site it pretends to be on 127.0.0.1), runs
build/SorrelTest.app off every monitor on a fresh scratch profile per part, all parts at once, and prints the failed
checks. The `upgrade` part also asks http://example.com, as SORREL_SECTEST does: only a real name gets the https upgrade.

    tools/address-test.py [part ...]     (build first with ./build.sh in a worktree)
    tools/address-test.py --serve PORT   (just the fixture)
"""
import http.server, os, re, subprocess, sys, tempfile, threading, time
from pathlib import Path

EXE = Path(__file__).resolve().parent.parent / "build/SorrelTest.app/Contents/MacOS/Sorrel"
PARTS = ["spoof", "decisions", "upgrade", "windows", "person", "normal"]
LIMIT = 55


class Fixture(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/hang":            # never answers, so it never commits
            time.sleep(LIMIT)
            return
        if path == "/hop":             # a redirect to something that never answers
            self.send_response(302); self.send_header("Location", "/hang"); self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/go":              # a redirect that works
            self.send_response(302); self.send_header("Location", "/real?via=go"); self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/nothing":         # answers, but never commits
            self.send_response(204); self.end_headers()
            return
        body = f"<!doctype html><title>{path}</title><h1>{'FAKE' if path == '/fake' else 'REAL'}</h1>".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html"); self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body))); self.end_headers()
        self.wfile.write(body)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, *a):        # the browser hangs up on /hang
        pass


def launch(part, port):
    scratch = Path(tempfile.mkdtemp(prefix="sorrel-test.", dir="/private/tmp"))
    (scratch / "p1").mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith("SORREL_")}
    env.update(SORREL_HOME=str(scratch / "p1"), SORREL_SNAPSHOT=str(scratch / "shot.png"), SORREL_OFFSCREEN="1",
               SORREL_DELAY=str(LIMIT), SORREL_ADDRTEST=part, SORREL_ADDRPORT=str(port))
    log = open(scratch / "app.log", "w")
    return part, scratch / "app.log", subprocess.Popen([str(EXE)], env=env, stdout=log, stderr=log)


def main():
    if sys.argv[1:2] == ["--serve"]:
        Server(("127.0.0.1", int(sys.argv[2])), Fixture).serve_forever()
    server = Server(("127.0.0.1", 0), Fixture)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    bad = 0
    runs = [launch(p, server.server_port) for p in sys.argv[1:] or PARTS]
    deadline = time.monotonic() + LIMIT + 10
    for part, log, app in runs:
        try:
            app.wait(max(1, deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            app.kill()                 # only the process started here
        lines = [l for l in log.read_text(errors="replace").splitlines() if l.startswith("addr:")]
        checks = [m for l in lines if (m := re.match(r"addr: (.*) expected=(\S*) got=(\S*)(.*)", l))]
        failed = [m for m in checks if m[2] != m[3]]
        finished = "addr: done" in lines
        bad += len(failed) + (not finished)
        print(f"{part}: {len(checks)} checks, {len(failed)} failed{'' if finished else ', DID NOT FINISH'}  ({log})")
        for m in failed:
            print("   " + m[0])
    sys.exit(1 if bad else 0)


main()
