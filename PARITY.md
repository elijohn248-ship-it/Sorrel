# Parity: changes another edition still needs

Owner rule (2026-11-25): **every change goes to every edition of Birch**, unless it is specific to one platform. The rule itself is in `CLAUDE.md` ▸ Every change goes to every edition. This file is the list of changes made in this repository (Mac WebKit edition, Chromium edition for Windows and Linux) that another edition has not received yet.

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
| 2026-12-04 | Settings redesign (`settings-redesign`): searchable sidebar of pages (General, Privacy & Security, Websites, Tabs, Sidebar, Memory & Storage, Extensions, Keyboard Shortcuts, Updates), grouped cards, rising sections and gliding selection; two new settings, `defaultPageZoom` (zoom for sites without their own, ⌘0 returns to it, Reset All for per-site zooms) and `minimumFontSize`, applied live to open pages. Spec 3.0.0 (settings-fields/-decode, saved-data.md) | Chromium, iOS | One edition per session. Chromium has no settings UI beyond Sidebar yet (not owed until it does), but owes the two settings' behaviour through the spec (CEF zoom levels and `minimum_font_size` pref); iOS: the two settings in its Settings screen (WKWebView `pageZoom`, `minimumFontSize`) and the same page grouping. Spec 3.0.0 also catches up fixtures for `popupAllowedSites` and ⌘G / ⇧⌘G (`find.next`/`find.previous`), already owed by the rows below. Until the Chromium catch-up sets `kSpecMajor` to "3." in `chromium/tests/spec/spec_runner.cc` (after handling the new settings fields), its spec tests fail on purpose. |
| 2026-12-04 | Site panel (`site-panel`): one panel dropping out of the address box replaces the blocked-pop-up notice and menus: blocked pop-ups with Open / Open All / Always Allow, a per-site pop-ups switch, location shown as this page's status only (still asked every time, never remembered); opens by itself on a block, from the site button or a right-click; Esc / outside click close | Chromium, iOS | One edition per session. Take it together with the row below. Chromium: an HTML panel from the sidebar's address box over the UI channel (needs new typed messages, owner approval rule for the channel); iOS: a sheet or popover from the address bar. Motion per each edition's helpers. |
| 2026-12-04 | Blocked pop-ups: notice over the page plus an address-box icon (Open / Always Allow) and a right-click "Allow Pop-ups on <site>" toggle; `popupAllowedSites` setting (`location-popups`) | Chromium, iOS | One edition per session. Chromium blocks gesture-less pop-ups with no way to allow them; iOS has its own pop-up handling in `WebTab.swift`. Location fixes in the same branch are Mac only (WebKit-on-Mac provider gap and a Mac-only delegate). |

Prompt 5 (`cx-spaces-sidebar`, 2026-11-25) ports existing Mac space/sidebar behavior. Its overlay shutdown, address focus, engine storage and native cursor fixes are specific to CEF/HTML UI; they create no owed change in Mac or iOS. Shared spec behavior was preserved.

The Linux test updater (`codex/linux-test-updater`, 2026-11-25) is platform/channel-specific: Debian packaging, polkit authorization and Linux sealed files. Mac/iOS updates are unchanged; future Windows updater work can reuse the signed feed format when that feature is ported. No parity debt is created.

Linux sidebar polish (`codex/linux-sidebar-polish`, 2026-11-26) corrects Chromium HTML gradient/grain rendering and clarifies its existing auto-hide button. Mac/iOS do not use this HTML overlay; palettes, theme fixtures and saved mode behaviour are unchanged. No parity debt.

Managed maximize and fullscreen coverage is specific to Linux Chromium CI. Openbox supplies X11 window management for the sidebar test, which checks the native window geometry and windowed size restoration.
