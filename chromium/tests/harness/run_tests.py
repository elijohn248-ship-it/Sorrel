#!/usr/bin/env python3
"""Runs the Chromium edition's app tests against local fixtures (CI).

Every launch gets a fresh scratch BIRCH_HOME under the system temp folder;
nothing touches a real profile. Logs hold fixture hosts, counts and
Chromium diagnostics only. Writes <out>/summary.md and <out>/results.json and
exits 1 when a required check fails.

  python3 -I run_tests.py --app <birch executable> --platform windows|linux \
      --out <dir> [--only shell,restore,...] [--zip <Windows zip to smoke-test>]

Checks: shell (tabs, sidebar, address box, shortcuts, state.json), restore,
corrupt (unreadable state.json), private (storage isolation + nothing on
disk), download (Downloads folder, Mark of the Web, private origin removed),
perm, tls, netlog (+ a positive control), sandbox (process tokens/seccomp, and
sandbox-disabling switches stripped), zip (the CI artifact unpacked fresh).
"""
import argparse
import json
import math
import os
import pathlib
import re
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import netlog_check  # noqa: E402  (same folder; -I keeps cwd out of the path)

FIXTURES = os.path.join(HERE, "..", "fixtures")
CHECK = re.compile(r"^([\w-]+): (.*) expected=(.*) got=(.*) -> (PASS|FAIL)$")

A = None
WORK = ""
RESULTS = {}
REQUIRED_FAIL = []
SERVER_LOG = None
PORTS = {}


def record(name, status, evidence, required=True):
    entry = RESULTS.setdefault(name, {"status": status, "evidence": []})
    order = {"FAIL": 3, "NOT TESTED": 2, "INFO": 1, "PASS": 0}
    if order[status] > order[entry["status"]]:
        entry["status"] = status
    entry["evidence"] += evidence if isinstance(evidence, list) else [evidence]
    if status == "FAIL" and required:
        REQUIRED_FAIL.append(name)
    print(f"[{name}] {status}: " + "; ".join(
        evidence if isinstance(evidence, list) else [evidence])[:3000], flush=True)
    # The line above is cut; the CI log must still name every failed check.
    for line in evidence if isinstance(evidence, list) else [evidence]:
        if "-> FAIL" in str(line):
            print(f"  failed: {line}"[:1000], flush=True)


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def openssl():
    found = shutil.which("openssl")
    if found:
        return found
    git = r"C:\Program Files\Git\usr\bin\openssl.exe"
    if os.path.exists(git):
        return git
    sys.exit("tests: openssl not found")


def start_server(work):
    global SERVER_LOG
    cert, key = os.path.join(work, "bad.crt"), os.path.join(work, "bad.key")
    subprocess.run([openssl(), "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-days", "2", "-subj", "/CN=bad.birch.test",
                    "-addext", "subjectAltName=DNS:bad.birch.test",
                    "-keyout", key, "-out", cert], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    PORTS["http"], PORTS["https"], PORTS["card"] = free_port(), free_port(), free_port()
    # Its own authority and a site certificate from it (test_clientcert).
    ca, leaf = os.path.join(work, "ca"), os.path.join(work, "card")
    quiet = {"check": True, "stdout": subprocess.DEVNULL, "stderr": subprocess.DEVNULL}
    subprocess.run([openssl(), "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
                    "-subj", "/CN=Aureo test authority", "-keyout", ca + ".key", "-out", ca + ".crt"], **quiet)
    subprocess.run([openssl(), "x509", "-in", ca + ".crt", "-outform", "DER", "-out", ca + ".der"], **quiet)
    subprocess.run([openssl(), "req", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=card.birch.test",
                    "-keyout", leaf + ".key", "-out", leaf + ".csr"], **quiet)
    with open(leaf + ".ext", "w", encoding="ascii") as f:
        f.write("subjectAltName=DNS:card.birch.test\nbasicConstraints=CA:FALSE\n")
    subprocess.run([openssl(), "x509", "-req", "-in", leaf + ".csr", "-CA", ca + ".crt", "-CAkey", ca + ".key",
                    "-CAcreateserial", "-days", "2", "-extfile", leaf + ".ext", "-out", leaf + ".crt"], **quiet)
    SERVER_LOG = os.path.join(work, "server-requests.jsonl")
    proc = subprocess.Popen([sys.executable, "-I", os.path.join(FIXTURES, "server.py"),
                             "--http-port", str(PORTS["http"]),
                             "--https-port", str(PORTS["https"]),
                             "--cert", cert, "--key", key, "--log", SERVER_LOG,
                             "--client-port", str(PORTS["card"]), "--client-cert", leaf + ".crt",
                             "--client-key", leaf + ".key", "--client-ca", ca + ".crt"],
                            stdout=subprocess.PIPE, text=True)
    assert "ready" in proc.stdout.readline()
    return proc


def server_requests():
    if not os.path.exists(SERVER_LOG):
        return []
    with open(SERVER_LOG, encoding="utf-8") as f:
        return [json.loads(line) for line in f if line.strip()]


def kill_tree(proc):
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(proc.pid)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    else:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


def new_home():
    scratch = tempfile.mkdtemp(prefix="birch-test.")
    home = os.path.join(scratch, "profile")
    os.makedirs(home)
    return scratch, home


def run_app(name, env_extra, timeout, marker=None, during=None, app=None,
            args=(), home=None, scratch=None):
    """One launch with a fresh scratch profile (or |home| prepared by the
    caller). Returns a dict with the log lines, checks and exit status."""
    if home is None:
        scratch, home = new_home()
    log = os.path.join(scratch, "app.log")
    env = dict(os.environ)
    env.update({"BIRCH_HOME": home, "BIRCH_LOG": log, "BIRCH_SHOW": "1",
                "BIRCH_CEF_LOG": os.path.join(scratch, "cef.log"),
                "BIRCH_HTTP_PORT": str(PORTS["http"]),
                "BIRCH_HTTPS_PORT": str(PORTS["https"]),
                "BIRCH_DELAY": str(max(30, timeout - 25))})
    env.update(env_extra)
    stdout = open(os.path.join(scratch, "stdout.txt"), "wb")
    kwargs = {"start_new_session": True} if os.name != "nt" else {}
    started = time.time()
    proc = subprocess.Popen([app or A.app, *args], env=env, stdout=stdout,
                            stderr=subprocess.STDOUT, cwd=scratch, **kwargs)
    proc.birch_log = log
    during_result, timed_out = None, False
    try:
        if marker:
            while time.time() - started < timeout:
                if os.path.exists(log) and marker in open(
                        log, encoding="utf-8", errors="replace").read():
                    time.sleep(2)
                    during_result = during(proc)
                    break
                if proc.poll() is not None:
                    break
                time.sleep(0.5)
        proc.wait(timeout=max(5, timeout - (time.time() - started)))
    except subprocess.TimeoutExpired:
        timed_out = True
        kill_tree(proc)
        proc.wait()
    stdout.close()
    lines = []
    if os.path.exists(log):
        with open(log, encoding="utf-8", errors="replace") as f:
            lines = [line.rstrip("\n") for line in f]
    dest = os.path.join(A.out, "logs")
    os.makedirs(dest, exist_ok=True)
    if os.path.exists(log):
        shutil.copy(log, os.path.join(dest, f"{name}.log"))
    cef_log = os.path.join(scratch, "cef.log")
    if os.path.exists(cef_log):
        with open(cef_log, encoding="utf-8", errors="replace") as f:
            tail = f.readlines()[-300:]
        with open(os.path.join(dest, f"{name}.cef.log"), "w", encoding="utf-8") as f:
            f.writelines(tail)
    checks = [m.groups() for m in (CHECK.match(line) for line in lines) if m]
    elapsed = round(time.time() - started, 1)
    print(f"run {name}: exit={proc.returncode} timed_out={timed_out} {elapsed}s "
          f"checks={len(checks)} failed={sum(1 for c in checks if c[4] == 'FAIL')}",
          flush=True)
    return {"lines": lines, "checks": checks, "exit": proc.returncode,
            "timed_out": timed_out, "scratch": scratch, "home": home,
            "during": during_result, "clean_exit": ("app: exited" in lines and "app: all browsers closed" in lines
                           and not any("shutdown forced" in line for line in lines))}


def check_lines(run, areas=None):
    return [f"{a}: {w} expected={e} got={g} -> {r}"
            for a, w, e, g, r in run["checks"] if areas is None or a in areas]


def grep(run, prefix, limit=40):
    return [line for line in run["lines"] if line.startswith(prefix)][:limit]


def passed(run, need_checks=True):
    fails = [c for c in run["checks"] if c[4] == "FAIL"]
    summary = [line for line in run["lines"] if line.startswith("summary:")]
    return ((bool(run["checks"]) or not need_checks) and not fails and not run["timed_out"]
            and bool(summary) and summary[-1].endswith("failed=0")
            and run["clean_exit"])


def scan(root, needles):
    """Files under |root| containing any needle (ASCII or UTF-16LE)."""
    pats = []
    for n in needles:
        pats += [n.encode(), n.encode("utf-16-le")]
    hits, files = [], 0
    for d, _, fs in os.walk(root):
        for fn in fs:
            p = os.path.join(d, fn)
            try:
                if os.path.getsize(p) > 200 * 1024 * 1024:
                    continue
                with open(p, "rb") as f:
                    data = f.read()
            except OSError:
                continue
            files += 1
            if any(pat in data for pat in pats):
                hits.append(os.path.relpath(p, root))
    return sorted(hits), files


# ---- real keys and clicks, from outside the app -----------------------------------

def _windows_input(kind, *args):
    """SendInput, which Windows treats like a keyboard and mouse."""
    import ctypes
    from ctypes import wintypes as w

    class Key(ctypes.Structure):
        _fields_ = [("vk", w.WORD), ("scan", w.WORD), ("flags", w.DWORD),
                    ("time", w.DWORD), ("extra", ctypes.c_size_t)]

    class Mouse(ctypes.Structure):
        _fields_ = [("dx", w.LONG), ("dy", w.LONG), ("data", w.DWORD), ("flags", w.DWORD),
                    ("time", w.DWORD), ("extra", ctypes.c_size_t)]

    class Either(ctypes.Union):
        _fields_ = [("key", Key), ("mouse", Mouse)]

    class Input(ctypes.Structure):
        _fields_ = [("type", w.DWORD), ("u", Either)]

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.SendInput.argtypes = (w.UINT, ctypes.POINTER(Input), ctypes.c_int)
    user32.SendInput.restype = w.UINT

    def send(event):
        if user32.SendInput(1, ctypes.byref(event), ctypes.sizeof(Input)) != 1:
            raise OSError(ctypes.get_last_error(), "SendInput was refused")

    if kind == "click":
        if not user32.SetCursorPos(int(args[0]), int(args[1])):
            raise OSError(ctypes.get_last_error(), "SetCursorPos was refused")
        for flags in (0x0002, 0x0004):  # left button down, up
            send(Input(0, Either(mouse=Mouse(0, 0, 0, flags, 0, 0))))
    elif kind == "type":
        for ch in args[0]:
            for up in (0, 0x0002):
                send(Input(1, Either(key=Key(0, ord(ch), 0x0004 | up, 0, 0))))  # by character
            time.sleep(0.04)
    elif kind == "key":
        for up in (0, 0x0002):
            send(Input(1, Either(key=Key({"Escape": 0x1B, "Return": 0x0D}[args[0]], 0, up, 0, 0))))


def real_input(kind, *args):
    """click x y, type text, or key Escape|Return. Returns an error text, or
    None; a missing tool fails the check that needed it, not the whole run."""
    try:
        if A.platform == "windows":
            _windows_input(kind, *args)
        else:
            command = {"click": ["mousemove", *map(str, args), "click", "1"],
                       "type": ["type", "--delay", "40", *args], "key": ["key", *args]}[kind]
            subprocess.run(["xdotool", *command], check=True, timeout=15)
    except (OSError, subprocess.SubprocessError) as e:
        return f"{kind}: {e}"
    return None


# ---- screenshots (CI only; the window is shown there) -----------------------------

def screenshot(path):
    try:
        if A.platform == "windows":
            ps = ("Add-Type -AssemblyName System.Windows.Forms,System.Drawing;"
                  "$b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds;"
                  "$m=New-Object System.Drawing.Bitmap $b.Width,$b.Height;"
                  "$g=[System.Drawing.Graphics]::FromImage($m);"
                  "$g.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size);"
                  f"$m.Save('{path}')")
            subprocess.run(["powershell", "-NoProfile", "-Command", ps],
                           capture_output=True, timeout=30)
        elif shutil.which("import"):
            subprocess.run(["import", "-window", "root", path],
                           capture_output=True, timeout=30)
        elif shutil.which("scrot"):
            subprocess.run(["scrot", "-o", path], capture_output=True, timeout=30)
    except (OSError, subprocess.SubprocessError):
        pass
    return os.path.exists(path)


# ---- checks -------------------------------------------------------------------------------

def test_shell():
    shot = os.path.abspath(os.path.join(A.out, f"sidebar-{A.platform}.png"))
    run = run_app("shell", {"BIRCH_TEST": "shell", "BIRCH_HOLD": "5"}, 180,
                  marker="shell: hold", during=lambda _p: screenshot(shot))
    ev = check_lines(run) + grep(run, "crash:") + grep(run, "popup:") + grep(run, "ui:") + [
        f"screenshot taken: {run['during']}",
        f"exit={run['exit']} clean={run['clean_exit']}"]
    record("shell: tabs, sidebar, address box, shortcuts, state.json",
           "PASS" if passed(run) else "FAIL", ev)
    return run


def wait_marker(proc, log, marker, timeout=60):
    end = time.time() + timeout
    while time.time() < end and proc.poll() is None:
        if os.path.exists(log) and marker in open(log, encoding="utf-8", errors="replace").read():
            return True
        time.sleep(0.5)
    return False


def test_channel():
    """The UI host's channel: only Aureo's own UI pages reach the app."""
    shot = os.path.abspath(os.path.join(A.out, f"sidebar-channel-{A.platform}.png"))
    pshot = os.path.abspath(os.path.join(A.out, f"sidebar-private-{A.platform}.png"))

    def shots(proc):
        got = {"sidebar": screenshot(shot)}
        if wait_marker(proc, proc.birch_log, "channel: private hold"):
            time.sleep(2)
            got["private"] = screenshot(pshot)
        return got

    scratch, home = new_home()
    extension = os.path.join(scratch, "channel-extension")
    shutil.copytree(os.path.join(FIXTURES, "channel_extension"), extension)
    # Chromium installs unpacked extensions only in a regular profile. Keep
    # this one on disk inside the fresh scratch home; UI/private contexts
    # remain off the record, as in the existing private-storage control.
    run = run_app("channel", {"BIRCH_TEST": "channel", "BIRCH_HOLD": "4",
                              "BIRCH_PERSIST": "1",
                              "BIRCH_CHANNEL_EXTENSION": extension}, 240,
                  marker="channel: hold", during=shots, scratch=scratch, home=home)
    ev = check_lines(run) + grep(run, "channel:") + grep(run, "ui:") + [
        f"screenshots: {run['during']}", f"exit={run['exit']} clean={run['clean_exit']}"]
    record("channel: only Aureo's UI pages reach the app; UI pages locked; "
           "separate renderer processes", "PASS" if passed(run) else "FAIL", ev)


def test_updateui():
    shot = os.path.abspath(os.path.join(A.out, f"linux-updater-{A.platform}.png"))
    run = run_app("updateui", {"BIRCH_TEST": "updateui"}, 90,
                  marker="updateui: hold", during=lambda _p: screenshot(shot))
    record("Linux updater UI: typed actions and app-side install gating",
           "PASS" if passed(run) else "FAIL", check_lines(run))


UPDATE_HELPER = r"""
import json, sys, time
from pathlib import Path
here = Path(__file__).parent
steps = here / "steps"
n = int(steps.read_text()) if steps.exists() else 0
steps.write_text(str(n + 1))
new = "0.0.0+test.12"
def say(status, message, version="", build=0, ready=False):
    print(json.dumps({"supported": True, "status": status, "message": message,
                      "version": version, "build": build, "canInstall": ready}))
expected = ["check", "check", "check", "install", "check"][n]
if sys.argv[1] != expected:
    say("error", "unexpected " + sys.argv[1])
elif n == 0:
    say("unpublished", "No Linux test update has been published yet.")
elif n == 1:
    say("available", "A newer Linux test build is available.", new, 12, True)
elif n == 2:
    say("error", "Could not reach the update server.")
elif n == 3:
    time.sleep(3)
    (here / "update-config.json").write_text(json.dumps({"build": 12, "version": new}))
    say("installed", "Update installed. Quit and reopen Aureo to use it.", new, 12)
else:
    say("current", "This test build is up to date.")
"""


def test_updatehost():
    """The app's side of the updater, with a scripted helper: no network, no package tools."""
    if A.platform != "linux":
        return
    folder = tempfile.mkdtemp(prefix="birch-updatehost-")
    try:
        with open(os.path.join(folder, "linux-updater.py"), "w", encoding="utf-8") as f:
            f.write(UPDATE_HELPER)
        with open(os.path.join(folder, "update-config.json"), "w", encoding="utf-8") as f:
            f.write('{"build": 11, "version": "0.0.0+test.11"}')
        shot = os.path.abspath(os.path.join(A.out, "linux-updater-settings.png"))
        run = run_app("updatehost", {"BIRCH_TEST": "updatehost", "BIRCH_UPDATER_DIR": folder}, 90,
                      marker="updatehost: hold", during=lambda _p: screenshot(shot))
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    record("Linux updater: check, failure, install and restart notice in Settings and the sidebar",
           "PASS" if passed(run) else "FAIL", check_lines(run))


def test_sidebar():
    """Spaces, favorites, folders, separate logins, sleep, archive; then a relaunch."""
    shot = os.path.abspath(os.path.join(A.out, f"spaces-sidebar-{A.platform}.png"))

    def shots(proc):
        out = {}
        if wait_marker(proc, proc.birch_log, "sidebar: hold"):
            time.sleep(1.5)
            out["sidebar"] = screenshot(shot)
        for name, marker in (("hover-light", "sidebar: hover-light"),
                             ("hover-dark", "sidebar: hover-dark")):
            if wait_marker(proc, proc.birch_log, marker, timeout=60):
                time.sleep(0.4)
                p = os.path.abspath(os.path.join(A.out, f"sidebar-copy-{name}-{A.platform}.png"))
                out[name] = screenshot(p)
        for name, marker in (("light", "sidebar: rowmenu-light"),
                             ("dark", "sidebar: rowmenu-dark")):
            if wait_marker(proc, proc.birch_log, marker, timeout=60):
                time.sleep(0.4)
                p = os.path.abspath(os.path.join(A.out, f"sidebar-rowmenu-{name}-{A.platform}.png"))
                out[name] = screenshot(p)
        for name, marker in (("foldermenu-light", "sidebar: foldermenu-light"),
                             ("foldermenu-dark", "sidebar: foldermenu-dark"),
                             ("rename-light", "sidebar: rename-light"),
                             ("rename-dark", "sidebar: rename-dark"),
                             ("space-options", "sidebar: space-options"),
                             ("space-delete", "sidebar: space-delete")):
            if wait_marker(proc, proc.birch_log, marker, timeout=60):
                time.sleep(0.4)
                p = os.path.abspath(os.path.join(A.out, f"sidebar-{name}-{A.platform}.png"))
                out[name] = screenshot(p)
        return out

    scratch, home = new_home()
    run = run_app("sidebar", {"BIRCH_TEST": "sidebar", "BIRCH_HOLD": "3", "BIRCH_PERSIST": "1"}, 240,
                  marker="sidebar: hold", during=shots, scratch=scratch, home=home)
    state = os.path.join(home, "state.json")
    ev = check_lines(run) + [f"screenshots: {run['during']}",
                             f"exit={run['exit']} clean={run['clean_exit']}"]
    ok = passed(run) and os.path.exists(state)
    if ok:
        # Reopen the same disk-backed scratch profile with a separate log.
        with tempfile.TemporaryDirectory(prefix="birch-sidebar-relaunch.") as relaunch:
            run2 = run_app("sidebarrestore", {"BIRCH_TEST": "sidebarrestore",
                                            "BIRCH_PERSIST": "1"}, 120,
                           home=home, scratch=relaunch)
        ev += check_lines(run2) + [f"relaunch exit={run2['exit']}"]
        ok = passed(run2)
    record("sidebar: spaces, favorites, folders, separate logins, sleep, archive, restore",
           "PASS" if ok else "FAIL", ev)


def test_sidebar_layout():
    def shots(proc):
        paths = []
        stages = ("short", "maximized", "fullscreen", "floating", "midslide") if A.platform == "linux" else (
            "short", "fullscreen")
        for stage in stages:
            if stage != "short" and not wait_marker(
                    proc, proc.birch_log, f"sidebarlayout: {stage} screenshot", timeout=30):
                break
            path = os.path.abspath(os.path.join(A.out, f"sidebar-{stage}-{A.platform}.png"))
            if screenshot(path):
                paths.append(path)
        return paths

    run = run_app("sidebarlayout", {"BIRCH_TEST": "sidebarlayout"}, 160,
                  marker="sidebarlayout: short screenshot", during=shots)
    record("sidebar hover dismissal and layout through native window state changes",
           "PASS" if passed(run) else "FAIL", check_lines(run) + (run["during"] or []))

    if (A.platform == "linux" and os.environ.get("BIRCH_TEST_WAYLAND") != "1"
            and shutil.which("xdotool")):
        test_sidebar_resize()


def test_sidebar_resize():
    def drag_sidebar(proc):
        def bounds(marker):
            if not wait_marker(proc, proc.birch_log, marker, timeout=8):
                raise ValueError(f"missing {marker}")
            with open(proc.birch_log, encoding="utf-8") as log:
                match = re.search(re.escape(marker) + r" (-?\d+),(-?\d+) (\d+)x(\d+)", log.read())
            if not match:
                raise ValueError(f"missing coordinates for {marker}")
            return tuple(map(int, match.groups()))

        def pointer(*args):
            subprocess.run(["xdotool", *map(str, args)], check=True, timeout=3)

        def start(x, y):
            pointer("mousemove", x, y, "mousedown", 1)

        def drag(x, y, dx):
            start(x, y)
            pointer("mousemove", x + dx, y, "sleep", 0.12, "mouseup", 1)

        shot = os.path.abspath(os.path.join(A.out, "sidebar-resizing-linux.png"))
        try:
            x, y, _, h = bounds("sidebarresize: drag from")
            y += h // 2
            start(x + 247, y)
            pointer("mousemove", x + 337, y)
            if not wait_marker(proc, proc.birch_log, "sidebarresize: live preview checked", timeout=8):
                raise ValueError("the page did not relayout during the drag")
            captured = screenshot(shot)
            pointer("mouseup", 1)
            for current, dx in ((340, 240), (420, -300)):
                if not wait_marker(proc, proc.birch_log, f"sidebarresize: width {current}", timeout=8):
                    raise ValueError(f"width {current} did not settle")
                drag(x + current - 3, y, dx)
            for marker, keys in (("keys", ("Right", "Right", "shift+Right")),
                                 ("width 260", ("End",)), ("keyed 420", ("Home", "Escape"))):
                if not wait_marker(proc, proc.birch_log, f"sidebarresize: {marker}", timeout=12):
                    raise ValueError(f"no {marker}")
                pointer("key", "--delay", 120, *keys)
            x, y, w, h = bounds("sidebarresize: window edge")
            drag(x + w - 2, y + h // 2, -60)
            x, y, _, h = bounds("sidebarresize: hover edge")
            pointer("mousemove", x + 3, y + h // 2)
            x, y, w, h = bounds("sidebarresize: floating")
            drag(x + w - 3, y + h // 2, 60)
            x, y, _, h = bounds("sidebarresize: private")
            drag(x + 247, y + h // 2, 60)
            return {"ok": True, "screenshot": shot if captured else None}
        except (ValueError, subprocess.SubprocessError) as err:
            pointer("mouseup", 1)
            return {"ok": False, "error": str(err)}

    run = run_app("sidebarresize", {"BIRCH_TEST": "sidebarresize", "BIRCH_PERSIST": "1"}, 95,
                  marker="sidebarresize: drag from", during=drag_sidebar)
    ok = passed(run) and bool(run["during"] and run["during"]["ok"])
    ev = check_lines(run) + [f"xdotool: {run['during']}"]
    if ok:
        with tempfile.TemporaryDirectory(prefix="birch-sidebar-resize-relaunch.") as scratch:
            restored = run_app("sidebarresizerestore", {"BIRCH_TEST": "sidebarresizerestore",
                               "BIRCH_PERSIST": "1"}, 45, home=run["home"], scratch=scratch)
        ok = passed(restored)
        ev += check_lines(restored)
    record("sidebar resize: real drag, clamps, window border, hover and relaunch",
           "PASS" if ok else "FAIL", ev)


def test_commandbar():
    """Command bar, bangs, keybindings and Control+Tab (agent 6)."""
    def shots(proc):
        paths = []
        for stage, marker in (("switcher", None), ("bar", "commandbar: bar screenshot")):
            if marker and not wait_marker(proc, proc.birch_log, marker, timeout=40):
                break
            path = os.path.abspath(os.path.join(A.out, f"commandbar-{stage}-{A.platform}.png"))
            if screenshot(path):
                paths.append(path)
        return paths

    before = len(server_requests())
    run = run_app("commandbar", {
        "BIRCH_TEST": "commandbar",
        "BIRCH_HOLD": "2",
        "BIRCH_SUGGEST_URL": f"http://suggest.birch.test:{PORTS['http']}/suggest?q=%s",
    }, 240, marker="commandbar: switcher screenshot", during=shots)
    reqs = server_requests()[before:]
    sugs = [r for r in reqs if r["host"] == "suggest.birch.test" and r["path"] == "/suggest"]
    queries = [r.get("query", "") for r in sugs]
    cookie_leaks = [r for r in sugs if r.get("has_cookie")]
    bad_queries = [q for q in queries if "offtest" in q or "privtest" in q]
    sug_ok = (any("q=ap" in q for q in queries) and any("q=slow2" in q for q in queries)
              and not cookie_leaks and not bad_queries)
    record("command bar: Ctrl+T/Ctrl+L bar, bangs, suggestions, shortcuts file, Control+Tab switcher",
           "PASS" if passed(run) and sug_ok else "FAIL",
           check_lines(run) + [f"suggest queries seen: {queries}; cookie leaks: {len(cookie_leaks)}",
                               f"screenshots: {run['during']}",
                               f"exit={run['exit']} clean={run['clean_exit']}"])


def test_restore(shell_run):
    state = os.path.join(shell_run["home"], "state.json")
    if not os.path.exists(state):
        record("restore after relaunch", "FAIL", "shell run left no state.json")
        return
    scratch, home = new_home()
    shutil.copy(state, os.path.join(home, "state.json"))
    run = run_app("restore", {"BIRCH_TEST": "restore", "BIRCH_EXPECT_ROWS": "1",
                              "BIRCH_EXPECT_SUFFIX": "/page2.html"}, 120,
                  home=home, scratch=scratch)
    record("restore after relaunch (fresh profile, copied state.json)",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + [f"exit={run['exit']} clean={run['clean_exit']}"])


def test_corrupt():
    scratch, home = new_home()
    with open(os.path.join(home, "state.json"), "w") as f:
        f.write("not json")
    run = run_app("corrupt", {"BIRCH_TEST": "corrupt"}, 120, home=home, scratch=scratch)
    record("unreadable state.json: fresh profile + backup",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + [f"exit={run['exit']} clean={run['clean_exit']}"])


def test_private():
    nonce = secrets.token_hex(6)
    t0 = time.time()
    shot = os.path.abspath(os.path.join(A.out, f"private-window-{A.platform}.png"))
    run = run_app("private", {"BIRCH_TEST": "private", "BIRCH_PERSIST": "1",
                              "BIRCH_NONCE": nonce}, 180,
                  marker="private: shot window", during=lambda _p: screenshot(shot))
    priv = ["private.birch.test", f"birchprivate_{nonce}", f"birchprivshared_{nonce}"]
    priv_hits, files = scan(run["home"], priv)
    norm_hits, _ = scan(run["home"], ["normal.birch.test", f"birchnormal_{nonce}"])
    tmp_hits = []
    tmp = tempfile.gettempdir()
    for d, _, fs in os.walk(tmp):
        if d.startswith(run["scratch"]) or d.startswith(WORK):
            continue
        for fn in fs:
            p = os.path.join(d, fn)
            try:
                if os.path.getmtime(p) < t0 or os.path.getsize(p) > 50 * 1024 * 1024:
                    continue
                with open(p, "rb") as f:
                    data = f.read()
            except OSError:
                continue
            if any(m.encode() in data for m in priv):
                tmp_hits.append(os.path.relpath(p, tmp))
    ev = check_lines(run) + [
        f"profile after exit: {files} files; top level: {', '.join(sorted(os.listdir(run['home'])))}",
        f"files with private-window markers: {len(priv_hits)} {priv_hits[:10]}",
        f"files with normal-window markers (scanner works): {len(norm_hits)} {norm_hits[:6]}",
        f"temp files written during the run with private markers: {len(tmp_hits)} {tmp_hits[:5]}",
        f"exit={run['exit']} clean={run['clean_exit']}"]
    ok = passed(run) and not priv_hits and norm_hits and not tmp_hits
    record("private window: separate storage, nothing on disk after close",
           "PASS" if ok else "FAIL", ev)


def test_download():
    scratch, home = new_home()
    downloads = os.path.join(scratch, "Downloads")
    run = run_app("download", {"BIRCH_TEST": "download", "BIRCH_DOWNLOADS": downloads},
                  150, home=home, scratch=scratch)
    files = sorted(os.listdir(downloads)) if os.path.isdir(downloads) else []
    marks = []
    if A.platform == "windows":
        for f in files:
            try:
                with open(os.path.join(downloads, f) + ":Zone.Identifier",
                          encoding="utf-8", errors="replace") as z:
                    marks.append(f"{f}: " + z.read().replace("\r", "").replace("\n", " | "))
            except OSError as e:
                marks.append(f"{f}: no Zone.Identifier ({e.__class__.__name__})")
    else:
        for f in files:
            try:
                names = os.listxattr(os.path.join(downloads, f))
            except OSError:
                names = []
            marks.append(f"{f}: xattrs {names}")
    hits, _ = scan(home, ["pdl.birch.test", "birch-private.bin"])
    ev = check_lines(run) + grep(run, "motw:") + [
        f"files in the scratch Downloads folder: {files}"] + marks + [
        f"profile files naming the private download: {hits}"]
    ok = passed(run) and len(files) == 2 and not hits
    if A.platform == "windows":
        normal = [m for m in marks if m.startswith("birch-test.bin")]
        private = [m for m in marks if m.startswith("birch-private.bin")]
        ok = ok and normal and "ZoneId=3" in normal[0] and "HostUrl" in normal[0]
        ok = ok and private and "ZoneId=3" in private[0] and "HostUrl" not in private[0]
    record("downloads: Downloads folder, Mark of the Web, private origin removed",
           "PASS" if ok else "FAIL", ev)


def test_perm():
    """Camera, microphone and location are asked (card, the Mac's wording);
    notifications and the rest stay refused; frames, hidden tabs, tab
    switches, private windows and the queue (perm_hooks.cc). The same run
    records a NetLog: allowing the camera and location must contact nobody
    but the fixture server."""
    d = tempfile.mkdtemp(prefix="birch-perm.")
    netlog = os.path.join(d, "netlog.json")
    shot = os.path.join(A.out, f"permission-card-{A.platform}.png")
    run = run_app("perm", {"BIRCH_TEST": "perm", "BIRCH_FAKE_MEDIA": "1",
                           "BIRCH_HOLD": "3", "BIRCH_NETLOG": netlog}, 300,
                  marker="perm: hold camera card", during=lambda _p: screenshot(shot))
    record("permissions: camera, microphone and location asked, the rest refused",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "perm:", 60) + [f"screenshot taken: {run['during']}"])
    if not os.path.exists(netlog):
        record("permissions: no network beyond the fixture server", "FAIL", "no NetLog written")
        return
    r = netlog_check.analyze(netlog)
    ev = ["hosts requested: " + ", ".join(r["requested"]),
          "addresses contacted: " + ", ".join(r["contacted"]),
          "non-fixture requests/connections: " +
          (json.dumps(r["offenders"], sort_keys=True) if r["offenders"] else "none")]
    record("permissions: camera, microphone and refused location contact only the fixture server",
           "PASS" if not r["offenders"] else "FAIL", ev)

    # The location question's code path (kept, off in shipped builds): the
    # same scenario with BIRCH_TEST_LOCATION=1. Its NetLog is expected to show
    # Google's location service being contacted once a page is allowed its
    # location; that is why the shipped build does not ask (spec S8), and
    # this evidence is recorded, not required.
    d2 = tempfile.mkdtemp(prefix="birch-perm-loc.")
    netlog2 = os.path.join(d2, "netlog.json")
    run2 = run_app("perm-location", {"BIRCH_TEST": "perm", "BIRCH_FAKE_MEDIA": "1",
                                     "BIRCH_TEST_LOCATION": "1", "BIRCH_NETLOG": netlog2}, 300)
    record("permissions: location question path (test-only, off when shipped)",
           "PASS" if passed(run2) else "FAIL",
           check_lines(run2) + grep(run2, "perm:", 20))
    if os.path.exists(netlog2):
        r2 = netlog_check.analyze(netlog2)
        record("permissions: why location is off: allowing it contacts a non-fixture host (informational)",
               "PASS",
               ["non-fixture requests/connections with a page allowed its location: " +
                (json.dumps(sorted(r2["offenders"]), sort_keys=True) if r2["offenders"] else "none")],
               required=False)


def test_tls():
    before = len(server_requests())
    run = run_app("tls", {"BIRCH_TEST": "tls"}, 120)
    secret = [r for r in server_requests()[before:] if r["path"] == "/tls/secret.html"]
    ok = passed(run) and not secret
    record("bad certificate never loads", "PASS" if ok else "FAIL",
           check_lines(run) + grep(run, "tls:") + grep(run, "load:") +
           [f"HTTPS fixture requests for the page: {len(secret)}"])


def test_clientcert():
    """A site that insists on a certificate from the visitor (a smartcard):
    Aureo says so instead of "can't open this page" (pagetools_hooks.cc). The
    test authority is trusted in this run's scratch home only."""
    if A.platform != "linux":
        return
    scratch, home = new_home()
    fake_home = os.path.join(scratch, "home")
    trust = subprocess.run([sys.executable, "-I", os.path.join(HERE, "nss_trust.py"), fake_home,
                            os.path.join(WORK, "ca.der")], capture_output=True, text=True, timeout=30)
    shot = os.path.abspath(os.path.join(A.out, "clientcert-linux.png"))
    run = run_app("clientcert", {"BIRCH_TEST": "clientcert", "HOME": fake_home,
                                 "BIRCH_CARD_PORT": str(PORTS["card"])}, 90, home=home, scratch=scratch,
                  marker="clientcert: hold", during=lambda _p: screenshot(shot))
    record("a site that needs a smartcard or certificate says so",
           "PASS" if passed(run) and trust.returncode == 0 else "FAIL",
           check_lines(run) + grep(run, "tls:") + grep(run, "load:") + [f"trust: {trust.stderr.strip() or 'ok'}"])


def test_pagetools():
    """F11, F12, the link address pill, New Folder and Edit Space Theme from
    the keyboard, Translate Page, spell check, sites with JavaScript off and
    the YouTube choices (pagetools_hooks.cc). Google Translate and YouTube are
    mapped to this computer: nothing reaches them. From outside: the private
    window's address is nowhere on disk; the shipped dictionary is in place."""
    shots, input_errors = {}, []

    def write(proc, box):
        """Real keys into the page's text box, once the app says where it is."""
        if not wait_marker(proc, proc.birch_log, f"pagetools: type {box} at", timeout=60):
            return
        time.sleep(0.3)
        with open(proc.birch_log, encoding="utf-8") as f:
            x, y = re.search(rf"pagetools: type {box} at (\d+),(\d+)", f.read()).groups()
        for args in (("click", x, y), ("type", "This sentence has a speling mistaek in it. ")):
            error = real_input(*args)
            if error:
                input_errors.append(error)

    def capture(proc):
        for name in ("link", "spelling", "devtools"):
            if name == "spelling":
                write(proc, "box")
            elif name == "devtools":
                write(proc, "private box")
            if wait_marker(proc, proc.birch_log, f"pagetools: shot {name}", timeout=120):
                time.sleep(0.5)
                shots[name] = screenshot(os.path.abspath(os.path.join(A.out, f"pagetools-{name}-{A.platform}.png")))
        return shots

    run = run_app("pagetools", {
        "BIRCH_TEST": "pagetools", "BIRCH_PERSIST": "1",
        "BIRCH_HOSTMAP": "translate.google.com,www.youtube-nocookie.com,public-site.com,jsbare.example,jspriv.example"},
        240, marker="pagetools: shot link", during=capture)
    hits, files = scan(run["home"], ["jspriv.example"])
    seen = [r for r in server_requests() if r["host"] == "jspriv.example"]
    # Quit with developer tools open: the setting that spares session cookies
    # while they are (page.cc DevToolsOpened) must not outlive them.
    startup = []
    for d, _, names in os.walk(run["home"]):
        if "Preferences" in names:
            with open(os.path.join(d, "Preferences"), encoding="utf-8") as f:
                startup.append(json.load(f).get("session", {}).get("restore_on_startup"))
    ok = passed(run) and not hits and seen and len(shots) == 3 and startup and 1 not in startup \
        and not input_errors
    record("page tools: full screen, developer tools, link address, folder and theme, translation, "
           "spell check, scripts off, YouTube", "PASS" if ok else "FAIL",
           check_lines(run) + [f"profile files: {files}; naming the private page: {hits}",
                               f"private page requests seen by the server: {len(seen)}", f"screenshots: {shots}",
                               f"real keys and clicks refused: {input_errors}",
                               f"saved start-up setting, 1 would keep session cookies after a quit: {startup}"])


def test_privacy():
    """HTTPS-first, the not-secure warning, URL cleaning, data: and hidden
    dialogs (privacy_hooks.cc). From the server's side: the http page on the
    upgradable fixture name is fetched only after Continue (exactly once),
    and nothing on that name is fetched over http before it."""
    before = len(server_requests())
    run = run_app("privacy", {"BIRCH_TEST": "privacy"}, 180)
    reqs = server_requests()[before:]
    host = "nohttps.birch-fixture.example.com"
    plain = [r["path"] for r in reqs if r["host"] == host and r["scheme"] == "http"
             and r["path"].endswith(".html")]
    ok = passed(run) and plain == ["/page2.html", "/page1.html"]
    record("HTTPS-first, warning, clean URLs, data:, hidden dialogs",
           "PASS" if ok else "FAIL",
           check_lines(run) + grep(run, "https-first:") + grep(run, "nav:") +
           grep(run, "dialog:") +
           [f"http requests to {host} in order: {plain} "
            "(expected ['/page2.html', '/page1.html'], both after Continue)"])


def test_blocking():
    """Bundled uBlock Origin Lite (privacy_hooks.cc ▸ blocking): the ad and
    tracker hosts are never requested; ordinary requests are. The shipped
    extension folder is read-only here, as the .deb installs it under /opt:
    Chromium indexes uBOL's rules into Aureo's copy in the profile and never
    writes beside the executable."""
    before = len(server_requests())
    hosts = ("ad.doubleclick.net", "www.google-analytics.com")
    cookie_host = "9jdq2a.poco.de"
    installed = os.path.join(os.path.dirname(A.app), "extensions", "ubol")
    locked = []
    if A.platform == "linux":
        locked = [(d, os.stat(d).st_mode) for d, _, _ in os.walk(installed)]
        for d, mode in locked:
            os.chmod(d, mode & ~0o222)
    try:
        run = run_app("blocking", {"BIRCH_TEST": "blocking", "BIRCH_PERSIST": "1",
                                   "BIRCH_HOSTMAP": ",".join(hosts + (cookie_host,))}, 120)
    finally:
        for d, mode in reversed(locked):
            os.chmod(d, mode)
    reqs = server_requests()[before:]
    reached = [r for r in reqs if r["host"] in hosts]
    osano = [r for r in reqs if r["host"] == cookie_host]
    indexed = os.path.isdir(os.path.join(run["home"], "extensions", "ubol", "_metadata",
                                         "generated_indexed_rulesets"))
    written = os.path.exists(os.path.join(installed, "_metadata"))
    ok = passed(run) and not reached and len(osano) == 3 and indexed and not written
    record("built-in blocking (uBlock Origin Lite), normal and private",
           "PASS" if ok else "FAIL",
           check_lines(run) + grep(run, "blocking:") +
           [f"ad/tracker requests that reached the server: {len(reached)}",
            f"cookie-notice host requests (expected 3: off normal, off private, off again): {len(osano)}",
            f"shipped uBOL folder read-only during the run: {'yes' if locked else 'no'} "
            f"({len(locked)} folders)",
            f"uBOL rules indexed in the profile copy: {'yes' if indexed else 'no'} (expected yes)",
            f"anything written into the shipped uBOL folder: {'yes' if written else 'no'} "
            "(expected no)"])


def test_identity():
    """What sites are told about the browser (identity_hooks.cc, owner decision
    2026-11-28): the in-page values and the echoed headers are checked by the
    hook; here the fixture server's own log proves what the FIRST request of
    each navigation carried (before any Accept-CH), and that no request in a
    normal window, a private window or a separate-login space, or to a
    third-party origin, carried anything but the generic identity."""
    before = len(server_requests())
    run = run_app("identity", {"BIRCH_TEST": "identity"}, 240)
    reqs = [r for r in server_requests()[before:] if r["path"].startswith("/identity")]
    deps = json.load(open(os.path.join(os.path.dirname(HERE), "..", "deps.json"), encoding="utf-8"))
    major = re.search(r"chromium-(\d+)\.", deps["cef"]["version"]).group(1)
    plat = "Windows" if A.platform == "windows" else "Linux"
    os_part = "Windows NT 10.0; Win64; x64" if A.platform == "windows" else "X11; Linux x86_64"
    ua = (f"Mozilla/5.0 ({os_part}) AppleWebKit/537.36 (KHTML, like Gecko) "
          f"Chrome/{major}.0.0.0 Safari/537.36")
    low = {"sec-ch-ua": f'"Not.A/Brand";v="24", "Chromium";v="{major}"',
           "sec-ch-ua-mobile": "?0", "sec-ch-ua-platform": f'"{plat}"'}
    high = {"sec-ch-ua-platform-version": '""', "sec-ch-ua-arch": '""',
            "sec-ch-ua-bitness": '""', "sec-ch-ua-model": '""',
            "sec-ch-ua-full-version": f'"{major}.0.0.0"',
            "sec-ch-ua-full-version-list":
                f'"Not.A/Brand";v="24.0.0.0", "Chromium";v="{major}.0.0.0"',
            "sec-ch-ua-wow64": "?0", "sec-ch-ua-form-factors": '"Desktop"'}
    firsts = {}
    for r in reqs:
        if r["path"] == "/identity.html":
            firsts.setdefault(r["query"], r)
    ev = check_lines(run)
    ok = passed(run)
    for role in ("normal", "private", "space", "normal-again", "private-again", "space-again"):
        r = firsts.get(f"role={role}")
        h = (r or {}).get("headers", {})
        # A brand-new tab on a site that already sent Accept-CH: its very first
        # request already carries the high-entropy hints, so they must already
        # be the generic values (the real ones would be arch x86, bitness 64).
        want = {"user-agent": ua, **low, **(high if role.endswith("-again") else {})}
        bad = {k: (v, h.get(k)) for k, v in want.items() if h.get(k) != v}
        ev.append(f"first request of the {role} navigation: expected={want} got={h} -> "
                  f"{'PASS' if r and not bad else 'FAIL'}")
        ok = ok and bool(r) and not bad
    r = firsts.get("role=plain")
    h = (r or {}).get("headers", {})
    plain_ok = bool(r) and h.get("user-agent") == ua and not any(k.startswith("sec-ch-") for k in h)
    ev.append(f"first request over plain http: expected=User-Agent only got={h} -> "
              f"{'PASS' if plain_ok else 'FAIL'}")
    ok = ok and plain_ok
    strays = []
    for r in reqs:
        h = r.get("headers", {})
        if h.get("user-agent") != ua:
            strays.append((r["path"], r["query"], "user-agent", h.get("user-agent")))
        for k, v in h.items():
            if k.startswith("sec-ch-") and low.get(k, high.get(k)) != v:
                strays.append((r["path"], r["query"], k, v))
    ev.append(f"requests logged: {len(reqs)}; headers that are not the generic identity: "
              f"{strays[:6]} ({len(strays)})")
    ok = ok and not strays and len(reqs) >= 9
    record("identity: reduced Chrome user agent, Chromium + GREASE brands, generic client hints",
           "PASS" if ok else "FAIL", ev + grep(run, "identity:", 80))


def test_clear():
    """Clear Browsing Data / Forget This Site (clear_hooks.cc): cookies,
    localStorage, cache and archived tabs, with real on-disk storage."""
    run = run_app("clear", {"BIRCH_TEST": "clear", "BIRCH_PERSIST": "1",
                            "BIRCH_HOSTMAP": "siteb.example"}, 180)
    record("Clear Browsing Data and Forget This Site (cookies, storage, cache, archive)",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "clear:"))


def test_library():
    """History, the downloads list and the Library (library_hooks.cc, prompt 8
    part 1): visits, the History and Downloads sections driven through their
    own buttons, a download in progress, private windows leaving nothing, and
    Clear Browsing Data by range. From outside, after Aureo quit: history.json
    and downloads.json decode, hold the last normal visit and download, and
    name nothing from the private window; the Downloads folder holds the
    expected files; and the fixture server saw the private pages (so the
    absence in the files is not because they never loaded)."""
    before = len(server_requests())
    scratch, home = new_home()
    downloads = os.path.join(scratch, "Downloads")
    shot = os.path.join(A.out, f"library-downloads-{A.platform}.png")
    run = run_app("library", {"BIRCH_TEST": "library", "BIRCH_PERSIST": "1",
                              "BIRCH_DOWNLOADS": downloads}, 420, home=home, scratch=scratch,
                  marker="library: downloads screenshot", during=lambda _p: screenshot(shot))
    files = sorted(os.listdir(downloads)) if os.path.isdir(downloads) else []
    reqs = server_requests()[before:]
    private_seen = [r for r in reqs if r["host"] in ("privvisit.birch.test", "privdl.birch.test")]
    ev = check_lines(run) + grep(run, "library:", 40)
    ev.append(f"Library screenshot: {shot}" if run["during"] else "Library screenshot unavailable")
    hist_ok = dl_ok = False
    try:
        with open(os.path.join(home, "history.json"), encoding="utf-8") as f:
            history = json.load(f)
        hist_ok = (isinstance(history, list) and len(history) == 1
                   and set(history[0]) == {"url", "title", "visits", "last"}
                   and history[0]["url"].endswith("/page2.html")
                   and history[0]["title"] == "Aureo fixture page 2")
        ev.append(f"history.json after quit: {[(h['url'].split('/')[-1], h['visits']) for h in history]}")
    except (OSError, ValueError, KeyError, TypeError) as e:
        ev.append(f"history.json unreadable after quit: {e!r}")
    try:
        with open(os.path.join(home, "downloads.json"), encoding="utf-8") as f:
            saved = json.load(f)
        dl_ok = (isinstance(saved, list) and len(saved) == 1
                 and set(saved[0]) == {"path", "bytes", "finished"}
                 and os.path.basename(saved[0]["path"]) == "library-final.pdf"
                 and saved[0]["bytes"] == 1280)
        ev.append(f"downloads.json after quit: {[os.path.basename(d['path']) for d in saved]}")
    except (OSError, ValueError, KeyError, TypeError) as e:
        ev.append(f"downloads.json unreadable after quit: {e!r}")
    top = ["history.json", "downloads.json"]
    leaked, _ = scan(home, ["privvisit.birch.test", "privdl.birch.test", "library-private"])
    leaked = [p for p in leaked if p in top]
    ev += [f"files in the scratch Downloads folder: {files}",
           f"private pages the fixture server was asked for: {len(private_seen)}",
           f"history.json / downloads.json naming private pages or files: {leaked}"]
    expected = ["library-final.pdf", "library-private.pdf", "library-run.sh",
                "library-slow.pdf", "library-test.pdf"]
    ok = (passed(run) and hist_ok and dl_ok and not leaked and len(private_seen) >= 2
          and all(f in files for f in expected) and not any("cancel" in f for f in files))
    record("history, downloads list and Library (visits, sections, progress, private, clear by range)",
           "PASS" if ok else "FAIL", ev)


def test_everyday():
    """Background tabs, the row menu, the download ring, notices, long file
    names, zoom keys, a page's dialogs by keyboard and Ctrl+N in a private
    window (everyday_hooks.cc), with real key presses. The saved file is also
    looked at from outside."""
    scratch, home = new_home()
    downloads = os.path.join(scratch, "Downloads")
    run = run_app("everyday", {"BIRCH_TEST": "everyday", "BIRCH_DOWNLOADS": downloads},
                  200, home=home, scratch=scratch, marker="everyday: press ctrl+KP_0",
                  during=lambda _p: real_input("key", "ctrl+KP_0"))
    files = sorted(os.listdir(downloads)) if os.path.isdir(downloads) else []
    ok = passed(run) and len(files) == 1 and files[0].endswith(".tar.gz") and (
        # Windows: the whole path is what has a limit (core/file_name.h).
        len(os.path.join(downloads, files[0])) == 236 if A.platform == "windows" else len(files[0]) == 200)
    record("everyday: background tabs, menus, notices, file names, zoom and dialog keys, Ctrl+N",
           "PASS" if ok else "FAIL",
           check_lines(run) + [f"files in the scratch Downloads folder: {[(f[:8], f[-10:], len(f)) for f in files]}",
                               f"exit={run['exit']} clean={run['clean_exit']}"])


def test_downloadfx():
    """The Mac's download feedback (downloadfx_hooks.cc): the file icon's
    flight to the Library button, the strip and ring waiting for it, Reduce
    Motion, the capsule over the page while the sidebar is hidden, the hover
    preview (newest first, click cancels, private ones kept out) and
    downloads.show. Screenshots: mid-flight, the capsule and the preview."""
    scratch, home = new_home()
    downloads = os.path.join(scratch, "Downloads")

    def shots(proc):
        paths = []
        for stage in ("flight", "capsule", "preview"):
            if not wait_marker(proc, proc.birch_log, f"downloadfx: {stage} screenshot", timeout=120):
                break
            time.sleep(2)
            path = os.path.abspath(os.path.join(A.out, f"downloadfx-{stage}-{A.platform}.png"))
            if screenshot(path):
                paths.append(path)
        return paths

    run = run_app("downloadfx", {"BIRCH_TEST": "downloadfx", "BIRCH_DOWNLOADS": downloads},
                  300, home=home, scratch=scratch, marker="downloadfx: flight screenshot", during=shots)
    record("download feedback: flight, capsule, hover preview, downloads.show",
           "PASS" if passed(run) else "FAIL", check_lines(run) + [f"screenshots: {run['during']}"])


def test_peek():
    """Peek, mini windows, private Ctrl-click and History row opening
    (peek_hooks.cc, prompt 8 part 2). Aureo is started with the address of a
    page as an argument (a link from another app: a mini window), and the
    harness starts it a second time with another address once the scenario
    says it is ready (CEF forwards it to the running Aureo). From outside,
    after Aureo quit: nothing a private window's preview loaded is on disk
    (host name, cookie and storage markers), while the same markers from a
    normal window's preview are (so the scan works), and the fixture server
    saw the private preview's page (so its absence is not because it never
    loaded)."""
    nonce = secrets.token_hex(6)
    t0 = time.time()
    before = len(server_requests())
    scratch, home = new_home()
    first = f"http://mini-a.example:{PORTS['http']}/page1.html"
    second = f"http://mini-b.example:{PORTS['http']}/page2.html"
    hostmap = ",".join(["peeka.example", "www.peeka.example", "peekb.example", "duckduckgo.com",
                        "pvt-peeka.example", "pvt-peekb.example", "mini-a.example", "mini-b.example",
                        "histrow.example"])
    second_log = os.path.join(scratch, "second.log")

    def launch_again(proc):
        env = dict(os.environ)
        env.update({"BIRCH_HOME": home, "BIRCH_LOG": second_log, "BIRCH_SHOW": "1",
                    "BIRCH_HTTP_PORT": str(PORTS["http"]), "BIRCH_HTTPS_PORT": str(PORTS["https"]),
                    "BIRCH_HOSTMAP": hostmap, "BIRCH_TEST": "peek"})
        try:
            result = subprocess.run([A.app, second], env=env, cwd=scratch, timeout=60,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                    **({"start_new_session": True} if os.name != "nt" else {}))
            return result.returncode
        except subprocess.TimeoutExpired:
            return "timeout"

    # CEF's "another Aureo has this profile; your command line was passed on"
    # exit code (ProcessSingleton NORMAL_EXIT_PROCESS_NOTIFIED) is 24.

    shot = os.path.join(A.out, f"peek-{A.platform}.png")
    mini_shot = os.path.join(A.out, f"mini-{A.platform}.png")

    def take_shot():
        # While the preview is up and while the mini window is (the scenario
        # logs "peek: card up" and "peek: mini up" and waits a moment).
        log = os.path.join(scratch, "app.log")
        for marker, path in (("peek: card up", shot), ("peek: mini up", mini_shot)):
            deadline = time.time() + 150
            while time.time() < deadline:
                if os.path.exists(log) and marker in open(log, encoding="utf-8", errors="replace").read():
                    time.sleep(1.0)
                    screenshot(path)
                    break
                time.sleep(0.3)

    import threading
    threading.Thread(target=take_shot, daemon=True).start()
    run = run_app("peek", {"BIRCH_TEST": "peek", "BIRCH_PERSIST": "1", "BIRCH_NONCE": nonce,
                           "BIRCH_HOSTMAP": hostmap}, 360,
                  marker="peek: ready for second launch", during=launch_again,
                  args=[first], home=home, scratch=scratch)
    reqs = server_requests()[before:]
    priv_seen = [r for r in reqs if r["host"] == "pvt-peekb.example"]
    norm_seen = [r for r in reqs if r["host"] == "peekb.example"]
    priv = ["pvt-peeka.example", "pvt-peekb.example", f"birchpeekprivate_{nonce}", "peekprivate"]
    priv_hits, files = scan(run["home"], priv)
    norm_hits, _ = scan(run["home"], ["peekb.example", f"birchpeeknormal_{nonce}"])
    tmp_hits = []
    tmp = tempfile.gettempdir()
    for d, _, fs in os.walk(tmp):
        if d.startswith(run["scratch"]) or d.startswith(WORK) or d.startswith(os.path.abspath(A.out)):
            continue
        for fn in fs:
            p = os.path.join(d, fn)
            try:
                if os.path.getmtime(p) < t0 or os.path.getsize(p) > 50 * 1024 * 1024:
                    continue
                with open(p, "rb") as f:
                    data = f.read()
            except OSError:
                continue
            if any(m.encode() in data for m in priv):
                tmp_hits.append(os.path.relpath(p, tmp))
    ev = check_lines(run) + grep(run, "peek:", 30) + grep(run, "mini:", 10) + [
        f"second launch exit: {run['during']}",
        f"files with the private preview's markers: {len(priv_hits)} {priv_hits[:10]}",
        f"files with the normal preview's markers (scanner works): {len(norm_hits)} {norm_hits[:6]}",
        f"private preview requests the fixture server saw: {len(priv_seen)}; normal preview: {len(norm_seen)}",
        f"temp files with private markers: {len(tmp_hits)} {tmp_hits[:5]}",
        f"profile after exit: {files} files",
        f"screenshots: {[os.path.basename(p) for p in (shot, mini_shot) if os.path.exists(p)]}",
        f"exit={run['exit']} clean={run['clean_exit']}"]
    ok = (passed(run) and not priv_hits and norm_hits and not tmp_hits
          and len(priv_seen) >= 1 and len(norm_seen) >= 1 and run["during"] in (0, 24))
    record("Peek, mini windows, private Ctrl-click, History row (previews, expand, private storage)",
           "PASS" if ok else "FAIL", ev)


def test_popup():
    """Sign-in pop-ups (popup_hooks.cc, prompt 8): a click's window.open with
    window features is a real pop-up window that keeps its opener, posts back
    and closes itself; no features is a tab; no gesture is blocked; a private
    window's pop-up is private. From outside, after Aureo quit: nothing of
    the private pop-up's storage is on disk is not asserted here (the Peek
    test scans for private markers); the app must exit cleanly with a pop-up
    still open."""
    scratch, home = new_home()
    run = run_app("popup", {"BIRCH_TEST": "popup"}, 240, home=home, scratch=scratch)
    record("sign-in pop-ups (opener kept, posts back, closes itself, policy, private)",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "popup:", 30) + [f"exit={run['exit']} clean={run['clean_exit']}"])


def test_favicons():
    """Site icons (favicon_hooks.cc): a normal page's icon is fetched, saved
    and drawn; a cross-origin icon redirect is refused; a private window
    fetches and shows none; clearing the cache removes saved icons. From
    outside, after Aureo quit: no file in the profile names the private-only
    host and the favicons folder holds only the normal page's icon."""
    scratch, home = new_home()
    run = run_app("favicons", {"BIRCH_TEST": "favicons", "BIRCH_PERSIST": "1"}, 180,
                  home=home, scratch=scratch)
    folder = os.path.join(home, "favicons")
    names = sorted(os.listdir(folder)) if os.path.isdir(folder) else []
    unexpected = [n for n in names if n not in ("index.json",)]
    ev = check_lines(run) + grep(run, "favicons:", 12)
    ev.append(f"favicons folder after quit: {names}")
    ev.append(f"exit={run['exit']} clean={run['clean_exit']}")
    record("site icons (fetch, save, draw, cross-origin redirect refused, private none, cleared with cache)",
           "PASS" if passed(run) and not unexpected else "FAIL", ev)


def test_mediaplayer():
    """Sidebar media player (mediaplayer_hooks.cc): a normal tab playing
    audible media shows the player; its play/pause, mute and 15 s seek drive
    that tab; a private window's media never shows it."""
    scratch, home = new_home()
    run = run_app("mediaplayer", {"BIRCH_TEST": "mediaplayer"}, 180, home=home, scratch=scratch)
    ev = check_lines(run) + grep(run, "mediaplayer:", 30)
    ev.append(f"exit={run['exit']} clean={run['clean_exit']}")
    record("sidebar media player (show, play/pause, mute, seek, select tab, private none)",
           "PASS" if passed(run) else "FAIL", ev)


def test_find():
    """Find on page (find_hooks.cc, cx-peek-split-library): Ctrl+F opens a
    bar centred along the bottom of the page, Chromium's own search counts
    and steps (case-insensitive, wrapping), Enter / F3 / Ctrl+G and the
    Shift forms step, a query full of quotes and backticks stays data, Esc and
    Done give the keyboard back, another address or tab or a split coming
    apart closes it, the bar follows the focused split pane, and private,
    mini and pop-up windows have their own. From outside, after Aureo quit:
    the typed queries are nowhere in the scratch folder."""
    scratch, home = new_home()
    shot = os.path.join(A.out, f"find-{A.platform}.png")
    run = run_app("find", {"BIRCH_TEST": "find"}, 360, home=home, scratch=scratch,
                  marker="find: shot split", during=lambda _p: screenshot(shot))
    hits, files = scan(scratch, ["xqzmarkerfind", "xqzprivatefind"])
    ev = check_lines(run) + grep(run, "find:", 12)
    ev.append(f"files holding a typed query after quit: {len(hits)} {hits[:6]} (of {files} scanned)")
    ev.append(f"exit={run['exit']} clean={run['clean_exit']}")
    record("find on page (counts, next/previous wrap, case, no match, data not script, Esc, "
           "navigation, tab, split follow, private/mini/pop-up bars, nothing saved)",
           "PASS" if passed(run) and not hits and files > 0 else "FAIL", ev)


def test_import():
    """Import from Another Browser (import_hooks.cc, cx-peek-split-library):
    the card is driven through its own DOM handlers on synthetic fixtures
    (tests/fixtures/import: an Arc StorableSidebar.json, a Chromium config
    folder with two profiles, a bookmarks HTML). The picked file comes from
    BIRCH_IMPORT_PICK (one path per dialog, test runs only), the installed
    browsers from BIRCH_IMPORT_ROOT. From outside, after Aureo quit: state.json
    holds the imported spaces, folders, split, favorites exactly once, and the
    log holds counts only (no fixture title, address or path)."""
    fx = os.path.abspath(os.path.join(FIXTURES, "import"))
    arc = os.path.join(fx, "StorableSidebar.json")
    html = os.path.join(fx, "bookmarks.html")
    pick = "|".join(["", arc, arc, html, html, arc, os.path.join(fx, "no-such-file.json")])
    scratch, home = new_home()
    shot = os.path.join(A.out, f"import-{A.platform}.png")
    run = run_app("import", {"BIRCH_TEST": "import", "BIRCH_IMPORT_ROOT": os.path.join(fx, "config"),
                             "BIRCH_IMPORT_PICK": pick}, 300, home=home, scratch=scratch,
                  marker="import: shot choose", during=lambda _p: screenshot(shot))
    ev = check_lines(run) + grep(run, "import:", 14)
    state = {}
    try:
        with open(os.path.join(home, "state.json"), encoding="utf-8") as f:
            state = json.load(f)
    except (OSError, ValueError):
        pass
    names = [s.get("name") for s in state.get("spaces", [])]
    favs = [f.get("url") for f in state.get("favorites", [])]

    def urls(items):
        out = []
        for i in items:
            if i.get("url"):
                out.append(i["url"])
            out += urls(i.get("children", []))
        return out
    all_urls = []
    for s in state.get("spaces", []):
        if s.get("name") in ("Work Stuff", "Play", "Google Chrome", "Imported Bookmarks"):
            all_urls += urls(s.get("pinned", [])) + urls(s.get("today", []))
    hostile = [u for u in all_urls if not u.startswith(("http://", "https://"))]
    once = len(all_urls) == len(set(all_urls)) + 1  # work.example/a is in two spaces
    # Everything the app logs except the check lines (which name the fixtures on purpose).
    log_text = "\n".join(l for l in run["lines"] if " expected=" not in l)
    leaks = [w for w in ("work.example", "docs.example", "Work Stuff", "Recipes", "news.example",
                         "p1.example", "StorableSidebar", "bookmarks.html", "fav.example", "travel.example")
             if w in log_text]
    ev.append(f"spaces in state.json after quit: {names}; favorites {len(favs)}; imported pages {len(all_urls)}; "
              f"not http(s): {len(hostile)}; each page once per space: {once}; fixture words in the log: {leaks}")
    ok = (passed(run) and names.count("Work Stuff") == 1 and names.count("Google Chrome") == 1 and
          names.count("Play") == 1 and names.count("Imported Bookmarks") == 1 and len(favs) == 2 and
          len(set(favs)) == 2 and not hostile and once and not leaks)
    ev.append(f"exit={run['exit']} clean={run['clean_exit']}")
    record("import from another browser (Arc, Chromium profiles, bookmarks HTML; twice adds nothing; "
           "errors; private window; counts only in the log)", "PASS" if ok else "FAIL", ev)


def test_settings():
    """The Settings window (settings_hooks.cc, cx-peek-split-library): the
    page is driven through its own DOM handlers. From outside: after Aureo
    quit, settings.json is a strict file holding exactly the existing fields,
    keybindings.json holds the remap, the fixture server saw the plain http
    page on the upgradable name only while HTTPS-first was off, and a second
    launch in a fresh profile holding the copied settings.json and
    keybindings.json (BIRCH_SETTINGS_PHASE=relaunch) still has every value,
    applied at launch and shown by the page. Empty cache on quit ran in both.
    Redesign (cx-settings-redesign): zoom.json holds no site after Reset All
    (and never the private window's), the default page zoom and minimum font
    size are saved and applied at the relaunch, and every page is captured in
    light and dark (settings-<page>-<light|dark>-<os>.png) plus the search."""
    before = len(server_requests())
    scratch, home = new_home()
    shot = os.path.join(A.out, f"settings-{A.platform}.png")
    shot2 = os.path.join(A.out, f"settings-shortcuts-{A.platform}.png")
    log = os.path.join(scratch, "app.log")
    pages = ["general", "blocking", "privacy", "websites", "tabs", "sidebar", "memory", "extensions", "shortcuts", "updates", "search"]
    wanted = ["websitedata"] + [f"{p}-{look}" for look in ("light", "dark") for p in pages]

    def take_shots():
        for name in wanted:
            deadline = time.time() + 600
            while time.time() < deadline:
                if os.path.exists(log) and f"settings: shot {name}" in open(log, encoding="utf-8", errors="replace").read():
                    time.sleep(0.6)
                    screenshot(os.path.join(A.out, f"settings-{name}-{A.platform}.png"))
                    break
                time.sleep(0.2)

    import threading
    threading.Thread(target=take_shots, daemon=True).start()
    run = run_app("settings", {"BIRCH_TEST": "settings", "BIRCH_HOSTMAP": "siteb.example"},
                  600, home=home, scratch=scratch,
                  marker="settings: shot shortcuts", during=lambda _p: screenshot(shot2))
    reqs = server_requests()[before:]
    host = "nohttps.birch-fixture.example.com"
    plain = [r["path"] for r in reqs if r["host"] == host and r["scheme"] == "http"
             and r["path"].endswith(".html")]
    ev = check_lines(run) + grep(run, "settings:", 12)
    saved, keys, fields, zooms = {}, {}, set(), None
    try:
        with open(os.path.join(home, "settings.json"), encoding="utf-8") as f:
            saved = json.load(f)
    except (OSError, ValueError):
        pass
    try:
        with open(os.path.join(home, "keybindings.json"), encoding="utf-8") as f:
            keys = json.load(f)
    except (OSError, ValueError):
        pass
    try:
        with open(os.path.join(home, "zoom.json"), encoding="utf-8") as f:
            zooms = json.load(f)
    except (OSError, ValueError):
        pass
    with open(os.path.join(HERE, "..", "..", "core", "settings.h"), encoding="utf-8") as f:
        fields = set(re.findall(r"^\s*X\(\w+,\s*(\w+),", f.read(), re.M))
    values_ok = (saved.get("httpsFirst") is False and saved.get("stripTrackingParameters") is False and
                 saved.get("blockCookieNotices") is True and saved.get("searchSuggestions") is True and
                 saved.get("externalLinksOpenInMiniWindow") is False and
                 saved.get("sleepTabsAfterMinutes") == 30 and saved.get("archiveAfterHours") == 168 and
                 saved.get("removeHistoryAfterDays") == 30 and saved.get("emptyCacheOnQuit") is True and
                 saved.get("controlTabUsesRecency") is False and
                 saved.get("searchEngineName") == "search.birch.test" and
                 saved.get("defaultPageZoom") == 1.1 and saved.get("minimumFontSize") == 12 and
                 "example.org" in saved.get("peekExcludedSites", []) and "google" not in saved.get("peekExcludedSites", []) and
                 saved.get("peekLinksFromAllTabs") is True and
                 saved.get("searchEngineURL") == "https://search.birch.test/find?q=%s" and
                 saved.get("sidebarHideDelay") == 0.5 and saved.get("sidebarHoverEdgeWidth") == 20 and
                 saved.get("sidebarHoverWhenInactive") is False and
                 saved.get("blockingDisabledSites") == [])
    same_fields = set(saved) == fields
    keys_ok = keys.get("ctrl+shift+j") == "tab.new" and keys.get("ctrl+t") is None and "ctrl+t" in keys
    cache1 = "app: cache emptied before quitting" in run["lines"]
    zooms_ok = zooms == {}
    ev.append(f"zoom.json after quit (Reset All, then only a private window zoomed): {zooms}")
    ev.append(f"settings.json after quit: values ok={values_ok}, same fields as core/settings.h={same_fields}; "
              f"keybindings.json: {keys}; plain http requests to {host}: {plain} (expected ['/page2.html'])")
    # A second launch: a fresh profile with the two files copied.
    scratch2, home2 = new_home()
    for name in ("settings.json", "keybindings.json"):
        if os.path.exists(os.path.join(home, name)):
            shutil.copy(os.path.join(home, name), os.path.join(home2, name))
    run2 = run_app("settings-relaunch", {"BIRCH_TEST": "settings", "BIRCH_SETTINGS_PHASE": "relaunch"}, 300,
                   home=home2, scratch=scratch2, marker="settings: shot relaunch",
                   during=lambda _p: screenshot(shot))
    cache2 = "app: cache emptied before quitting" in run2["lines"]
    ev += check_lines(run2) + [f"relaunch: exit={run2['exit']} clean={run2['clean_exit']}; empty cache on quit ran in both: {cache1} {cache2}"]
    shots = [n for n in wanted if os.path.exists(os.path.join(A.out, f"settings-{n}-{A.platform}.png"))]
    ev.append(f"page screenshots: {len(shots)}/{len(wanted)}")
    ok = (passed(run) and passed(run2) and values_ok and same_fields and keys_ok and zooms_ok and plain == ["/page2.html"]
          and cache1 and cache2 and run["clean_exit"] and run2["clean_exit"])
    record("Settings window (the Mac's ten pages and search driven through the page; default zoom, Ctrl+0, "
           "Reset All, minimum font size; remap, conflicts, reset; invalid values; private window; saved and "
           "applied again after a relaunch)", "PASS" if ok else "FAIL", ev)


def motion_lint():
    """Static half of the motion test: no ad-hoc duration or curve in any UI
    page (only the shared tokens and helpers move things), every endless loop
    stops with Reduce Motion, and every card goes through BirchMotion.
    Returns (problems, files)."""
    web = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "ui", "web")
    problems, files = [], 0
    for folder, _, names in os.walk(web):
        for name in sorted(names):
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, web).replace(os.sep, "/")
            if not name.endswith((".css", ".js")) or rel.startswith("shared/motion."):
                continue
            files += 1
            text = open(path, encoding="utf-8").read()
            if name.endswith(".css"):
                for m in re.finditer(r"(transition|animation)[a-z-]*\s*:([^;]*);", text):
                    for d in re.findall(r"(?<![\w.-])(\d*\.?\d+m?s)\b", m.group(2)):
                        problems.append(f"{rel}: ad-hoc duration {d} in '{m.group(0)[:60]}'")
                    if re.search(r"cubic-bezier|\bease\b|ease-in|ease-out|linear", re.sub(r"var\([^)]*\)", "", m.group(2))) and \
                            "infinite" not in m.group(2):
                        problems.append(f"{rel}: own easing in '{m.group(0)[:60]}'")
                if "infinite" in text and "prefers-reduced-motion" not in text:
                    problems.append(f"{rel}: an endless animation without a Reduce Motion rule")
            else:
                for n, line in enumerate(text.splitlines(), 1):
                    if re.search(r"(?<!BirchMotion)\.animate\(", line) and "BirchMotion" not in line:
                        problems.append(f"{rel}:{n}: element.animate() outside the shared helper")
                    if re.search(r"\.style\.(transition|animation)", line):
                        problems.append(f"{rel}:{n}: inline transition/animation")
    must = {"sidebar/asks.js": ["BirchMotion.enter", "BirchMotion.leave"],
            "sidebar/cleardata.js": ["BirchMotion.enter", "BirchMotion.leave"],
            "sidebar/sitecontrols.js": ["BirchMotion.enter"], "sidebar/update.js": ["BirchMotion.enter"],
            "sidebar/library.js": ["BirchMotion.enter", "BirchMotion.leave", "BirchMotion.rows"],
            "sidebar/sidebar.js": ["BirchMotion.rows", "BirchMotion.release"],
            "sidebar/split.js": ["BirchMotion.enter", "BirchMotion.fadeOut"],
            "commandbar/commandbar.js": ["BirchMotion.enter", "BirchMotion.rows", "BirchMotion.fadeIn"],
            "find/find.js": ["BirchMotion.animate"], "import/import.js": ["BirchMotion.animate"],
            "settings/settings.js": ["BirchMotion.enter", "BirchMotion.animate"], "peek/peek.js": ["BirchMotion.enter", "BirchMotion.leave"]}
    for rel, needles in must.items():
        text = open(os.path.join(web, rel), encoding="utf-8").read()
        for needle in needles:
            if needle not in text:
                problems.append(f"{rel}: does not use {needle}")
    # The numbers in motion.css, motion.js and ui/motion.h are one set.
    css = open(os.path.join(web, "shared", "motion.css"), encoding="utf-8").read()
    js = open(os.path.join(web, "shared", "motion.js"), encoding="utf-8").read()
    native = open(os.path.join(web, "..", "motion.h"), encoding="utf-8").read()
    for token, ms in (("move-settle", 220), ("move-leave", 140), ("move-glide", 180),
                      ("fade-in", 140), ("fade-out", 120), ("fade-glide", 160)):
        if not re.search(rf"--{token}:\s*{ms}ms", css):
            problems.append(f"motion.css: --{token} is not {ms}ms")
    for key, ms in (("settle", 220), ("leave", 140), ("glide", 180)):
        if not re.search(rf"{key}:\s*{ms}\b", js):
            problems.append(f"motion.js: {key} is not {ms}")
    for const, ms in (("kMoveSettleMs", 220), ("kMoveLeaveMs", 140), ("kMoveGlideMs", 180),
                      ("kFadeInMs", 140), ("kFadeOutMs", 120)):
        if not re.search(rf"{const}\s*=\s*{ms};", native):
            problems.append(f"ui/motion.h: {const} is not {ms}")
    return problems, files


def ui_lint():
    """Static design lint of the HTML UI (Wave 3b): colour literals only in
    shared/base.css; font sizes and radii from the token scales; no text-glyph
    icons in HTML/JS (icons come from shared/icons.svg); every icon sprite
    symbol referenced exists. Returns (problems, files)."""
    web = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "ui", "web")
    glyphs = "\u00d7\u2212\u25a1\u22ef\u25eb\u25c8\u2315\u2197\u203a\u2302\u2022\u2715\u2716\u2630"
    colour = re.compile(r"#[0-9a-fA-F]{3,8}\b|\brgba?\(|\bhsla?\(|\b(?:white|black)\b(?!-)")
    problems, files = [], 0
    sprite = open(os.path.join(web, "shared", "icons.svg"), encoding="utf-8").read()
    symbols = set(re.findall(r'<symbol id="([^"]+)"', sprite))
    for folder, _, names in os.walk(web):
        for name in sorted(names):
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, web).replace(os.sep, "/")
            if not name.endswith((".css", ".js", ".html")):
                continue
            files += 1
            text = open(path, encoding="utf-8").read()
            if name.endswith(".css"):
                if rel == "shared/base.css":
                    continue
                code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
                for m in colour.finditer(code):
                    problems.append(f"{rel}: colour literal {m.group(0)}")
                for m in re.finditer(r"font-size:\s*([^;}]+)", code):
                    if not re.fullmatch(r"var\(--font-(xs|detail|sm|md|lg|xl|2xl)\)|inherit|0", m.group(1).strip()):
                        problems.append(f"{rel}: font-size {m.group(1).strip()} is not a token")
                for m in re.finditer(r"border-radius:\s*([^;}]+)", code):
                    for v in m.group(1).split():
                        if not re.fullmatch(r"var\(--radius-(xs|sm|md|lg|xl|pill|space|row|key|tile)\)|0|50%|999px|inherit", v):
                            problems.append(f"{rel}: border-radius {v} is not a token")
            else:
                for ch in glyphs:
                    if ch in text or "&times;" in text:
                        problems.append(f"{rel}: text-glyph icon {ch!r} (use shared/icons.svg)")
                        break
                if rel != "shared/icons.js":
                    for sym in re.findall(r'icons\.svg#([a-z0-9-]+)', text):
                        if sym not in symbols:
                            problems.append(f"{rel}: icon '{sym}' is not in shared/icons.svg")
    return problems, files


def contrast_lint():
    """Text contrast (WCAG AA, 4.5:1) of the shared/base.css label tokens: the
    sidebar's on every preset theme's gradient (the maths of core/theme.cc,
    without grain), the overlays' on their surface, plain, hovered and chosen.
    Returns (problems, checks)."""
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
    css = open(os.path.join(root, "ui", "web", "shared", "base.css"), encoding="utf-8").read()
    model = open(os.path.join(root, "core", "model.cc"), encoding="utf-8").read()
    light_css, dark_css = css.split(":root.dark,", 1)

    def token(name, dark):
        found = re.search(rf"{name}: ([^;]+);", dark_css if dark else light_css).group(1)
        if found.startswith("#"):
            return [int(found[i:i + 2], 16) / 255 for i in (1, 3, 5)], 1.0
        r, g, b, a = (float(v) for v in re.findall(r"[\d.]+", found))
        return [r / 255, g / 255, b / 255], a

    def linear(v):
        return v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4

    def encode(v):
        v = min(1, max(0, v))
        return 12.92 * v if v <= .0031308 else 1.055 * v ** (1 / 2.4) - .055

    def over(colour, under):
        rgb, a = colour
        return [c * a + u * (1 - a) for c, u in zip(rgb, under)]

    def ratio(a, b):
        la, lb = (.2126 * linear(c[0]) + .7152 * linear(c[1]) + .0722 * linear(c[2]) for c in (a, b))
        return (max(la, lb) + .05) / (min(la, lb) + .05)

    def lab(c):
        r, g, b = map(linear, c)
        l, m, s = (x ** (1 / 3) for x in (.4122214708 * r + .5363325363 * g + .0514459929 * b,
                                          .2119034982 * r + .6806995451 * g + .1073969566 * b,
                                          .0883024619 * r + .2817188376 * g + .6299787005 * b))
        return [.2104542553 * l + .7936177850 * m - .0040720468 * s,
                1.9779984951 * l - 2.4285922050 * m + .4505937099 * s,
                .0259040371 * l + .7827717662 * m - .8086757660 * s]

    def rgb(v):
        bright, a, b = min(1, max(0, v[0])), v[1], v[2]
        for _ in range(25):
            l, m, s = ((bright + p * a + q * b) ** 3 for p, q in (
                (.3963377774, .2158037573), (-.1055613458, -.0638541728), (-.0894841775, -1.2914855480)))
            c = [4.0767416621 * l - 3.3077115913 * m + .2309699292 * s,
                 -1.2684380046 * l + 2.6097574011 * m - .3413193965 * s,
                 -.0041960863 * l - .7034186147 * m + 1.7076147010 * s]
            if all(-.0005 <= x <= 1.0005 for x in c):
                break
            a, b = a * .92, b * .92
        return [encode(x) for x in c]

    def mix(p, q, t):
        return [x + (y - x) * t for x, y in zip(p, q)]

    def stops(colours, intensity, dark):
        base, labs = lab([.12, .12, .14]) if dark else [1, 0, 0], []
        for colour in colours:
            v = lab([int(colour[i:i + 2], 16) / 255 for i in (1, 3, 5)])
            chroma = math.hypot(v[1], v[2])
            soft = .15 * math.tanh(chroma / .15) * .9 / chroma if chroma > .0001 else 1
            v = [min(v[0], .3 + .2 * v[0]) if dark else v[0], v[1] * soft, v[2] * soft]
            labs.append(mix(base, v, intensity))
        if len(labs) == 1:
            (bright, a, b), = labs
            labs = [[min(1, bright + .025), a, b], [max(0, bright - .025), a, b]]
        return [rgb(mix(labs[0], labs[1], .5 * f + .5 * f * f * (3 - 2 * f))) for f in (k / 15 for k in range(16))]

    problems, checks = [], 0

    def need(what, text, under):
        nonlocal checks
        checks += 1
        got = ratio(over(text, under), under)
        if got < 4.5:
            problems.append(f"{what}: {got:.2f}:1")

    presets = re.findall(r"t\(\{([^}]+)\}, \d+, ([\d.]+)", model.split("Theme::Presets()", 1)[1].split("return kPresets", 1)[0])
    if len(presets) != 10:
        problems.append(f"read {len(presets)} preset themes, not 10")
    for number, (colours, intensity) in enumerate(presets):
        for system_dark in (False, True):
            ground = stops(re.findall(r"#\w{6}", colours), float(intensity), system_dark)
            mean = sum(.2126 * c[0] + .7152 * c[1] + .0722 * c[2] for c in ground) / 16
            dark = mean < .55  # sidebar.js applyColours
            for name in ("--side-soft", "--side-faint"):
                for c in ground:
                    need(f"{name} on preset {number} {'dark' if system_dark else 'light'}", token(name, dark), c)
    for dark in (False, True):
        surface = token("--surface", dark)[0]
        for name in ("--text-soft", "--text-faint"):
            for state in (None, "--hover", "--chosen"):
                need(f"{name} on --surface {state or ''} dark={dark}", token(name, dark),
                     over(token(state, dark), surface) if state else surface)
        need(f"--warning-text dark={dark}", token("--warning-text", dark), token("--warning-fill", dark)[0])
        # The site panel (its blocked card is the accent at 12 %) and the toast.
        # The sidebar page's --text-soft is --side-soft.
        accent, control = token("--accent", dark)[0], token("--control", dark)
        card = over((accent, .12), surface)
        for name in ("--text", "--side-soft"):
            for where, ground in (("panel", surface), ("blocked card", card)):
                need(f"{name} on the site {where} dark={dark}", token(name, dark), ground)
        face = over(control, card)
        need(f"--text on a site panel button dark={dark}", token("--text", dark), face)
        need(f"--text on a hovered site panel button dark={dark}", token("--text", dark), over(token("--hover", dark), face))
        # The accent as a word, and under words.
        need(f"--accent-ink on --surface dark={dark}", token("--accent-ink", dark), surface)
        need(f"--accent-text on --accent-strong dark={dark}", token("--accent-text", dark), token("--accent-strong", dark)[0])
        need(f"--set-faint dark={dark}", token("--set-faint", dark), token("--set-sidebar", dark)[0])
    # Those pairs hold only while the pages use them.
    web = os.path.join(root, "ui", "web")
    for rel, selector, wanted in (("sidebar/sitepanel.css", ".site-panel", "background: var(--surface);"),
                                  ("sidebar/sidebar.css", "#toast", "background: var(--surface);"),
                                  ("sidebar/sitepanel.css", ".sp-btn", "background: var(--control);")):
        rules = re.findall(rf"^{re.escape(selector)} \{{(.*?)\}}", open(os.path.join(web, rel), encoding="utf-8").read(), re.S | re.M)
        checks += 1
        if not any(wanted in rule for rule in rules):
            problems.append(f"{rel}: {selector} is not {wanted}")
    for folder, _, names in os.walk(web):
        for name in names:
            if not name.endswith(".css") or name == "base.css":
                continue
            css = open(os.path.join(folder, name), encoding="utf-8").read()
            for selector, rule in re.findall(r"([^{}]+)\{([^{}]*)\}", re.sub(r"/\*.*?\*/", "", css, flags=re.S)):
                checks += 1
                if re.search(r"(?<![\w-])color: var\(--accent\)", rule) or (
                        "color: var(--accent-text)" in rule and "background: var(--accent);" in rule):
                    problems.append(f"{name}: {selector.strip()} puts text on or in --accent (use --accent-strong / --accent-ink)")
    return problems, checks


def test_motion():
    """Motion (motion_hooks.cc, cx-peek-split-library): every animated piece
    uses the shared curves and durations (computed transition and animation
    timing read through DevTools on the sidebar, command bar, find bar, Peek
    strip and split divider), Reduce Motion drops movement and keeps fades,
    the command bar's top edge stays put while its height glides, typing
    during an animation lands, Peek opens rounded and scales in; plus a
    static lint of every page. Screenshots of the bar, the find bar, Peek
    and the split, of Ctrl+S, a closing tab and a space's colours are taken
    while the animations are held mid-way."""
    scratch, home = new_home()
    log = os.path.join(scratch, "app.log")
    shots = {m: os.path.join(A.out, f"motion-{m}-{A.platform}.png") for m in ("glide", "rows", "colours", "bar", "find", "peek", "settled", "split")}

    def take_shots():
        import threading  # noqa: F401
        for m, path in shots.items():
            deadline = time.time() + 200
            while time.time() < deadline:
                if os.path.exists(log) and f"motion: shot {m}" in open(log, encoding="utf-8", errors="replace").read():
                    time.sleep(1.2)
                    screenshot(path)
                    break
                time.sleep(0.2)

    import threading
    threading.Thread(target=take_shots, daemon=True).start()
    run = run_app("motion", {"BIRCH_TEST": "motion", "BIRCH_PERSIST": "1",
                             "BIRCH_HOSTMAP": "motiona.example,motionb.example"}, 360,
                  home=home, scratch=scratch)
    problems, files = motion_lint()
    design, design_files = ui_lint()
    contrast, contrast_checks = contrast_lint()
    problems += design + contrast
    ev = check_lines(run) + grep(run, "motion:", 14)
    ev.append(f"lint: {files} motion + {design_files} design UI files, {contrast_checks} contrast checks, {len(problems)} problems {problems[:20]}")
    ev.append(f"screenshots: {[os.path.basename(p) for p in shots.values() if os.path.exists(p)]}")
    ev.append(f"exit={run['exit']} clean={run['clean_exit']}")
    record("motion (shared curves and durations, Reduce Motion, command bar spring, typing during animation, "
           "Peek rounded and scaling, split grip, lint)",
           "PASS" if passed(run) and not problems and all(os.path.exists(p) for p in shots.values()) else "FAIL", ev)


def test_memory():
    """Free Up Memory and Linux memory pressure (memory_hooks.cc): the
    sidebar's Free Up Memory sleeps every tab not on screen (visible split
    panes, a media page, Peek stay; another window is covered) and says how
    many; the pressure-stall file (here a scratch file the scenario rewrites)
    drives the warning and critical sleep policies, on Linux only: Aureo has
    no pressure source on Windows (BUGS.md)."""
    scratch, home = new_home()
    pressure = os.path.join(scratch, "pressure.txt")
    with open(pressure, "w") as f:
        f.write("some avg10=0.00 avg60=0.00 avg300=0.00 total=0\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n")
    run = run_app("memory", {"BIRCH_TEST": "memory", "BIRCH_PRESSURE_FILE": pressure}, 360,
                  home=home, scratch=scratch)
    record("Free Up Memory (background tabs sleep, visible/media/Peek stay, toast)"
           + (" and Linux memory pressure" if A.platform == "linux" else "; memory pressure is Linux only, not run"),
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "memory:", 12) + [f"exit={run['exit']} clean={run['clean_exit']}"])


def test_split():
    """Split view (split_hooks.cc, prompt 8 part 3): a first run makes, uses
    and ends splits through the shortcuts, the command bar pick, the
    sidebar's menu actions, a divider page's drag and Peek's split button,
    ending in a stacked three-pane split with sizes; a second launch in a
    fresh profile holding only that run's state.json (fresh profile, copied
    state.json) finds the same split. Screenshots of the two- and three-pane
    states are taken while the scenario waits (CI shows the window)."""
    scratch, home = new_home()
    hostmap = "splita.example,splitb.example"
    log = os.path.join(scratch, "app.log")
    shots = [(os.path.join(A.out, f"split-two-{A.platform}.png"), "split: shot two panes"),
             (os.path.join(A.out, f"split-three-{A.platform}.png"), "split: shot three panes")]

    def take_shots():
        for path, marker in shots:
            deadline = time.time() + 150
            while time.time() < deadline:
                if os.path.exists(log) and marker in open(log, encoding="utf-8", errors="replace").read():
                    time.sleep(0.8)
                    screenshot(path)
                    break
                time.sleep(0.3)

    import threading
    threading.Thread(target=take_shots, daemon=True).start()
    run = run_app("split", {"BIRCH_TEST": "split", "BIRCH_HOSTMAP": hostmap}, 300,
                  home=home, scratch=scratch)
    record("split view: make, focus, dividers, shortcuts, pinned, Peek, save",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "split:", 40) +
           [f"screenshots: {[os.path.basename(p) for p, _ in shots if os.path.exists(p)]}",
            f"exit={run['exit']} clean={run['clean_exit']}"])
    state = os.path.join(run["home"], "state.json")
    if not os.path.exists(state):
        record("split view: restore after relaunch", "FAIL", "the split run left no state.json")
        return
    scratch2, home2 = new_home()
    shutil.copy(state, os.path.join(home2, "state.json"))
    run2 = run_app("splitrestore", {"BIRCH_TEST": "splitrestore"}, 120, home=home2, scratch=scratch2)
    record("split view: restore (fresh profile, copied state.json)",
           "PASS" if passed(run2) else "FAIL",
           check_lines(run2) + [f"exit={run2['exit']} clean={run2['clean_exit']}"])


def test_sitecontrols():
    """The sidebar's per-site blocking toggle and the Clear Browsing Data card
    with Forget This Site (sitecontrols_hooks.cc), clicked through the page's
    own buttons. Two launches: a private window, the normal window (uBlock
    Origin Lite follows the same choice) and the card; then a separate-login space, where the
    saved setting reaches Aureo's built-in list. From the server's side: the ad
    host was reached only while blocking was off for the page's own site (
    in the private window twice, the normal window once, the space once); never
    from another site or after turning it back on."""
    before = len(server_requests())
    hosts = ("ad.doubleclick.net", "www.google-analytics.com")
    mapped = ",".join(hosts) + ",siteb.example"
    run = run_app("sitecontrols", {"BIRCH_TEST": "sitecontrols", "BIRCH_PERSIST": "1",
                                   "BIRCH_HOSTMAP": mapped}, 240)
    mid = len(server_requests())
    lab = run_app("sitecontrols-lab", {"BIRCH_TEST": "sitecontrols_lab",
                                       "BIRCH_HOSTMAP": mapped}, 180)
    ubol = run_app("sitecontrols-ubol", {"BIRCH_TEST": "sitecontrols_ubol", "BIRCH_PERSIST": "1"}, 180)
    reqs = [r for r in server_requests()[before:] if r["host"] in hosts]
    first = [r for r in server_requests()[before:mid] if r["host"] in hosts]
    second = [r for r in server_requests()[mid:] if r["host"] in hosts]
    ok = (passed(run) and passed(lab) and passed(ubol) and len(first) == 3 and len(second) == 1
          and len(reqs) == 4 and all(r["host"] == hosts[0] for r in reqs))
    record("site controls: per-site blocking toggle, Clear Browsing Data card, Forget This Site",
           "PASS" if ok else "FAIL",
           check_lines(run) + check_lines(lab) + check_lines(ubol) + grep(run, "site controls:") +
           grep(lab, "site controls:") +
           [f"ad/tracker requests that reached the server: {len(first)} in the private/normal/card "
            f"launch, {len(second)} in the separate-login launch (expected 3 and 1, ad host only)"])


def test_asks():
    """Asking before another app opens, before a download nobody clicked for,
    and "Don't let this page show more dialogs" (asks_hooks.cc). Nothing is
    ever launched: the hook records "would open". The Downloads folder is
    inspected from outside."""
    scratch, home = new_home()
    downloads = os.path.join(scratch, "Downloads")
    run = run_app("asks", {"BIRCH_TEST": "asks", "BIRCH_DOWNLOADS": downloads},
                  300, home=home, scratch=scratch)
    files = sorted(os.listdir(downloads)) if os.path.isdir(downloads) else []
    record("asking: other apps, downloads nobody clicked for, repeated dialogs",
           "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "asks:", 80) +
           [f"files in the scratch Downloads folder at exit: {files}"])


def test_leave():
    """Closing without losing anything (leave_hooks.cc): unsaved changes,
    running downloads, pinned tabs, and the window left whole by Cancel."""
    scratch, home = new_home()
    run = run_app("leave", {"BIRCH_TEST": "leave", "BIRCH_DOWNLOADS": os.path.join(scratch, "Downloads")},
                  300, home=home, scratch=scratch)
    last = run_app("leave-last", {"BIRCH_TEST": "leave_last"}, 120)
    record("closing: unsaved changes and running downloads are asked about, Cancel leaves all as it was",
           "PASS" if passed(run) and passed(last) else "FAIL",
           check_lines(run) + check_lines(last) + grep(run, "window:", 20) + grep(last, "app:", 20))

    if (A.platform == "linux" and os.environ.get("BIRCH_TEST_WAYLAND") != "1"
            and shutil.which("xdotool")):
        test_leave_mini()


def test_multiwindow():
    """Tabs across windows, pages that close themselves, Clear and closing with
    a preview open (multiwindow_hooks.cc)."""
    names = ["multi_close", "multi_page", "multi_space", "multi_neighbour", "self_close",
             "clear_button", "small_things", "peek_quit", "peek_window"]
    ok, ev = True, []
    for name in names:
        scratch, home = new_home()
        run = run_app(name, {"BIRCH_TEST": name, "BIRCH_DOWNLOADS": os.path.join(scratch, "Downloads")},
                      120, home=home, scratch=scratch)
        # A close that hangs is ended by Aureo's own timer, which is no clean exit.
        good = passed(run) and run["clean_exit"]
        ok = ok and good
        ev += check_lines(run) + [f"{name}: clean exit: {run['clean_exit']}"]
    record("windows: one live page per tab, questions in the right window, pages that close themselves",
           "PASS" if ok else "FAIL", ev)


def test_new_page():
    """Forms and window.open('') into new tabs (multiwindow_hooks.cc), and what
    the server got of each form."""
    before = len(server_requests())
    scratch, home = new_home()
    file = os.path.join(scratch, "upload.txt")
    with open(file, "w") as f:
        f.write("file from the disk")
    run = run_app("new_page", {"BIRCH_TEST": "new_page", "BIRCH_FILE": file}, 180, home=home, scratch=scratch)
    forms = [r for r in server_requests()[before:] if r["path"] == "/form"]
    ev, ok = check_lines(run), passed(run)
    generic = {"sec-ch-ua-arch": '""', "sec-ch-ua-bitness": '""', "sec-ch-ua-platform-version": '""'}
    for n in range(1, 7):
        got = [r for r in forms if r["query"] == f"n={n}"]
        r = got[0] if len(got) == 1 else {}
        body = r.get("body", "")
        if n in (4, 5):  # multipart
            data = "caf\u00c3\u00a9 & 1" in body and ("file from the disk" in body) == (n == 5)
        else:
            data = body == "q=caf%C3%A9+%26+1"
        good = (r.get("method") == "POST" and data and r.get("site") == "same-origin"
                and r.get("origin", "").startswith("http://127.0.0.1:")
                and all(v == generic.get(k, v) for k, v in r["headers"].items()))
        ok = ok and good
        ev.append(f"form {n} reached the site once, as sent, from its page: "
                  f"{[(g['method'], g['origin'], g['site'], g['body'][:300]) for g in got]} -> {'PASS' if good else 'FAIL'}")
    unsent = [r for r in forms if r["query"] == "n=7"]
    ok = ok and not unsent
    ev.append(f"a form whose file would be lost never reached the site: {len(unsent)} -> {'FAIL' if unsent else 'PASS'}")
    record("new tabs: a form keeps its data, window.open('') gives a window, the identity is in place",
           "PASS" if ok else "FAIL", ev + grep(run, "nav: ", 20))


def test_site_storage():
    """Site storage kept by one run is cleared in the next, which learns the
    sites' names from site-origins.json (multiwindow_hooks.cc)."""
    scratch, home = new_home()
    env = {"BIRCH_PERSIST": "1"}
    first = run_app("store_first", {"BIRCH_TEST": "store_first", **env}, 90, home=home, scratch=scratch)
    control = run_app("store_control", {"BIRCH_TEST": "store_last", "BIRCH_CONTROL": "1", **env}, 90,
                      home=home, scratch=scratch)
    last = run_app("store_last", {"BIRCH_TEST": "store_last", **env}, 90, home=home, scratch=scratch)
    with open(os.path.join(home, "site-origins.json"), encoding="utf-8") as f:
        origins = json.load(f)
    clean = (set(origins) == {"normal"} and
             all(re.fullmatch(r"https?://[a-z0-9.-]+(:\d+)?", o) for o in origins["normal"]))
    record("Clear Browsing Data reaches site storage kept by an earlier run",
           "PASS" if passed(first) and passed(control) and passed(last) and clean else "FAIL",
           check_lines(first) + check_lines(control) + check_lines(last) + [f"site-origins.json: {origins}"])


def test_leave_mini():
    """A mini window has no card: Chromium's own dialog, answered by keys."""
    def answer(proc):
        for marker, key in (("hold: mini cancel", "Escape"), ("hold: mini leave", "Return")):
            if not wait_marker(proc, proc.birch_log, marker, timeout=60):
                return {"ok": False, "error": f"missing {marker}"}
            time.sleep(1.5)
            error = real_input("key", key)
            if error:
                return {"ok": False, "error": error}
        return {"ok": True}

    run = run_app("leave_mini", {"BIRCH_TEST": "leave_mini", "BIRCH_HOLD": "4"}, 120,
                  marker="hold: mini fullscreen", during=answer)
    record("a mini window asks before losing changes, and can be asked again after Cancel",
           "PASS" if passed(run) and (run["during"] or {}).get("ok") else "FAIL",
           check_lines(run) + [f"real keys: {run['during']}"])


def test_pagefull():
    run = run_app("pagefull", {"BIRCH_TEST": "pagefull"}, 180)
    record("page fullscreen fills the screen and gives it back", "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "page: fullscreen", 20))


def test_errorpage():
    run = run_app("errorpage", {"BIRCH_TEST": "errorpage"}, 180)
    record("error pages: address kept, Reload and Try Again, readable codes", "PASS" if passed(run) else "FAIL",
           check_lines(run) + grep(run, "load:", 20))


def test_pagemenu():
    scratch, home = new_home()
    run = run_app("pagemenu", {"BIRCH_TEST": "pagemenu",
                               "BIRCH_DOWNLOADS": os.path.join(scratch, "Downloads")},
                  180, home=home, scratch=scratch)
    record("right-click menu: link, image and search rows", "PASS" if passed(run) else "FAIL",
           check_lines(run))


def test_signin():
    """HTTP Basic sign-in on the card. The fixture's password must appear in
    no log and in no file of the profile."""
    run = run_app("signin", {"BIRCH_TEST": "signin", "BIRCH_PERSIST": "1"}, 180)
    found = []
    for root, _, names in os.walk(run["scratch"]):
        for name in names:
            with open(os.path.join(root, name), "rb") as f:
                if b"nest-fixture" in f.read():
                    found.append(os.path.relpath(os.path.join(root, name), run["scratch"]))
    record("website sign-in (HTTP Basic) on the card; the password is kept nowhere",
           "PASS" if passed(run) and not found else "FAIL",
           check_lines(run) + grep(run, "signin:", 20) + [f"files holding the password: {found}"])


def test_ime():
    run = run_app("ime", {"BIRCH_TEST": "ime"}, 120)
    record("Enter that belongs to an input method acts on nothing", "PASS" if passed(run) else "FAIL",
           check_lines(run))


def test_netlog():
    d = tempfile.mkdtemp(prefix="birch-netlog.")
    netlog = os.path.join(d, "netlog.json")
    run = run_app("netlog", {"BIRCH_TEST": "netlog", "BIRCH_PERSIST": "1",
                             "BIRCH_NETLOG": netlog, "BIRCH_HOLD": str(A.netlog_hold)},
                  A.netlog_hold + 150)
    if not os.path.exists(netlog):
        record("NetLog: only the fixture server contacted", "FAIL", "no NetLog written")
        return
    r = netlog_check.analyze(netlog)
    ev = [f"NetLog {os.path.getsize(netlog)} bytes, idle {A.netlog_hold} s after browsing",
          "hosts requested: " + ", ".join(r["requested"]),
          "addresses contacted: " + ", ".join(r["contacted"]),
          "route probes (no packet sent): " + (", ".join(r["route_probes"]) or "none"),
          "OS proxy auto-detect (wpad) lookup: " + ("yes" if r["wpad"] else "no"),
          "non-fixture requests/connections: " +
          (json.dumps(r["offenders"], sort_keys=True) if r["offenders"] else "none")]
    ok = passed(run, need_checks=False) and not r["offenders"]
    record("NetLog: only the fixture server contacted", "PASS" if ok else "FAIL", ev)
    shutil.copy(netlog, os.path.join(A.out, f"netlog-{A.platform}.json"))

    # Positive control: a deliberate lookup of a non-fixture host must be caught.
    d2 = tempfile.mkdtemp(prefix="birch-netlog.")
    control = os.path.join(d2, "netlog.json")
    crun = run_app("netlog-control", {"BIRCH_TEST": "netlogcontrol",
                                      "BIRCH_NETLOG": control}, 90)
    caught = False
    if os.path.exists(control):
        cr = netlog_check.analyze(control)
        caught = "control.example" in cr["offenders"]
    record("NetLog check catches a non-fixture host (positive control)",
           "PASS" if caught and crun["clean_exit"] else "FAIL",
           [f"control.example flagged: {caught}", f"exit={crun['exit']}"])


# ---- sandbox ------------------------------------------------------------------------------

def win_processes(app):
    ps = ("Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' } | "
          "Select-Object ProcessId,CommandLine | ConvertTo-Json -Compress"
          % app.replace("'", "''"))
    out = subprocess.run(["powershell", "-NoProfile", "-Command", ps],
                         capture_output=True, text=True).stdout.strip()
    data = json.loads(out) if out else []
    return data if isinstance(data, list) else [data]


def win_token(pid):
    import ctypes
    from ctypes import wintypes
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    adv = ctypes.WinDLL("advapi32", use_last_error=True)
    k32.OpenProcess.restype = wintypes.HANDLE
    adv.GetSidSubAuthorityCount.restype = ctypes.c_void_p
    adv.GetSidSubAuthority.restype = ctypes.c_void_p
    adv.GetSidSubAuthority.argtypes = [ctypes.c_void_p, wintypes.DWORD]
    adv.GetSidSubAuthorityCount.argtypes = [ctypes.c_void_p]
    info = {}
    h = k32.OpenProcess(0x1000, False, pid)
    if not h:
        return {"error": f"OpenProcess {ctypes.get_last_error()}"}
    in_job = wintypes.BOOL()
    if k32.IsProcessInJob(h, None, ctypes.byref(in_job)):
        info["job"] = bool(in_job.value)
    tok = wintypes.HANDLE()
    if not adv.OpenProcessToken(h, 0x0008, ctypes.byref(tok)):
        k32.CloseHandle(h)
        info["token"] = "unreadable"
        return info

    def query(cls):
        size = wintypes.DWORD()
        adv.GetTokenInformation(tok, cls, None, 0, ctypes.byref(size))
        buf = ctypes.create_string_buffer(max(size.value, 4))
        if not adv.GetTokenInformation(tok, cls, buf, size, ctypes.byref(size)):
            return None
        return buf

    buf = query(25)  # TokenIntegrityLevel
    if buf is not None:
        psid = ctypes.cast(buf, ctypes.POINTER(ctypes.c_void_p))[0]
        count = ctypes.cast(adv.GetSidSubAuthorityCount(psid), ctypes.POINTER(ctypes.c_ubyte))[0]
        rid = ctypes.cast(adv.GetSidSubAuthority(psid, count - 1),
                          ctypes.POINTER(ctypes.c_ulong))[0]
        info["integrity"] = {0: "untrusted", 0x1000: "low", 0x2000: "medium",
                             0x3000: "high", 0x4000: "system"}.get(rid, hex(rid))
    buf = query(29)  # TokenIsAppContainer
    if buf is not None:
        info["appcontainer"] = bool(ctypes.cast(buf, ctypes.POINTER(ctypes.c_ulong))[0])
    info["restricted"] = bool(adv.IsTokenRestricted(tok))
    k32.CloseHandle(tok)
    k32.CloseHandle(h)
    return info


def ptype(cmd):
    m = re.search(r"--type=([\w-]+)", cmd or "")
    t = m.group(1) if m else "browser"
    s = re.search(r"--utility-sub-type=([\w.]+)", cmd or "")
    return t + (f"({s.group(1).split('.')[-1]})" if s else "")


def inspect_windows(app):
    rows = []
    for p in win_processes(app):
        cmd = p.get("CommandLine") or ""
        rows.append({"type": ptype(cmd), "pid": p["ProcessId"],
                     "disabling_switch": bool(re.search(
                         r"--(no-sandbox|disable-gpu-sandbox|no-zygote-sandbox|single-process)\b", cmd)),
                     **win_token(p["ProcessId"])})
    return rows


def session_of(pid):
    try:
        with open(f"/proc/{pid}/stat") as f:
            return int(f.read().rsplit(")", 1)[1].split()[3])
    except (OSError, ValueError, IndexError):
        return -1


def inspect_linux(proc):
    rows = []
    for pid in os.listdir("/proc"):
        if not pid.isdigit() or session_of(pid) != proc.pid:
            continue
        try:
            with open(f"/proc/{pid}/cmdline", "rb") as f:
                argv = f.read().split(b"\0")
        except OSError:
            continue
        if not argv or not argv[0]:
            continue
        cmd = " ".join(a.decode(errors="replace") for a in argv)
        seccomp = "?"
        try:
            with open(f"/proc/{pid}/status") as f:
                for line in f:
                    if line.startswith("Seccomp:"):
                        seccomp = line.split()[1]
        except OSError:
            pass
        rows.append({"type": ptype(cmd), "pid": int(pid), "seccomp": seccomp,
                     # Chromium's own unsandboxed helper zygote always carries
                     # --no-zygote-sandbox (it hosts the GPU and network
                     # processes, as in Chrome); only the switches a caller
                     # could pass to weaken the sandbox count here.
                     "disabling_switch": bool(re.search(
                         r"--(no-sandbox|disable-gpu-sandbox|disable-setuid-sandbox|single-process)\b", cmd))})
    return rows


def sandbox_verdict(rows):
    renderers = [r for r in rows if r["type"] == "renderer"]
    # The browser process's own command line is what the harness passed; what
    # matters is that no child process was started with such a switch.
    flagged = any(r["disabling_switch"] for r in rows if r["type"] != "browser")
    if A.platform == "windows":
        def confined(r):
            return r.get("integrity") in ("untrusted", "low") and (
                r.get("restricted") or r.get("appcontainer"))
        net = [r for r in rows if r["type"] == "utility(NetworkService)"]
        ok = (renderers and all(confined(r) for r in renderers) and not flagged
              and all(r.get("appcontainer") or r.get("integrity") in ("untrusted", "low")
                      for r in net))
    else:
        ok = renderers and all(r["seccomp"] == "2" for r in renderers) and not flagged
    return bool(ok), renderers


def test_handoff():
    """Single-instance URL hand-off, externalLinksOpenInMiniWindow, and URL
    handler registration (handoff_hooks.cc)."""
    desktop_path = os.path.join(HERE, "..", "..", "resources", "linux-test", "birch-chromium-test.desktop")
    desktop_text = open(desktop_path, encoding="utf-8").read()
    desktop_ok = ("Exec=/usr/bin/birch-chromium-test %u" in desktop_text and
                  "x-scheme-handler/http" in desktop_text and
                  "x-scheme-handler/https" in desktop_text)
    if A.platform == "linux" and shutil.which("desktop-file-validate"):
        val = subprocess.run(["desktop-file-validate", desktop_path],
                             capture_output=True, text=True)
        desktop_ok = desktop_ok and val.returncode == 0

    scratch, home = new_home()
    first = f"http://handoff-a.birch.test:{PORTS['http']}/page1.html"
    second = f"http://handoff-b.birch.test:{PORTS['http']}/page2.html"
    third = f"http://handoff-c.birch.test:{PORTS['http']}/page1.html"

    def launch_url(url, tag):
        env = dict(os.environ)
        env.update({"BIRCH_HOME": home, "BIRCH_LOG": os.path.join(scratch, f"{tag}.log"),
                    "BIRCH_SHOW": "1", "BIRCH_HTTP_PORT": str(PORTS["http"]),
                    "BIRCH_HTTPS_PORT": str(PORTS["https"]), "BIRCH_TEST": "handoff"})
        try:
            r = subprocess.run([A.app, url], env=env, cwd=scratch, timeout=60,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                               **({"start_new_session": True} if os.name != "nt" else {}))
            return r.returncode
        except subprocess.TimeoutExpired:
            return "timeout"

    def drive_handoffs(proc):
        rc2 = launch_url(second, "second")
        rc3 = None
        if wait_marker(proc, proc.birch_log, "handoff: ready for tab launch", timeout=60):
            rc3 = launch_url(third, "third")
        if wait_marker(proc, proc.birch_log, "handoff: ready for file launch", timeout=60):
            launch_url(pathlib.Path(folder, "secret.txt").as_uri(), "text")
            launch_url(page, "file")
        return {"second": rc2, "third": rc3}

    # A name with a space, as the file manager passes it (%20).
    folder = os.path.join(scratch, "my files")
    os.makedirs(folder)
    with open(os.path.join(folder, "secret.txt"), "w") as f:
        f.write("secret")
    with open(os.path.join(folder, "local page.html"), "w") as f:
        f.write("<!doctype html><title>local page</title><script>document.title += ' ran'</script>")
    page = pathlib.Path(folder, "local page.html").as_uri()

    run = run_app("handoff", {"BIRCH_TEST": "handoff", "BIRCH_FILE": page}, 240,
                  marker="handoff: ready for second launch", during=drive_handoffs,
                  args=[first], home=home, scratch=scratch)
    exits = run.get("during") or {}
    exits_ok = exits.get("second") in (0, 24) and exits.get("third") in (0, 24)
    ok = passed(run) and desktop_ok and exits_ok
    record("single-instance URL hand-off (mini window vs tab) and .desktop URL handler",
           "PASS" if ok else "FAIL",
           check_lines(run) + [f"desktop registration valid: {desktop_ok}",
                               f"handoff exits: {exits}",
                               f"exit={run['exit']} clean={run['clean_exit']}"])


def test_sandbox():
    inspect = (lambda _p: inspect_windows(A.app)) if A.platform == "windows" else inspect_linux
    # Launched WITH sandbox-disabling switches: Aureo must strip them (or
    # refuse to start) and every renderer must still be sandboxed.
    bad = ["--no-sandbox", "--disable-gpu-sandbox", "--single-process"]
    run = run_app("sandbox", {"BIRCH_TEST": "sandbox", "BIRCH_HOLD": "20"}, 160,
                  marker="sandbox: hold", during=inspect, args=bad)
    stripped = [line for line in run["lines"] if line.startswith("sandbox: removed forbidden switch")]
    refused = run["exit"] == 3 and any("refusing" in line for line in run["lines"])
    ev = [f"launched with {' '.join(bad)}: stripped={len(stripped)} refused={refused}"] + stripped
    if refused:
        run = run_app("sandbox-plain", {"BIRCH_TEST": "sandbox", "BIRCH_HOLD": "20"}, 160,
                      marker="sandbox: hold", during=inspect)
    rows = run["during"] or []
    ok, renderers = sandbox_verdict(rows)
    ev += [json.dumps(r, sort_keys=True) for r in rows]
    ev += grep(run, "sandboxpage", 40) + grep(run, "sandbox:")
    ev.append(f"renderers={len(renderers)} processes={len(rows)}")
    ok = ok and (refused or len(stripped) >= 2) and passed(run, need_checks=False)
    record("sandbox on for every renderer; disabling switches stripped",
           "PASS" if ok else "FAIL", ev)


# ---- the Windows zip, unpacked fresh (no build-time ACLs) ----------------------------------

def test_zip():
    if not A.zip or A.platform != "windows":
        return
    dest = tempfile.mkdtemp(prefix="birch-zip.")
    with zipfile.ZipFile(A.zip) as z:
        z.extractall(dest)
    exes = [os.path.join(d, f) for d, _, fs in os.walk(dest) for f in fs if f == "birch.exe"]
    if len(exes) != 1:
        record("Windows zip: unpacked and run", "FAIL", f"birch.exe found {len(exes)} times")
        return
    app = exes[0]
    sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
    import set_exe_icon  # noqa: E402
    icons = set_exe_icon.existing(app)
    groups = [n for t, n, _ in icons if t == set_exe_icon.RT_GROUP_ICON]
    shot = os.path.abspath(os.path.join(A.out, "zip-window-windows.png"))
    run = run_app("zip-smoke", {"BIRCH_TEST": "smoke", "BIRCH_HOLD": "4"}, 120, app=app,
                  marker="smoke: hold", during=lambda _p: screenshot(shot))
    acl = grep(run, "sandbox: app folder")
    ev = check_lines(run) + acl + [
        f"icon groups in birch.exe: {groups}",
        f"top-level files: {sorted(os.listdir(os.path.dirname(app)))[:40]}",
        f"exit={run['exit']} clean={run['clean_exit']}"]
    ok = passed(run) and groups == [1] and any(line.endswith("added") for line in acl)
    record("Windows zip: unpacked fresh, runs, loads pages, Aureo icon",
           "PASS" if ok else "FAIL", ev)


def test_regress():
    """The seven bugs fixed on cx-seven-fixes (regress_hooks.cc)."""
    scratch, home = new_home()
    downloads = os.path.join(scratch, "Downloads")
    run = run_app("regress", {"BIRCH_TEST": "regress", "BIRCH_DOWNLOADS": downloads},
                  240, home=home, scratch=scratch)
    files = {f: os.path.getsize(os.path.join(downloads, f))
             for f in (sorted(os.listdir(downloads)) if os.path.isdir(downloads) else [])}
    pairs = {f: size for f, size in files.items() if f.startswith(("same", "slow"))}
    wanted = {"same.bin": 1280, "same (1).bin": 1280, "slow.bin": 200000, "slow (1).bin": 200000}
    record("media sleep, crash reload, same-name downloads, last unpinned tab, focused window saved",
           "PASS" if passed(run) and pairs == wanted else "FAIL",
           check_lines(run) + grep(run, "regress: note") + grep(run, "crash:") + grep(run, "download: start")
           + [f"files: {files}", f"exit={run['exit']} clean={run['clean_exit']}"])
    os.remove(os.path.join(scratch, "app.log"))  # the next launch appends to it
    again = run_app("regressrestore", {"BIRCH_TEST": "regressrestore"}, 90, home=home, scratch=scratch)
    record("a relaunch gives the focus back to the window that had it",
           "PASS" if passed(again) else "FAIL", check_lines(again))

    scratch, home = new_home()
    with open(os.path.join(home, "history.json"), "w") as f:
        f.write('{"broken history": ')
    run = run_app("regresshistory", {"BIRCH_TEST": "regresshistory"}, 90, home=home, scratch=scratch)
    record("an unreadable history.json is kept aside until history is cleared",
           "PASS" if passed(run) else "FAIL", check_lines(run) + grep(run, "library:"))


def ci_animations(wanted=None):
    """Windows' "Animation effects" setting on GitHub's CI machine, where it
    is off: Chromium then reports Reduce Motion and the app rightly skips the
    movement that motion, downloadfx and sidebarlayout look at. Sets it to
    |wanted| (None: on) for this session only and returns what it was; None
    when nothing was changed. Never touches anyone's own computer. Reduce
    Motion itself is still tested: those checks ask for it by themselves."""
    if A.platform != "windows" or os.environ.get("GITHUB_ACTIONS") != "true":
        return None
    import ctypes
    from ctypes import wintypes as w
    call = ctypes.WinDLL("user32", use_last_error=True).SystemParametersInfoW
    call.argtypes, call.restype = (w.UINT, w.UINT, ctypes.c_void_p, w.UINT), w.BOOL
    get, put, tell = 0x1042, 0x1043, 0x0002  # client area animation; SPIF_SENDCHANGE, not saved
    before, after = w.BOOL(), w.BOOL()
    ok = call(get, 0, ctypes.byref(before), 0)
    ok = ok and call(put, 0, ctypes.c_void_p(1 if wanted is None else int(wanted)), tell)
    ok = ok and call(get, 0, ctypes.byref(after), 0)
    print(f"windows animations: were {bool(before.value)}, now {bool(after.value)}, ok={bool(ok)}", flush=True)
    return bool(before.value) if ok else None


def main():
    global A, WORK
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True)
    p.add_argument("--platform", required=True, choices=["windows", "linux"])
    p.add_argument("--out", required=True)
    p.add_argument("--only", default="")
    p.add_argument("--zip", default="")
    p.add_argument("--netlog-hold", type=int, default=75)
    A = p.parse_args()
    A.app = os.path.abspath(A.app)
    if A.platform == "linux" and os.environ.get("BIRCH_TEST_WAYLAND") != "1":
        # Chromium prefers Wayland whenever WAYLAND_DISPLAY is set, so a run
        # under xvfb-run from a Wayland desktop would show its windows on
        # the physical monitors. Keep every launch on the private X display.
        # BIRCH_TEST_WAYLAND=1 is for a private headless Wayland session.
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET"):
            os.environ.pop(key, None)
        os.environ["XDG_SESSION_TYPE"] = "x11"
    os.makedirs(A.out, exist_ok=True)
    WORK = tempfile.mkdtemp(prefix="birch-fixtures.")
    server = start_server(WORK)
    only = set(filter(None, A.only.split(",")))
    want = lambda n: not only or n in only  # noqa: E731
    animations = None
    try:
        animations = ci_animations()
        shell_run = test_shell() if want("shell") else None
        if want("restore") and shell_run:
            test_restore(shell_run)
        if want("channel"):
            test_channel()
        if want("updateui"):
            test_updateui()
        if want("updatehost"):
            test_updatehost()
        if want("sidebar") or want("sidebarrestore"):
            test_sidebar()
        if want("sidebarlayout"):
            test_sidebar_layout()
        if want("commandbar"):
            test_commandbar()
        if want("corrupt"):
            test_corrupt()
        if want("private"):
            test_private()
        if want("download"):
            test_download()
        if want("perm"):
            test_perm()
        if want("tls"):
            test_tls()
        if want("clientcert"):
            test_clientcert()
        if want("pagetools"):
            test_pagetools()
        if want("privacy"):
            test_privacy()
        if want("blocking"):
            test_blocking()
        if want("identity"):
            test_identity()
        if want("clear"):
            test_clear()
        if want("library"):
            test_library()
        if want("everyday"):
            test_everyday()
        if want("downloadfx"):
            test_downloadfx()
        if want("peek"):
            test_peek()
        if want("popup"):
            test_popup()
        if want("split"):
            test_split()
        if want("find"):
            test_find()
        if want("favicons"):
            test_favicons()
        if want("mediaplayer"):
            test_mediaplayer()
        if want("import"):
            test_import()
        if want("settings"):
            test_settings()
        if want("handoff"):
            test_handoff()
        if want("motion"):
            test_motion()
        if want("memory"):
            test_memory()
        if want("sitecontrols"):
            test_sitecontrols()
        if want("asks"):
            test_asks()
        if want("leave"):
            test_leave()
        if want("windows"):
            test_multiwindow()
        if want("newpage"):
            test_new_page()
        if want("sitestorage"):
            test_site_storage()
        if want("pagefull"):
            test_pagefull()
        if want("errorpage"):
            test_errorpage()
        if want("pagemenu"):
            test_pagemenu()
        if want("signin"):
            test_signin()
        if want("ime"):
            test_ime()
        if want("netlog"):
            test_netlog()
        if want("sandbox"):
            test_sandbox()
        if want("zip"):
            test_zip()
        if want("regress"):
            test_regress()
    finally:
        server.terminate()
        if animations is not None:
            ci_animations(animations)
    with open(os.path.join(A.out, "results.json"), "w") as f:
        json.dump(RESULTS, f, indent=1)
    with open(os.path.join(A.out, "summary.md"), "w", encoding="utf-8") as f:
        f.write(f"# Aureo (Chromium) app tests on {A.platform}\n\n")
        for name, r in RESULTS.items():
            f.write(f"## {name}: {r['status']}\n\n")
            for e in r["evidence"]:
                f.write(f"- `{e}`\n")
            f.write("\n")
    print("\nSUMMARY " + json.dumps({k: v["status"] for k, v in RESULTS.items()}))
    if REQUIRED_FAIL:
        print("required failures: " + ", ".join(REQUIRED_FAIL))
        sys.exit(1)


if __name__ == "__main__":
    main()
