#!/bin/zsh
# Links to other apps (SORREL_APPLINKTEST, spec S11): runs build/SorrelTest.app on a fresh scratch profile and
# prints the expected/got lines. Opens no other app and needs no network. Build first with ./build.sh in a worktree.
set -u
W=${0:A:h:h}; S=$(mktemp -d /private/tmp/sorrel-test.XXXXXX); mkdir "$S/p1"
SORREL_HOME="$S/p1" SORREL_SNAPSHOT="$S/shot.png" SORREL_DELAY=60 SORREL_APPLINKTEST=1 \
  "$W/build/SorrelTest.app/Contents/MacOS/Sorrel" > "$S/app.log" 2>&1
grep "applink:" "$S/app.log"
python3 -I -c '
import re, sys
text = open(sys.argv[1]).read()
lines = re.findall(r"applink: .* expected=(\S+) got=(\S+)", text)
bad = sum(a != b for a, b in lines)
print(f"applink: {len(lines)} checks, {bad} failed")
sys.exit(1 if bad or "applink: done" not in text else 0)' "$S/app.log"
