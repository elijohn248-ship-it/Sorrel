# Birch visual reference

**Visual version: 1.0.0** (2026-12-05). Generated from the Mac (WebKit) edition; `look-window.private.*` regenerated 2026-12-22 on `private-window`, when the private window became a full window (every other file and the version unchanged). Plan and reasons: `docs/visual-reference.md` (branch `visual-reference-plan`).

`spec/fixtures/` makes behaviour checkable; this folder does the same for look and motion. The Mac app writes everything here from its real views and real animations. Nobody edits these files by hand: change the Mac app, regenerate, bump `visual_version`. Another edition (Chromium) dumps the same states under the same ids and compares.

| Files | What | Made by |
|---|---|---|
| `look-<area>.<state>.<light\|dark>.json` | the view tree of each named state | `SORREL_LOOKDUMP` |
| `motion-<scenario>.json`, `motion-<scenario>.reduced.json` | every animation an interaction starts, normal and with Reduce Motion | `SORREL_MOTIONDUMP` |
| `motion.md` | the motion logs as one table: interaction → what moves → duration → curve | `SORREL_MOTIONDUMP` |
| `screenshots/look-*.png` | the composited window (vibrancy, corners, shadow) at 1x, for eyes only | `tools/look-screenshots.sh` (the owner runs it) |

JSON is the exact reference; PNGs are for judging by eye.

## Look files

One JSON object per state and appearance, one node per line so diffs stay readable:

```
{"appearance":"light","generated_by":"…","reduced_motion":false,"state":"window/sidebar-pinned/light","visual_version":"1.0.0","windows":[
    {"corner_radius":16,"origin":[0,0],"root":"window","scale":2,"size":[1320,860],"nodes":[
      {"class":"ThemeBackgroundView","frame":[0,0,1320,860],"id":"window.background","parent":"window","theme":{…},"z":0},
      …
    ]}
]}
```

- **Window:** 1320×860 pt unless the state says otherwise. `windows` lists the main window first, then any other window the state shows (a popover, the private window, Settings); `origin` is that window's content top-left relative to the main window's.
- **Coordinates:** points, top-left origin, relative to the window's content area; numbers rounded to 0.01 pt.
- **Nodes** are flat, in drawing order (`z` = position in that order), with `parent` and `kind` (`view`, or `layer` for a layer that belongs to no view). Hidden or fully transparent subtrees are cut after the hidden node itself.
- **Colours** are sRGB `#RRGGBBAA`, resolved in the state's appearance (dynamic colours resolved, not named). `"pattern"` marks a pattern colour (grain).
- **Per node, where it applies:** `frame`, `alpha`, `hidden`; `layer` (background, cornerRadius, cornerCurve, maskedCorners, border, shadow, clips, opacity, zPosition, transform, contents, gradient, shape, mask); `text` (font `system` / `system-mono` / `system-rounded`, size, CSS weight, colour, line height, alignment, truncation, string); `button`, `imageView` (SF Symbol name when it is one), `material` (NSVisualEffectView material, blending, state), `progress`, `slider`, `switch`, `web`, `scroll`, `theme` (the saved space theme: colours, angle, intensity, brightness, grain). `drawsItself: true` marks a view that paints in `draw(_:)`: its look is in the screenshot, not the JSON.

### Ids (the join key with other editions)

Ids name roles, not classes, and come from the Swift property that holds the view (`MainWindowController.sidebar` → `sidebar`, `SidebarView.pill` → `sidebar.pill`), found by reflection in the test build; production code carries no tags. Rules, in order:

1. Top-level roles: `window`, `window.background`, `card`, `sidebar`, `commandbar`, `tabswitcher`, `toast`, `downloads.capsule`, `peek`, `importer`, `sitepanel`; other windows are `popover`, `private` / `mini`, `settings`.
2. A view held in a stored property: `<parent id>.<property>` (`sidebar.pill`, `commandbar.field`). Arrays add `[n]`.
3. Table and outline rows: `<table id>.row.<n>`; the row's cell is `….row.<n>.cell`.
4. Anything else: `<parent id>.<Class>[n]`, with the SF Symbol for an unnamed icon button (`NSButton(xmark)[0]`).
5. Layers that belong to no view: `<view id>.layer.<name or Class[n]>`.

Controls (text fields, buttons, image views, progress, web views) are sealed: AppKit's own subviews inside them are left out unless ours.

## Named states

Every state in light and dark, theme preset 0 unless named. Each state starts from the same sidebar (tab order and folders reset, 1 s after the previous state left), so states differ only by what they name. The fixture profile (synthetic, `birch://spec-*` tabs that load nothing): spaces Studying 📚 / Personal 🌿 / Work 🔥, four favorites, a pinned section, an open folder (2 tabs) and a closed one, today's tabs with one selected, one very long title and one never opened.

| Area | States |
|---|---|
| window | sidebar-pinned, sidebar-hidden, sidebar-peeking, sidebar-width-min, sidebar-width-max, minimum-size, fullscreen-pinned, fullscreen-hidden, private |
| theme | preset-0 … preset-9, custom-1/2/3-colour, brightness-0 / 0.5 / 1, grain-0 / default / 1 |
| sidebar | hover-row, many-spaces (rows for normal, selected, sleeping, folders, favorites, pinned and long titles are in every window state) |
| overlay | commandbar-empty, commandbar-suggestions, address-editor, tab-switcher, peek, find-bar, library, theme-editor, toast, downloads-strip, downloads-capsule |
| site | address-box, panel, popup-blocked-icon, popup-blocked-notice, location-allowed |
| settings | general, privacy, websites, tabs, sidebar, memory-storage, extensions, shortcuts, updates, search (searching "zoom") |
| split | left-focused, right-focused |

## Motion files

```
{"scenario":"space-switch.click","reduced_motion":false,"steps":[{"action":"click the second space icon","step":0,"t_ms":0,"wait_ms":1200},…],"events":[
  {"step":0,"t_ms":0,"site":"Sidebar.swift:1103","node":"sidebar.spaceBar.buttons.1","key":"transform","layer_key":"press",
   "from":{"affine":[1,0,0,1,0,0]},"to":{"affine":[0.93,0,0,0.93,0.98,0.91]},"duration_ms":90,"curve":"glide","autoreverses":true,"spring":null},
  …
]}
```

- Recorded in the test build by watching `CALayer.add(_:forKey:)` (every Core Animation animation, `Motion`'s and AppKit's implicit ones, with the curve and duration Core Animation actually stored) and `NSLayoutConstraint.animation(forKey:)` (constraint slides through the animator).
- `site` is the `Motion` call site (file:line) when a `Motion` helper started it, otherwise the first Birch function on the stack.
- `curve` is `settle`, `leave`, `glide`, a system name (`linear`, `easeIn`, `easeOut`, `easeInEaseOut`, `default`) or four control points. Springs (`CASpringAnimation`, and the display-link springs of the space pager and the command bar's list height) give mass, stiffness, damping, initial velocity and settling time; `"instant"` means the spring jumps (Reduce Motion).
- `t_ms` is the scenario's nominal script time, not wall-clock time, so runs compare. Animations whose start and end are equal are dropped. Optional keys: `delay_ms`, `autoreverses`, `keyframes`, `transition`, `unit`, and `to_source` (`model`: the end value was read from the layer, because the animation itself gave none).
- Scenarios: space-switch.click / .swipe / .scrub, sidebar.hide-show, sidebar.peek, tab.new-select-close, folder.expand-collapse, tab.reorder, commandbar.open-type-close, tabswitcher.open-cycle-dismiss, peek.open-close, peek.open-expand, split.open-close, library.open-close, theme-editor.open-close, toast.in-out, download.flight, findbar.show-hide.

## Regenerating

Test build only (`build/SorrelTest.app`), fresh scratch profile under `/private/tmp`, quiet (the window stays behind and takes no focus). Each takes a few minutes and quits by itself.

```sh
S=$(mktemp -d /private/tmp/sorrel-test.XXXXXX); mkdir "$S/p1" "$S/out"
SORREL_HOME=$S/p1 SORREL_SNAPSHOT=$S/shot.png SORREL_DELAY=900 SORREL_LOOKDUMP=$S/out \
  build/SorrelTest.app/Contents/MacOS/Sorrel 2>&1 | grep '^lookdump: done'
```

The same with `SORREL_MOTIONDUMP=$S/out` for the motion files and `motion.md`. `SORREL_LOOKONLY=<prefix>[,…]` / `SORREL_MOTIONONLY=<prefix>[,…]` limit the run to states or scenarios starting with those names (e.g. `overlay/,settings/`). Copy the output over this folder and bump `LookDump.visualVersion` (it is written into every file) when anything changed: minor for added states, scenarios or keys; major when an existing value changed.

Two runs give byte-identical files, except where noted under Known limits (checked 2026-12-05: 116 look files over three runs, 36 motion files over two).

### Screenshots (the owner's step)

```sh
tools/look-screenshots.sh spec/visual/screenshots
```

About 6 minutes. Runs the look dump again on a scratch profile and, at each state, captures each top-level window it shows (a popover is part of its window's picture) by its id with `screencapture -l` and scales it to 1x. The test window opens behind other windows and takes no focus; capturing by id works while it is covered. Needs **Screen Recording** permission for the app running the script (System Settings ▸ Privacy & Security ▸ Screen Recording); without it the first picture comes out empty and the script stops. `--only window/,overlay/` for fewer, `--no-shadow` to leave out the window shadow, `--dry-run` to test the handshake without capturing. If the script is interrupted it stops the test app; the app's own `SORREL_DELAY` ends it after 15 minutes regardless.

## Known limits

- AppKit's private internals (title bar, scrollers, text cursors, the inside of standard controls) are left out; `allowed-differences.md` (the Chromium side's job) lists intended platform differences.
- Views that paint themselves (`drawsItself`) and NSVisualEffectView blur only show in the screenshots.
- Popover open/close is a window-level animation AppKit runs outside Core Animation's layer tree, so `theme-editor.open-close` logs no events; likewise the outline's `reloadData`, so `folder.expand-collapse` and `tab.reorder` log none. That is what the Mac does, not a gap in the recording.
- No "playing audio" row state: the sidebar has no audio indicator on rows (the mini player is a separate card). "Peek expanded" is not a state: expanding Peek turns it into an ordinary tab.
- `settings.memory-storage` shows this Mac's memory use and disk sizes, which vary between runs (text and a usage bar's width); the rest of the layout does not. `settings.updates` shows the update status text, which can change too.
- Three motion files vary slightly between runs: `space-switch.swipe`, `space-switch.scrub` (and its reduced run) and `commandbar.open-type-close`. Their gestures run alongside a display-link spring, so a few end values (space icon opacity) and the command bar list spring's starting height and velocity are sampled mid-spring, at whatever frame the run hits. Nodes, keys, durations, curves and spring constants are stable.
- The site states use a private page loaded from a string under `https://reading.example/list`, so nothing is fetched and no favicon or history lookup happens.
