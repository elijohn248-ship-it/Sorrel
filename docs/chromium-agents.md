# Aureo Chromium edition: agent plan and prompts

Written 2026-11-23 for the owner to paste into Claude Code sessions. It carries out `docs/dual-engine-plan.md` with one change of order the owner asked for on 2026-11-23: **the Chromium edition targets Windows first, then Linux.** The Mac keeps its WebKit edition; a Mac Chromium build is not needed for now.

## How many agents

**11 agent sessions in 5 waves. At most 4 run at once.** More would not be faster: in waves 2–5 they all work in one new codebase, and the slow parts are the engine gate and your checks on Windows, not typing code.

| Wave | Agents (run together) | Starts when |
|---|---|---|
| 1. Prove it | 1 CEF prototype · 2 Qt WebEngine prototype · 3 Shared spec | You have done "Before wave 1" below |
| 2. Foundation | 4 App shell on the chosen engine | You picked an engine from reports 1 and 2 |
| 3. Features | 5 Spaces & sidebar · 6 Command bar & shortcuts · 7 Privacy & extensions · 8 Peek, splits, downloads, Library | Agent 4's branch is merged |
| 4. Windows release | 9 Installer, updater, release script · 10 Security audit | Wave 3 is merged and you tried a Windows build |
| 5. Linux | 11 Linux packaging and release | Agent 9's branch is merged |

### Change of order (owner, 2026-11-25): Linux first, then Windows

Waves 1 and 2 are done (CEF picked; `chromium-shell` merged 2026-11-25). The owner has an Ubuntu machine that is easy to test on; their Windows install is encrypted for school and inconvenient to boot into. So from wave 3 on, **Ubuntu is the edition the owner tests first, and it gets polished before Windows**. Windows keeps building and passing its tests in CI the whole time (so it never falls behind), and the owner tries it once, after Linux is polished. This replaces the order in the table below:

| Wave | Agents | Starts when |
|---|---|---|
| 2b. Arc-style UI host | 4b HTML UI host and its UI-only channel (below) | now |
| 3. Features | 5 Spaces & sidebar · 6 Command bar & shortcuts · 7 Privacy & extensions · 8 Peek, splits, downloads, Library | 4b is merged |
| 4. Linux release | 11 Linux packaging, updater and release script (does agent 9's updater/feed design, for Linux) · then 10 Security audit (Linux) | wave 3 is merged |
| — | **Owner tests the polished Ubuntu build** | wave 4 is merged |
| 5. Windows release | 9 Windows installer and updater (reusing wave 4's feed design) · 10 audit again for Windows | owner is happy with Linux |
| — | **Owner tests Windows once** | wave 5 is merged |

Notes for every agent from wave 3 on:
- "CI on Windows and Linux" still means both, every time. Screenshots, the "things for the owner to try" list and feel checks are written for **Ubuntu** (the owner runs Zorin OS 18.1 = Ubuntu 24.04 base, so CI uses the `ubuntu-24.04` runner). Windows owner checks are collected for wave 5, not asked for now.
- **UI is HTML (owner, 2026-11-25: "I want it to work like Arc did; however that works is fine").** Sidebar, command bar, Peek chrome, Library, switcher and settings are Aureo's own bundled HTML/CSS pages in the UI host from prompt 4b, talking to the app only through its UI-only channel. Rule 4 still holds for everything else: no web page, extension or site ever reaches that channel.
- Model choice (owner, 2026-11-25: fewest tokens that fit the job): Opus for 4b, 7, 9, 10 and 11's updater; Sonnet for 5, 6, 8.

### Prompt 4b: HTML UI host and UI-only channel (branch `chromium-ui-host`)

```text
Follow docs/chromium-agents.md ▸ Shared rules and ▸ Change of order. Your branch: chromium-ui-host. Security-critical: you are building the one approved exception to rule 4.

The owner approved (2026-11-25) a channel between Aureo's OWN bundled UI pages and the app, so the Chromium edition can look and move like Arc. Build it narrowly:
1. UI pages ship inside the app (served from the app's files under an Aureo-only scheme, never from the network or the profile), each in a CEF browser of its own that never loads web content: any navigation away from the UI origin is cancelled, pop-ups refused, no extensions, DevTools off in release builds, UI and web content never share a renderer process.
2. The channel accepts messages only from those UI browsers' main frames; the browser process checks which browser/frame sent each message and never trusts what the renderer claims. Web tabs, iframes, pop-ups, extension pages and private windows' web content get nothing (the channel's JS function must not even exist there).
3. A fixed list of message names, each with a typed argument schema validated in the browser process; unknown names or bad arguments are refused and logged. No message runs script, reads or writes arbitrary files, or returns page content beyond what the UI shows (tab titles, URLs, favicons, state). App -> UI data goes as JSON arguments, never as JavaScript source built from strings.
4. Replace the wave-2 plain sidebar with an HTML sidebar on this host showing the same things (tabs of the current space, selection, new/close tab, address box with the real origin and "Not secure"), styled as a starting point for Arc's look (space gradient background, rounded page card inset beside the sidebar). Put the three motion curves (settle, leave, glide) and reduce-motion handling in one shared CSS/JS file that wave 3 will use. Lay out chromium/ui/web/ so wave-3 agents each own a folder (sidebar/, commandbar/, peek/ + split/ + library/, settings privacy/extensions pages); update the module map in CLAUDE.md ▸ Chromium edition.
5. Tests (CI, Windows and Linux, fresh BIRCH_HOME): every existing shell check still passes through the HTML sidebar; a web page, a cross-origin iframe, a pop-up and an extension page each try to reach the channel and fail (expected/got lines); a UI page cannot be navigated to a web address; unknown/malformed messages are refused; the NetLog check still shows only the fixture server; no UI browser and web tab share a process. Screenshots of the sidebar on Ubuntu as CI artifacts.

Record the approval and its limits in CLAUDE.md ▸ Chromium edition (one short subsection). Don't merge.
```

Waves 1 and 3 are the parallel ones. If a prototype fails its gate (section "Gates" in prompt 1), stop there: that is the plan's stop condition, not a reason to drop protections.

## Before wave 1 (owner)

1. **Merge `dual-engine-plan` into `main`** (it holds this file and the rule change from "WebKit only" to two editions). Without it, agents starting from `main` will refuse Chromium work.
2. **Decide how Windows and Linux builds get compiled.** This Mac can't compile or run Windows programs. Recommended: **GitHub Actions** (free for public repositories, has Windows and Linux machines). That means agents push their task branch to the public `origin` to run the build. The prompts below allow exactly that and nothing more (no releases, no `main`). If you'd rather not, say so and the agents will stop and ask.
3. **Tell agents if you have a Windows PC** (or a free Windows virtual machine, e.g. UTM). Automatic checks run in CI; feel, sign-ins and the installer need you on a real Windows machine.
4. **Proton Pass for testing:** agents 1, 2 and 7 will ask you for an unmodified copy of Proton Pass's Chrome package. The copy in Aureo's profile was patched for WebKit and can't be used, and tests may not download from the Chrome Web Store.

## Things to know up front

- **One repository for everything.** The Chromium edition lives in the existing GitHub repository (`elijohn248-ship-it/Sorrel`) in its own `chromium/` folder, beside the Mac app. Its Windows and Linux downloads go on the same Releases page as the Mac zip and disk image, each with its own file names and update feed.

- **No paid code signing.** Windows will show "Windows protected your PC" on first run (More info ▸ Run anyway), like Gatekeeper's Open Anyway on the Mac. A free option for open-source projects (SignPath Foundation) exists; agent 9 may propose it, you decide.
- **Video codecs:** ready-made CEF and Qt WebEngine builds leave out H.264/AAC and have no Widevine (Netflix-style DRM). Most of YouTube works; some sites won't. The prototypes must report this.
- **Updates must never cross editions.** The Mac's `updates.json` must never offer a Windows build, and a Mac-only release must not break Windows updates. Agent 9 designs this; the update signing key stays on this Mac and never goes into CI.

## Shared rules (every agent reads these)

Every prompt below starts with "Follow `docs/chromium-agents.md` ▸ Shared rules". They are:

1. Read `AGENTS.md`, then `docs/dual-engine-plan.md`, `PROGRESS.md`, and the parts of `CLAUDE.md` your task touches. The stricter rule wins. If this file is missing from `main`, stop: the owner hasn't merged `dual-engine-plan`.
2. Start with `git worktree list` and `git status`. Work only in your own worktree: `cd ~/sorrel && git worktree add ../sorrel-<branch> -b <branch>` (branch name given in your prompt). Never edit, build or run `./build.sh` in `~/sorrel`.
3. New Chromium-edition code lives under `chromium/` (prototypes under `prototypes/<name>/`, shared spec under `spec/`). Don't change the Mac app (`Sources/`, `Resources/`, `build.sh`, `Package.swift`, `tools/release.sh`, the updater, `vendor/`) unless your prompt says so; agent 3 may add one test hook. **Owner rule, 2026-11-25:** a fix or behaviour change to a feature the Mac or iOS edition also has gets a `PARITY.md` row for them (security fixes: change every edition at once); see `CLAUDE.md` ▸ Every change goes to every edition.
4. Security and privacy rules apply to every edition: AGENTS.md 2.2–2.4 and CLAUDE.md "Security invariants". In particular: no telemetry or new runtime network destinations (Chromium's own Google services must be switched off and proven off), private windows leave nothing on disk, permissions are never auto-granted, the address bar shows the real origin, blocking is on by default, updates install only with a verified signature, and no web page ever gets a bridge into the app. **Never ship or test with `--no-sandbox`** or any switch that disables Chromium's sandbox.
5. Dependencies (CEF, Qt, compilers, uBOL) are pinned to an exact version with a checksum, and their source and license are recorded in `chromium/THIRD_PARTY.md`. Downloaded binaries never go into git (add them to `.gitignore`). Don't install toolchains on this Mac or add Homebrew without asking the owner.
6. **CI:** you may add your own workflow file `.github/workflows/<branch>.yml` and push **your task branch only** to `origin` to run it (the repository is public: no secrets, keys, tokens, personal data or real-profile data in commits, logs or artifacts). Workflows must not publish releases, use repository secrets, or run on `main`. To read runs and artifacts, use the GitHub REST API with the token in `~/.config/sorrel/github-token` read-only; never print it. Never push `main`, tags or other branches.
7. Tests never touch a real profile. The Chromium edition takes its profile folder from `BIRCH_HOME` when set; every test sets it to a fresh scratch folder, and with it set, site data stays in memory. Test hooks are `BIRCH_*` environment variables (`BIRCH_HOME`, `BIRCH_OPEN`, `BIRCH_DELAY`, `BIRCH_SNAPSHOT`, plus your own), logging `<area>: expected=… got=…` lines, the same pattern as the Mac's `SORREL_*` hooks. On the owner's machine, test windows stay in the background.
8. Zero compiler warnings in Aureo's own code (MSVC `/W4`, GCC/Clang `-Wall -Wextra`); record any third-party header warnings you can't avoid in `CLAUDE.md` ▸ Chromium edition.
9. Docs: keep a short **"Chromium edition"** section in `CLAUDE.md` (create it if missing; edit only your own subsection) and add your handoff line to the top of `PROGRESS.md`. Don't rewrite other sections.
10. Before saying done: commit on your branch, merge `main` into it, make CI green, rerun your checks, and report in plain words what was verified (and where: CI on Windows/Linux, or the owner) and what wasn't. **The owner decides merges**; don't merge into `main`. Stop and ask when a rule blocks you, rather than working around it.

---

## Wave 1

### Prompt 1: CEF prototype (branch `chromium-cef-proto`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: chromium-cef-proto. You are milestone 2 of docs/dual-engine-plan.md for CEF (Chromium Embedded Framework), Windows first, Linux second. Another agent is building the same prototype on Qt WebEngine at the same time; you'll be compared on the same gates, so be honest about failures.

Build a small throwaway browser in prototypes/cef/ (C++, CMake), compiled for Windows x64 and Linux x64 in GitHub Actions (.github/workflows/chromium-cef-proto.yml). Pin the latest CEF stable build from the official CEF automated builds (version + checksum in THIRD_PARTY.md, cached in CI). It is not the product: no sidebar polish, just enough window to test.

Gates (each gets PASS / FAIL / NOT TESTED with evidence, run in CI on Windows unless noted):
1. Two tabs, back/forward/reload, address bar showing the committed URL's real origin (a punycode lookalike shows as punycode), page teardown, a crashed renderer recovers to an error page.
2. Separate normal and private storage: a private window's cookies, cache and history are gone from disk after it closes (inspect the scratch folder).
3. A download into a scratch folder, with Windows' Mark of the Web (Zone.Identifier) set.
4. Sandbox: renderer/GPU processes run sandboxed on Windows (check the process command lines and Chromium's sandbox status page). Report what whole-app confinement exists or doesn't on Windows. Never use --no-sandbox.
5. Network: with BIRCH_HOME set, run against local fixtures only and record a NetLog (--log-net-log). The only connections allowed are to the local fixture server. List every Google/Chromium background service you had to switch off and how.
6. Permissions: camera/mic/location/notifications requests reach your code and are refused by default; nothing auto-granted.
7. HTTPS: a bad certificate shows an error, never loads silently.
8. Extensions: load uBlock Origin Lite's Chromium MV3 build (pinned upstream release, unmodified) and prove a known ad/tracker request is blocked. Then Proton Pass: ask the owner for an unmodified Chrome package (don't download from the Chrome Web Store, don't use the copy in Aureo's profile). Report whether it loads, its pop-up opens, and whether Chrome Web Store installs are possible at all in CEF.
9. Interface: say how Aureo's Arc-style sidebar would be built on CEF (CEF Views, native Win32/GTK, or HTML). If HTML, it needs a channel between Aureo's own UI page and the app: that is rule 4 territory, so describe how it is kept unreachable from web content and flag it for the owner; don't build it without approval.
10. Codecs and DRM: which of H.264, AAC, VP9, AV1, Opus play; Widevine yes/no.
11. Linux: the same build compiles and gates 1, 2, 5 pass on ubuntu-latest (headless via Xvfb is fine). Note the Ubuntu 24.04 user-namespace/AppArmor sandbox issue and how it would be handled without disabling the sandbox.
12. Cost: download size, installed size, idle memory with one blank tab, CI build time, how often CEF ships security updates and what updating it takes.

Deliver prototypes/cef/REPORT.md with the gate table, evidence (log excerpts, not page content), licenses, and your recommendation. Put "Wave 1: CEF prototype" in PROGRESS.md. Don't merge.
```

### Prompt 2: Qt WebEngine prototype (branch `chromium-qt-proto`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: chromium-qt-proto. You are milestone 2 of docs/dual-engine-plan.md for Qt WebEngine (Chromium inside Qt), Windows first, Linux second. Another agent is building the same prototype on CEF at the same time; you'll be compared on the same gates, so be honest about failures.

Build a small throwaway browser in prototypes/qt/ (C++ with Qt Widgets or QML, CMake), compiled for Windows x64 and Linux x64 in GitHub Actions (.github/workflows/chromium-qt-proto.yml). Pin the newest Qt release whose WebEngine has the extension manager (6.10 or later), installed in CI with a pinned aqtinstall (versions + checksums in THIRD_PARTY.md, cached). Use Qt under the LGPL/GPL (Aureo is GPL-3.0); no Qt account, no commercial licence. It is not the product: just enough window to test.

Run exactly the same 12 gates as the CEF prototype, word for word (copy them from docs/chromium-agents.md ▸ Prompt 1), with these Qt specifics:
- Gate 5: Qt WebEngine's Chromium flags via QTWEBENGINE_CHROMIUM_FLAGS; record the NetLog the same way.
- Gate 8: use QWebEngineExtensionManager for uBOL Lite (Chromium MV3 build, pinned upstream, unmodified) and Proton Pass (ask the owner for an unmodified package; no Chrome Web Store download, not the copy in Aureo's profile). Note Qt documents no extensions in off-the-record profiles; say what that means for private windows.
- Gate 9: Qt draws the sidebar natively (QML or Widgets), so say how far Arc-style gradients, grain, hover reveal and smooth motion get you, with a screenshot from CI.
- Gate 12: also record which Chromium version this Qt release is based on and how quickly Qt ships Chromium security fixes compared with Chrome; an engine that lags months behind security fixes is a FAIL for gate 12.

Deliver prototypes/qt/REPORT.md with the gate table, evidence (log excerpts, not page content), licenses, and your recommendation. Put "Wave 1: Qt WebEngine prototype" in PROGRESS.md. Don't merge.
```

### Prompt 3: Shared spec and fixtures (branch `birch-spec`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: birch-spec. Goal: the Chromium edition (written in C++, possibly Qt) must behave like the Mac app without sharing its Swift code. You write the language-neutral specification and test fixtures it will be built and tested against, taken from the real Mac code. Read the Mac source; don't change its behaviour.

Write spec/ with one Markdown file per area plus JSON fixtures (input -> expected output):
1. Saved data: state.json (AppState, windows, spaces, items, folders, splits, favorites, theme), settings.json (every field, its default, and what an old file without it decodes to), keybindings (the defaults Aureo writes to keybindings.default.json), archive.json, history.json, bangs.json. Mark which fields are portable between editions and which are WebKit-only (interactionState and other opaque engine state are never shared).
2. Typed text -> URL (Resolver), bangs (bundled + custom), URL cleaning (URLCleaner), address-box display (Site.display: leading www., long-host trimming, punycode), HTTPS-first rules (which hosts are upgraded, which never are).
3. Behaviour rules: tab sleep and archive timing (including memory-pressure intervals and Never), Peek decisions (which links open in Peek, excluded sites), split rules (2–4 panes, favorites never in splits, closing panes), Control+Tab recency, space colours (Theme.soften, gradient stops, grain, brightness) with numeric fixtures.
4. Security invariants as checkable statements, each with how a test would prove it in a Chromium edition.

Fixtures must come from the real Swift code, not from reading it by eye: add one test hook, SORREL_SPECDUMP=<scratch dir>, as its own `if env[...]` block in App.swift (see CLAUDE.md ▸ Working in parallel ▸ collision hotspots), that runs the real functions on your inputs and writes the JSON. Run it with build/SorrelTest.app in your worktree (./build.sh is fine there) and a fresh /private/tmp scratch SORREL_HOME. Verify: swift build and swift build -c release pass with no new warnings, and nearby hooks still pass (SORREL_TABRECENCYTEST=1, SORREL_BRIGHTNESSTEST=<dir>). The real profile is never read.

Add spec/README.md saying how an edition proves it matches (load each fixture, compare) and the version number of the spec. Put "Wave 1: shared spec" in PROGRESS.md. Don't merge.
```

---

## Wave 2

Before pasting prompt 4, read `prototypes/cef/REPORT.md` and `prototypes/qt/REPORT.md` (on their branches), pick one, and write it on the first line. Merge `birch-spec` first.

### Prompt 4: App shell on the chosen engine (branch `chromium-shell`)

```text
ENGINE: <owner writes CEF or Qt WebEngine here>

Follow docs/chromium-agents.md ▸ Shared rules. Your branch: chromium-shell. The owner picked the engine above after reading both prototype reports. If the line above is still a placeholder, stop and ask. Read that engine's REPORT.md (git show chromium-cef-proto:prototypes/cef/REPORT.md or chromium-qt-proto:prototypes/qt/REPORT.md) and spec/. Start chromium/ fresh: reuse what the prototype proved, not its throwaway code.

Build the foundation four other agents will work in at the same time after you, so the layout matters most:
1. chromium/ layout with clear modules and one owner each: core/ (spec model: spaces, items, windows, settings, persistence, all engine-free and UI-free), engine/ (the only code that touches CEF/Qt WebEngine), ui/ (windows, sidebar, controls), platform/ (Windows/Linux paths, file pickers, notifications), tests/. Write the module map into CLAUDE.md ▸ Chromium edition, with which wave-3 agent owns which folder.
2. core/ loads and saves state.json/settings.json per spec/ and passes every spec fixture it covers (a test runner that loads spec/ fixtures and prints expected/got).
3. A working browser: one window, a plain sidebar listing the current space's tabs, address bar showing the real origin, new/close/select tab, back/forward/reload, private window (non-persistent, nothing on disk after close), downloads to the user's Downloads folder with Mark of the Web, profile at %LOCALAPPDATA%\Birch (Windows) and ~/.local/share/birch (Linux), BIRCH_HOME for tests.
4. All the prototype's privacy settings carried over (Google services off, NetLog check against local fixtures only, sandbox on, permissions refused by default). Make the NetLog check a CI test that fails the build if anything but the fixture server is contacted.
5. CI (.github/workflows/chromium-shell.yml) builds and tests on windows-latest and ubuntu-latest and uploads a Windows zip as a CI artifact (not a release). Name: "Aureo (Chromium) for Windows". Aureo's existing birch-leaf icon from Resources/AppIcon.icns converted to .ico/.png at build time.

Report what CI verified on Windows and Linux, and give the owner one specific thing to try on a Windows machine (download the CI zip, unpack, run) and what to paste back. Don't merge.
```

---

## Wave 3 (paste all four after `chromium-shell` is merged)

### Prompt 5: Spaces, favorites and the sidebar (branch `cx-spaces-sidebar`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: cx-spaces-sidebar. You own chromium/ui/sidebar/ and the space/favorite/folder parts of chromium/core/ (see CLAUDE.md ▸ Chromium edition ▸ module map); three other agents work in chromium/ at the same time, so keep diffs elsewhere tiny.

Bring over, matching spec/ and the Mac behaviour described in CLAUDE.md ▸ How the pieces behave: spaces (name, emoji, colours with soften/gradient/grain/brightness from the spec fixtures, separate logins per space as separate engine storage), favorites shared across spaces, pinned tabs and folders per space, drag to reorder, the sidebar's pinned/hidden/hover-peek modes with the same settings (reveal width, delay, speed), space switching (click, shortcut; two-finger swipe where the platform offers it), session restore of windows and selections, archiving and tab sleeping (sleep releases the engine page and keeps its URL).

Motion: use one shared set of three curves (settle, leave, glide) like the Mac's Motion helpers, respect the OS's reduce-motion setting. Tests: hooks that check order, restore after relaunch (fresh scratch profile), theme fixtures and sleep/archive timing, in CI on Windows and Linux; screenshots as CI artifacts. Hover and swipe feel are the owner's to judge: give them a short list of things to try.
```

### Prompt 6: Command bar, bangs and shortcuts (branch `cx-commandbar`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: cx-commandbar. You own chromium/ui/commandbar/ and the commands/keybindings parts of chromium/core/; three other agents work in chromium/ at the same time, so keep diffs elsewhere tiny.

Bring over, matching spec/ and CLAUDE.md ▸ How the pieces behave ▸ Command bar and Control+Tab: the centered new-tab bar (Ctrl+T) and in-place address editing (Ctrl+L), typed text -> URL and bangs exactly per the spec fixtures, suggestions from history/open tabs/commands (search suggestions only from the same provider and under the same setting as the Mac; no new network destination), the commands registry with remappable keybindings (keybindings.json, same command ids as the Mac; Windows/Linux use Ctrl where the Mac uses Cmd, and document the mapping), Control+Tab recency with the switcher, and the menus/shortcuts that exist on the Mac where the platform allows.

Tests: every spec fixture for the resolver/bangs/keybindings passes in CI on Windows and Linux; hooks for typing into the bar and for recency order. Typing feel is the owner's.
```

### Prompt 7: Privacy, blocking and extensions (branch `cx-privacy-extensions`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: cx-privacy-extensions. You own chromium/engine/privacy/ and chromium/engine/extensions/ and the Privacy/Extensions settings pages; three other agents work in chromium/ at the same time. This is the security-critical branch: re-read AGENTS.md 2.3 and CLAUDE.md ▸ Security behaviour before starting.

Bring over: built-in uBlock Origin Lite (Chromium MV3, pinned upstream, unmodified; updates only with the same "more permissions = ask first" rule as the Mac), a per-site blocking toggle (never a global off switch), HTTPS-first with Aureo's own not-secure warning whose Continue works only from that warning, permission prompts for camera/mic/location/notifications (never auto-granted, never remembered in private windows, hidden tabs refused), asking before opening other apps (except clicked mailto/tel), refusing main-frame data: navigations, downloads a page starts without a click asking once per site, JavaScript dialogs from hidden tabs cancelled, Clear Browsing Data with time ranges, Forget This Site, and the Chromium identity: the engine's own honest Chrome user agent with client hints reduced to the minimum; propose it to the owner before shipping (don't copy the Mac's Safari identity). Extensions: adding unpacked/packaged extensions, Proton Pass end to end (ask the owner for an unmodified package; no Chrome Web Store downloads from tests), and whether Chrome Web Store installs can be offered to users safely; if they need a bridge from the store page into the app, stop and ask (rule 4).

Tests in CI on Windows and Linux: each item above gets a hook with expected/got lines, plus the NetLog check (only local fixtures contacted, with uBOL on). Signed-in Proton Pass is the owner's: give them exact steps and what to paste back.
```

### Prompt 8: Peek, split view, downloads and Library (branch `cx-peek-split-library`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: cx-peek-split-library. You own chromium/ui/peek/, chromium/ui/split/, chromium/ui/library/ and the downloads/history parts of chromium/core/; three other agents work in chromium/ at the same time.

Bring over, matching spec/ and CLAUDE.md ▸ How the pieces behave: Peek (links to other sites open in a preview over the page, expand/close, excluded search engines, off for script-opened windows so sign-in pop-ups work), split view (2–4 panes as one sidebar item, focus follows the clicked pane, all the Mac's ways in/out), mini windows for links from other apps and private windows (isolated storage, never restored), downloads (progress in the sidebar, the Library button, recent list, open/show in folder; private downloads leave no record), Library with Downloads, History (search, delete one, Forget site) and Archive, Free Up Memory. Media mini player and Picture in Picture can wait; note them as not done.

Tests in CI on Windows and Linux: hooks with expected/got lines for each feature, including that a private window's download leaves nothing in history or downloads.json. Feel and drag-and-drop are the owner's.
```

---

## Wave 3b: UI polish contract (audit 2026-11-28)

This is the contract for the two UI polish agents (12 HTML, 13 native). It replaces the planned `ui-polish.md` reference, which was never written. The audit was read-only, apart from one harness safety fix (see Tests). Mac WebKit stays the design reference. Its measurements come from `Sources/Sorrel/Sidebar.swift`, `MainWindow.swift`, `Split.swift` and `Support.swift` (Motion). No Mac screenshots exist in the repository, and the Mac app can't run on the Linux audit host, so Mac targets are quoted from source.

### Baseline (verified live 2026-11-28)

- **Start from branch `cx-ui-polish`**, which holds this contract. It is `cx-peek-split-library` @ `5fc42f8` plus this commit. It is local and unpushed: no CI has run on it, and Windows has not been built at this commit.
- `5fc42f8` is 44 commits ahead of `main` (`50bfb7b` = `origin/main`) and 0 behind. By ancestry it contains `codex/linux-frameless-sidebar`, `codex/zorin-sidebar-layout`, `cx-privacy-extensions` and `origin/codex/linux-sidebar-polish`. It lacks two things: `origin/cx-commandbar` `89a48fc` (PROGRESS.md only) and local `main` `7530428` (the condensed AGENTS/CLAUDE docs and the `docs/agent-reference/archive/` restore). Merging needs the owner's approval. Do not build on `site-permissions`, which has another session's uncommitted `core/ui_channel.*` work.
- Local Linux build of the clean `5fc42f8` worktree: `/tmp/birch-combined-build` (CEF 158.0.3, deps `/tmp/birch-zorin-deps`). An incremental rebuild was a no-op. On Xvfb 1440×900 with Openbox, these harness groups pass: shell, channel, updateui, sidebar (+restore), sidebarlayout, commandbar, library, peek, split (+restore), find, import, settings, motion (including the motion lint), sitecontrols and asks. The unit checks also pass: spec 756/756 across 18 fixtures, ui-channel 422, sidebar-store 60/60, commandbar 30, import 157 and the grain SHA-256. Not run locally: private, download, perm, tls, privacy, blocking, identity, clear, popup, memory, netlog and sandbox.

### Reference screenshots (baseline `5fc42f8`, Linux, Xvfb + Openbox)

The images in `docs/screenshots/chromium-ui-baseline-5fc42f8/` are cropped to the window (1280×840) and show test fixture content only. They are quantized to 256 colours to keep the repository small, so take colour values from fresh harness output, not from these files. Each defect below names the image that shows it. After every change, regenerate the same set with the harness and compare.

| File | Scenario |
|---|---|
| `sidebar.png` | shell: one tab, site-control lines, Linux caption row |
| `spaces-sidebar.png` | sidebar: favorites tile, pinned folder, sections |
| `sidebar-private.png` | channel: private window, dark gradient, top-strip seam |
| `sidebar-short.png` | sidebarlayout: overflowing tab list, classic scrollbar |
| `commandbar-bar.png`, `commandbar-switcher.png` | commandbar: bar and Control+Tab tiles |
| `peek.png`, `split-three.png`, `find.png` | Peek sheet and card, 3-pane split, find bar in a split |
| `settings.png`, `import.png` | Settings and Import cards |

### Prioritized defects

Category tags: **H** = HTML/CSS, **J** = JavaScript in `ui/web`, **N** = native CEF integration, **P** = platform-specific.

| ID | Pri | Cat | Defect (evidence) | Target |
|---|---|---|---|---|
| D1 | P0 | H | An overflowing tab list shows the classic GTK scrollbar: a white track and arrow buttons (`sidebar-short.png`). | Thin scrollbar with no buttons and a transparent track. The thumb is `color-mix(in srgb, var(--text) 30%, transparent)`, about 6 px wide with a 3 px radius. It goes in `shared/base.css` so the Library, archive, Settings and Import lists use it too. |
| D2 | P0 | H/J | Tab rows have no leading icon; every row is bare text (`sidebar.png`, `split-three.png`). The Mac draws a 16 px favicon, or a globe, 9 px before the title. | A 16×16 leading slot on every tab, pinned and split row. Sites get a monogram: the first letter of the registrable host, 10 px semibold, on a 4 px-radius tile. Its colour comes from a deterministic hash of the host into an 8-colour token palette. Bundled pages get an Aureo mark, folders a folder SVG and splits a split SVG. The ◫ text glyph goes. Real favicons are deferred (see Restrictions). |
| D3 | P0 | H (+N/P) | On Linux the chrome stacks a 20 px flat move strip, a caption row (× − □) and a nav row. The address pill sits 80 px below the sidebar page top. The strip is the flat surround colour above the sidebar gradient, a visible band in private windows (`sidebar.png`, `sidebar-private.png`). | **H:** with `windowControls`, the caption buttons and nav share one 32 px row: close, minimize and maximize at 28 px, a 6 px gap, back/forward/reload, then the sidebar toggle at the right edge. The pill top is ≤ 48 px from the sidebar page top (today 80). **N2 (optional spike):** see Prompt 13. |
| D4 | P0 | H/J | Site controls are 1–2 permanent text lines under the address pill: "Blocking is on for … Turn off" and "Open uBlock Origin Lite settings". They take 24–48 px and truncate ("Turn…") (`sidebar.png`, `peek.png`). On the Mac they are an icon inside the pill, plus a command and a toast. | A 24×24 shield button at the pill's trailing edge, inside the pill. It opens the existing site-controls items as a menu that uses the `.menu` component. Blocking off shows the shield in `--not-secure` colour, with an accessible label saying so. Nothing renders below the pill while blocking is on. Use the existing messages: `siteblock.set`, `ubol.open`, `clear.*`. |
| D5 | P0 | H | Control+Tab tile titles clip their descenders ("page" renders as "paqe"). Cause: the 92 px tile with 12 px padding leaves 68 px, and the content needs about 77 px (`commandbar-switcher.png`). | Content fits with no clipping. For every `.tile .name`, `scrollHeight ≤ clientHeight` and the line-height is ≥ 1.3. Either reduce the padding to 8 px and the avatar to 28 px, or raise the tile to 100 px. |
| D6 | P1 | H | Row hover is white at 42 %, which washes out light gradients; selected is white at 78 %. Both diverge from the Mac `SidebarRowView`. | Light themes: hover `rgba(0,0,0,.06)`, selected `rgba(255,255,255,.85)` with `0 1px 2px rgba(0,0,0,.08)`. Dark, private and dark-theme: hover `rgba(255,255,255,.08)`, selected `rgba(255,255,255,.20)`. Highlights crossfade through `--fade-glide` only. |
| D7 | P1 | H | The design system is duplicated. `--card/--card-line/--hover/--accent/--bad` (with `.private` twins) are redefined in commandbar, find, import, peek and settings. The sidebar-only `:root.dark` sits in `sidebar.css`. Radii come in 8 values (2–12 px), font sizes in 9 values (10–18 px), and shadows are ad-hoc (`#0002`, …). | One token set in `shared/base.css`, with light, `.dark` and `.private` variants. Surfaces: `--surface`, `--surface-line`, `--hover`, `--selected`, `--accent`, `--accent-text`, `--danger`, `--good`, `--focus-ring`. Type: 11, 12, 13, 15 and 18 px (`--font-xs…xl`). Radius: 4, 6, 8, 10 and 12 px (`--radius-xs…xl`). Two shadows: `--shadow-sm` and `--shadow-md`. Page CSS uses the tokens only (see the lint). |
| D8 | P1 | J/H | Overlay pages (command bar, switcher, find, Peek strip, Settings, Import, split grip) go dark only for private windows. A dark space theme gives a dark sidebar beside a light command bar. | A shared helper, `shared/theme.js` (or part of `channel.js`), applies `.dark` with the sidebar's rule: private, or the mean stop luminance below 0.55, or no stops and OS dark. It uses the `colors` and `private` fields each page's show/state message already carries: command bar, switcher, find, Peek, Settings and Import all do. The split grip has only `background`, so it uses that colour's luminance. No native change is needed. |
| D9 | P1 | H | Icons mix text glyphs (× − □ ⋯ ◫ ◈ and the tab-close ×) with 1.7-stroke SVGs. Their weight and baseline depend on the font. | Every chrome icon comes from one same-origin sprite, `shared/icons.svg` (`.svg` is already embeddable), drawn in a 16 px box with stroke 1.6–1.7, round caps and `currentColor`. User-chosen emoji space icons stay. |
| D10 | P1 | N+H | Sleeping tabs and loading tabs look the same as live, idle tabs. The Mac shows the icon at 0.55 alpha when asleep and a spinner in place of the icon while loading. The row JSON has no such fields. | **N1** adds `asleep`, `loading` and `host` to rows. **H:** an asleep row shows its icon at opacity 0.55. A loading row shows a 12 px spinner in the icon slot. The spinner exists only while `loading` is true (no idle animation). Under Reduce Motion it is a static ring. |
| D11 | P1 | N | A split view has no focused-pane indicator, so the user can't see which pane the address box, Ctrl+L and Ctrl+W act on (`split-three.png`). The Mac draws a 2 px border: black at 45 % on light themes, white at 85 % on dark. Unfocused panes get 0.5 px black at 15 %. | **N3:** a native focus ring on the focused pane, only while split, in those colours. It must not add browser views or renderers. |
| D12 | P2 | H | Favorites are 54 px tiles in 3 columns with a letter and a truncated title. The Mac uses 44 px icon-only tiles in up to 4 columns. | Tiles 44 px high, columns = min(count, 4), 6 px gap, 20 px icon (monogram until favicons are approved). The title moves to `title`/`aria-label`. |
| D13 | P2 | H | Settings and Import controls use the native select and checkbox look. Accents are inconsistent: blue toggles and an Import button beside a lavender nav selection. A mouse-selected nav item keeps a focus ring (`settings.png`, `import.png`). | Styled `select` (appearance none, an SVG chevron from the sprite). Checkboxes and toggles use `accent-color: var(--accent)`. One accent. Focus rings only on `:focus-visible`. |
| D14 | P2 | H | Focus ring colour is hard-coded (`rgba(80,90,255,.5)`). Contrast is unverified on gradients and in private windows. | `--focus-ring` token, 2 px, 1 px offset, ≥ 3:1 against the pill and the gradient in the default light theme, a dark theme and private. |
| D15 | P2 | P | A pinned sidebar blends into a solid native surround over its last 8 px. When the gradient's right edge varies vertically, this reads as a soft seam (`sidebar-private.png`). | Accepted limitation, no work: CEF panels paint one colour. |

Not defects: the command bar, find bar and Settings card are square-cornered rectangles over page content. CEF windowed browsers cannot be transparent (`cef_types.h`: `background_color` alpha 0 means opaque white for windowed browsers). True rounded corners or shadows over arbitrary pages would therefore need off-screen rendering, which is rejected for cost. Design these surfaces for a rectangle: a 1 px `--surface-line` hairline, no radius on the outermost surface, and inner elements may be rounded. The Linux frameless window and its caption controls are Linux-only; Windows keeps its native frame.

### Visual acceptance criteria (all measured in the CEF harness screenshots and DOM, light, dark and private)

1. Sidebar chrome, Linux: pill top ≤ 48 px from the sidebar page top; one 32 px control row. Windows (no `windowControls`): pill top ≤ 44 px.
2. Address pill: 34 px high, `--radius-lg` (10 px), 13 px text. The site-control button is inside it. Nothing sits between the pill and the space heading except an 8–12 px gap.
3. Tab row: 34 px high. 16 px icon slot at `10px + depth × 14px`, 8 px icon-to-title gap. 13 px regular title, single line with an ellipsis. Close button: 24×24 hit area, 10 px SVG glyph. Section labels: 22 px high, 11 px semibold, `--text-soft`.
4. No text-glyph icons remain in `ui/web/**/*.html|js` (the lint below enforces this). Every icon is from `shared/icons.svg`.
5. Scrollbars: no arrow buttons and no opaque track anywhere (`sidebar-short.png` regenerated shows a thin thumb only).
6. Tokens: `shared/base.css` is the only stylesheet with colour literals. The one exception is the window-close red, `--danger-strong`, also a token. Font sizes and radii in page CSS use the token scales only.
7. Text contrast: ≥ 4.5:1 for titles and the address; ≥ 3:1 for `--text-soft` labels and the focus ring. Check the default light theme, one dark theme (mean luminance < 0.55) and private.
8. Overlays follow the sidebar's light/dark decision in the same window.
9. Motion: every transition still uses the shared tokens and BirchMotion; the existing `motion` group and the motion lint pass unchanged. Reduce Motion drops movement and keeps fades. Nothing animates while idle. The only infinite animations are those already present plus the loading spinner, and each one runs only while its state is active.
10. Resources: no new browser views, renderers, timers or polling. Use the same measurement as the baseline: fresh `BIRCH_HOME`, `BIRCH_SHOW=1 BIRCH_DELAY=75`, no `BIRCH_TEST`, welcome page, private Xvfb. Wait 25 s, then sample `utime+stime` from `/proc/<pid>/stat` and `VmRSS` for every Aureo process over 30 s. **Baseline `5fc42f8`:** total idle CPU 0.20 % (browser 0.17 %, busiest renderer 0.03 %, GPU 0.00 %); 7 renderers at 77–148 MiB RSS; browser 284 MiB; GPU 164 MiB. Targets: total idle CPU ≤ 0.5 %, and no process type's RSS more than 5 % above baseline. Report both sets of numbers.
11. Accessibility: every control has an accessible name, Tab reaches every control in visual order, `:focus-visible` rings appear only for keyboard focus, and new menus are reachable and closable with the keyboard (Escape).
12. The ×/−/□ control group, nav buttons, site-control button and row close buttons each keep a hit target of at least 24×24 px.

### Standalone HTML preview (none exists; specified, owned by Prompt 12)

`channel.js` already runs without the native object (`Birch.available === false`), so a test-only mock is enough. It must never be compiled in: `tools/embed_ui.py` embeds only `chromium/ui/web/`.

- `chromium/tests/preview/serve.py` (Python stdlib only, bound to `127.0.0.1`, prints its URL). It serves `/<page>/…` from `ui/web/<page>/` and `/<page>/shared/…` from `ui/web/shared/`, mirroring `birch-ui://`. It sends the exact `kCsp` string, read from `engine/cef/ui_scheme.cc` at start-up so it cannot drift, plus `nosniff` and `no-store`. It rewrites only `index.html`, inserting `<script src="__preview/mock.js" defer></script>` before the first script tag. An index page at `/` links every page × state.
- `chromium/tests/preview/mock.js` defines `window.birchUI` with `send` (records into `window.__previewSent` and `console.debug`) and `onMessage`. On `DOMContentLoaded` it appends `<script src="__preview/state.js?page=…&state=…">`. `connect-src 'none'` forbids fetch; a script element is allowed. That script is generated by the server from JSON and calls `__previewReplay([...messages])` in order. Query flags `?dark=1`, `?private=1` and `?reduced=1` pick the state variants. Reduce Motion is the OS media query, so the preview notes it rather than faking it.
- `chromium/tests/preview/states/<page>/<state>.json` hold deterministic message lists, hand-written from the JSON builders in `core/ui_channel.cc`, with fixed UUIDs, titles and colours and no time-based values. Minimum set: sidebar `default`, `overflow` (40 rows), `favorites-folders`, `private`, `dark-theme`, `split`, `blocking-off`, `asleep-loading` (uses the N1 fields); commandbar `bar`, `switcher`; find `result`; peek `strip`; settings `memory`; import `choose`.
- Use: `python3 -I chromium/tests/preview/serve.py --port 8765`, then open, for example, `http://127.0.0.1:8765/sidebar/index.html?state=overflow` at 250×840 in any Chromium-based browser. In Claude Code that is the built-in browser pane, which needs no new dependency. It is for iteration only. **Acceptance screenshots always come from the CEF harness**, because preview fonts, scrollbars and CSP behaviour can differ.

### Architectural restrictions (binding)

- Keep CEF Views, the bundled HTML/CSS/JS, `shared/motion.*`, `channel.js` and `RoundedCard`. No UI framework, no build step, no npm, no web fonts from the network, no new dependency.
- No new UI→app message, and no widening of `core/ui_channel.cc` schemas, without the owner. App→UI data may gain only the output fields named in N1. CSP stays byte-identical: no `unsafe-inline` and no new sources.
- **Favicons are out of scope** until the owner decides. Fetching them adds requests (page-declared, possibly third-party icon URLs, via `CefBrowserHost::DownloadImage`). That needs approval under "no new outbound requests". Private windows must never store them. The monogram is the fallback design.
- No transparency or off-screen rendering experiments, and no extra browser views, renderers, timers or native polling.
- Native work touches only the files listed for Prompt 13. Diffs in `ui/main_window.cc` stay minimal (shared hotspot).
- Every change keeps the existing harness groups green. The channel isolation checks are untouchable.
- Parity: these are Chromium catch-ups to existing Mac behaviour (icons, row states, split focus ring, row colours) and create no Mac or iOS rows. Record any intentional divergence in `PARITY.md`.

### File ownership (non-overlapping)

| Prompt 12, HTML/JS (Sonnet) | Prompt 13, native (Sonnet; escalate only if N2's hit-testing needs design) |
|---|---|
| `chromium/ui/web/**` (all pages, `shared/*`, new `shared/icons.svg`, `shared/theme.js`) | `chromium/core/store.h` (`SidebarRow` fields), `chromium/core/ui_channel.{h,cc}` (row JSON only) |
| `chromium/ui/web/README.md` | `chromium/ui/main_window.cc` (fill the N1 fields in the existing row loop at `st.rows = …`), `chromium/ui/split/**` (N3) |
| `chromium/tests/preview/**` (new) | `chromium/ui/sidebar/features.cc` (`LayoutSidebar`, N2 spike only) |
| `chromium/tests/harness/run_tests.py`: only `motion_lint()` and a new `ui_lint()` called from `test_motion()` | `chromium/tests/unit/ui_channel_tests.cc`, `chromium/tests/unit/sidebar_store_tests.cc`, `chromium/tests/hooks/{sidebar,split,sidebar_layout}_hooks.cc` |

Shared ledgers (`PROGRESS.md`, `BUGS.md`, `PARITY.md`) are append-only, one entry per agent, and the integrator resolves any conflicts. Prompt 12 must not edit C++. Prompt 13 must not edit `ui/web/**`, except to add a `data-*` attribute that a hook needs, agreed in its report.

### Required order and dependencies

1. **Prompt 12, phase A:** tokens, `ui_lint`, the preview and the icons (D7, D9, D14, D1). Gate: all existing groups green, plus lint.
2. **Prompt 12, phase B** (after A): sidebar layout and rows (D3-H, D4, D2, D6, D12), overlays (D5, D8, D13). It renders `asleep`/`loading` when present and treats missing fields as false, so it does **not** wait for Prompt 13.
3. **Prompt 13** runs in parallel with 12-B (no shared files): N1 row fields (with JSON shape fixed below), N3 split focus ring, then the N2 spike last.
4. **Integration** (owner-approved): merge 12 and 13 into `cx-ui-polish`, rebuild, run the full harness and screenshot set, then CI on Windows and Ubuntu 24.04 (pushing needs the owner's go-ahead).

**N1 JSON shape (fixed now):** every row object gains `"asleep": bool` (no live engine page), `"loading": bool` and `"host": string` (the display host of the row's target URL, with punycode shown as `site.cc` shows it; empty for folders and bundled pages). Split rows also report `asleep`/`loading` for their selected pane. Values are app→UI JSON only, rendered with `textContent`. The page refreshes on load start/stop through the existing `Refresh()` path: no new timer.

**N2 (optional; skip unless it passes):** on Linux, extend the sidebar overlay to `y = 0` so its gradient fills the 20 px move strip, keeping the existing `SetDraggableRegions` grip and four-pixel resize border. HTML pads its top by 20 px when `windowControls` is set. Accept only if all existing `sidebarlayout` drag, resize and maximize checks still pass on Xvfb+Openbox and the owner confirms a drag on Zorin Wayland (CEF overlay widgets may swallow the non-client hit test). Otherwise revert it and report: D3-H alone is acceptable.

**Native assignment verdict:** necessary but small. N1 and N3 are each roughly 30–80 lines and cannot be done in HTML. N2 is an optional spike. Skip Prompt 13 entirely only if the owner accepts no sleep/loading row states and no split focus ring.

### Test commands

Local Linux, the same steps as CI. **Never run GUI tests on the owner's display.** The harness now removes `WAYLAND_DISPLAY`/`WAYLAND_SOCKET` and sets `XDG_SESSION_TYPE=x11` itself. Before that fix, a run under `xvfb-run` from a Wayland desktop opened its windows on the physical monitors.

```
# build (deps already at /tmp/birch-zorin-deps; otherwise fetch_deps.py as in CLAUDE.md ▸ Chromium edition ▸ Build)
cmake -S chromium -B /tmp/birch-ui-polish-build -DBIRCH_DEPS=/tmp/birch-zorin-deps -DCEF_ROOT=/tmp/birch-zorin-deps/cef
cmake --build /tmp/birch-ui-polish-build --config Release -j8     # must print zero Aureo warnings

# unit and spec checks
/tmp/birch-ui-polish-build/Release/birch_spec_tests spec/fixtures
/tmp/birch-ui-polish-build/Release/birch_ui_channel_tests
/tmp/birch-ui-polish-build/Release/birch_sidebar_store_tests
/tmp/birch-ui-polish-build/Release/birch_commandbar_tests
/tmp/birch-ui-polish-build/Release/birch_import_tests chromium/tests/fixtures/import
python3 -I chromium/tests/spec/check_grain.py /tmp/birch-ui-polish-build/Release/birch_spec_tests spec/fixtures/theme-math.json

# app groups on a private display (hard timeout, own process group)
ulimit -c 0
timeout -k 10 2400 setsid xvfb-run -a -s "-screen 0 1440x900x24" bash -c \
  'openbox >/dev/null 2>&1 & python3 -I chromium/tests/harness/run_tests.py \
     --app /tmp/birch-ui-polish-build/Release/birch --platform linux --out "$OUT" \
     --only shell,channel,updateui,sidebar,sidebarlayout,commandbar,library,peek,split,find,import,settings,motion,sitecontrols,asks'
```

- Iterating with Prompt 12: `--only shell,sidebarlayout,commandbar,motion` and the preview. Before reporting: the full list above.
- Iterating with Prompt 13: `birch_ui_channel_tests`, `birch_sidebar_store_tests`, `--only sidebar,split,sidebarlayout`.
- Integration: the full list above plus `private,download,perm,tls,privacy,blocking,identity,clear,popup,memory,netlog,sandbox`. Then CI on Windows and Ubuntu 24.04, which needs a workflow for this branch and the owner's approval to push. Inspect the regenerated screenshot set against the baseline set and every criterion above. Report the CPU and RSS numbers for criterion 10.
- Audit-host note: before the harness fix, every capture on this Zorin Wayland machine was black, and a framebuffer read of the private Xvfb showed only the cursor. Chromium had put the windows on the Wayland desktop. With the fix, stock `scrot` captures correctly with `WAYLAND_DISPLAY` still set in the calling shell. If a capture is ever black, stop and check where the window went before retrying.

### Prompt 12: UI polish, HTML (branch `cx-ui-polish-html` from `cx-ui-polish`)

```text
Follow AGENTS.md, then docs/chromium-agents.md ▸ Wave 3b: UI polish contract (all of it) and chromium/ui/web/README.md. Branch cx-ui-polish-html from cx-ui-polish, in its own worktree. You own only the HTML/JS files listed for Prompt 12. Do phase A, then phase B, each against the acceptance criteria, with the preview for iteration and CEF harness screenshots for evidence. Do not touch C++, the channel schemas or the CSP. Treat missing row fields as false. Commit locally, report the regenerated screenshots, criteria results and test output, and stop.
```

### Prompt 13: UI polish, native (branch `cx-ui-polish-native` from `cx-ui-polish`)

```text
Follow AGENTS.md, then docs/chromium-agents.md ▸ Wave 3b: UI polish contract (all of it) and CLAUDE.md ▸ Chromium edition ▸ UI host and UI-only channel (after main's doc restructure: docs/agent-reference/archive/CLAUDE.md, same heading). Branch cx-ui-polish-native from cx-ui-polish, in its own worktree. Do N1 (exact JSON shape in the contract), N3, then the optional N2 spike with its strict accept/revert rule. Touch only the files listed for Prompt 13, add unit/hook checks for each, keep zero Aureo warnings, and run the listed tests offscreen. Commit locally, report, and stop.
```

---

## Wave 4

### Prompt 9: Windows installer, updater and release (branch `chromium-release-windows`)

> **Changed 2026-11-25:** this now runs in wave 5, after the Linux edition. Reuse the update feed, edition checks and release script that wave 4 built for Linux; add windows-x64 to them rather than designing a second system.

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: chromium-release-windows. Read CLAUDE.md ▸ Updates first: the Windows edition must keep every property of the Mac updater (signed with the Ed25519 update key, size + sha256 + signature checked, only newer builds, failed installs reported, never left without a browser), without changing any Mac updater file (Sources/SorrelUpdateCore, Sources/SorrelUpdater, tools/release.sh, tools/update-sign.swift are protected).

1. Installer: per-user, no admin rights, into %LOCALAPPDATA%\Programs\Aureo, Start menu shortcut, uninstaller that leaves the profile unless asked. Propose the tool (e.g. Inno Setup in CI, or a plain zip) and ask the owner before choosing. Optional "Make Aureo the default browser" through Windows' own settings page.
2. Updater: the app checks a Windows feed, downloads, verifies the signature with the public key built into the app, and swaps the install on quit with a small helper. Design the feed so editions can never cross: the Mac's updates.json never names a Windows file, the Windows feed names only windows-x64 archives, the archive itself carries its edition/OS/arch inside the signed bytes and the installer refuses a mismatch, and a Mac-only GitHub release must not break or downgrade Windows updates (GitHub's releases/latest is shared by both editions). Ask the owner whether to reuse the existing update key or create a separate one for the Chromium edition; the private key never leaves this Mac and never goes into CI (CI builds the unsigned archive; signing happens on this Mac).
3. A release script for the Windows edition (separate from tools/release.sh) that downloads the CI artifact for a given commit, checks it, signs it locally, writes the feed and notes (including the "Windows protected your PC ▸ More info ▸ Run anyway" step), and commits; publishing stays a separate step that only runs with the owner's go-ahead. Code signing: unsigned for now; you may write a short proposal for the free SignPath Foundation programme for the owner, but configure nothing.

Test end to end in CI on Windows with throwaway builds and a test key (never the real key in CI): update installs, bad signature refused, wrong edition refused, older build refused, broken build reported with the old copy reopened. Cut nothing and publish nothing unless the owner asks.
```

### Prompt 10: Security audit before the first Windows release (branch `chromium-security-audit`)

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: chromium-security-audit. You are an independent reviewer of chromium/ before its first public Windows release. You did not write it; assume it has mistakes.

Check every rule in AGENTS.md 2.2–2.4 and CLAUDE.md ▸ Security invariants and ▸ Security behaviour against the Chromium edition, plus Chromium-specific risks: sandbox actually on for every process type on Windows and Linux (no --no-sandbox or equivalent anywhere, including docs and CI), every Google/Chromium background service off (re-run the NetLog check yourself with extra fixtures: a page with WebRTC, prefetch hints, a service worker), private windows leave nothing on disk (inspect the scratch folder after close, including the cache and crash dump folders), no channel from web content into the app, extension permissions and update holds, the updater's signature and edition checks (try tampered archives and feeds), the installer's file permissions, DLL search order and uninstaller, Mark of the Web on downloads, the address bar under lookalike domains and long hosts, and what crash reporting does (it must be off: no crash uploads).

Write chromium/SECURITY-AUDIT.md: each finding with severity, evidence and a fix. Fix only clear, small issues on your branch, each with a test; list the rest for the owner. Don't merge.
```

---

## Wave 5

### Prompt 11: Linux edition (branch `chromium-linux`)

> **Changed 2026-11-25 (see Change of order):** this now runs in wave 4, before Windows. Agent 9 hasn't run, so you design the signed update feed yourself, following prompt 9 ▸ 2 (editions can never cross; ask the owner whether to reuse the existing update key; signing stays on this Mac), for linux-x64 first. The owner uses Ubuntu and chose a **.deb** (2026-11-25): it installs Aureo and an AppArmor profile so Chromium's sandbox works on Ubuntu 23.10+. **The owner's machine runs Zorin OS 18.1, which is based on Ubuntu 24.04 LTS**: build and test the .deb for Ubuntu 24.04 (pin the `ubuntu-24.04` CI runner rather than `ubuntu-latest`), make it install cleanly on Zorin (same packages; don't assume stock Ubuntu's desktop or that the userns restriction is on or off: check both), and write owner checks for Zorin. Propose how the .deb edition updates itself (with the signed feed above) and ask before building that part; an AppImage is not needed for now. Ignore "The Windows edition is merged" below.

```text
Follow docs/chromium-agents.md ▸ Shared rules. Your branch: chromium-linux. The Windows edition is merged; CI has built chromium/ on Linux since wave 2. Your job is a Linux download people can install, with the same privacy and update guarantees.

1. Packaging: an AppImage first (one file, no root), x86_64; propose .deb and Flatpak to the owner as later options. Desktop file, icon, MIME/URL handlers, profile at ~/.local/share/birch.
2. Sandbox: Chromium's sandbox must work out of the box. Handle Ubuntu 23.10+'s restriction on unprivileged user namespaces (AppArmor) properly: document the options (an AppArmor profile, the setuid sandbox helper, Flatpak's zypak) with their trade-offs and ask the owner before choosing. Never ship --no-sandbox or tell users to use it.
3. Updates: reuse agent 9's design with a linux-x64 feed and the same edition checks (AppImage self-replacement, keeping the old file until the new one verifies). Signing stays on this Mac.
4. Test in CI on ubuntu-latest and at least one other distribution image (e.g. Fedora in a container): launch, NetLog check, private window cleanup, spec fixtures, update install/refusals, sandbox status.

Extend the Windows release script (or add a sibling) for Linux; publish nothing without the owner's go-ahead. Report what CI verified and give the owner one thing to try on a Linux machine if they have one.
```
