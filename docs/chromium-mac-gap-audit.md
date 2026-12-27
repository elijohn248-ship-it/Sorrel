# Chromium vs Mac: missing-feature audit and fix prompts

Audit date 2026-12-05. Read-only; nothing was built or run.

**What was compared.** Mac = `Sources/` as of `origin/main` 3abaf43 (v0.7.0, Settings redesign, site panel, spec 3.0.0). Chromium = `chromium/` on `cx-visual-match` @ f0a4c25, the newest Chromium line (it contains `chromium`, `cx-macos-ui-match` and the Mac commit above). Local `main` (7530428) is older than both, so it was not used.

**Uncommitted work exists.** The `birch-chromium` worktree (branch `cx-settings-redesign`) has 29 changed files that are not committed yet. They add the Settings pages Websites / Extensions / Updates, per-site zoom (`core/zoom_store`) with `view.zoomIn/zoomOut/zoomReset`, default page zoom, minimum font size, Link Previews exclusions, and Memory & Storage history and cache. **Those features are left out of this audit.** The work touches `core/ui_channel.cc`, `ui/main_window.*`, `app/shell.*` and Settings, and nearly every prompt below touches the same files. So **commit or finish `cx-settings-redesign` before you start any prompt**, then use its tip as the base.

**How the audit was done.** It checked all 71 Mac command ids (`Commands.shared`) against Chromium's dispatcher (`MainWindow::RunCommand`) and the command bar's `Supported()` list. It also compared every Mac context menu, sidebar control, Settings row, setting field and overlay with the Chromium HTML/native UI. Settings fields that are stored but never read count as missing. The differences already recorded in `PARITY.md`, `PROGRESS.md` and `BUGS.md` were checked too.

## Gap list

| # | Missing in Chromium | Size | Owner approval needed | Prompt |
|---|---|---|---|---|
| 1 | Address-bar **copy-link button** (hover), `tab.copyURL` (Ctrl+Shift+C), "Link copied" toast | S | New page→app message; how the clipboard is written | P1 |
| 2 | **Tab right-click menu**: Copy Link, Duplicate, Pin/Unpin, Add to/Remove from Favorites, Move to Space ▸, Go Back to Pinned Page / Pin This Page Instead, Put Tab to Sleep, Put Other Tabs to Sleep, Close / Close and Unpin. The same menu on favorite tiles. Split-row extras: Show Stacked/Side by Side, Swap/Rotate, Remove from Split ▸, Pin Split View, Move to Space, Close Split View. **"−" unload button** on loaded pinned rows. Commands `tab.togglePin` (Ctrl+D), `tab.toggleFavorite` (Ctrl+Shift+D), `tab.duplicate`. Today the row menu has split items only. | M | New `sidebar.action` actions | P2 |
| 3 | **Rename** tabs and folders (double-click or Rename…). **Folder menu**: New Folder Inside, Rename…, Remove Folder (Keep Tabs) | S–M | New `sidebar.action` actions | P3 |
| 4 | **Space management**: Delete Space… (with confirmation), right-click menu on any space icon (Customize Space…, Keep Separate Logins ✓, Put Tabs in This Space to Sleep, Delete Space…), the header's Space options button, the empty-area menu (Customize Space…, New Tab, New Folder, New Space), the space bar's "+" offering New Space / New Folder, `tabs.sleepSpace`. Today a space can't be deleted at all. | M | New `sidebar.action` actions | P4 |
| 5 | **Drag to resize the sidebar** (Mac `ResizeHandle`; Chromium saves `sidebarWidth` but there is no handle) | S | none expected | P5 |
| 6 | **Download extras**: flight animation from the click point to the Library button, the downloads **capsule** while the sidebar is hidden, the **hover preview** of recent downloads on the Library button, `downloads.show` | M | Possibly a new message for the hover preview | P6 |
| 7 | **Commands with no Chromium action**: `tab.print`, `tab.openInFallback` (+ the Backup browser setting), `window.show`, `config.open`, `cache.empty`, `blocking.toggleSite`, `extensions.manage`, `updates.check`. `data.clear` and `history.clear` run but are missing from the command bar's list. | S–M | Launching another browser (`tab.openInFallback`) | P7 |
| 8 | **Picture in Picture** (`video.pictureInPicture`) | M, uncertain | Fixed script in page frames (same rule as the media player) | P8 |
| 9 | **Site panel + blocked pop-ups** (`popupAllowedSites`, Open / Open All / Always Allow, the address-box site button with its states, right-click on the address opens the panel). Already owed in `PARITY.md` | L | New channel messages (PARITY row says so) | P9 |
| 10 | **Permission prompts**: Mac asks for camera/microphone and location (location is never remembered); Chromium denies every request silently. WIP commit 61d9b53 on `site-permissions` (unreviewed) | L | Yes: a security behaviour change | P10 |
| 11 | **Manage Website Data…** (`data.manage`, Mac `WebsiteDataPanel`) and **Forget This Site…** (`site.forget`) | M | New messages; Chromium storage enumeration contract | P11 |
| 12 | **Settings rows with no behaviour**: Search suggestions (`searchSuggestions` stored, never used), Hide cookie notices (`blockCookieNotices` stored, never used), Open links from other apps in a mini window (`externalLinksOpenInMiniWindow`), Default browser | M | Yes: suggestions and cookie lists are new outbound requests; default-browser registration is excluded from the test package by owner decision | P12 |
| 13 | **Extensions UI**: the space bar's puzzle-piece Extensions button/menu (`extensions.menu`), icons for switched-on extensions in the address box (up to 4, each with its menu). Chromium shows only uBOL's button. | M | Scope decision (see prompt) | P13 |
| 14 | **Page right-click menu wording/behaviour**: the Mac renames "Open Link in New Window" → "Open Link in New Tab" (image/frame/video too) and opens them as tabs. Not verified in Chromium. | S | none expected | P14 |
| 15 | **Visual-match leftovers** recorded on `cx-visual-match`: split panes' own 0.5 pt lines and inactive-pane hairline, the command bar's 130 ms closing animation, the download flight timings, `BIRCH_LOOKDUMP` + `tools/look-compare.py` | M | none for the first two | P15 |

### Already recorded, blocked on CEF limits or owner decisions (no prompt)

These are in `PARITY.md` ▸ Chromium desktop UX follow-up and `BUGS.md`, each with its reason. Each needs an owner decision before an agent can act on it, so this audit doesn't add prompts for them:

- vibrancy/see-through Settings and Peek card;
- the Mac's predictive two-Space swipe with velocity release and footer scrubbing;
- split edge drop targets from the sidebar;
- a Peek/mini "Open in Space" chooser;
- archive-only bulk clear;
- download file thumbnails and drag-out;
- sleeping-tab back/forward and scroll restore;
- browser-history import;
- live storage measurements;
- media-session track/artist;
- rounded corners on native Wayland.

### Platform-specific, not owed

These don't apply to the Chromium edition:

- the macOS menu bar and its History/Archived Tabs menus (Chromium reaches the same commands through the command bar and the Library);
- Move to Applications, sandbox migration, the Sparkle-style Mac updater card (Linux has its own test updater);
- `blocking.update`, `blocking.updateExtension`, `extensions.update`: Chromium ships uBOL with bundled rulesets, so updates arrive with app updates. Adding network update checks would be a new outbound destination.

### Recommended order

Run the prompts one at a time. Each one starts from the previous prompt's branch, because they share `sidebar.js`, `main_window.cc`, `ui_channel.cc` and `commandbar_window.cc` (no parallel agents, per `AGENTS.md`).

1. P1 → P2 → P3 → P4 → P5 (sidebar interaction, small to medium)
2. P7 → P14 → P15 → P6 (commands and polish)
3. P9 → P11 → P10 (site and data surfaces; security-sensitive)
4. P8, P12, P13 (need owner scope decisions first)

---

## Rules for every prompt

Each prompt below says "Apply the shared rules". These are those rules:

```text
SHARED RULES (Birch Chromium parity work)
1. Read AGENTS.md at the repository root, then CLAUDE.md for routing. Open only these headings of docs/agent-reference/archive/CLAUDE.md (grep -n '^##' first, then read the range):
   - "Chromium edition" ▸ "UI host and UI-only channel"
   - "Build" and "Testing" under "Chromium edition"
   Also read chromium/ui/web/README.md and docs/chromium-agents.md ▸ "Test commands". Do not read whole archive files.
2. Chromium edition only. Sources/ (the Mac app) is the reference: read it, never edit it. Match the Mac's behaviour, wording, order of menu items, sizes, colours and timings. For look and motion, use spec/visual/ (look-*.json, motion.md, allowed-differences.md). Map Cmd to Ctrl (and the Mac's Control strokes to Alt) as chromium/core/keybindings.cc already does for Windows/Linux.
3. Worktree: `git worktree list` and `git status` first. Create your own worktree beside the repo:
     git worktree add ../birch-<slug> -b <branch> <base>
   <base> is the branch named in the prompt. If none is named, use the tip of cx-settings-redesign once its work is committed. If that work is still uncommitted, stop and ask. Never edit files in ../birch-chromium or ~/sorrel. Never push, merge or delete branches/worktrees.
4. UI-only channel: do NOT add a page→app message name, a sidebar.action action, or a new argument unless the prompt's "Owner approval" line grants it in the owner's words. If you need one that isn't granted, stop and report: the exact schema line you would add to core/ui_channel.cc, why, and what it can and cannot do. Never add a message that runs script, takes a path, or returns page content. Never loosen CSP, origin checks, context separation, or the UI pages' javascript_access_clipboard=DISABLED. Every new message gets cases in tests/unit/ui_channel_tests.cc. Hosts act only on ids they show.
5. Privacy and security: no new outbound requests or destinations. Private windows persist nothing (no history, no saved state, no files). Show the real origin (punycode as site.cc shows it). External apps launch only with the user's action and the existing confirmations. No telemetry.
6. Reuse what exists: shared/base.css tokens, BirchMotion and BirchMotion.timings (0 under Reduce Motion), BirchIcons, the shared .menu component (split.js row menu), the sidebar #toast, Store methods in core/store.h. Keep keyboard access and ARIA roles. Put text in with textContent only.
7. Tests: build with zero Birch warnings. Run the unit checks and the app harness on a private Xvfb + Openbox display with a hard timeout, exactly as in docs/chromium-agents.md ▸ Test commands. Never use the owner's display. Use a fresh BIRCH_HOME. Unset WAYLAND_DISPLAY and WAYLAND_SOCKET.
   For every new behaviour, add checks to the matching tests/hooks/<group>_hooks.cc (and run_tests.py if a group is new). Capture screenshots of the new UI in light and dark and look at them. Before reporting, run the groups the prompt lists plus shell,channel,sidebar,sidebarlayout,commandbar,private.
8. Records, in the same commit:
   - PROGRESS.md: a short dated entry with branch, commit, what was verified, and what was not.
   - PARITY.md: no row for porting existing Mac behaviour. Do write down any deliberate Chromium-only difference and why.
   - BUGS.md: only for bugs you find and fix.
   Commit locally on your branch with the attribution line the harness gives you.
9. Stop after three distinct evidence-based failures on one problem, and report the evidence. Final report: changed files, commit hash, tests run with counts, screenshots inspected, what is not verified (Windows, Wayland, owner's eye), and any approval you still need.
```

---

## P1: Address-bar copy-link button and `tab.copyURL`

```text
Apply the shared rules (docs/chromium-mac-gap-audit.md ▸ Rules for every prompt). Branch: cx-copy-link.
Owner approval: <owner fills in, e.g. "approved: page→app message `tab.copyURL` {} and the clipboard approach you propose">. If blank, do step 1, then stop and ask.

Goal: make the Chromium address pill and command work exactly like the Mac's copy-link feature.

Mac reference:
- Sources/Sorrel/Sidebar.swift URLPill (≈lines 512–680):
  - copyButton = IconButton(symbol "link", 12 pt) in a 24×24 box, 1 pt left of the site button at the pill's trailing end.
  - It is shown only while the pointer is over the pill AND the page can be copied (a real web address, not an empty/new-tab pill). It fades in on mouseEntered and out on mouseExited.
  - Tooltip: "Copy link (⌘⇧C)". Chromium shows the bound shortcut from keybindings, e.g. "Copy link (Ctrl+Shift+C)".
  - The label's trailing edge stops 4 pt before the button.
- App.swift:346 `tab.copyURL` "Copy Link": copies the active page's full URL (the focused split pane's page), then shows the toast "Link copied". MainWindow.swift:738 showToast: 300 ms in/out, leaves after 2.6 s.
- spec/keybindings.md and chromium/core/keybindings.cc already bind ctrl+shift+c → tab.copyURL on Windows/Linux.

Chromium today:
- chromium/ui/web/sidebar/index.html #address-pill has only #not-secure and #address. sitecontrols.js adds the shield at the trailing edge.
- RunCommand (chromium/ui/main_window.cc ≈line 351) has no tab.copyURL case.
- Supported() in chromium/ui/commandbar/commandbar_window.cc leaves it out.
- UI pages have javascript_access_clipboard disabled (engine/cef/ui_page.cc ≈line 448). Keep it disabled.

Do:
1. Choose how the browser process writes plain text to the system clipboard without giving any page clipboard access. Write the choice down before coding. Candidates:
   (a) platform code: Win32 CF_UNICODETEXT; X11 CLIPBOARD selection owner; Wayland through the toolkit CEF already uses;
   (b) put the text in an off-screen readonly field in a Birch UI page and call CefFrame::Copy() on that UI page's main frame from the browser process.
   Prefer the option that writes only the URL, reads nothing, and works on X11, Wayland and Windows. Never run script in web content.
2. Add the RunCommand case. It copies the committed URL of the active page (the focused pane in split view). It does nothing for blank, bundled or birch-ui pages, the same rule as the Mac's canCopy. Show the sidebar toast "Link copied" (existing #toast, motion tokens --move-toast; 2.6 s). Add "tab.copyURL" to Supported().
3. Add the copy button to the pill with the Mac's geometry and hover fade (BirchMotion; no fade under Reduce Motion). It is a <button> with aria-label "Copy link". Clicking it sends the approved message, which runs the same command. Pass the tooltip's shortcut text from the app with the existing state (keybinding display).
4. Private windows: copying is allowed (the Mac allows it), but nothing is persisted.

Tests: ui_channel_tests for the new message: accepted from the sidebar only, any argument refused. Harness, sidebar group:
- the button is hidden at rest, visible on hover for a web page, absent for a blank tab;
- clicking it puts the exact URL on the clipboard (read it back with xclip -selection clipboard -o inside the Xvfb session);
- the toast shows;
- the Ctrl+Shift+C stroke does the same;
- the command bar lists "Copy Link".
Groups: sidebar, commandbar, channel, private.
Done when every check passes and the hover screenshots (light and dark) match the Mac's look-*.json pill geometry within 1 pt.
```

## P2: Tab right-click menu, pin/favorite/duplicate, unload button

```text
Apply the shared rules. Branch: cx-row-menu (from P1's branch).
Owner approval: <owner fills in, e.g. "approved: sidebar.action actions tab.pin, tab.favorite, tab.duplicate, tab.copyURL, tab.moveToSpace, tab.sleep, tab.sleepOthers, tab.closeUnpin, tab.backToPinned, tab.pinHere, split.rotate, split.swap, split.removeTab, split.pin, split.moveToSpace">. If blank, list the exact actions and arguments you need, then stop.

Goal: right-clicking a tab row, favorite tile or split row in the Chromium sidebar gives the Mac's menu: same items, same order, same separators, same wording. The keyboard commands work too.

Mac reference:
- Sources/Sorrel/Sidebar.swift `menu(for item:)` ≈line 1890, `splitMenuItem` ≈1978, `splitMenu(for:)` ≈2012. Favorite tiles use the same menu (≈line 1366).
- Order for a tab: [Open in Split View ▸ / Move to Another Split View ▸], Copy Link, Duplicate, Pin Tab / Unpin Tab (not for favorites), Add to Favorites / Remove from Favorites, Move to Space ▸ (other spaces, "icon  name"), Rename… (P3 adds this; leave a hook), Go Back to Pinned Page / Pin This Page Instead (pinned tab whose page moved away from pinned_url), Put Tab to Sleep (loaded tab not on screen), Put Other Tabs to Sleep, then Put Tab to Sleep (favorite or pinned) / Close Tab, Close and Unpin (pinned).
  Read the code for each item's enable/hidden conditions; don't guess.
- Split view: Separate Split View, Show Stacked / Show Side by Side, Swap Panes (2 panes) / Rotate Panes, Remove from Split View ▸ (each pane), Pin / Unpin Split View, Move to Space ▸, Put Split View to Sleep (pinned) / Close Split View.
- TabActionButton (Sidebar.swift ≈139–250, ≈312): the row's trailing button is "−" ("Unload Tab") for a loaded pinned tab and "×" otherwise. Tooltips: "Unload Tab", "Close and Unpin" (pinned, unloaded), "Close". Clicks within a short time after the mode changes are ignored.
- App.swift ≈340–354: tab.togglePin, tab.toggleFavorite, tab.duplicate (new tab after the selected one, same URL and title).

Chromium today:
- chromium/ui/web/sidebar/split.js builds #row-menu with split items only.
- core/store.h already has TogglePin, ToggleFavorite, CloseAndUnpin, MoveItem, AddTab, RemoveFromSplit, SetSplitStacked, RotatePanes, Unsplit. Sleep: find the existing tabs.sleepNow path.
- Row close button: sidebar.js ≈line 328, always "Close Tab".

Do:
1. Extend the row menu in split.js, or move it into its own file if that is cleaner, keeping the shared .menu component and its keyboard handling. Build items from app-sent row facts only (pinned, favorite, asleep, loaded, onScreen, pinnedUrlDiffers, spaces list). Add missing facts to the app→UI row JSON in features.cc; numbers and booleans only, with textContent rendering.
2. Handle the approved actions in the sidebar host (ui/sidebar/features.cc). Validate every id against rows this window shows; refuse cross-profile moves the same way item.move does.
3. Copy Link reuses P1's command for that row's URL. Duplicate opens the new tab right after the source.
4. Wire tab.togglePin, tab.toggleFavorite and tab.duplicate in RunCommand and Supported(). Keybindings exist already.
5. The "−"/"×" button with the Mac's modes and tooltips.
6. Private windows: hide items that would persist (pin, favorite, move to space) exactly as the Mac does in private; check the Mac's code for which ones.

Tests: sidebar-store unit tests for any new Store method. ui_channel_tests for each new action (bad uuid, unknown action, extra args). Harness, sidebar and split groups: open the menu on a normal tab, a pinned tab, a favorite and a split row, and compare item lists to the Mac's; run each action and check the resulting state.json; the − button unloads a pinned tab and × closes. Groups: sidebar, sidebarrestore, split, commandbar, channel, private.
Done when menus match the Mac item-for-item and every action is checked.
```

## P3: Rename tabs and folders; folder menu

```text
Apply the shared rules. Branch: cx-rename (from P2's branch).
Owner approval: <owner fills in, e.g. "approved: sidebar.action actions item.rename {id, text ≤96 chars}, folder.ungroup {id}, folder.createInside {id}">. If blank, stop after listing the exact actions.

Goal: rename tabs and folders in place, and give folders the Mac's right-click menu.

Mac reference:
- Sources/Sorrel/Sidebar.swift ItemCell.beginRename (≈343): an inline text field in the row. Enter commits, Esc cancels, an empty name restores the page title for tabs. Read the code for the exact rule.
- Rename is triggered by double-clicking a row (`rowDoubleClicked` ≈1848), by beginRename (≈1854) and by "Rename…" in the menus.
- Folder menu (`menu(for item:)` folder branch ≈1892): New Folder Inside, Rename…, Remove Folder (Keep Tabs) → store.ungroup.
- Data: a renamed tab keeps its custom title in state (check Models.swift Item for the field, and spec/saved-data.md for the saved key). The Chromium state file must round-trip the same key; see core/state_file.cc.

Chromium today: no rename anywhere (core/store.h has no rename). Store::Ungroup exists. folder.create exists (top level only). Folder editor dialog in index.html (#folder-editor).

Do:
1. Store::RenameItem(id, text) with the Mac's trimming and empty-name rule. Store::AddFolder inside a folder, if not already supported.
2. Inline rename in the row (an <input> replacing the title; same font and metrics). Double-click on a tab or folder row starts it. Add "Rename…" to the P2 tab menu and the folder menu.
3. Folder menu items with the Mac's order and wording.
4. Private windows: renames live in memory only.

Tests: sidebar-store tests (rename, empty name, ungroup keeps tabs in place, folder inside folder). Spec fixtures still pass (spec runner). Harness sidebar + sidebarrestore: rename survives a relaunch in a normal window and is not written in a private one. ui_channel_tests for the new actions.
Done when rename and the folder menu match the Mac and survive a relaunch.
```

## P4: Space management (delete, menus, + button, sleep space)

```text
Apply the shared rules. Branch: cx-space-menu (from P3's branch).
Owner approval: <owner fills in, e.g. "approved: sidebar.action actions space.delete {id}, space.sleep {id}, space.logins {id, value 0/1}">. If blank, stop after listing them.

Goal: manage Spaces in the Chromium sidebar the way the Mac does.

Mac reference (Sources/Sorrel/Sidebar.swift):
- `menu(for space:)` ≈2049: Customize Space…, Keep Separate Logins (checkmark), Put Tabs in This Space to Sleep, separator, Delete Space…
  - `confirmDelete` ≈2248: the confirmation wording, what happens to its tabs, which space is selected next, and that the last space can't be deleted. Copy the exact rules.
- Space options button in the header (`showSpaceMenuFromHeader` ≈2073; spaceIcon tooltip "Space options" ≈1308).
- `spaceAreaMenu` ≈1878 (right-click on empty sidebar area): Customize Space…, separator, New Tab, New Folder, New Space.
- Space bar "+" (`addButton` ≈933, tooltip "New space or folder"): check what it shows (menu or direct action) and copy it.
- App.swift ≈502 tabs.sleepSpace.

Chromium today:
- Right-clicking the *current* space icon opens the editor; other icons do nothing (sidebar.js ≈517).
- #new-space creates a space directly.
- There is no space deletion: core/store.h has AddSpace/EditSpace/MoveSpace/SetSeparateLogins, no delete.
- The Separate logins checkbox is in the space editor.

Do:
1. Store::DeleteSpace with the Mac's rules (tabs closed and remembered for Reopen like the Mac, or moved; follow the Mac code). It updates selection in every open window and prunes saved selections. A separate-logins space's profile data is handled exactly as the Mac does (read it; if the Mac deletes the profile store, Chromium must delete that space's profile folder only after its browsers have closed).
2. Space icon right-click menu for any space, the header options button, the empty-area menu and the "+" behaviour, using the shared .menu component and a confirm dialog styled like the existing dialogs.
3. Wire tabs.sleepSpace in RunCommand and Supported().
4. Private windows have one space and no menu items that persist.

Tests: sidebar-store unit tests for delete (last space refused, selection moves, closed tabs reopenable if the Mac does that). Harness sidebar + sidebarrestore: delete a space, relaunch, gone. Delete a separate-logins space: its profile folder is removed only after its browsers close, and no other profile is touched. ui_channel_tests for the new actions. Groups: sidebar, sidebarrestore, sidebarlayout, private, channel.
Done when all Mac space actions exist and pass.
```

## P5: Drag to resize the sidebar

```text
Apply the shared rules. Branch: cx-sidebar-resize (from P4's branch).
Owner approval: none expected. If you need a new page→app message (e.g. sidebar.width {value}), stop and ask, and prefer a native handle that needs none.

Goal: drag the sidebar's right edge to resize it, as on the Mac.

Mac reference:
- Sources/Sorrel/Sidebar.swift ResizeHandle (≈1170), used at ≈1201 (`handle`): a thin strip on the sidebar's trailing edge with a left-right resize cursor; dragging sets the width.
- MainWindow.swift sidebarWidth constraint (≈385) and Models.swift sidebarWidth (state, default 250, saved).
- Read the min/max clamp and whether the floating (peeking) sidebar can be resized too. Copy both.

Chromium today: state has sidebar_width (core/model.h, saved as "sidebarWidth"), and the layout reads it (ui/main_window.cc ≈149). Nothing lets the user change it except settings defaults. The window's 4 px border is Chromium's window resize zone (ui/sidebar/features.cc ≈160, ≈364): don't break window resizing or the Wayland/X11 hover sensors.

Do: a native (or HTML, if no new message is needed) resize strip on the pinned sidebar's trailing edge with an ew-resize cursor, the Mac's clamp, live relayout of the card and backdrop, saved on release (normal windows only; private in memory). No relayout storm: throttle to frames.

Tests: sidebarlayout: drag with xdotool inside Xvfb; the width changes and is clamped; it survives a relaunch; the window edge still resizes the window; the hover reveal still works when hidden. Groups: sidebarlayout, sidebar, sidebarrestore, motion.
Done when resize works and every existing sidebarlayout check still passes.
```

## P6: Download flight, capsule and hover preview

```text
Apply the shared rules. Branch: cx-download-extras (from the previous prompt's branch).
Owner approval: <owner fills in if a new message is needed, e.g. "approved: page→app library.preview {open: bool}">. App→UI data needs no approval.

Goal: match the Mac's download feedback.

Mac reference:
- Sources/Sorrel/DownloadFlight.swift: the file icon lifts off where the person last clicked and flies to the Library button; the button gives under it and a ring of the space's colour spreads. The strip, the capsule and the button leave a download out until its icon lands.
  Timings: spec/visual/motion.md (download flight) and the constants in the file.
- DownloadFlight.swift ≈221 DownloadsCapsule: while the sidebar is hidden, a small capsule shows download progress.
  Read where it sits and when it hides.
- Downloads.swift ≈203 DownloadsPreview: resting on the Library button shows the most recent downloads, newest first. A click opens the Library and cancels a pending preview.
- Downloads.swift ≈13 DownloadsButton ring (Chromium already has the ring).
- App.swift ≈463 downloads.show opens the Downloads folder in the file manager.

Chromium today: the Library button with ring and the downloads strip exist (sidebar index.html #library-button, #downloads-strip). There is no flight, no capsule and no hover preview. downloads.show is bound (ctrl+j) but does nothing.

Do:
1. Flight: the app knows the click point (last mouse-down in the page, in window coordinates, kept for a few seconds as on the Mac). It animates a native inert image overlay or, if simpler and correct, a sidebar-page element when the sidebar is visible. Reduce Motion: no flight, just appear.
2. Capsule while the sidebar is hidden or floating-away, with the Mac's position and look.
3. Hover preview of recent downloads after the Mac's resting delay, rows like the Library's downloads rows.
4. downloads.show: open the downloads folder with the existing file-manager action (no new process type). Add it to Supported().
5. Private downloads never appear in a normal window's preview.

Tests: download group: flight starts, lands, and the strip row appears after landing; capsule visible when hidden; preview lists newest first; Reduce Motion run has no flight. Screenshots mid-flight and of the capsule. Groups: download, library, sidebar, motion, private.
Done when the flight, the capsule and the preview match the Mac's timings in motion.md.
```

## P7: Remaining commands (print, open in backup browser, utilities)

```text
Apply the shared rules. Branch: cx-commands (base per the order).
Owner approval: <owner fills in, e.g. "approved: tab.openInFallback may launch the configured browser executable with the page URL as a single argv argument">. Without it, do everything else and leave tab.openInFallback out.

Goal: every Mac command that makes sense on Windows/Linux runs in Chromium and appears in the command bar.

Mac reference: Sources/Sorrel/App.swift register(...) calls:
- tab.print ≈431 and printPage ≈561 (the system print dialog for the active page)
- tab.openInFallback ≈355 and openInFallbackBrowser ≈638 (http/https only; toast "<name> isn't installed")
- window.show ≈459
- config.open ≈462 (open the settings folder)
- cache.empty ≈492
- blocking.toggleSite ≈511 and toggleBlockingForSite ≈568
- extensions.manage ≈520 (Settings ▸ Extensions)
- updates.check ≈538
- data.clear ≈549, history.clear ≈558

Chromium today: all are listed in core/commands.cc, but RunCommand (ui/main_window.cc ≈351) and Supported() (ui/commandbar/commandbar_window.cc ≈147) leave them out. data.clear and history.clear are dispatched but not listed.

Do:
1. tab.print: CefBrowserHost::Print() on the active page (focused split pane). No print of birch-ui pages.
2. tab.openInFallback: Settings `fallbackBrowser` (Settings ▸ General "Backup browser" row, as on the Mac). Resolve the executable on Linux (PATH lookup of a .desktop Exec or a known name) and Windows (App Paths registry). Launch without a shell, the URL as one argument, http/https only. If not found: toast "<name> isn't installed". The command title shows the name ("Open Page in <name>"), as the Mac does.
3. window.show: bring the main window forward, or open one if only private/mini windows remain.
4. config.open: open BIRCH_HOME's settings folder in the file manager (existing file-manager action).
5. cache.empty: the existing EmptyCache path from cx-settings-redesign, then a toast with the Mac's wording.
6. blocking.toggleSite: the same change as the site shield's menu (siteblock.set), for the active page's site.
7. extensions.manage → Settings ▸ Extensions. updates.check → the Linux test updater's check (Linux only; Windows: hide it from Supported()).
8. Add data.clear and history.clear to Supported().
Any command that can't apply in a private window is hidden there, as on the Mac.

Tests: commandbar group: each command is listed and runs (print opens a print dialog or a test hook records the call; the fallback launch is recorded through a test hook with a fake executable on PATH, never a real browser). Groups: commandbar, settings, sitecontrols, blocking, private.
Done when every command in this list runs and is listed.
```

## P8: Picture in Picture

```text
Apply the shared rules. Branch: cx-pip.
Owner approval: <owner fills in, e.g. "approved: a fixed (constant, argument-free) script in the active page's frames that toggles requestPictureInPicture on its largest playing video, same rule as the media player scripts">. If blank, do step 1 only and report.

Goal: video.pictureInPicture toggles Picture in Picture for the active page's video, as on the Mac.

Mac reference: App.swift ≈402 and PictureInPicture.swift (the Mac borrows the web view into its own window). On Chromium, the browser's own video PiP window is the equivalent; a custom window is not needed. Read the Mac's rules: which video is picked, what happens with no video, and what a second invocation does.

Do:
1. Investigate first (stop and report if it fails): does this CEF build support document.pictureInPictureEnabled and open a PiP window from a script run with ExecuteJavaScript (user activation is required)? Check the media player's fixed scripts (ui/sidebar/media_host.cc, engine/cef/page.cc) for how they get activation. Report what works on stock and patched CEF.
2. If supported: wire the command (RunCommand, Supported()). Add a Picture in Picture button to the sidebar media player if the Mac's MediaPlayer.swift has one (check), and nothing otherwise.
3. If not supported: record it in PARITY.md (Chromium desktop UX follow-up table) with the evidence, and stop.

Tests: mediaplayer group with the local video fixture: the command opens and closes PiP; nothing happens with no video. Groups: mediaplayer, commandbar, private.
```

## P9: Site panel and blocked pop-ups (owed in PARITY.md)

```text
Apply the shared rules. Branch: cx-site-panel.
Owner approval: <owner fills in the exact messages, e.g. "approved: page→app sitepanel.open {}, popup.open {id}, popup.openAll {}, popup.allowSite {site}, popup.setSite {site, allowed}; channel widening per PARITY row 2026-12-04">. If blank, write the proposed schema lines and stop.

Goal: port the Mac's site panel and blocked pop-up handling. These are the two PARITY.md rows dated 2026-12-04 ("Site panel", "Blocked pop-ups"). Take both together.

Mac reference:
- Sources/Sorrel/SitePanel.swift (all, ≈800 lines): the panel drops out of the address box. It lists blocked pop-ups with Open / Open All / Always Allow, a per-site pop-ups switch, and a location status line (this page only; never remembered).
  It opens by itself on a block, from the site button, or from a right-click on the address box. Esc and an outside click close it.
- Sidebar.swift URLPill site button (≈500–640): SiteButtonState .none / .quiet (shows on hover only) / .blocked(count, site) (accent colour, pop-in 0.6 scale over 0.3 s, tooltip "Pop-up blocked" or "N pop-ups blocked on <site>") / .location. Right-clicking the pill opens the panel.
- The setting popupAllowedSites (spec fixtures; Settings ▸ Websites "Pop-ups allowed on").

Chromium today:
- Gesture-less pop-ups are blocked with no way to allow them (tests/hooks/popup_hooks.cc).
- popupAllowedSites is stored but unused.
- The address pill has the uBOL shield (sitecontrols.js). The Mac's site button sits beside the extensions; place them as the Mac does.

Do:
1. Engine: remember each blocked pop-up's target (URL with its real origin) per tab. Clear the list on navigation as the Mac does. Allow sites from popupAllowedSites (Site::key matching from core/site.cc).
2. App→UI facts for the site button state; the panel as an HTML panel in the sidebar page (or its own UI page if the sidebar can't host it over the card; follow the find bar or command bar pattern).
3. Open / Open All open the pop-ups as new tabs in the current space, never as windows. Always Allow adds the site and opens them.
4. Location: show the page's location status line only (P10 adds prompts).
5. Settings ▸ Websites "Pop-ups allowed on" list, with the existing list add/remove messages from cx-settings-redesign if they fit; otherwise ask.
6. Remove both PARITY.md rows' "Chromium" entries (keep iOS).

Tests: popup group: blocked count and button state; Open, Open All, Always Allow; the switch persists for normal windows and never for private; the right-click opens the panel; Esc closes it. ui_channel_tests for every new message. Groups: popup, sitecontrols, sidebar, settings, private, channel.
```

## P10: Camera, microphone and location prompts

```text
Apply the shared rules. Branch: cx-permission-prompts.
Owner approval: <owner fills in. REQUIRED: this changes Chromium's security behaviour from "deny all" to "ask". Name which permissions, and whether to build on WIP commit 61d9b53 (branch site-permissions, unreviewed, based on 50bfb7b)>. If blank, do step 1 only.

Goal: Chromium asks before a site uses the camera, microphone or location, as the Mac does. Notifications and everything else stay denied.

Mac reference:
- Web.swift ≈1043 requestMediaCapturePermissionFor: the dialog wording per kind (camera / microphone / camera and microphone), what is remembered, and for how long. Read it; don't assume.
- Web.swift ≈1076 Location and Geolocation.swift: location is asked every time, never remembered, and the site panel shows the page's status ("This page may use your location until you leave or reload"). The site button shows location.fill while allowed.
- spec/security-invariants.md: no silent grants. Read it fully before coding.

Chromium today: engine/cef/page.cc ≈845 OnShowPermissionPrompt denies everything and counts it (the perm harness group checks this).

Do:
1. Review 61d9b53 (read-only diff against its base). Report what it does, what is safe to reuse, and every deviation from the Mac. Stop here if the approval is blank.
2. Prompt UI: the existing asks.js pattern (chromium/ui/web/sidebar/asks.js, core/asks.h), with the Mac's wording and real origin. Private windows: never remembered.
3. Grants live only as long as the Mac's do. Location is never remembered. The site panel (P9) shows the location state.
4. Update the perm harness group: still deny notifications and unknown types; the prompt appears for camera, mic and location; Deny and Allow both work; cross-origin iframes show the top-level and requesting origins as the Mac does.

Tests: perm, asks, private, sandbox, netlog (no new network). Security review: list every change to permission handling in the report.
```

## P11: Manage Website Data and Forget This Site

```text
Apply the shared rules. Branch: cx-website-data.
Owner approval: <owner fills in, e.g. "approved: page→app websitedata.list {}, websitedata.remove {site}, site.forget {site}; app→UI site list with kinds">. If blank, stop after proposing the contract.

Goal: port the Mac's Website Data window and Forget This Site.

Mac reference:
- Sources/Sorrel/ClearDataPanel.swift ≈230 WebsiteDataPanel ("Manage Website Data"): searchable table, columns Website and Stored (kinds), Remove and Remove All with confirmation. Read the wording and the rules.
- App.swift ≈488 site.forget: removes the current site's cookies, storage, history entries, per-site settings (check exactly which).
- App.swift ≈487 data.manage. Settings ▸ Memory & Storage "Cookies and site data — Manage…" opens it.
- Cleanup.swift ≈136 "Websites with stored data".

Chromium today: Clear Browsing Data exists (cleardata.js, engine/cef/clear_data.cc). PARITY.md notes "per-site storage controls need Chromium reporting and management contracts".

Do:
1. Engine: list sites with stored data per normal profile. Use the CEF cookie manager's VisitAllCookies for cookies; for other storage use Chromium's storage APIs reachable from CEF (DevTools Storage.getUsageAndQuota / clearDataForOrigin through the browser-side DevTools message path that clear_data.cc may already use; check). Group by site key (core/site.cc). Never include private profiles.
2. A dialog in the sidebar page or Settings (follow where cx-settings-redesign put Memory & Storage) with the Mac's layout and wording.
3. site.forget: confirm, then remove exactly what the Mac removes for the active page's site. Add data.manage and site.forget to Supported().

Tests: clear group: seed cookies and localStorage on two fixture hosts; the list shows both; removing one leaves the other; Forget This Site removes its history entries too (if the Mac does). Groups: clear, settings, commandbar, private, channel.
```

## P12: Settings rows that do nothing yet

```text
Apply the shared rules. Branch: cx-settings-behaviour (base: cx-settings-redesign tip).
Owner approval: <owner fills in per item:
 (a) search suggestions: "approved: requests to the chosen search engine's suggestion endpoint while typing, only when the setting is on (default off)"
 (b) hide cookie notices: "approved: enable uBOL's bundled cookie-notice/annoyances ruleset" (no download; uBOL ships it) or not approved
 (c) external links in a mini window + default browser: "approved: register Birch as a URL handler in the Linux .desktop file / Windows registry">
Do only the items approved. For the rest, add one line each to PARITY.md's Chromium follow-up table saying what is waiting on what.

Mac reference:
- SettingsWindow.swift rows (fields in Models.swift Settings): "Search suggestions", "Hide cookie notices", "Open links from other apps in a mini window", "Default browser".
- CommandBar.swift ≈107 suggestions: only when on, nothing carried between openings.
- Blocker.swift ≈307 cookie list.
- App.swift ≈163 application(_:open:) and ≈227 externalLinksOpenInMiniWindow.

Chromium today: searchSuggestions, blockCookieNotices and externalLinksOpenInMiniWindow are in core/settings.h but no code reads them. Nothing handles URLs passed by other apps (no single-instance hand-off, no URL handler registration). The Linux test package deliberately has no default-browser registration (archive CLAUDE.md ▸ Zorin UI test download).

Do (approved items only):
(a) Suggestions in the command bar from the current engine's suggestion URL. Use the normal profile's network context, no cookies, cancel stale requests, never in private windows. NetLog test: no request when off.
(b) Turn uBOL's matching bundled ruleset on/off from the setting (no new network).
(c) Single-instance hand-off: a second launch with a URL passes it to the running process (CEF's process singleton or a local socket under BIRCH_HOME, owner-only permissions). It opens in a mini window or a tab per the setting. Add the "Default browser" row with the platform's own way to set it (xdg-settings / Windows Settings deep link), never silently.

Tests: settings, commandbar, netlog (+ positive control), private, and a new hand-off check.
```

## P13: Extensions button and address-box extension icons

```text
Apply the shared rules. Branch: cx-extensions-ui.
Owner approval: <owner fills in the scope: e.g. "approved: show icons and the extensions menu for extensions already installed in the profile (uBOL and any the owner installs manually); adding extensions from the Chrome Web Store is NOT in scope">.

Goal: the Mac's extension surfaces, for the extensions Chromium already has.

Mac reference:
- Sidebar.swift ≈937 extensionsButton (puzzle piece, tooltip "Extensions") in the space bar, and its menu ("No Extensions Turned On" when empty, ≈2207).
- URLPill extension icons (≈420 ExtensionIconButton, ≈586 setExtensions; up to 4, badge, click = the extension's action/popup, right-click = its menu).
- App.swift ≈521 extensions.menu.

Chromium today: sitecontrols.js shows only uBOL's button, which opens uBOL's settings.

Do:
1. Investigate and report first: which extensions this CEF profile can have (bundled uBOL; can the owner add more? how?), and whether CEF exposes each extension's action icon, badge and popup (CefExtension / chrome.action through the Chrome runtime). Stop and report if action popups can't be opened from a native or UI-page button without new script-running messages.
2. If feasible: the space-bar Extensions button and menu, and the pill icons with the Mac's limit and order, built from app→UI data (name, icon as a bundled-safe data URL, badge text via textContent).

Tests: sitecontrols-ubol and a new extensionsui check with the local channel_extension fixture. Never download from the Chrome Web Store.
```

## P14: Page right-click menu wording

```text
Apply the shared rules. Branch: cx-page-menu.
Owner approval: none expected.

Goal: the web page's context menu says "tab", not "window", and opens links as tabs, as on the Mac.

Mac reference: Sources/Sorrel/Web.swift (SorrelWebView, ≈lines 5–60) renames:
- Open Link in New Window → Open Link in New Tab
- Open Image in New Window → Open Image in New Tab
- Open Frame in New Window → Open Frame in New Tab
- Open Video in New Window → Open Video in New Tab
and those open as new tabs in the current space.

Do:
1. Reproduce first. In a harness run, right-click a link, an image and a video on fixture pages and record the menu items Chromium shows (CefContextMenuHandler is not set for web pages; check engine/cef/page.cc). If they already open tabs and say "tab", record that in PROGRESS.md and stop.
2. Otherwise add a CefContextMenuHandler for web pages that renames or replaces those items and routes them to a new tab in the current space (the existing new-tab-from-page path, with the same link cleaning and HTTPS-first). Private windows open private tabs. Never add items that run script.

Tests: a new check in the privacy or popup group for each item. Groups: popup, privacy, private.
```

## P15: Visual-match leftovers

```text
Apply the shared rules. Branch: continue on cx-visual-match in its own new worktree (it is local only; don't touch ../birch-chromium).
Owner approval: none for 1–2. Item 3 is tooling (test-only paths; no channel to websites).

Goal: finish the items cx-visual-match lists as remaining (PROGRESS.md "Visual match, first pass"; BUGS.md first two Open entries).
1. Split panes: each pane's own 0.5 pt line (black 0x26, 8 pt corners, as the page card) and the Mac's inactive-pane hairline. Read spec/visual/look-*split*.json and Sources/Sorrel/Split.swift.
2. Command bar closing animation: 130 ms on the leave curve (spec/visual/motion.md). On stock CEF the opaque overlay can't fade; implement it on the patched see-through path and record the stock-CEF difference in spec/visual/allowed-differences.md.
3. The download flight's exact timings, if P6 has landed; otherwise skip.
4. Only if 1–3 pass: BIRCH_LOOKDUMP and tools/look-compare.py per docs/visual-reference.md step 4.

Tests: split, commandbar, motion, peek on stock and patched CEF. Screenshots compared with spec/visual PNGs. Update the BUGS.md entries' "Not done" lists.
```
