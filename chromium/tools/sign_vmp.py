#!/usr/bin/env python3
"""Optional zero-cost Widevine VMP (.sig) signing hook for Aureo builds.

Gracefully skips (exit 0) when no signing credentials are provided via
environment variables so local builds, PRs, and forks stay 100% free and
functional without paid signing tools or proprietary SDKs.

Supported environment variables (all optional):
  - WIDEVINE_VMP_SIGN_CMD: shell template or executable taking <input> <output.sig>
    (e.g., a wrapper around Chromium's third_party/widevine/scripts/signature_generator.py
    or CastLabs/Google VMP signing script after free OSS Widevine registration).
  - WIDEVINE_VMP_PRIVATE_KEY + WIDEVINE_VMP_CERT: PEM key and certificate paths
    used with OpenSSL/Chromium signature_generator.py (optional WIDEVINE_VMP_KEY_PASSWORD).

Usage:
    python3 -I chromium/tools/sign_vmp.py --dir out/Release
"""

import argparse
import os
import shlex
import subprocess
import sys

# Binaries that require VMP .sig files on platforms enforcing Verified Media Path.
CANDIDATE_BINARIES = (
    "birch",
    "birch.exe",
    "birch.dll",
    "libcef.so",
    "libcef.dll",
    "chrome_elf.dll",
)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Optional Widevine VMP (.sig) signing hook (skips cleanly without credentials)."
    )
    parser.add_argument("--dir", required=True, help="Directory containing built Aureo/CEF binaries")
    args = parser.parse_args()

    sign_cmd = os.environ.get("WIDEVINE_VMP_SIGN_CMD", "").strip()
    priv_key = os.environ.get("WIDEVINE_VMP_PRIVATE_KEY", "").strip()
    cert = os.environ.get("WIDEVINE_VMP_CERT", "").strip()

    if not sign_cmd and not (priv_key and cert):
        print("sign_vmp: no WIDEVINE_VMP_* credentials configured; skipping VMP .sig generation (zero-cost local/CI build).")
        return 0

    if not os.path.isdir(args.dir):
        print(f"sign_vmp: output directory does not exist: {args.dir}", file=sys.stderr)
        return 1

    targets = [
        os.path.join(args.dir, name)
        for name in CANDIDATE_BINARIES
        if os.path.isfile(os.path.join(args.dir, name))
    ]
    if not targets:
        print(f"sign_vmp: no candidate binaries found in {args.dir}; skipping.")
        return 0

    for target in targets:
        sig_path = target + ".sig"
        if sign_cmd:
            cmd = shlex.split(sign_cmd) + [target, sig_path]
        else:
            # Standard Chromium/Widevine signature_generator.py invocation if provided via
            # WIDEVINE_SIGNATURE_GENERATOR, otherwise fall back to openssl dgst.
            gen = os.environ.get("WIDEVINE_SIGNATURE_GENERATOR", "").strip()
            if gen and os.path.isfile(gen):
                cmd = [
                    sys.executable,
                    gen,
                    "--input_file",
                    target,
                    "--output_file",
                    sig_path,
                    "--private_key",
                    priv_key,
                    "--certificate",
                    cert,
                ]
            else:
                cmd = [
                    "openssl",
                    "dgst",
                    "-sha512",
                    "-sign",
                    priv_key,
                    "-out",
                    sig_path,
                    target,
                ]
        print(f"sign_vmp: signing {os.path.basename(target)} -> {os.path.basename(sig_path)}")
        res = subprocess.run(cmd, check=False)
        if res.returncode != 0:
            print(f"sign_vmp: signing failed for {target} (exit {res.returncode})", file=sys.stderr)
            return res.returncode

    print(f"sign_vmp: generated {len(targets)} VMP signature file(s).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
