# Parity: changes another edition still needs

Owner rule (2026-11-25): **every change goes to every edition of Birch**, unless it is specific to one platform. The rule itself is in `AGENTS.md` ▸ Parity and `docs/agent-reference/archive/CLAUDE.md` ▸ Every change goes to every edition. This file is the list of changes made in this repository (Mac WebKit edition, Chromium edition for Windows and Linux) that another edition has not received yet.

The iPhone/iPad app keeps the same list for its own changes in `~/birch-mobile/docs/PARITY.md`. **A catch-up session reads both files for rows that name its edition.**

## How to use it

- A normal session changes one edition and adds a row here, in the same commit, for every other edition that needs it.
- Catch-up sessions (one per edition, when the owner asks) clear an edition's rows: delete its name from the row (and the row once no edition is left), in the same commit as the catch-up.
- Security and privacy fixes don't wait here: they go to every edition at once.
- Editions: **Mac** (`Sources/`), **Chromium** (`chromium/`; one codebase, verified on both Windows and Linux in CI), **iOS** (`~/birch-mobile`, iPhone and iPad), **Android** (not started; until it exists it gets changes through `spec/`, see the rule, so it never gets rows here).
- Not a row: a feature an edition doesn't have yet (the Chromium wave 3 work, for example). When that feature is ported, it is ported as it is then, including every later fix. Only changes to something an edition already has are owed.

## Owed

| Date | Change (branch / commit) | Still needed by | Why not done yet / what's left |
|---|---|---|---|
| 2026-12-04 | Settings redesign (`settings-redesign`): searchable sidebar of pages (General, Privacy & Security, Websites, Tabs, Sidebar, Memory & Storage, Extensions, Keyboard Shortcuts, Updates), grouped cards, rising sections and gliding selection; two new settings, `defaultPageZoom` (zoom for sites without their own, ⌘0 returns to it, Reset All for per-site zooms) and `minimumFontSize`, applied live to open pages. Spec 3.0.0 (settings-fields/-decode, saved-data.md) | iOS | Chromium done 2026-12-05 (`cx-settings-redesign`: the Mac's nine pages, search, grouped cards and motion; `defaultPageZoom`, Ctrl+0 and Reset All on CEF zoom levels with zoom.json, `minimumFontSize` through the `minimum_font_size` pref, both live on open pages). iOS: the two settings in its Settings screen (WKWebView `pageZoom`, `minimumFontSize`) and the same page grouping. |
| 2026-12-04 | Site panel (`site-panel`): one panel dropping out of the address box replaces the blocked-pop-up notice and menus: blocked pop-ups with Open / Open All / Always Allow, a per-site pop-ups switch, location shown as this page's status only (still asked every time, never remembered); opens by itself on a block, from the site button or a right-click; Esc / outside click close | Chromium, iOS | One edition per session. Take it together with the row below. Chromium: an HTML panel from the sidebar's address box over the UI channel (needs new typed messages, owner approval rule for the channel); iOS: a sheet or popover from the address bar. Motion per each edition's helpers. |
| 2026-12-04 | Blocked pop-ups: notice over the page plus an address-box icon (Open / Always Allow) and a right-click "Allow Pop-ups on <site>" toggle; `popupAllowedSites` setting (`location-popups`) | Chromium, iOS | One edition per session. Chromium blocks gesture-less pop-ups with no way to allow them; iOS has its own pop-up handling in `WebTab.swift`. Location fixes in the same branch are Mac only (WebKit-on-Mac provider gap and a Mac-only delegate). |

Prompt 5 (`cx-spaces-sidebar`, 2026-11-25) ports existing Mac space/sidebar behavior. Its overlay shutdown, address focus, engine storage and native cursor fixes are specific to CEF/HTML UI; they create no owed change in Mac or iOS. Shared spec behavior was preserved.

The Linux test updater (`codex/linux-test-updater`, 2026-11-25) is platform/channel-specific: Debian packaging, polkit authorization and Linux sealed files. Mac/iOS updates are unchanged; future Windows updater work can reuse the signed feed format when that feature is ported. No parity debt is created.

Prompt 7 part 1 (`cx-privacy-extensions`, 2026-11-27) ports the Mac's existing HTTPS-first, not-secure warning, URL cleaning, `data:` refusal and hidden-tab dialog behaviour to Chromium, matching the spec fixtures. Switching off Chromium's own HTTPS-Upgrades is CEF-specific. No change to Mac or iOS behaviour, so no parity debt is created.

Linux sidebar polish (`codex/linux-sidebar-polish`, 2026-11-26) corrects Chromium HTML gradient/grain rendering and clarifies its existing auto-hide button. Mac/iOS do not use this HTML overlay; palettes, theme fixtures and saved mode behaviour are unchanged. No parity debt.

Managed maximize and fullscreen coverage is specific to Linux Chromium CI. Openbox supplies X11 window management for the sidebar test, which checks the native window geometry and windowed size restoration.

Command bar, bangs and shortcuts (`cx-commandbar`, 2026-11-27) is new Chromium work, not a change to the Mac or iOS. Its Windows/Linux shortcut table is platform-specific (Ctrl for Cmd, Alt for the Mac's Control strokes); the resolver, bangs, keybindings grammar and recency behave exactly as the Mac fixtures say (nothing owed).

The Zorin sidebar fix (`codex/zorin-sidebar-layout`, 2026-11-27) distinguishes Wayland from XWayland for CEF cursor polling. New Tab follows the existing Mac order, and heading visibility applies to the Chromium HTML sidebar on both platforms. The Linux test updater dialog is specific to that channel. No parity debt is created.

Linux frameless caption controls are specific to the Linux Chromium window. Hard reload and reopen closed tab bring the existing Mac commands to the shared Chromium edition. Linux verified locally. Windows runtime verification remains pending.

Chromium Library supports History, Downloads, and individual Archive restore and remove. The follow-up below records the remaining difference in bulk clearing.

The Linux caption strip and floating sidebar repair the Chromium frameless host. The Mac already floats its hover sidebar. The Chromium web animation follows the shared motion and reduced-motion settings.
- Chromium catch-up (Wave 3b native): row sleeping/loading state fields and the split focus ring match existing Mac behaviour; no Mac/iOS rows owed. Divergence: the ring has no unfocused 0.5 px hairline (Mac draws one).
- Chromium Linux drag/hover round (2026-11-30): the move area and the Wayland hover sensor are specific to the frameless Linux window; the Mac already moves by its background and reveals on hover. The non-resizing slide is shared Chromium code. No Mac/iOS rows owed.

## Chromium desktop UX follow-up (2026-12-04)

The Mac reference pass on `cx-macos-ui-match` ports existing desktop interactions. The CEF overlay layout, sidebar renderers and native Windows/Linux window controls are edition-specific.

| Surface | Remaining difference and reason |
|---|---|
| Window materials | Stock CEF: Settings, the command bar and Peek are opaque overlays. With the patched see-through CEF (`chromium/cef-patches`, owner-approved for overlays 2026-12-05) the command bar and Control+Tab switcher float as rounded, shadowed panels and scale in as on the Mac; Settings and the Peek card stay opaque (the Peek card is the web page itself). AppKit vibrancy has no CEF equivalent. |
| Private window | Chromium keeps its private browser window (its own off-the-record context, tabs, site controls and the existing private checks) but presents it as the Mac does: compact, sidebar tucked away (it still reveals from the edge), and a top strip with the address centred, a Private badge and, on Linux, the caption buttons. The Mac's private window is a single-page mini window. |
| Space gestures and appearance | Horizontal wheel swipes move the visible Space and settle at the end of the wheel stream. As on the Mac, favorites hold still while the Space's own rows follow the swipe and slide, and the two themes crossfade. CEF's DOM wheel events expose neither gesture phase nor a momentum flag. Matching the Mac's predictive two-Space rendering, velocity-based release, and footer scrubbing needs a native gesture path and safe adjacent-Space preview state. The Space editor now follows the Mac layout: captioned sections, the 105-icon list, softened preset swatches (the Mac's OKLab math, checked against `theme-math` fixtures), the drag colour wheel and live changes. The colour wells still open the platform colour picker for exact values, and emoji use installed fonts. |
| Split view | Existing split commands, active-pane ring and divider drag remain available. Sidebar-to-pane edge drop targets need drag routing between separate CEF views and scoped target validation. The Mac's inactive-pane hairline and hover pane controls need additional native layout over the hosted page. |
| Mini windows and Peek | Peek's controls sit on a rail painted the colour of the dimmed sheet, so they float beside the card as on the Mac; the host stays in the controls' labels. The CEF overlay cannot draw the Mac's rounded, shadowed card edge or scale the command bar and switcher in (opaque windowed overlays; the patched see-through CEF is used only by the sidebar). The mini address editor uses the same resolver as the main window and the mini keeps its native caption. Open in Birch targets the main window's current Space when its login profile matches. A Space chooser needs a host-owned destination list and a validated selection action. Peek link modes and exclusions are honored from saved settings; exposing those options in Settings needs approval to expand the typed settings channel. |
| Library | Archive opens the existing History clearing flow with only History ticked; the time range is never preset to all time. Clearing History clears page history and the downloads list along with Archive. An archive-only bulk action needs a separately approved operation. Downloads use a bundled file icon and the existing progress and file-manager actions. File-specific thumbnails and drag-out need platform file integration. |
| Sidebar media player | Implemented 2026-12-05 (owner-approved channel widening: media.toggle, media.mute, media.seek, media.select). Playback facts come from Chromium's media log (DevTools Media events, about 1 s behind), mute from CEF, play/pause and 15 s seek from fixed scripts in the tab's frames. CEF exposes no media-session metadata, so the card shows the tab's title and site where the Mac can show the track and artist. |
| Sleeping tabs | Waking a tab reloads its saved URL. Chromium closes the live browser when a tab sleeps. The engine has no snapshot/replay path for the closed browser's back/forward list and page scroll position. |
| Browser import | The Chromium import picker handles supported bookmarks and Arc structure. Browser history needs a separate read-only SQLite import and an explicit deduplication and persistence path. |
| Settings detail | The section navigation is in place. The Mac's live storage measurements and per-site storage controls need Chromium reporting and management contracts. Extensions and website permissions retain the baseline controls and decisions. |
| Site icons | Implemented 2026-12-05 (owner-approved): fetched after a normal page loads over https through Chromium's cookie-less favicon download, cross-origin redirects cancelled, saved per host in the profile, cleared with the cache and Forget This Site, never in private windows. Shown in the sidebar, the command bar and the switcher. Mini windows and previews do not fetch until their page becomes a tab. |
| Page commands and platform work | Page zoom/reset, printing, Picture in Picture, clipboard/hand-off commands and OS integrations still need Chromium handlers and native verification. Windows caption, DPI and focus behavior need a Windows run. Native Wayland window corners retain their recorded platform limitation. |
| Separate security and release scope | The baseline refuses camera, microphone, location and notification requests. Bundled blocking and the baseline extension flows remain in place. General extension installation or updates, changes to blocking, new network requests, and production installer and updater work are separate decisions with their own review. |
