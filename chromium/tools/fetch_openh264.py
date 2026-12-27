#!/usr/bin/env python3
"""Zero-cost on-demand downloader for Cisco's official OpenH264 binary.

Cisco distributes prebuilt OpenH264 binaries under its MPEG-LA patent royalty
agreement at $0 cost to users and open-source browsers, provided the binary is
downloaded directly from Cisco rather than bundled in the repository.

Usage:
    python3 -I chromium/tools/fetch_openh264.py --dest <profile>/OpenH264 [--platform linux64|windows64]
"""

import argparse
import bz2
import hashlib
import os
import platform
import sys
import urllib.request

# Official Cisco OpenH264 v2.6.0 release binaries (downloaded directly from Cisco).
OPENH264_VERSION = "2.6.0"
OPENH264_ASSETS = {
    "linux64": {
        "url": f"https://ciscobinary.openh264.org/libopenh264-{OPENH264_VERSION}-linux64.7.so.bz2",
        "filename": f"libopenh264-{OPENH264_VERSION}-linux64.7.so",
        "symlink": "libopenh264.so",
    },
    "windows64": {
        "url": f"https://ciscobinary.openh264.org/openh264-{OPENH264_VERSION}-win64.dll.bz2",
        "filename": f"openh264-{OPENH264_VERSION}-win64.dll",
        "symlink": "openh264.dll",
    },
}


def detect_platform() -> str:
    sys_name = platform.system().lower()
    if sys_name == "windows":
        return "windows64"
    if sys_name == "linux":
        return "linux64"
    raise SystemExit(f"Unsupported platform for Chromium edition: {sys_name}")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Download Cisco's $0 royalty-covered OpenH264 binary on demand."
    )
    parser.add_argument("--dest", required=True, help="Destination directory")
    parser.add_argument(
        "--platform",
        choices=sorted(OPENH264_ASSETS.keys()),
        default=None,
        help="Target platform (default: auto-detect)",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Print download URL and destination without contacting the network",
    )
    args = parser.parse_args()

    plat = args.platform or detect_platform()
    asset = OPENH264_ASSETS[plat]
    out_path = os.path.join(args.dest, asset["filename"])

    if args.dry_run:
        print(f"openh264: dry-run platform={plat} url={asset['url']} dest={out_path}")
        return 0

    os.makedirs(args.dest, exist_ok=True)
    if os.path.isfile(out_path):
        print(f"openh264: already present at {out_path}")
        return 0

    print(f"openh264: downloading Cisco OpenH264 {OPENH264_VERSION} from {asset['url']}")
    req = urllib.request.Request(asset["url"], headers={"User-Agent": "Aureo/OpenH264Fetcher"})
    with urllib.request.urlopen(req, timeout=60) as resp:
        compressed = resp.read()

    raw = bz2.decompress(compressed)
    sha256 = hashlib.sha256(raw).hexdigest()
    tmp_path = out_path + ".tmp"
    with open(tmp_path, "wb") as f:
        f.write(raw)
    if plat == "linux64":
        os.chmod(tmp_path, 0o755)
    os.replace(tmp_path, out_path)

    link_path = os.path.join(args.dest, asset["symlink"])
    if plat == "linux64":
        try:
            if os.path.islink(link_path) or os.path.exists(link_path):
                os.unlink(link_path)
            os.symlink(asset["filename"], link_path)
        except OSError:
            pass

    print(f"openh264: installed {out_path} ({len(raw)} bytes, sha256={sha256})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
