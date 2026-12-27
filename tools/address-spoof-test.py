#!/usr/bin/env python3
"""Does the address box ever name a site that isn't the page on screen? (SORREL_SPOOFTEST, AddressTest.swift)

Serves the pages on 127.0.0.1 ("localhost" on the same port plays the other site), runs build/SorrelTest.app on a fresh
scratch profile with its windows off every monitor, and prints the checks that failed. Two checks reach example.com and
the site with no https that SORREL_SECTEST uses; nothing else leaves this Mac.
Usage: python3 -I tools/address-spoof-test.py [path to SorrelTest.app]   (build first with ./build.sh in a worktree)
"""
import concurrent.futures, http.server, os, re, subprocess, sys, tempfile, threading, time, urllib.parse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 8795
PARTS = ["hold", "decide", "person", "browse"]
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


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, *a):
        pass


def run(app, part):
    scratch = tempfile.mkdtemp(prefix="sorrel-test.", dir="/private/tmp")
    os.makedirs(scratch + "/p1/dl")
    env = dict(os.environ, SORREL_HOME=scratch + "/p1", SORREL_SNAPSHOT=scratch + "/shot.png", SORREL_DELAY="70",
               SORREL_DOWNLOADS=scratch + "/p1/dl", SORREL_OFFSCREEN="1", SORREL_OPEN="aureo://welcome",
               SORREL_SPOOFTEST=HERE, SORREL_SPOOFPART=part)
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
    with concurrent.futures.ThreadPoolExecutor(len(PARTS)) as pool:
        out = list(pool.map(lambda part: run(app, part), PARTS))
    done = all("spoof: done" in o for o in out)
    out = "\n".join(out)
    lines = [l for l in out.splitlines() if l.startswith("spoof:")]
    checks = [(m, l) for l in lines if (m := re.match(r"spoof: (.*) expected=(.*) got=(.*)$", l))]
    bad = [l for m, l in checks if m[2] != m[3]]
    if "-v" in sys.argv or os.environ.get("VERBOSE"):
        print("\n".join(lines))
    print(f"spoof: {len(checks)} checks, {len(bad)} failed" + ("" if done else ", DID NOT FINISH"))
    print("\n".join(bad))
    sys.exit(1 if bad or not done else 0)


if __name__ == "__main__":
    main()
