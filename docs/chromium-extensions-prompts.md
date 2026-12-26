# Chromium edition: user-installed extensions, prompts E1–E4

Written 2026-12-06 for Sonnet-level agents. Goal: the Chromium edition gets what the Mac's Settings ▸ Extensions already has. You can add an extension (unpacked folder, .zip, Chrome Web Store link), turn it on and off, remove it, open its options and get updates, with S18's "more permissions = held until you agree". You can also reach its button and pop-up from the sidebar and address box.

**Today:** Chromium loads only the bundled uBlock Origin Lite, through `--load-extension` (`chromium/engine/extensions/bundled.cc`). `chromium/engine/cef/app.cc` `AddTestSwitches` loads the `channel_extension` fixture in tests. Every window is `CEF_RUNTIME_STYLE_ALLOY` (CEF 158, `chromium/deps.json`), so Chrome's toolbar, `chrome://extensions` and Web Store install UI are not there. `extensions.manage` opens Settings ▸ Extensions (from `cx-commands`, merged into `main` 2026-12-06).

## Run order and models

| # | Prompt | Branch | Base | Model |
|---|---|---|---|---|
| E1 | Feasibility spike (report only, throwaway code) | `cx-ext-spike` | `main` | Sonnet. If it stops on a CEF limit, rerun E1 on Opus before E2 |
| E2 | Add / turn on / remove / options (local sources only) | `cx-ext-manage` | `main` (E1's throwaway code stays out) | Sonnet |
| E3 | Chrome Web Store installs and updates | `cx-ext-store` | E2's branch | Sonnet |
| E4 | Extensions button, address-box icons, pop-ups (replaces gap-audit P13) | `cx-ext-ui` | E3's branch (or E2's if E3 is declined) | Sonnet |

Run them one at a time: E2–E4 all touch `settings.js`, `core/ui_channel.cc`, `ui/main_window.cc` and `app/shell.cc`. Paste each prompt as the agent's first message. The `Owner approval:` lines are filled in. The agent may not add channel messages or network destinations that the line doesn't grant (shared rule 4 and `AGENTS.md` ▸ Security).

## Owner decisions (filled in 2026-12-06)

1. **E2 channel messages:** granted provisionally. The owner reviews them after the build.
2. **E3 network:** granted for `clients2.google.com` (and its download redirect) under the conditions in E3's approval line. Spec S8 already lists extension updates as allowed, and the Mac does the same.
3. **E4 channel messages:** granted provisionally. The owner judges them after building.

The approval lines are only the owner's words. An agent never widens them. If a grant turns out to be insufficient, the agent stops and reports the exact schema line it would need.

---

## E1: Feasibility spike

```text
Apply the shared rules in docs/chromium-mac-gap-audit.md ▸ "Rules for every prompt", with these overrides: base is `main` (it must already contain cx-commands and cx-pip; stop and ask if `git merge-base --is-ancestor cx-commands main` fails). Branch: cx-ext-spike. This is a report-only task. The code you write is throwaway and stays on this branch. Never touch Sources/.

Owner approval: none needed. No channel messages, no network, no Chrome Web Store.

Goal: find out how a CEF 158 app whose windows are all CEF_RUNTIME_STYLE_ALLOY can host user-installed MV3 extensions, before anyone builds UI.

Read first: chromium/engine/extensions/bundled.{h,cc} (how uBOL is copied into the profile and added to --load-extension), chromium/engine/cef/app.cc AddTestSwitches, chromium/core/extension_id.{h,cc}, chromium/engine/cef/page.cc OnBeforeBrowse (extension navigation rule), chromium/tests/hooks/channel_hooks.cc and sitecontrols_ubol_hooks.cc, tests/fixtures/channel_extension/. Also the CEF headers in the unpacked CEF distribution (include/cef_request_context.h, cef_extension*.h if present, cef_browser.h). Use grep and don't read whole headers.

Answer each question with evidence: a test hook or log line you ran, or the exact header line. Never answer from memory.
Q1 Loading. Besides --load-extension at start, can an extension be loaded, unloaded, enabled or disabled while Birch runs? Check whether CefRequestContext::LoadExtension or anything like it still exists in this CEF. If only start-up loading works, confirm that several folders in one comma-separated --load-extension all load and keep their own ids. Also confirm that a folder with a manifest "key" gets the key-derived id and not the path id.
Q2 Ids. An unpacked folder without "key" gets the path-hash id (core/extension_id). Measure whether moving or copying the folder changes the id, and whether chrome.storage data survives a restart at the same path (BIRCH_PERSIST=1).
Q3 Service workers. Build a tiny local MV3 fixture under tests/fixtures/ with a service worker, a content script and an action pop-up. Does the worker start, does the content script run on a fixture page, and does chrome.storage persist?
Q4 Action pop-up. Without Chrome's toolbar, can Birch show the action pop-up? Try opening chrome-extension://<id>/<default_popup> in a small Alloy popup window. Check whether chrome.tabs.query({active:true,currentWindow:true}) inside it returns the tab the user was on. If it doesn't, record what it returns. Can chrome.action.onClicked be fired for extensions without a pop-up? Can the current icon and badge text be read (CEF API, or a Chromium pref or file)? If not, Birch can only show the manifest's static icon.
Q5 Options pages. Do chrome-extension://<id>/<options_page> pages work in a normal Birch tab, and does ExtensionNavigationAllowed already allow Birch opening them?
Q6 Private and separate-login spaces. Confirm no user extension runs there, as the Settings footer promises.
Q7 Network. Run the NetLog check with the fixture loaded. Does Chromium make any extension-related request on its own (component updater, update_url checks)? It must not. If it does, find the switch that stops it.

Deliverable: docs/chromium-extensions-spike.md (under 150 lines). Give each Q its finding and evidence. End with a RECOMMENDED APPROACH section: (a) how extensions are stored (proposed: <BIRCH_HOME profile>/extensions/<id>/, each loaded at start; changes take effect after restart if Q1 says so), (b) how the pop-up and options are shown, (c) which Mac behaviours can't be matched and why. Add a PROGRESS.md entry. Commit both on cx-ext-spike. Stop when every Q is answered, or after three failed attempts on one Q (report that Q as blocked with the evidence).
```

---

## E2: Add, turn on, remove, options (local sources)

```text
Apply the shared rules in docs/chromium-mac-gap-audit.md ▸ "Rules for every prompt". Base: main. Branch: cx-ext-manage. Read the spike report first (`git show cx-ext-spike:docs/chromium-extensions-spike.md`) and copy it into your branch in your first commit: its RECOMMENDED APPROACH is binding. If it marks something blocked, don't work around it. Report it.

Owner approval (2026-12-06, provisional; the owner will review after the build): approved UI → app messages, Settings page only, normal windows only:
- extensions.add {source: "folder"|"zip"}: the app opens the native picker; no path ever crosses the channel in either direction.
- extensions.setEnabled {id, enabled}
- extensions.remove {id}
- extensions.options {id}
- extensions.reveal {}
Every id is exactly 32 letters a–p, and the app acts only on ids it listed to that page. App → UI may send the installed list: id, name, version, enabled, source, "needs your OK" permissions, problems text, the "restart to finish" flag. Nothing else is approved. No message runs script, takes or returns a path, or returns page content.

Goal: Settings ▸ Extensions works like the Mac's for extensions from a folder or .zip. No network.

Mac reference (read only): Sources/Sorrel/SettingsWindow.swift extensionsPane() (≈1551–1700: rows "Add an extension" with "Chrome Web Store…" and "Choose…", the Installed card, Maintenance section, the "Turn on <name>?" alert and its wording, "Couldn't add that extension", the panel message). Sources/Sorrel/Extensions.swift add(from:) ≈747, setEnabled ≈740, remove ≈793, discover ≈535, and the approval logic ≈615–660 (extensionApproved / extensionGrants, "held back").
Chromium today: chromium/ui/web/settings/index.html ≈357 (Extensions pane, uBOL row, "No extensions found"), settings.js (SECTIONS, ubol state), engine/extensions/bundled.cc (--load-extension list), core/extension_id.

Do:
1. Store (core/, engine-free, unit-tested): a list of added extensions in the profile's settings with id, name, version, enabled, source ("folder"|"zip"|later "store") and approvedPermissions (the manifest's required permissions + host_permissions when the person turned it on). Keep the Mac's field meaning (extensionApproved). Private windows never read or write it.
2. Add: "Choose…" opens the native picker through the existing UiPage::RunFileDialog (see ui/import/import_card.cc). The page never sends or sees a path. A folder is copied, and a .zip is unpacked with CefZipReader (no new dependency), into <profile>/extensions/<id>/. Refuse absolute paths, "..", symlinks and archives over 100 MB. The manifest must be manifest_version 3, with name and version present. The id comes from manifest "key" when present (spike Q1), else from the final folder path (core/extension_id). On failure, show the Mac's "Couldn't add that extension" wording with the reason.
3. Turn on: show the Mac's alert text exactly ("Turn on <name>?" / "It will be able to read and change the pages you visit, …" / Turn On / Cancel) as a Settings card dialog. Only enabled extensions go into --load-extension, next to uBOL (bundled.cc keeps uBOL first and keeps test fixtures). If the spike found no live loading, the row says "Restart Birch to finish" until the next start. Do not add an automatic restart.
4. S18: at start, compare each enabled extension's current required permissions with approvedPermissions. If it now needs more, keep it off and log `ext: <name> now requires more access, held back: <added>` (the Mac's line). Show "Needs your OK: <added>" on its row and use the Turn On alert to approve. Optional permissions are prompted, never granted silently. If the spike shows CEF can't prompt them, refuse them and record that in PARITY.md as a Chromium difference.
5. Remove deletes <profile>/extensions/<id>/ and its settings entry (Mac ≈799 clears grants too). Options opens the extension's options_page / options_ui.page in a normal tab, built with SafeExtensionPagePath. "Extensions folder" → reveal in the file manager through the existing platform helper that the Library downloads use.
6. Installed card rows: Mac layout and wording, the uBOL row first and unchanged. Keep the footer about private windows. Hide the "Chrome Web Store…" button until E3.

Tests (new group extmanage, BIRCH_PERSIST=1, local fixtures only): add the E1 fixture folder and a .zip of it; reject a zip with "../x", a symlink and a missing manifest; the turn-on alert appears; after a restart the fixture's content script runs on a fixture page in a normal window and not in a private window; remove deletes the folder; v1→v2 fixture with an extra host permission is held back with the log line (S18); NetLog shows only the fixture server (S8). Also add ui_channel_tests cases for every new message, including a non a–p id and an id the app didn't list. Run extmanage plus the shared-rule groups plus blocking, sitecontrols_ubol and settings.
Records: PROGRESS.md entry; PARITY.md only for deliberate differences (for example restart to apply, static icons).
```

---

## E3: Chrome Web Store installs and updates

```text
Apply the shared rules in docs/chromium-mac-gap-audit.md ▸ "Rules for every prompt". Base: cx-ext-manage. Branch: cx-ext-store.

Owner approval (2026-12-06): Birch may contact https://clients2.google.com/service/update2/crx, and only the https download on clients2.googleusercontent.com that it redirects to. It may do so only (a) to install an extension the person pasted in Settings, and (b) to check extensions that were installed from the store for updates, every 3 days while the auto-update setting is on (default on, as on the Mac), or when the person presses Check Now. extensions.add may also take {source: "store", text}. text is the pasted link or id, at most 2048 characters; the app extracts the first [a-p]{32} and ignores the rest. Conditions: no cookies or credentials (a cookie-less request context, as the site-icon fetch uses); normal profile only, never from a private window or a separate-login space; the query carries only the id(s), the fixed acceptformat=crx3 and a prodversion equal to the bundled Chromium's version, with no machine, install or user identifiers; no redirect to any other host; nothing runs for extensions added from a folder or .zip. No other destinations. If any condition can't be met, stop and report instead of loosening it.

Goal: the Mac's "Chrome Web Store…" button and self-updating store extensions.

Mac reference (read only): Extensions.swift addFromChromeStore ≈418 (id = first [a-p]{32} in the pasted text; the clients2 URL ≈365), updateChromeExtensionsIfNeeded ≈485 (3-day stamp, gated by autoUpdateBlocker, pending copy swapped at next launch, never under a running extension), SettingsWindow.swift ≈1656 (dialog wording, placeholder https://chromewebstore.google.com/detail/…), "Updates" row + "Check Now".

Do:
1. Download only over https from the approved host. No cookies, normal profile only, never from a private window. Size cap 100 MB.
2. Parse CRX3 strictly and refuse anything else (no CRX2). Verify that the id derived from the header's signed public key equals the requested id, and verify the header's signature over the zip. If verification isn't feasible without a new dependency, stop and report: do not install unverified. Then unpack through E2's zip path.
3. Updates: a "Check Now" button and the 3-day check (setting auto-update, default on as on the Mac). A newer version is unpacked to <id>.update and swapped in at the next start before loading. A version needing more permissions is held (S18, E2's log line). Don't send an update_url request for non-store extensions.
4. Tests must never contact the store. A test-only BIRCH_CRX_DIR=<dir of <id>.crx> replaces the network (like the Mac's SORREL_CRX_DIR), and the release build ignores it (S19). Build test .crx files from the E1 fixture with a throwaway key generated by the test script, not committed. Cases: good install; wrong id; tampered zip; CRX2; newer version swapped at restart; newer version with more permissions held. NetLog shows no store host.
Records: PROGRESS.md entry; add the destination to spec/security-invariants.md S8's Chromium column only if the owner's approval line says so.
```

---

## E4: Extensions button, address-box icons, pop-ups

```text
Apply the shared rules in docs/chromium-mac-gap-audit.md ▸ "Rules for every prompt". Base: cx-ext-store (or cx-ext-manage if E3 was declined). Branch: cx-ext-ui. This replaces gap-audit P13. Read docs/chromium-extensions-spike.md ▸ Q4 first: it says what a pop-up can and can't do here.

Owner approval (2026-12-06, provisional; the owner will judge it after building): approved UI → app messages, sidebar page only, normal windows only:
- extensions.action {id, tabId}: open that extension's pop-up, or run its action, for a tab the sidebar currently shows.
- extensions.menu {id}: open that extension's right-click menu (Settings / Remove / Manage Extensions…).
Ids are 32 letters a–p from the list the app sent; tabId must be one the sidebar shows. App → UI may send each enabled extension's id, name, icon (PNG data URL, ≤ 64 KB, read from the extension's own folder) and, only if spike Q4 found a way, badge text. Nothing else is approved. No message runs script, takes or returns a path, or returns page content. The pop-up page is a normal extension page and never gets the birchUI channel.

Mac reference (read only): Sidebar.swift ≈937 extensionsButton (puzzle piece, tooltip "Extensions") and its menu (≈2207, "No Extensions Turned On" when empty); URLPill ExtensionIconButton ≈420 and setExtensions ≈586 (up to 4 icons, order, click = action/pop-up, right-click = its menu with Settings / Remove / shortcuts); App.swift ≈521 extensions.menu. Look: spec/visual/ (pill, menu) and docs/visual-reference.md.
Chromium today: ui/web/sidebar/sitecontrols.js shows only the uBOL shield. The site button placement rule is in docs/chromium-mac-gap-audit.md ≈350.

Do:
1. App → UI: the enabled extensions for normal windows (none in private or separate-login spaces), each with id, name and the manifest icon. Read the icon from the extension's own folder and send it as a data URL, PNG only, ≤ 64 KB, else the bundled puzzle icon. Set text with textContent only.
2. The space-bar Extensions button and its menu (the shared .menu component). Pill icons: Mac limit and order, uBOL's shield where the Mac puts it.
3. Click: do exactly what the spike's Q4 found works, for the tab the sidebar shows (act only on ids you show). If pop-ups can't get the right active tab, open them anyway, record the difference in PARITY.md, and note that extensions that act on "the current tab" may misbehave. Dynamic icon and badge: only if Q4 found a way. Otherwise use the static icon and record it in PARITY.md.
4. Right-click menu: Settings (options), Remove (E2's confirm), Manage Extensions… (extensions.manage).

Tests: new group extensionsui with the E1 fixture: button and menu present, "No Extensions Turned On" with none, the pill shows at most 4, click opens the pop-up page for the shown tab, nothing in a private window, forged ids refused (ui_channel_tests). Screenshots light and dark of the menu, the pill with 1 and with 5 extensions, and an open pop-up. Look at them. Run extensionsui, sitecontrols_ubol, extmanage and the shared-rule groups.
Owner check to hand back (state only the owner can see): install Proton Pass from its Web Store link (if E3 shipped) or an unpacked copy the owner supplies, sign in, and confirm the pop-up lists items and autofill works on a login page. Also confirm S10: a page on a subdomain that's not exactly listed in externally_connectable can't message it. Give exact steps and what to paste back.
```
