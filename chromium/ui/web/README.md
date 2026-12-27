# Aureo's UI pages (Chromium edition)

Aureo's own interface, as HTML/CSS/JS pages compiled into the app
(`tools/embed_ui.py`) and shown by the UI host (`engine/ui_page.h`) as
`birch-ui://<folder>/index.html`, each in a browser of its own that never
loads web content. Rules: CLAUDE.md ▸ Chromium edition ▸ UI host.

| Folder | What | Owner |
|---|---|---|
| `shared/` | `base.css` (the one token set: surfaces, text, accent, type and radius scales, shadows, scrollbars, focus ring, monogram), `motion.css` + `motion.js` (the three curves `settle` / `leave` / `glide`, Reduce Motion), `channel.js` (`Birch.send` / `Birch.on` over the native `birchUI`), `theme.js` (`.dark`/`.private` for overlay pages), `icons.svg` + `icons.js` (the icon sprite and monogram helper) | shared: change with care |
| `sidebar/` | the sidebar: space title, back/forward/reload, address box, tabs, + New Tab; `theme-look.js` (the Mac's OKLab theme math for the Space editor's previews), `media.js` (the media player card), `dock.js` (`BirchDock.change(fn)`: any change to the cards under the tab list goes through it, so the list and the cards glide) | agent 5 |
| `commandbar/` | the Ctrl+T command bar | agent 6 |
| `peek/`, `split/`, `library/` | `peek/`: the strip above a Peek preview, a mini window's page and a sign-in pop-up (one page, three modes); a private window has no strip of its own; `split/`: one divider between two split-view panes (the gap and its grip); the Library lives in `sidebar/library.*` | agent 8 |
| `find/` | the find-on-page bar (Ctrl+F): a floating field, count, previous/next and Done along the bottom of the focused page; one per window | agent 8 |
| `import/` | the Import from Another Browser card (pick -> choose -> done) in a window overlay, normal windows only | agent 8 |
| `settings/` | the Settings window (Ctrl+,), the Mac's redesigned one: a searchable sidebar of the Mac's nine pages (General, Privacy & Security, Websites, Tabs, Sidebar, Memory & Storage, Extensions, Keyboard Shortcuts, Updates) beside grouped cards, as an 820 x 600 card in a window overlay, normal windows only; an empty reserved place on Websites for website permissions (another session) | agent 8 (Extensions page: agent 7) |

Each page:
- loads only its own files and `shared/<file>` by relative URL
  (`shared/motion.js` from `birch-ui://<folder>/` serves `ui/web/shared/`);
- has no inline script or style (the CSP forbids them), no frames, no
  network, no forms;
- talks to the app only with `Birch.send(name, args)` (names and argument
  types are fixed in `core/ui_channel.cc`; anything else is refused) and
  hears from it with `Birch.on(name, fn)` (data arrives as JSON, already
  parsed); never puts app data into `innerHTML`: use `textContent`.

Only `.html .css .js .svg .png .woff2` files are built in. A new page
folder needs a C++ `engine::UiPage::Create("<folder>", …)` caller in its
`ui/<area>/` host; a new message needs a line in `core/ui_channel.cc` and a
case in `tests/unit/ui_channel_tests.cc`.

## Design rules (checked by `ui_lint` in the `motion` harness group)

- `shared/base.css` is the only stylesheet with colour literals. Pages use its
  tokens (`--surface`, `--hover`, `--selected`, `--chosen`, `--accent`,
  `--danger`, `--focus-ring`, ...), the type scale (`--font-xs..xl`: 11, 12, 13,
  15, 18 px; plus the Mac Settings window's `--font-detail` 11.5 and
  `--font-2xl` 20) and the radius scale (`--radius-xs..xl`: 4, 6, 8, 10, 12 px;
  plus the Mac's `--radius-pill` 9, `--radius-space` and `--radius-row` 7,
  `--radius-key` 5 and `--radius-tile` 9.5).
- Overlay pages call `BirchTheme.apply(msg)` from their show/state message, so
  they go dark with the sidebar (private, dark-space or OS dark).
- Icons come from `shared/icons.svg`: `<svg class="ic"><use href="shared/icons.svg#name"/></svg>`
  in HTML, `BirchIcons.icon("name")` in JS. No text-glyph icons. A site's
  leading icon is `BirchIcons.monogram(host, title)` (real favicons are not
  fetched; that needs the owner's approval).
- Scrollbars are thin (6 px thumb, no buttons, transparent track), set once in
  `base.css`. Focus rings show on `:focus-visible` only.

## Motion rules

- Arriving: `BirchMotion.release(BirchMotion.enter(el), el)`. Animations hold their
  last frame; one that is not released blocks later styles (a press, a fade out).
- Going: close a `<dialog>` with `.close()`; give a menu or card the class
  `fades-out` and use `BirchMotion.hide(el)`. Both are over at once for logic and
  the keyboard, and `motion.css` fades the picture.
- Lists: class `motion-rows`; `const rows = BirchMotion.rows(list)` before a change,
  `rows.leave(row)` for each row that goes, `rows.play()` after it.

## Standalone preview (test-only)

`chromium/tests/preview/` is not embedded (`tools/embed_ui.py` embeds only this
folder). It serves the real pages with the exact CSP and a mock `birchUI` that
replays `states/<page>/<state>.json`:

    python3 -I chromium/tests/preview/serve.py --port 8765

then open `http://127.0.0.1:8765/sidebar/index.html?state=overflow` (also
`?dark=1`, `?private=1`). It is for iteration only: acceptance screenshots
come from the CEF harness.

Site icons reach pages only as `data:image/png;base64,…` addresses in the
"icons" message (PNG bytes re-encoded by Chromium, at most 64 KiB, see
`core::ui_channel::IconsJson`); pages check the form with
`BirchIcons.validIcon` before using one and fall back to the monogram.
