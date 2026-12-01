# CEF patches (Linux test builds only, owner-approved 2026-11-30)

Birch normally builds against the **stock** CEF minimal distribution pinned in
`chromium/deps.json` / `chromium/THIRD_PARTY.md`, and still does in CI and on
Windows. This folder holds the small patches for an optional, locally built
CEF that lets the sidebar slide run on the compositor. Nothing here is wired
into `deps.json`, `fetch_deps.py`, CMake or CI: hosting a custom CEF build and
switching to it are owner decisions that have not been made.

## 0001-windowed-transparent-background.patch

- **Base:** CEF `158.0.3+g8c29be2+chromium-158.0.8127.18` (CEF commit
  `8c29be240971eebee960ac92114d3efccb5780ff`, branch 8127; Chromium
  `158.0.8127.18`, `6449d9f9a6a906edff724b7b220199b3fde4615c`).
- **What:** one function, `CefContext::GetBackgroundColor`
  (`libcef/browser/context.cc`, +12 lines). A *windowed* browser whose own
  `CefBrowserSettings.background_color` is fully transparent **with a
  non-zero RGB part** gets `SK_ColorTRANSPARENT` instead of the
  `CefSettings.background_color`/white fallback. Every caller (the
  BrowserView's views background, the RenderWidgetHostView colour and the
  WebContents page base colour) goes through this function, so the page
  composites see-through inside CEF's translucent overlay widget.
- **Unchanged:** `0` (the default, "unset") and every opaque or partly
  transparent value behave exactly as before; `CefSettings.background_color`
  never opts in; windowless browsers are untouched. No header, C API, API
  hash, sandbox, network or privacy code changes. Birch only asks for it on
  the sidebar UI page (`engine/cef/ui_page.cc`, `UiPage::Create(..., true)`);
  web pages never set `background_color` and stay opaque.

## How Birch detects it

- **Build time:** the patch is committed on a local CEF branch named
  `birch-transparent-ui`, so CEF's own version tool (`tools/cef_version.py`,
  off a release branch it uses the branch name) produces
  `CEF_VERSION "158.0.4-birch-transparent-ui.3746+g3c07100+chromium-158.0.8127.18"`
  in the distribution's `include/cef_version.h`. `engine/cef/ui_page.cc`
  checks for `-birch-transparent-ui` at compile time; stock CEF never has it,
  so stock builds never send the see-through colour (no white fallback).
- **Run time:** after creating the sidebar's BrowserView, Birch reads its
  background back; only alpha 0 turns on the compositor slide
  (`UiPage::transparent()`). Anything else restores the opaque colour and
  keeps the native slide (`ui/sidebar/features.cc`, `motion::Tween`), the
  same code stock CEF uses.

## Build (Zorin OS 18 / Ubuntu 24.04, x64)

Outside every git repo, in `~/Documents/ChatGPT/sorrel/cef-build`:

```bash
# 1. Sources (depot_tools, CEF at 8c29be2, Chromium 158.0.8127.18, no history)
python3 automate-git.py --download-dir=$PWD/dl --depot-tools-dir=$PWD/dl/depot_tools \
  --branch=8127 --checkout=8c29be240971eebee960ac92114d3efccb5780ff \
  --x64-build --no-chromium-history --no-build --no-distrib
# 2. Patch on the marker branch (the branch name is the version marker)
cd dl/chromium/src/cef && git checkout -b birch-transparent-ui && \
  git apply <birch>/chromium/cef-patches/0001-windowed-transparent-background.patch && \
  git commit -am "Birch: windowed browsers may opt in to a transparent background"
# 3. PGO profiles as the official build: set 'checkout_pgo_profiles': True in
#    dl/chromium/.gclient, then `gclient runhooks` in dl/chromium
# 4. Configure, build, package (cef-build/build.sh does 3-4)
export DEPOT_TOOLS_UPDATE=0 DEPOT_TOOLS_METRICS=0 CEF_ARCHIVE_FORMAT=tar.bz2
export GN_DEFINES="is_official_build=true use_sysroot=true symbol_level=1 is_cfi=false"
(cd dl/chromium/src/cef && python3 tools/gclient_hook.py)
(cd dl/chromium/src && autoninja -j 10 -C out/Release_GN_x64 cefsimple chrome_sandbox)
python3 dl/cef/tools/automate/automate-git.py --download-dir=$PWD/dl \
  --depot-tools-dir=$PWD/dl/depot_tools --branch=8127 \
  --checkout=8c29be240971eebee960ac92114d3efccb5780ff --x64-build --no-update \
  --no-depot-tools-update --no-build --force-distrib --minimal-distrib-only \
  --no-debug-build --no-chromium-history --build-target=cefsimple
```

GN defines are CEF's documented official Linux x64 set
(`docs/automated_build_setup.md` at 8c29be2) with PGO profiles; CEF adds its
required args (`enable_widevine=true` as in every official CEF build — the
CDM itself is not included and Birch never downloads it — `optimize_webui`,
no Chrome clang plugins). `proprietary_codecs` stays off (default), as in the
stock build. Generated `out/Release_GN_x64/args.gn`:

```
blink_heap_inside_shared_library=true clang_use_chrome_plugins=false
disable_fieldtrial_testing_config=true enable_background_mode=false
enable_backup_ref_ptr_support=false enable_downgrade_processing=false
enable_linux_installer=false enable_precompiled_headers=false
enable_resource_allowlist_generation=false enable_widevine=true
forbid_non_component_debug_builds=false is_cfi=false is_component_build=false
is_debug=false is_official_build=true optimize_webui=true symbol_level=1
target_cpu="x64" use_partition_alloc_as_malloc=false use_qt5=false
use_qt6=false use_sysroot=true
```

Output: `dl/chromium/src/cef/binary_distrib/cef_binary_158.0.4-birch-transparent-ui.3746+g3c07100+chromium-158.0.8127.18_linux64_minimal.tar.bz2`
(SHA-256 and size: see "Built" below). Unpack it anywhere outside the repo
and build Birch against it exactly like stock CEF:

```bash
cmake -S chromium -B build/out-patched -DBIRCH_DEPS=<deps> -DCEF_ROOT=<unpacked distribution>
cmake --build build/out-patched -j8
```

## Built (2026-11-30, Zorin OS 18, i7-12700K, `-j 10`)

- Sources: ~10 min, 31 GB (`--no-chromium-history`). Build: 2 h 04 min
  compile/link (14:17-16:21) + 2 min packaging. Disk: ~100 GB for the tree
  and `out/`.
- `cef_binary_158.0.4-birch-transparent-ui.3746+g3c07100+chromium-158.0.8127.18_linux64_minimal.tar.bz2`:
  339,075,795 bytes, SHA-256
  `6d09bd51e1b9d8cd4ca7f09d5801b37491644f858b40c9181bae260367227744`
  (stock: 338,967,910 bytes). `libcef.so` 1,492,848,360 bytes (stock
  1,492,848,712), i.e. the same configuration as the official build.
- Not hosted anywhere; it lives only in `cef-build/` on the build machine.

## Ongoing cost

Every CEF update (including security updates) needs this patch rebased onto
the new CEF commit (`git apply --3way`; it touches one function that has
been stable for years), CEF rebuilt (about 2-2.5 h here) and Birch re-tested.
Until the owner decides to host and pin a custom build, stock CEF stays the
default and the native slide its fallback.
