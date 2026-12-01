# Progress — active status

Snapshot from supplied documentation (latest recorded publication 2026-11-26). Verify live git ancestry, current worktrees, CI and branch permissions before implementation. No merge or release authorization is implied.

## Current Chromium baseline (2026-11-30)
- **`cx-baseline`** (worktree `../birch-baseline`, local, not pushed, not merged to `main`): `cx-cef-slide` (which already contains `cx-ui-fixes`, `cx-ui-polish-integration`, `cx-ui-polish*`, `cx-privacy-extensions`, `codex/linux-frameless-sidebar`, `codex/zorin-sidebar-layout`, `site-permissions`) merged with `main` (this documentation restructure), `cx-peek-split-library` @ `81e3889` and `origin/cx-commandbar` @ `89a48fc`. Not merged: `origin/chromium-cef-proto`, `origin/chromium-qt-proto` (wave-1 prototypes, superseded). Branch-era progress and bug entries: `docs/agent-reference/archive/branches-2026-11-30/`.
- Verified at `e8a58f3` (2026-11-30, private Xvfb+Openbox and headless GNOME Wayland): zero Birch warnings against stock and patched CEF; unit checks spec 756, ui-channel 424, sidebar-store 60, commandbar 30, import 157; every harness group (35 runs) passes on both builds, 1055 checks stock / 1057 patched, incl. channel isolation, private, download, perm, TLS, NetLog (+ control), sandbox; Wayland `sidebarlayout` 83/83 stock, 85/85 patched, `wlpeekdrag` 3/3 drags, `wlrepro` identical to c39e649. CI not run (needs owner approval to push).
- Latest work on it: compositor sidebar slide with the patched CEF (`chromium/cef-patches/`, BUGS.md ▸ Open). Stock CEF remains the default build.

## Verified Chromium baseline (git ancestry checked 2026-11-28; CI not re-verifiable here, `gh` unauthenticated)
- `main` = `origin/main` = `50bfb7b`. Already contains (ancestry verified) `chromium-ui-host`, `cx-spaces-sidebar` and `codex/linux-test-updater` (merged by PR #1). The earlier "not merged" notes for those three were stale. Last recorded green Windows/Ubuntu CI for that line: 45760158451 (Linux test build published with owner approval; future publications need new approval). Mac production v0.5.0 unchanged.
- **Recommended baseline for further Chromium UI work: local branch `cx-peek-split-library` @ `5fc42f8`** (worktree `../sorrel-cx-peek-split-library`, clean). It is 44 commits ahead of `main`, 0 behind, and contains by ancestry `codex/linux-frameless-sidebar`, `codex/zorin-sidebar-layout`, `cx-privacy-extensions` and `origin/codex/linux-sidebar-polish`. Only `origin/cx-commandbar` has one commit it lacks (`89a48fc`, a PROGRESS.md-only note). It adds Peek, split view, Library history/downloads, find, Settings, import, motion, identity and uBOL work. Caveats: unmerged, unpushed, so no CI has run on it; Windows never run; owner checks recorded in its own PROGRESS.md. If a CI-verified baseline is required, use `main`.
- Remaining unmerged dependencies: all of the above sit on `cx-peek-split-library` (merge needs owner approval). `birch-site-permissions` (branch `site-permissions`, at `main`) has 19 uncommitted files in another session's worktree (incl. `chromium/core/ui_channel.*`); do not touch or build on it.
- Superseded/older branches (ancestors of the baseline or of `main`): `chromium-shell`, `chromium-ui-host`, `cx-spaces-sidebar`, `codex/linux-test-updater`.
- Linux test package: https://github.com/elijohn248-ship-it/Sorrel/releases/tag/linux-test-45760158451 .

## Remaining Chromium work
Consult current `docs/chromium-agents.md` and verify actual branch contents for remaining command bar, bangs, keybindings, Control+Tab, Peek, split, Library/history/downloads, blocking/extensions, permission prompts, HTTPS-first, settings and production packaging/updating. Do not infer completion from a green early shell test.

## Outstanding verification and limitations
- Zorin actual installer/authentication, keyboard/mouse/hover/swipe/drag, animation, DPI/multi-monitor and signed-in behavior.
- Native Wayland overshoot outside window unsupported in documented implementation; media sleep conservative; no CEF history/scroll snapshot on sleep; native memory-pressure notification delivery not wired.
- Mac find-bar-bottom branch recorded unmerged (not re-checked); actual appearance and real-site counts require verification. Other Mac owner checks and pending branch details are in historical progress; do not assume all are resolved.

## Next proposed milestone (not authorization)
Verify an integrated Chromium baseline, audit screenshots, reuse existing HTML UI design and test tooling, then perform bounded UI/native fixes and required final CI. Rules: `AGENTS.md`, `chromium/ui/web/README.md`, `docs/agent-reference/archive/CLAUDE.md` ▸ Chromium edition ▸ UI host and UI-only channel.

## History
`docs/agent-reference/archive/PROGRESS.md` preserves all supplied milestone reports, CI links, package hashes, limitations and owner checks. Keep this active ledger short; archive completed entries with evidence rather than deleting them.
