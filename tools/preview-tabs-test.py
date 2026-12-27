#!/usr/bin/env python3
"""Extensions and pages that are not tabs yet: previews (Peek) and mini windows (SORREL_PREVIEWTEST).

A small extension is put in a fresh scratch profile. Its page script sends the background a message the way Zotero
does, and both report what they saw to a server here on 127.0.0.1. The app's hook logs each step it takes; reports
and steps are read as one list, in order of arrival.

Usage: python3 -I tools/preview-tabs-test.py [path to SorrelTest.app]   (build first with ./build.sh in a worktree)
       PARTS=peek,mini,private runs only those (they run side by side); VERBOSE=1 prints every event.
       PARTS=basic needs no hook: it only checks that a message from a preview and a mini window is answered.
"""
import json, os, pathlib, subprocess, sys, tempfile, threading, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = pathlib.Path(__file__).resolve().parent.parent
APP = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build/SorrelTest.app"
VERBOSE = os.environ.get("VERBOSE") == "1"
DELAY = {"basic": 10, "peek": 22, "mini": 16, "private": 12}

MANIFEST = {
    "manifest_version": 3, "name": "Preview Echo", "version": "1.0", "description": "Test only",
    "permissions": ["tabs"], "host_permissions": ["<all_urls>"], "action": {"default_title": "Echo"},
    "background": {"scripts": ["background.js"], "persistent": False},
    "content_scripts": [{"matches": ["<all_urls>"], "js": ["content.js"], "run_at": "document_start"}],
}

BACKGROUND = """
const report = (kind, data) => fetch('http://127.0.0.1:%PORT%/report?' + new URLSearchParams(
    { kind, data: JSON.stringify(data) })).catch(() => {});
const brief = (t) => t ? { id: t.id, win: t.windowId, active: t.active, index: t.index, path: t.url ? new URL(t.url).pathname : null } : null;
browser.runtime.onMessage.addListener(async (m, sender) => {
    const tab = brief(sender.tab);
    let front = null, listed = null, back = null, win = null;
    try { front = brief((await browser.tabs.query({ active: true, windowId: sender.tab.windowId }))[0]); } catch (e) { front = String(e); }
    try { listed = (await browser.tabs.query({})).some(t => t.id === sender.tab.id); } catch (e) { listed = String(e); }
    try { back = await browser.tabs.sendMessage(sender.tab.id, 'hello'); } catch (e) { back = String(e); }
    try { win = (await browser.windows.get(sender.tab.windowId)).type; } catch (e) { win = String(e); }
    return { tab, front, listed, back, win };
});
browser.action.onClicked.addListener((t) => report('clicked', brief(t)));
browser.tabs.onRemoved.addListener((id) => report('removed', { id }));
"""

CONTENT = """
if (window === top && location.pathname.startsWith('/page-')) {
    browser.runtime.onMessage.addListener((m) => Promise.resolve(m + ' ' + location.pathname));
    const report = (data) => fetch('http://127.0.0.1:%PORT%/report?' + new URLSearchParams(
        { kind: 'message', data: JSON.stringify({ page: location.pathname, ...data }) })).catch(() => {});
    browser.runtime.sendMessage({ from: location.pathname })
        .then((reply) => report({ reply: reply === undefined ? null : reply }), (e) => report({ error: String(e && e.message || e) }));
}
"""


class Run:
    def __init__(self, part):
        self.part, self.events, self.lock = part, [], threading.Lock()
        run = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                url = urllib.parse.urlparse(self.path)
                body = b""
                if url.path == "/report":
                    q = urllib.parse.parse_qs(url.query)
                    run.add(q["kind"][0], json.loads(q["data"][0]))
                elif url.path.startswith("/page-"):
                    other = f"http://localhost:{run.port}/page-linked"
                    body = f"<!doctype html><title>{url.path}</title><h1>{url.path}</h1><a href='{other}'>other site</a>".encode()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Access-Control-Allow-Origin", "*")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *a): pass

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def add(self, kind, data):
        with self.lock:
            self.events.append((kind, data))
        if VERBOSE: print(f"  [{self.part}] {kind} {data}", flush=True)

    def launch(self):
        scratch = pathlib.Path(tempfile.mkdtemp(prefix="sorrel-test.", dir="/private/tmp"))
        home = scratch / "p1"
        ext = home / "Extensions/preview-echo"
        ext.mkdir(parents=True)
        (ext / "manifest.json").write_text(json.dumps(MANIFEST))
        (ext / "background.js").write_text(BACKGROUND.replace("%PORT%", str(self.port)))
        (ext / "content.js").write_text(CONTENT.replace("%PORT%", str(self.port)))
        (home / "settings.json").write_text(json.dumps(
            {"extensionStates": {"added-preview-echo": True, "ublock-origin-lite": False}}))
        base = f"http://127.0.0.1:{self.port}"
        env = dict(os.environ, SORREL_HOME=str(home), SORREL_SNAPSHOT=str(scratch / "shot.png"), SORREL_OFFSCREEN="1",
                   SORREL_EXTPAGES="1", SORREL_DELAY=str(DELAY[self.part]))
        if self.part == "basic":
            env.update(SORREL_PEEKTEST="close", SORREL_PEEKURL=base + "/page-under", SORREL_MINI=base + "/page-mini")
        else:
            env.update(SORREL_PREVIEWTEST=self.part, SORREL_PREVIEWBASE=base)
        app = subprocess.Popen([str(APP / "Contents/MacOS/Sorrel")], env=env, text=True, errors="replace",
                               stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        killer = threading.Timer(DELAY[self.part] + 20, app.kill)   # only this test's own process
        killer.start()
        with open(scratch / "app.log", "w") as log:
            for line in app.stderr:
                log.write(line)
                if line.startswith("preview: "): self.add("step", line[len("preview: "):].strip())
        app.wait()
        killer.cancel()
        self.server.shutdown()

    # Reading the list

    def message(self, page):
        return next((d for k, d in self.events if k == "message" and d["page"] == page), None)

    def after(self, step, kind):
        """The first event of a kind between a step and the next one (the app's own checks are not steps)."""
        steps = [i for i, e in enumerate(self.events) if e == ("step", step)]
        if not steps: return None
        for k, d in self.events[steps[0] + 1:]:
            if k == kind: return d
            if k == "step" and not d.startswith("app "): return None
        return None

    def checks(self):
        out = []
        check = lambda what, expected, got: out.append((what, expected, got))

        def answered(page, name):
            m = self.message(page) or {}
            reply = m.get("reply") or {}
            check(f"{name}: message answered", None, m.get("error", None if reply else "no answer"))
            check(f"{name}: background can write back", f"hello {page}", reply.get("back"))
            check(f"{name}: listed among tabs", True, reply.get("listed"))
            return reply.get("tab") or {}, reply

        if self.part == "basic":
            for page, name in (("/page-under", "tab"), ("/page-linked", "preview"), ("/page-mini", "mini window")):
                answered(page, name)
        if self.part == "peek":
            under, _ = answered("/page-under", "tab under the preview")
            peek, r = answered("/page-peek1", "preview")
            check("preview is the active tab", peek.get("id", "none"), (r.get("front") or {}).get("id"))
            check("preview is in the same window", under.get("win", "none"), peek.get("win"))
            check("preview has its own address", "/page-peek1", peek.get("path"))
            check("button acts on the preview", peek.get("id", "none"), (self.after("click in preview", "clicked") or {}).get("id"))
            check("closing the preview closes its tab", peek.get("id", "none"), (self.after("closed preview", "removed") or {}).get("id"))
            check("button acts on the tab again", under.get("id", "none"), (self.after("click after closing", "clicked") or {}).get("id"))
            kept, _ = answered("/page-peek2", "second preview")
            clicked = self.after("click after expanding", "clicked") or {}
            check("expanded preview keeps its tab number", kept.get("id", "none"), clicked.get("id"))
            check("expanded preview is active", True, clicked.get("active"))
            check("expanding closes nothing", None, self.after("expanded preview", "removed"))
            gone, _ = answered("/page-peek3", "preview over an expanded tab")
            check("choosing another tab closes the preview", gone.get("id", "none"), (self.after("selected another tab", "removed") or {}).get("id"))
        if self.part == "mini":
            mini, r = answered("/page-mini1", "mini window")
            check("mini window's page is active in its window", mini.get("id", "none"), (r.get("front") or {}).get("id"))
            check("mini window is a window of its own", True, mini.get("win", -1) > 0 and mini.get("win") != (self.message("/page-under") or {}).get("reply", {}).get("tab", {}).get("win"))
            check("mini window is a pop-up window", "popup", r.get("win"))
            check("closing the mini window closes its tab", mini.get("id", "none"), (self.after("closed mini", "removed") or {}).get("id"))
            kept, _ = answered("/page-mini2", "second mini window")
            clicked = self.after("click after expanding", "clicked") or {}
            check("expanded mini window keeps its tab number", kept.get("id", "none"), clicked.get("id"))
            check("expanded mini window is in the main window", True, clicked.get("win", -1) not in (-1, kept.get("win", -1)))
            check("expanding closes nothing", None, self.after("expanded mini", "removed"))
        if self.part == "private":
            answered("/page-under", "normal tab")
            check("private tab is unknown to extensions", None, self.message("/page-private"))
            check("private preview is unknown to extensions", None, self.message("/page-privatepeek"))
            check("no tab closed for extensions", None, next((d for k, d in self.events if k == "removed"), None))
        if self.part != "basic":
            check("hook finished", True, ("step", "done") in self.events)
            for k, d in self.events:
                if k == "step" and d.startswith("app "):
                    what, got = d[4:].rsplit("=", 1)
                    check("app: " + what, "true", got)
        return out


parts = [p for p in os.environ.get("PARTS", "peek,mini,private").split(",") if p]
runs = [Run(p) for p in parts]
threads = [threading.Thread(target=r.launch) for r in runs]
for t in threads: t.start()
for t in threads: t.join()
total = failed = 0
for r in runs:
    for what, expected, got in r.checks():
        total += 1
        ok = expected == got
        failed += not ok
        if VERBOSE or not ok: print(f"{'ok  ' if ok else 'FAIL'} [{r.part}] {what}: expected={expected} got={got}")
print(f"preview tabs: {total} checks, {failed} failed")
sys.exit(1 if failed or not total else 0)
