#!/bin/sh
# Builds the Chromium edition from a clean `main` checkout and installs it for
# the current user as the everyday Aureo app (Linux, x86_64). No root, no
# system changes, no updater. It is listed as able to open web links, but
# becomes the default browser only if you choose it (Settings or the system).
#
#   chromium/tools/install_local_linux.sh [--skip-tests]
#
# Build folder:  $BIRCH_DAILY_WORK (default: <checkout>/../birch-main-build),
#                holding deps/ (fetch_deps.py cache) and out/.
# Installs:      ~/.local/opt/birch            the app (previous one kept as birch.old)
#                ~/.local/bin/birch            launcher (clears every BIRCH_* test variable)
#                ~/.local/share/applications/birch.desktop, hicolor icon
# Profile:       ~/.local/share/birch (Aureo's normal profile; never touched here).
#
# Chromium's sandbox needs unprivileged user namespaces. Zorin allows them
# (kernel.apparmor_restrict_unprivileged_userns = 0); stock Ubuntu does not, and
# the script then stops rather than weakening anything.
set -eu

skip_tests=0
for arg in "$@"; do
  case "$arg" in
    --skip-tests) skip_tests=1 ;;
    *) echo "usage: $0 [--skip-tests]" >&2; exit 2 ;;
  esac
done

repo=$(git -C "$(dirname -- "$0")" rev-parse --show-toplevel)
cd "$repo"
branch=$(git symbolic-ref --quiet --short HEAD || echo detached)
if [ "$branch" != main ]; then
  echo "install: checkout is on '$branch'; the daily app is built from main only" >&2
  exit 1
fi
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
  echo "install: main has uncommitted changes; commit or stash them first" >&2
  exit 1
fi
if [ "$(cat /proc/sys/kernel/apparmor_restrict_unprivileged_userns 2>/dev/null || echo 0)" = 1 ]; then
  echo "install: this system restricts user namespaces, which Chromium's sandbox needs." >&2
  echo "         Install the birch-chromium-test .deb (per-app AppArmor profile) instead." >&2
  exit 1
fi
revision=$(git rev-parse HEAD)

work=${BIRCH_DAILY_WORK:-$(dirname -- "$repo")/birch-main-build}
deps=$work/deps
out=$work/out
data=${XDG_DATA_HOME:-$HOME/.local/share}
prefix=$HOME/.local/opt
app=$prefix/birch
bin=$HOME/.local/bin
mkdir -p "$work" "$prefix" "$bin" "$data/applications" "$data/icons/hicolor/256x256/apps"

echo "install: main @ $(git rev-parse --short HEAD) -> $app"
python3 -I chromium/tools/fetch_deps.py --dest "$deps" --platform linux64
cmake -S chromium -B "$out" -DCMAKE_BUILD_TYPE=Release \
  -DBIRCH_DEPS="$deps" -DCEF_ROOT="$deps/cef" >/dev/null
cmake --build "$out" --config Release -j "$(nproc)"
rel=$out/Release

if [ "$skip_tests" = 0 ]; then
  check() {  # name, then the command; prints only the summary lines
    log=$out/$1.txt
    shift
    if ! "$@" >"$log" 2>&1; then
      grep -E 'FAIL' "$log" | head -20 >&2 || true
      echo "install: $(basename -- "$1") failed (full log: $log); nothing installed" >&2
      exit 1
    fi
    grep -E 'summary|passed' "$log" | tail -1
  }
  check spec "$rel/birch_spec_tests" spec/fixtures
  check ui-channel "$rel/birch_ui_channel_tests"
  check sidebar-store "$rel/birch_sidebar_store_tests"
  check commandbar "$rel/birch_commandbar_tests"
  check import "$rel/birch_import_tests" chromium/tests/fixtures/import
fi

# Stage a fresh copy beside the live one, then swap folders. An Aureo that is
# already running keeps working from birch.old until it quits.
stage=$prefix/birch.new.$$
trap 'rm -rf "$stage"' EXIT
mkdir "$stage"
(cd "$rel" && find . -type f ! -name '*_tests' ! -name birch.ico \
   ! -name '*.a' ! -name '*.o' ! -name '*.log' ! -name '*.debug' -print) |
while IFS= read -r f; do
  mkdir -p "$stage/$(dirname -- "$f")"
  cp "$rel/$f" "$stage/$f"
  # Plain copies: never carry setuid/setgid bits.
  if [ -x "$rel/$f" ]; then chmod 755 "$stage/$f"; else chmod 644 "$stage/$f"; fi
done
for needed in birch libcef.so birch.png bangs.json licenses extensions spelling; do
  [ -e "$stage/$needed" ] || { echo "install: build is missing $needed" >&2; exit 1; }
done
printf 'revision=%s\nbuilt=%s\n' "$revision" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" >"$stage/BUILD-INFO"

rm -rf "$prefix/birch.old"
[ -d "$app" ] && mv "$app" "$prefix/birch.old"
mv "$stage" "$app"
trap - EXIT

cat >"$bin/birch.new.$$" <<EOF
#!/bin/sh
# Aureo (Chromium edition), everyday profile ~/.local/share/birch.
# Written by chromium/tools/install_local_linux.sh. Test variables are cleared
# so the daily app never runs as a test (BIRCH_HOME would swap the profile).
for v in \$(env | sed -n 's/^\(BIRCH_[A-Za-z0-9_]*\)=.*/\1/p'); do unset "\$v"; done
exec "$app/birch" "\$@"
EOF
chmod 755 "$bin/birch.new.$$"
mv "$bin/birch.new.$$" "$bin/birch"

cp "$app/birch.png" "$data/icons/hicolor/256x256/apps/birch.png"
cat >"$data/applications/birch.desktop.new" <<EOF
[Desktop Entry]
Type=Application
Name=Aureo
GenericName=Web Browser
Comment=Browse the web with Aureo (Chromium edition, local build of main)
Exec=$bin/birch %U
Icon=birch
Terminal=false
Categories=Network;WebBrowser;
MimeType=text/html;text/xml;application/xhtml+xml;x-scheme-handler/http;x-scheme-handler/https;
StartupNotify=true
StartupWMClass=birch
EOF
mv "$data/applications/birch.desktop.new" "$data/applications/birch.desktop"
command -v update-desktop-database >/dev/null && update-desktop-database "$data/applications" || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t "$data/icons/hicolor" || true

if pgrep -x birch >/dev/null 2>&1; then
  echo "install: done. Aureo is running: quit and reopen it to use the new build."
else
  echo "install: done. Open Aureo from the app menu, or run: $bin/birch"
fi
