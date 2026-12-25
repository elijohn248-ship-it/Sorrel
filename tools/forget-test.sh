#!/bin/zsh
# Forget This Site on numeric addresses and a named site (SORREL_FORGETTEST): runs build/SorrelTest.app on a fresh scratch profile and
# prints the expected/got lines. Needs no network. Build first with ./build.sh in a worktree.
set -u
W=${0:A:h:h}; S=$(mktemp -d /private/tmp/sorrel-test.XXXXXX); mkdir "$S/p1"
SORREL_HOME="$S/p1" SORREL_SNAPSHOT="$S/shot.png" SORREL_DELAY=60 SORREL_FORGETTEST=1 \
  "$W/build/SorrelTest.app/Contents/MacOS/Sorrel" > "$S/app.log" 2>&1
grep "forget:" "$S/app.log"
python3 -I -c '
import re, sys
text = open(sys.argv[1]).read()
lines = re.findall(r"forget: .* expected=(\S+) got=(\S+)", text)
bad = sum(a != b for a, b in lines)
print(f"forget: {len(lines)} checks, {bad} failed")
sys.exit(1 if bad or "forget: done" not in text else 0)' "$S/app.log"
