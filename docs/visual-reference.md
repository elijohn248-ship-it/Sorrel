# Visual reference: making the Mac look and feel checkable

Status: plan (2026-12-05). Nothing here is built yet.

## Why

`spec/` makes behaviour checkable: the Mac app writes fixtures from its real functions and the Chromium edition must reproduce them. Look and motion were left out (`spec/README.md` step 5), so the Chromium UI was built from screenshots and descriptions, and drifts in ways nobody can measure. Two examples:

- **Structure.** Mac: one `ThemeBackgroundView` sits behind the whole window (`MainWindow.swift`, `background`), the sidebar and the page card (inset by `margin` 8 pt) sit on it, so the space's gradient shows around the page. Chromium: the gradient is painted only inside the sidebar's HTML view and, when pinned, blends into a flat native `--surround` over its last 8 px (`chromium/ui/web/sidebar/sidebar.css`, `#sidebar-surface`). The window behind the page is that flat colour; it has nothing to show the gradient with. No colour tweak fixes that. (Fixed on `chromium` 2026-12-05 from the Mac source: `ui/backdrop`; the reference will check the numbers.)
- **Motion.** Nearly all Mac animation goes through `Motion` (`Support.swift`) with three named curves (`settle`, `leave`, `glide`), about 120 call sites, plus a few `CASpringAnimation`s. None of those durations or curves are written down for Chromium.

Existing Mac screenshot hooks are not an accurate reference either: they use `cacheDisplay`, which flattens vibrancy (`NSVisualEffectView` in the command bar, find bar, tab switcher, emoji picker, import card, site panel, settings) and drops the window's corners and shadow.

## What to build

Same pattern as `SORREL_SPECDUMP`: the Mac app produces the reference from its real views, nobody hand-writes it, and regenerating overwrites it. Output goes to `spec/visual/` (versioned like `spec/`, `visual_version` in each file).

### 1. Mac: `SORREL_LOOKDUMP=<scratch dir>` (Mac session, on the Mac)

Test build only, fresh `SORREL_HOME` under `/private/tmp`, synthetic content (`birch://spec-*` tabs, made-up titles, generated favicons; no network, no real profile). Window 1320×860 pt, sidebar width default unless the state says otherwise.

For each **named state** (list below) it sets the state up through the real code paths, waits for animations to finish, then writes `look-<state>.json`: the window's view tree, top-left origin, points:

```json
{ "visual_version": "1.0.0", "state": "sidebar-pinned/light/preset-0",
  "window": { "size": [1320, 860], "appearance": "light", "scale": 2 },
  "nodes": [
    { "id": "window.background", "class": "ThemeBackgroundView", "frame": [0,0,1320,860], "z": 0,
      "alpha": 1, "hidden": false,
      "theme": { "stops": ["#…"], "start": [0,0], "end": [1,1], "grainOpacity": 0.112 },
      "children": [] },
    { "id": "card", "frame": [8,8,…], "layer": { "background": "#RRGGBBAA", "cornerRadius": 8,
      "maskedCorners": "all", "border": null, "shadow": { "color": "#…", "opacity": 0.2, "radius": 6, "offset": [0,-1] } } },
    { "id": "sidebar.tab.2", "text": { "font": "SF Pro", "size": 13, "weight": 500, "color": "#…", "lineHeight": 16 } },
    { "id": "commandbar.panel", "material": { "material": "hudWindow", "blending": "behindWindow", "state": "active" } }
  ] }
```

- Colours resolved to sRGB `#RRGGBBAA` in the state's appearance (dynamic `NSColor`s resolved, not their names).
- Stable `id`s: give the views that matter a dotted role name (`window.background`, `sidebar`, `sidebar.pill`, `sidebar.tab.<n>`, `card`, `card.web`, `commandbar.*`, …). The ids are the join key with Chromium, so name by role, not class.
- Text: family, size, weight, colour, line height, alignment, truncation.
- Skip views with no visual effect (pure layout containers) unless they clip.
- Deterministic: two runs give byte-identical JSON.

### 2. Mac: motion log (same hook, `SORREL_MOTIONDUMP=<scratch dir>`)

In the test build only, record every animation actually added to a layer (a test-only hook on `CALayer.add(_:forKey:)` catches `Motion`, the direct springs and AppKit's implicit ones), tagged with the `Motion` call site that started it. Then run the **interaction scenarios** below through the real handlers and write `motion-<scenario>.json`:

```json
{ "scenario": "space-switch/click", "reduced_motion": false,
  "events": [ { "t_ms": 0, "site": "Sidebar.swift:1464", "node": "sidebar.spaces", "key": "position.x",
    "from": 0, "to": -248, "duration_ms": 300, "curve": "settle",
    "spring": null } ] }
```

`curve` is the `Motion` name when it is one, otherwise the four control points; springs give mass, stiffness, damping, initial velocity and settling duration. Run every scenario again with reduced motion on (the hook forces `Motion.reduced`) so Chromium can match that too.

Also write `spec/visual/motion.md` from the logs: one table, interaction → what moves → duration → curve.

### 3. Mac: real screenshots for eyes

`look-<state>.png` per state, captured as the composited window (vibrancy, corners and shadow included), not `cacheDisplay`. That needs a real on-screen window and Screen Recording permission for whatever captures it, e.g. the hook shows each state and an outside script runs `screencapture -o -l <window id>`. The owner grants that permission. A visible test needs the owner's go-ahead, a short stated duration, and cleanup that closes the test app independently of the agent; never use the owner's daily app or profile. Commit PNGs at 1x to keep the repo small; JSON is the exact reference, PNGs are for judging by eye.

### 4. Chromium: the same dump, and a comparer (Chromium session, on Linux)

- `BIRCH_LOOKDUMP=<dir>`: same state names, same JSON schema, from the UI pages' computed styles (via the existing test-only paths, never the UI channel to websites) plus native window/view geometry and backgrounds. Same ids.
- `tools/look-compare.py <mac dir> <chromium dir>`: joins by `id`, reports missing/extra nodes, frame differences > 0.5 pt, colour differences > 1/255 per channel, radius/shadow/font differences, motion duration/curve differences (exact). Writes side-by-side PNGs. Exit non-zero on unexplained differences, so it can run in CI later.
- `spec/visual/allowed-differences.md`: platform differences that are intended (system font, window buttons and title bar, scrollbars, native menus). Anything not listed is a bug.

### 5. Owner: intent notes

`spec/visual/intent.md`, a few lines per area in the owner's words: what something is meant to feel like ("sidebar and page surround read as one surface", "closing a tab should feel lighter than opening one"). The dumps say what was built; these say which details are deliberate.

## Named states (first pass)

Every state in light and dark. Preset 0 unless said; the full preset sweep only for `sidebar-pinned`.

| Area | States |
|---|---|
| Window | sidebar pinned / hidden / peeking; sidebar width min / default / max; window at minimum size (520×400); fullscreen layout; private window |
| Theme | presets 0–9; custom 1-, 2-, 3-colour themes; brightness 0 / 0.5 / 1; grain 0 / default / 1 |
| Sidebar rows | normal, hover, selected, sleeping, playing audio, folder open / closed, favorites grid, pinned section, long titles, many spaces (row overflow) |
| Overlays | command bar empty / with suggestions; tab switcher; Peek (small and expanded); find bar; library; theme editor; toast; downloads strip and capsule |
| Split | two panes, each pane focused |

## Interaction scenarios (motion)

Space switch (click, swipe, scrub); sidebar hide / show / peek in / peek out; new tab, close tab, select tab; folder expand / collapse; tab reorder; command bar open / type / close; tab switcher open / cycle / dismiss; Peek open / expand / close; split open / close; library open / close; theme editor open / close; toast in / out; download flight; find bar show / hide.

## Order of work

1. Mac session (on the Mac, in a worktree, not `~/sorrel` main): build hooks 1–3, generate `spec/visual/`, commit on its branch. Mac-only test tooling: no `PARITY.md` rows.
2. Owner: run the screenshot pass with Screen Recording permission; write `intent.md`.
3. Chromium session (Linux): hook 4, compare, then fix differences, structural ones first (window background).
4. When a Mac look or motion changes later: regenerate `spec/visual/`, bump `visual_version`, and the compare run shows what Chromium owes.
