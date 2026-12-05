#!/bin/bash
# Screenshots for spec/visual/ (docs/visual-reference.md, step 3): one PNG per named state, of the composited
# window (vibrancy, rounded corners and shadow included), which the JSON dumps can't show.
#
#   tools/look-screenshots.sh [--dry-run] [--no-shadow] [--only <prefix,...>] <output folder>
#
# Runs build/SorrelTest.app (never Birch.app) on a fresh scratch profile with SORREL_LOOKDUMP and
# SORREL_LOOKSHOTS: the app sets up each state, then waits while this script captures its window with
# `screencapture -l <window id>` and shrinks the picture to 1x. The test window opens behind your other
# windows and takes no focus; a capture by window id works while it is covered. The Customize Space popover,
# the private window and Settings open as their own windows for their states (still without taking focus).
#
# Needs: Screen Recording permission for the app running this script (Terminal, VS Code, ...), granted in
# System Settings > Privacy & Security > Screen Recording. Without it the first capture comes out empty and the
# script stops. Takes about 6 minutes for every state in light and dark (`--only window/,overlay/` for fewer).
# The test app quits by itself when done; if this script is interrupted it stops the app (trap below), and the
# app's own SORREL_DELAY ends it after 15 minutes whatever happens.
#
# --dry-run: no screencapture (no permission needed); answers the app's requests so the handshake can be tested.
set -euo pipefail

cd "$(dirname "$0")/.."
DRY=0; SHADOW=1; ONLY=""
while [[ $# -gt 1 ]]; do
  case "$1" in
    --dry-run) DRY=1 ;;
    --no-shadow) SHADOW=0 ;;
    --only) shift; ONLY="$1" ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
[[ $# -eq 1 ]] || { echo "usage: $0 [--dry-run] [--no-shadow] [--only <prefix,...>] <output folder>" >&2; exit 2; }
OUT="$1"
APP="$PWD/build/SorrelTest.app/Contents/MacOS/Sorrel"
[[ -x "$APP" ]] || { echo "build/SorrelTest.app is missing: run ./build.sh in this worktree first" >&2; exit 1; }
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"

S=$(mktemp -d /private/tmp/sorrel-look.XXXXXX)
mkdir "$S/p1" "$S/json" "$S/hs"
echo "scratch: $S"

env SORREL_HOME="$S/p1" SORREL_SNAPSHOT="$S/shot.png" SORREL_DELAY=900 \
    SORREL_LOOKDUMP="$S/json" SORREL_LOOKSHOTS="$S/hs" ${ONLY:+SORREL_LOOKONLY="$ONLY"} \
    "$APP" > "$S/app.log" 2>&1 &
PID=$!
cleanup() { kill "$PID" 2>/dev/null || true; }
trap cleanup EXIT INT TERM

count=0
while kill -0 "$PID" 2>/dev/null; do
  if [[ -f "$S/hs/ready" ]]; then
    read -r -a req < "$S/hs/ready"
    rm -f "$S/hs/ready"
    base="${req[0]}"; ids=("${req[@]:1}")
    i=0
    for id in "${ids[@]}"; do
      name="$base"; [[ ${#ids[@]} -gt 1 ]] && name="$base.$i"
      file="$OUT/$name.png"
      if [[ $DRY -eq 1 ]]; then
        echo "dry-run: would capture window $id -> $file"
      else
        flags=(-x -t png -l "$id"); [[ $SHADOW -eq 0 ]] && flags+=(-o)
        screencapture "${flags[@]}" "$file"
        w=$(sips -g pixelWidth "$file" 2>/dev/null | awk '/pixelWidth/ {print $2}')
        if [[ -z "$w" || "$w" -lt 50 ]]; then
          echo "capture of window $id failed: is Screen Recording allowed for this terminal?" >&2
          exit 1
        fi
        sips --resampleWidth $((w / 2)) "$file" > /dev/null   # Retina 2x -> 1x
      fi
      i=$((i + 1)); count=$((count + 1))
    done
    touch "$S/hs/taken"
  fi
  sleep 0.1
done
trap - EXIT INT TERM
grep -E '^lookdump: (done|shot timed out|refused)' "$S/app.log" || true
echo "$count pictures in $OUT"
