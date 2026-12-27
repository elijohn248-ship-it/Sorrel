#!/usr/bin/env python3
"""Downloads and verifies the Chromium edition's pinned dependencies
(chromium/deps.json): CEF's minimal binary distribution, nlohmann/json,
uBlock Origin Lite (official Chromium build, unpacked unmodified) and
Chromium's own US English spelling dictionary.
A file whose size or checksum differs from the pin is deleted and the script
fails. Nothing here is committed to git (chromium/deps/ is ignored).

  python3 -I fetch_deps.py --dest <dir> [--platform windows64|linux64] [--json-only]

Writes <dir>/cef (the unpacked CEF distribution) and
<dir>/nlohmann/include/nlohmann/json.hpp (+ LICENSE.MIT) and <dir>/ubol
(the unpacked extension; <dir>/ubol/birch-pin.txt holds its checksum) and
<dir>/spelling (the dictionary and its licence text).
"""
import argparse
import base64
import hashlib
import json
import os
import shutil
import sys
import tarfile
import urllib.parse
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
DEPS = os.path.join(HERE, "..", "deps.json")
CEF_CDN = "https://cef-builds.spotifycdn.com/"


def download(url, path):
    req = urllib.request.Request(url, headers={"User-Agent": "birch-ci-fetch"})
    with urllib.request.urlopen(req, timeout=900) as r, open(path, "wb") as f:
        shutil.copyfileobj(r, f, 1 << 20)


def digest(path, algo):
    h = hashlib.new(algo)
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify(path, size, **sums):
    actual = os.path.getsize(path)
    if actual != size:
        os.remove(path)
        sys.exit(f"fetch: {os.path.basename(path)} size {actual} != pinned {size}")
    for algo, want in sums.items():
        got = digest(path, algo)
        if got != want:
            os.remove(path)
            sys.exit(f"fetch: {os.path.basename(path)} {algo} {got} != pinned {want}")
    print(f"fetch: verified {os.path.basename(path)} size={size} "
          + " ".join(f"{a}={w}" for a, w in sums.items()))


def fetch_json(deps, dest):
    pin = deps["nlohmann_json"]
    root = os.path.join(dest, "nlohmann")
    inc = os.path.join(root, "include", "nlohmann")
    os.makedirs(inc, exist_ok=True)
    for name, f in pin["files"].items():
        target = os.path.join(inc if name.endswith(".hpp") else root, name)
        if os.path.isfile(target):
            verify(target, f["size"], sha256=f["sha256"])  # cache: re-check
            continue
        tmp = target + ".download"
        download(f["url"], tmp)
        verify(tmp, f["size"], sha256=f["sha256"])
        os.replace(tmp, target)
    print(f"fetch: nlohmann/json {pin['version']} ready")


def fetch_cef(deps, dest, platform):
    cef = deps["cef"]["files"][platform]
    cef_root = os.path.join(dest, "cef")
    marker = os.path.join(cef_root, "birch-pin.txt")
    if os.path.isfile(marker) and open(marker).read().strip() == cef["sha256"]:
        print("fetch: cef already unpacked (cache)")
        return
    dl = os.path.join(dest, "downloads")
    os.makedirs(dl, exist_ok=True)
    arch = os.path.join(dl, cef["name"])
    if not os.path.exists(arch):
        download(CEF_CDN + urllib.parse.quote(cef["name"]), arch)
    verify(arch, cef["size"], sha1=cef["sha1"], sha256=cef["sha256"])
    tmp = os.path.join(dest, "cef.unpack")
    shutil.rmtree(tmp, ignore_errors=True)
    with tarfile.open(arch, "r:bz2") as t:
        t.extractall(tmp, filter="data")
    top = os.path.join(tmp, os.listdir(tmp)[0])
    shutil.rmtree(cef_root, ignore_errors=True)
    os.replace(top, cef_root)
    shutil.rmtree(tmp, ignore_errors=True)
    os.remove(arch)
    with open(marker, "w") as f:
        f.write(cef["sha256"] + "\n")
    print(f"fetch: cef {deps['cef']['version']} unpacked")


def fetch_ubol(deps, dest):
    pin = deps["ubol"]["file"]
    root = os.path.join(dest, "ubol")
    marker = os.path.join(root, "birch-pin.txt")
    if os.path.isfile(marker) and open(marker).read().strip() == pin["sha256"]:
        print("fetch: ubol already unpacked (cache)")
        return
    dl = os.path.join(dest, "downloads")
    os.makedirs(dl, exist_ok=True)
    arch = os.path.join(dl, pin["name"])
    if not os.path.exists(arch):
        download(pin["url"], arch)
    verify(arch, pin["size"], sha256=pin["sha256"])
    tmp = os.path.join(dest, "ubol.unpack")
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    with zipfile.ZipFile(arch) as z:
        for info in z.infolist():
            name = info.filename
            parts = name.replace("\\", "/").split("/")
            if name.startswith(("/", "\\")) or ".." in parts or ":" in name:
                shutil.rmtree(tmp, ignore_errors=True)
                sys.exit(f"fetch: ubol archive has an unsafe path: {name!r}")
        z.extractall(tmp)
    if not os.path.isfile(os.path.join(tmp, "manifest.json")):
        shutil.rmtree(tmp, ignore_errors=True)
        sys.exit("fetch: ubol archive has no manifest.json at its top")
    shutil.rmtree(root, ignore_errors=True)
    os.replace(tmp, root)
    os.remove(arch)
    with open(marker, "w") as f:
        f.write(pin["sha256"] + "\n")
    print(f"fetch: ubol {deps['ubol']['version']} unpacked")


def fetch_spelling(deps, dest):
    pin = deps["spelling"]
    root = os.path.join(dest, "spelling")
    os.makedirs(root, exist_ok=True)
    for name, f in pin["files"].items():
        target = os.path.join(root, name)
        if os.path.isfile(target):
            verify(target, f["size"], sha256=f["sha256"])  # cache: re-check
            continue
        # The repository's web view serves one file as base64 text; the pin is
        # of the file itself.
        tmp = target + ".download"
        download(f["url"], tmp)
        with open(tmp, "rb") as r:
            data = base64.b64decode(r.read(), validate=False)
        with open(tmp, "wb") as w:
            w.write(data)
        verify(tmp, f["size"], sha256=f["sha256"])
        os.replace(tmp, target)
    print(f"fetch: spelling {pin['version']} ready")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--dest", required=True)
    p.add_argument("--platform", choices=["windows64", "linux64"])
    p.add_argument("--json-only", action="store_true")
    a = p.parse_args()
    deps = json.load(open(DEPS))
    os.makedirs(a.dest, exist_ok=True)
    fetch_json(deps, a.dest)
    if not a.json_only:
        if not a.platform:
            sys.exit("fetch: --platform is required for CEF")
        fetch_cef(deps, a.dest, a.platform)
        fetch_ubol(deps, a.dest)
        fetch_spelling(deps, a.dest)


if __name__ == "__main__":
    main()
