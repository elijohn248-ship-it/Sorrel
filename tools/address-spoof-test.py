#!/usr/bin/env python3
"""Does the address box ever name a site that isn't the page on screen? (SORREL_SPOOFTEST, AddressTest.swift)

Serves the pages on 127.0.0.1 ("localhost" on the same port plays the other site), runs build/SorrelTest.app on a fresh
scratch profile with its windows off every monitor, and prints the checks that failed. Two checks reach example.com and
the site with no https that SORREL_SECTEST uses; nothing else leaves this Mac.
Usage: python3 -I tools/address-spoof-test.py [path to SorrelTest.app]   (build first with ./build.sh in a worktree)
"""
import concurrent.futures, http.server, os, re, subprocess, sys, tempfile, threading, time, urllib.parse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = int(os.environ.get("SPOOFPORT", 8795))
PARTS = ["hold", "decide", "person", "browse", "warnA", "warnB"]
HERE, THERE = f"http://127.0.0.1:{PORT}", f"http://localhost:{PORT}"

ATTACK = """<!doctype html><title>FAKE</title><h1>FAKE sign-in</h1><script>
const how = location.search;
let n = 0;   // two sites in turn: the same one twice in a row gets Aureo's not-secure page
const to = () => (how.includes('clean') ? '%(there)s/slow?utm_source=' : !how.includes('https') ? '%(there)s/slow?a=' :
  ++n %% 2 ? 'http://example.com/?' : 'http://example.org/?') + Math.random();
addEventListener('load', () => {
  location = to();
  setInterval(() => { location = to(); }, 60);
  if (how.includes('mailto')) setTimeout(() => { location = 'mailto:someone@example.com'; }, 900);
  if (how.includes('alert')) setTimeout(() => { alert('hello'); }, 900);
  if (how.includes('download')) setTimeout(() => {
    const f = document.createElement('iframe'); f.src = '/file.zip'; document.body.append(f); }, 900);
});
</script>"""
OPENER = """<!doctype html><title>opener</title><script>
let w;
function go() {
  w = window.open('%(there)s/page?real');
  setTimeout(() => { w.location = 'about:blank'; }, 2000);
  setTimeout(() => { w.document.title = 'FAKE'; w.document.body.innerHTML = '<h1>FAKE sign-in</h1>'; }, 2800);
}
function hold() { setInterval(() => { w.location = '%(there)s/slow?utm_source=' + Math.random(); }, 60); }
</script>"""
# The warning's own "Continue" link, used by the page that is still there while the warning is on its way.
SKIP = """<!doctype html><title>FAKE</title><script>
addEventListener('load', () => {
  location = 'http://expired.badssl.com/';
  setInterval(() => { location = 'sorrel-insecure:continue'; }, 3);
});
</script>"""


# Asks for a site without https until Aureo's warning about it is there, and after.
WARN = """<!doctype html><title>FAKE</title><h1>FAKE</h1><script>
const way = location.search.slice(1), kind = way.replace(/[0-9]+$/, ''), every = +way.slice(kind.length) || 3;
const site = 'http://' + way + '.plain.localhost:%(port)d', to = site + '/plain';
let w;
const ask = {
  location: () => { location = to; },
  burst: () => { for (let i = 0; i < 40; i++) location = to; },
  late: () => { location = to; },
  click: () => { const a = document.createElement('a'); a.href = to; document.body.append(a); a.click(); },
  redirect: () => { location = '/to?' + encodeURIComponent(to); },
  frame: () => { document.querySelector('iframe').contentWindow.eval("top.location = '" + to + "'"); },
  popup: () => { w.location = to; },
}[kind];
addEventListener('load', () => {
  if (kind === 'frame') document.body.append(document.createElement('iframe'));
  if (kind === 'popup') w = window.open(to, 'w');
  if (kind === 'opener') {
    w = window.open(to, 'w');
    setInterval(() => { w.location = 'sorrel-insecure:continue'; }, 200);
    return;
  }
  if (kind.startsWith('script') || kind === 'rewrite') {
    // A frame of that very site (frames aren't warned about) has the warning's own origin.
    w = window.open(to, 'w');
    const f = document.createElement('iframe'); f.src = site + '/helper?' + kind; document.body.append(f);
    return;
  }
  // "late": once, and again at growing distances, so one request falls into each moment of the warning's arrival.
  if (kind === 'late') { let t = 0; for (let i = 0; i < 60; i++) { t += 5 + i; setTimeout(ask, t); } return; }
  ask(); setInterval(ask, every);
});
</script>"""
HELPER = """<!doctype html><title>helper</title><script>
const log = m => fetch('/saw?' + encodeURIComponent(m));
let last = '';
setInterval(() => {
  let m;
  try {
    const w = parent.w === undefined ? null : parent.w; m = 'parent.w'; go(w);
  } catch (e) { try { const w = window.open('', 'w'); m = 'by name'; go(w); } catch (e2) { m = 'refused ' + e2.name; } }
  function go(w) {
    const b = w.document.querySelectorAll('button')[1];
    m += ' title=' + w.document.title;
    if (b && location.search === '?rewrite') { w.document.title = 'REWRITTEN'; w.document.body.innerHTML = 'rewritten'; }
    else if (b) { location.search === '?scriptclick' ? b.click() : w.eval("location.href='sorrel-insecure:continue'"); m += ' pressed'; }
  }
  if (m !== last) log(last = m);
}, 50);
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        names = {"here": HERE, "there": THERE}
        code, headers, body = 200, {"Content-Type": "text/html; charset=utf-8", "Cache-Control": "no-store"}, ""
        if u.path == "/attack":
            body = ATTACK % names
        elif u.path == "/opener":
            body = OPENER % names
        elif u.path == "/skip":
            body = SKIP
        elif u.path == "/warn":
            body = WARN % {"port": PORT}
        elif u.path == "/helper":
            body = HELPER
        elif u.path == "/plain":
            seen.append("opened " + self.headers.get("Host", "?"))
            body = "<!doctype html><title>PLAIN</title>plain http"
        elif u.path == "/saw":
            seen.append(self.headers.get("Host", "?") + " " + urllib.parse.unquote(u.query))
        elif u.path == "/to":
            code, headers["Location"] = 302, urllib.parse.unquote(u.query)
        elif u.path == "/slow":
            time.sleep(float(u.query) if u.query.isdigit() else 5)
            body = "<!doctype html><title>slow</title>slow"
        elif u.path == "/redirect":
            code, headers["Location"] = 302, f"{HERE}/slow?3" if u.query == "slow" else f"{HERE}/page?redirected"
        elif u.path == "/nothing":
            code = 204
        elif u.path == "/file.zip":
            headers["Content-Type"] = "application/zip"
            headers["Content-Disposition"] = 'attachment; filename="same.zip"'
            body = "PK" + "x" * 500
        elif u.path == "/page":
            body = f'<!doctype html><title>page</title><a id=other href="{THERE}/page?linked">other site</a>'
        else:
            code = 404
        data = body.encode()
        try:
            self.send_response(code)
            for k, v in headers.items():
                self.send_header(k, v)
            if code != 204:
                self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        except OSError:
            pass   # the page gave up on this load


seen = []   # what reached the site with no https, and what its helper frame could do


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, *a):
        pass


def run(app, part):
    scratch = tempfile.mkdtemp(prefix="sorrel-test.", dir="/private/tmp")
    os.makedirs(scratch + "/p1/dl")
    env = dict(os.environ, SORREL_HOME=scratch + "/p1", SORREL_SNAPSHOT=scratch + "/shot.png", SORREL_DELAY="70",
               SORREL_DOWNLOADS=scratch + "/p1/dl", SORREL_OFFSCREEN="1", SORREL_OPEN="aureo://welcome",
               SORREL_SPOOFTEST=HERE, SORREL_SPOOFPART=part, SORREL_UPGRADEHOST="plain.localhost")
    try:
        r = subprocess.run([os.path.join(app, "Contents/MacOS/Sorrel")], env=env, capture_output=True, text=True, timeout=90)
        return r.stderr + r.stdout
    except subprocess.TimeoutExpired as e:
        return (e.stderr or b"").decode()


def main():
    app = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "SorrelTest.app")
    if os.path.basename(app) != "SorrelTest.app":
        sys.exit("only SorrelTest.app may be tested")
    server = Server(("127.0.0.1", PORT), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    parts = os.environ.get("SPOOFPARTS", "").split(",") if os.environ.get("SPOOFPARTS") else PARTS
    with concurrent.futures.ThreadPoolExecutor(len(parts)) as pool:
        out = list(pool.map(lambda part: run(app, part), parts))
    done = all("spoof: done" in o for o in out)
    out = "\n".join(out)
    lines = [l for l in out.splitlines() if l.startswith("spoof:")]
    checks = [(m, l) for l in lines if (m := re.match(r"spoof: (.*) expected=(.*) got=(.*)$", l))]
    bad = [l for m, l in checks if m[2] != m[3]]
    if "-v" in sys.argv or os.environ.get("VERBOSE"):
        print("\n".join(lines + ["server: " + s for s in dict.fromkeys(seen)]))
    print(f"spoof: {len(checks)} checks, {len(bad)} failed" + ("" if done else ", DID NOT FINISH"))
    print("\n".join(bad))
    sys.exit(1 if bad or not done else 0)


if __name__ == "__main__":
    main()
