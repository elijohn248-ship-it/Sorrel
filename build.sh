#!/bin/bash
# Builds Aureo.app into ./build. (Aureo was called Birch until 2026-12-24 and Sorrel until 2026-11-17; code names, the bundle id
# and SorrelTest.app keep the old name. See CLAUDE.md, Name.)
#   ./build.sh            build only
#   ./build.sh run        build and open it
#   ./build.sh install    build and copy to /Applications
set -euo pipefail
cd "$(dirname "$0")"

swift build -c release

# Code signature. With the self-signed identity from tools/make-signing-identity.sh (kept in ~/.config/sorrel,
# outside git), every build is the same app to macOS, so what the person allowed (Downloads folder, camera,
# microphone, location) stays allowed after a rebuild or update. Without it the signature is ad-hoc: it runs,
# but each new build is a stranger to macOS and asks again. See CLAUDE.md, Build and run.
SIGN_KC="${SORREL_SIGNING_DIR:-$HOME/.config/sorrel}/signing.keychain-db"
SIGN=(--sign -)
if [ -f "$SIGN_KC" ]; then
  security unlock-keychain -p "" "$SIGN_KC"
  SIGN_ID=$(security find-identity -p codesigning "$SIGN_KC" | awk '$1 == "1)" { print $2; exit }')
  if [ -n "$SIGN_ID" ]; then SIGN=(--keychain "$SIGN_KC" --sign "$SIGN_ID"); fi
fi
if [ "${SIGN[1]}" = "-" ]; then
  echo "Signing ad-hoc: macOS will ask for permissions again after every rebuild (tools/make-signing-identity.sh fixes that)."
fi

# Two apps from one build:
#   build/Aureo.app       the owner's browser (bundle id app.sorrel.browser, kept from before the rename)
#   build/SorrelTest.app  for test runs only: bundle id app.sorrel.browser.test, so it gets its own sandbox
#                         container, preferences and site data, and may also write to /private/tmp scratch folders.
make_app() {   # $1 = app path, $2 = Info.plist, $3 = entitlements, $4 = updater service Info.plist
  local APP="$1"
  rm -rf "$APP"
  mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
  cp .build/release/Sorrel "$APP/Contents/MacOS/Sorrel"
  cp "$2" "$APP/Contents/Info.plist"
  cp Resources/welcome.html Resources/bangs.json Resources/emoji.tsv "$APP/Contents/Resources/"
  [ -f Resources/AppIcon.icns ] && cp Resources/AppIcon.icns "$APP/Contents/Resources/"

  # uBlock Origin Lite ships inside the app (see vendor/ubol/README).
  if [ -f vendor/ubol/ext/manifest.json ]; then
    mkdir -p "$APP/Contents/Resources/extensions"
    cp -R vendor/ubol/ext "$APP/Contents/Resources/extensions/ubol"
  fi

  # The updater service (Sources/SorrelUpdater) replaces the app bundle after an update downloads. launchd
  # starts it for Sorrel on demand, and it is signed WITHOUT the sandbox entitlements on purpose: inside the
  # sandbox nothing could write to /Applications. It accepts only archives signed with the key in
  # Sources/SorrelUpdateCore (see CLAUDE.md, Updates).
  local XPC="$APP/Contents/XPCServices/SorrelUpdater.xpc"
  mkdir -p "$XPC/Contents/MacOS"
  cp .build/release/SorrelUpdater "$XPC/Contents/MacOS/SorrelUpdater"
  cp "$4" "$XPC/Contents/Info.plist"
  codesign --force --options runtime "${SIGN[@]}" "$XPC" >/dev/null

  # Self-signed or ad-hoc (see SIGN above): enough to run on this Mac, no Apple developer account needed.
  # The hardened runtime stops other programs injecting code into Sorrel; the entitlements switch on the
  # App Sandbox and list the few things outside it Sorrel may use (see CLAUDE.md, Sandbox).
  codesign --force --options runtime --entitlements "$3" "${SIGN[@]}" "$APP" >/dev/null
}

# The test build's Info.plist and entitlements are derived from the real ones.
GEN=".build/test-bundle"
mkdir -p "$GEN"
PB=/usr/libexec/PlistBuddy
cp Resources/Info.plist "$GEN/Info.plist"
$PB -c "Set :CFBundleIdentifier app.sorrel.browser.test" -c "Set :CFBundleDisplayName Aureo Test" \
    -c "Delete :CFBundleURLTypes" -c "Delete :CFBundleDocumentTypes" "$GEN/Info.plist" >/dev/null
sed -e 's|app\.sorrel\.browser|app.sorrel.browser.test|g' \
    -e 's|Application Support/Sorrel/|Application Support/Sorrel Test/|g' Resources/Sorrel.entitlements > "$GEN/Sorrel.entitlements"
$PB -c "Add :com.apple.security.temporary-exception.files.absolute-path.read-write array" \
    -c "Add :com.apple.security.temporary-exception.files.absolute-path.read-write:0 string /private/tmp/" \
    "$GEN/Sorrel.entitlements" >/dev/null
sed -e 's|app\.sorrel\.browser\.updater|app.sorrel.browser.test.updater|' Resources/SorrelUpdater.plist > "$GEN/SorrelUpdater.plist"

# A build from before a rename would be a second copy of the same app (same bundle id).
rm -rf build/Sorrel.app build/Birch.app
APP="build/Aureo.app"
make_app "$APP" Resources/Info.plist Resources/Sorrel.entitlements Resources/SorrelUpdater.plist
make_app build/SorrelTest.app "$GEN/Info.plist" "$GEN/Sorrel.entitlements" "$GEN/SorrelUpdater.plist"

echo "Built $APP (and build/SorrelTest.app for tests)"

case "${1:-}" in
  run)
    open "$APP"
    ;;
  install)
    # Sorrel.app and Birch.app are the same app under its old names: replace them too, so there is one copy.
    for OLD in Sorrel Birch; do
      if [ -d "/Applications/$OLD.app" ]; then rm -rf "/Applications/$OLD.app"; echo "Removed the old /Applications/$OLD.app"; fi
    done
    rm -rf /Applications/Aureo.app
    cp -R "$APP" /Applications/Aureo.app
    echo "Installed to /Applications/Aureo.app"
    ;;
esac
