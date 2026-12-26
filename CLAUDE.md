# Aureo — Claude entry point

Read `AGENTS.md` first. It is the shared mandatory instruction set. Do not recursively import the reference library; open only the sections relevant to the task. Existing owner decisions, task-specific branch permissions and stricter safeguards remain binding.

## Task routing
The topical reference files once planned (`mac-*.md`, `chromium-*.md`, `ui-polish.md`, `shared-original-rules.md`, `linux-test-updater.md`) were never created. Until someone splits them, the verbatim originals in `docs/agent-reference/archive/` are the reference. Open **only** the named heading (`grep -n '^##' <file>` then read that range), never the whole file. Paths: `C` = `docs/agent-reference/archive/CLAUDE.md`, `A` = `docs/agent-reference/archive/AGENTS.md`, `B` = `docs/agent-reference/archive/BUGS.md`, `P` = `docs/agent-reference/archive/PROGRESS.md`.

| Task | Read (heading in archive file, plus live files) |
|---|---|
| Mac identity, sandbox, migration, entitlements | C ▸ Sandbox, Non-negotiables, Security invariants; A ▸ 2.3, 2.4 |
| Mac implementation/build | C ▸ Build and run, Layout, How the pieces behave; A ▸ 7.1–7.2, 9 Recipes, 10 Map of the code |
| Mac tests | C ▸ Testing; A ▸ 7.3–7.6, 8 Compile warnings baseline |
| Mac performance | C ▸ Memory; relevant Testing hooks |
| Mac updater/release | C ▸ Updates; A ▸ 9.7 Cut a release (only when the owner asks) |
| Chromium work | C ▸ Chromium edition (Module map, Build, Profile, Privacy defaults, Testing); `docs/chromium-agents.md`, `docs/dual-engine-plan.md` (relevant sections) |
| Chromium UI | C ▸ Chromium edition ▸ UI host and UI-only channel, Spaces and sidebar; `chromium/ui/web/README.md`; `spec/` |
| Look, layout and motion parity (either edition) | `docs/visual-reference.md`; `spec/visual/` once generated |
| Chromium build or runtime tests | C ▸ Chromium edition ▸ Build, Testing, Zorin UI test download |
| Chromium privacy/profile/engine | C ▸ Chromium edition ▸ Profile/data/private windows, Privacy and security defaults; `spec/security-invariants.md` |
| Linux test updater/publication | C ▸ Chromium edition ▸ Linux test updater; current `BUGS.md`/`PROGRESS.md` entries |
| Parallel work/parity | A ▸ 3 Working in parallel; C ▸ Every change goes to every edition; `PARITY.md` |
| Bug workflow | A ▸ 6; C ▸ Bug workflow; live `BUGS.md` |
| Historical bugs or milestones | B, P (search only relevant entries) |
| Before reporting done | A ▸ 12 Self-check, 11 Pitfalls |

Everything the branches added after the snapshot (Chromium wave 3: command bar, navigation policy, Library, Peek, pop-ups, split view, find, memory, motion, Linux frame/sidebar work, CEF patch) is in `docs/agent-reference/archive/branches-2026-11-30/` (`CLAUDE.md` ▸ Chromium edition there is the current Chromium reference; open only the heading you need). `docs/agent-reference/archive/CLAUDE.md` and `AGENTS.md` there are the complete originals (git `HEAD` at the migration, 50bfb7b), since updated with `main`'s changes through 3abaf43 (2026-12-04: Settings redesign, site panel, location, pop-ups; the archived `BUGS.md`/`PROGRESS.md` too); the condensed `AGENTS.md` rules above them are authoritative where stricter. Verify branch status live: archived text is evidence, not current state. Later entries may supersede older status descriptions, never silently supersede safety rules.

Prefer Sonnet for bounded implementation and integration; escalate genuine architecture blockers to a stronger model. Do not spawn parallel agents by default. Use concise reports and batched tool output. Preserve required verification even when optimizing token use.

## Mac WebKit downloads

The navigation delegate supplies the tab for the download approval sheet. On a download targeted at a temporary tab, WebKit can report its detached opener on `WKDownload.webView`. The approval rules still use WebKit’s gesture flag and the existing site grant. Hidden tabs and additional requests while a sheet is open cannot ask. Allow supplies a destination to the same download. WebKit’s subsequent failure callback leaves Aureo’s block or denial message in place when Aureo declined to supply a destination.

## Chromium edition

Sidebar resizing on `cx-sidebar-resize` reuses the bundled split separator and its existing
`split.drag` messages. The pinned handle previews the 190–420 px width at frame cadence.
Release updates `sidebarWidth` through the existing Store save path. A private window keeps
its width in its own in-memory Store. The floating and hidden sidebar have no resize handle.

Page tools (`cx-missing-features`, `ui/page_tools.cc`): F11, F12 / Ctrl+Shift+I, `folder.new`, `theme.edit`,
`page.translate`, the link address pill (`ui/link_pill`). `core::EditionCommands()` is the shared command list plus
`ChromiumCommands()`; use it wherever this edition lists commands. Ad Blocking: `engine/site_tweaks` (fixed YouTube
scripts; JavaScript off per site through Chromium's own content setting, per context, so a private host never reaches
the normal profile) and `app/site_controls` + `engine/extensions/ubol_rulesets.cc` (one exceptions list with uBlock
Origin Lite; `blockingSitesSync` is `new`, `pending` or `done`, and a change waits for uBOL's answer before the page
reloads). Spell check: `engine/spelling` copies the pinned dictionary into the profile before `CefInitialize`; without it
checking stays off, because Chromium would download one. Private windows are full windows with a pinned sidebar.
Tests: `BIRCH_TEST=pagetools`, `clientcert` (trusts a test authority in a scratch `HOME` only).

Accessibility (`cx-accessibility`): `--text-soft` / `--text-faint` hold 4.5:1 on the overlay surfaces; the sidebar
replaces them with `--side-soft` / `--side-faint`, which hold it on every preset theme, and a warning on a space's
colour carries its own fill (`--warning-fill`). `contrast_lint` (harness group `motion`) checks them. The question card
takes the keyboard only from the page that asks. A page's own dialog focuses OK (or its field); every other question
focuses the card itself, never a button, so a key already on its way cannot answer; closing gives the keyboard back (`address.cancel`). The resize separators take arrow keys (10 px, Shift
50), Home and End, sent as whole `split.drag` drags; Escape or Return goes back to the page. The command bar's
`sidebar.resize` and `split.resize` put the keyboard there: they live in `core::ChromiumCommands`, not in the shared
command list, which must equal the spec's fixture.

Closing (`cx-ten-fixes`): a tab, window or quit asks every page first (`Page::ConfirmLeave`, `ui/leave_window.cc`) and takes nothing apart until all agree; only then `TryCloseForWindow` closes pages by force. New ways to close a tab go through `MainWindow::ConfirmTabs`, never straight to `CloseTabNow`. Fullscreen (`ui/fullscreen_window.cc`): whatever needs the sidebar calls `LeaveFullscreen` first. Site sign-in needs `--disable-chrome-login-prompt` (`engine/cef/app.cc`); its password crosses the UI channel once, in `ask.signin`, and is never logged, stored or sent to a proxy or another host.

Windows and new pages (`cx-bug-fixes`): a tab has at most one live page across normal windows. Selecting it moves the page (`MainWindow::EnsurePage`, `GiveUpPage`) unless it is on screen elsewhere; ask `Shell::OtherWindowWithPage` / `TabShownElsewhere`, never a window's selection. New tabs a page asks for are browsers Chromium makes (`OnPageWantsPage`, `OnPageOpened`), so the opener and form data survive. Chromium answers no DevTools call while a navigation is pending: never hold a request until one is answered (a form's POST gets `PostStandIn` and is sent by `ResendPost`). `site-origins.json` (`core/site_origins`) names the sites whose storage a later run must clear; nothing of a private window goes in. What the system hands over (links, local `.html`/`.htm`/`.xhtml` files) passes `core::peek::LaunchTarget` and nothing else does. Tests: `windows`, `newpage`, `sitestorage` (`tests/hooks/multiwindow_hooks.cc`).

Permissions (`cx-permission-prompts`, spec S3): camera and microphone are asked in the sidebar card (`core/asks.h` `kPermission`, `engine/cef/page.cc` `OnRequestMediaAccessPermission`) with the Mac's wording; a yes or no is remembered per asking origin + page host + kind until quit in normal windows (`Grants::Media`), never in private ones. Location is refused without a question: allowing it makes Chromium contact Google's location service (S8), so it is asked only when `BIRCH_TEST_LOCATION=1` in a test run (`engine::LocationAsksEnabled`). That path never keeps a grant: Chromium stores Accept/Deny per site, so the stored rules are emptied after a no, when the page reloads, leaves, is switched away from or closes, and at every browser creation (`ForgetStoredLocation`). Notifications, screen capture and every other type stay refused. `BIRCH_TEST=perm` (`tests/hooks/perm_hooks.cc`) covers it.
