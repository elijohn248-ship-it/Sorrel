#!/bin/zsh
# Pop-up / new-tab regression check (SORREL_POPUPTEST). Serves tools/popup-fixture on 127.0.0.1 (targets on
# localhost = another site), runs build/SorrelTest.app on a fresh scratch profile in the background, and prints
# the expected/got summary. Usage: tools/popup-test.sh [port]   (build first with ./build.sh in a worktree)
set -u
W=${0:A:h:h}; F=$W/tools/popup-fixture; PORT=${1:-8790}
S=$(mktemp -d /private/tmp/sorrel-test.XXXXXX); mkdir "$S/p1"
(cd "$F" && exec python3 -I "$F/server.py" $PORT) 2> "$S/srv.log" & SRV=$!
sleep 0.5
CASES=open-after-1500=notice+nav,open-after-1500=notice+bar,a-blank=open,open-sync=open,open-noopener=open,open-microtask=open,open-timeout-300=open,open-fetch=open,blank-then-assign=open,form-post=open,iframe-xorigin=open,iframe-xorigin-a=open,iframe-sandboxed=none,iframe-sandboxed-popups=open,open-after-1500=notice+open,open-fetch-slow=notice+allow,open-after-1500=open,iframe-xorigin-delayed=notice
SORREL_HOME="$S/p1" SORREL_SNAPSHOT="$S/shot.png" SORREL_DELAY=90 SORREL_OPEN="http://127.0.0.1:$PORT/index.html" \
SORREL_POPUPTEST=1 SORREL_POPUPPRIVATE=1 SORREL_POPUPCASES=$CASES "$W/build/SorrelTest.app/Contents/MacOS/Sorrel" 2>&1 \
  | grep -E '^popup:' > "$S/popup.log"
kill $SRV
python3 -I -c '
import re, sys
lines = [l for l in open(sys.argv[1]) if "expected=" in l]
bad = [l for l in lines if (m := re.search(r"expected=(\S*) got=(\S*)", l)) and m[1] != m[2]]
print(f"popup: {len(lines)} checks, {len(bad)} failed"); print("".join(bad), end="")
sys.exit(1 if bad or not any("popup: done" in l for l in open(sys.argv[1])) else 0)' "$S/popup.log"
