# Intended differences: Chromium edition vs the Mac reference

The Mac files in this folder are the reference (`README.md`). This list is the Chromium side's: differences that are meant to be there. Anything else a comparison finds is a bug. Started 2026-12-05 (`cx-visual-match`), against visual version 1.0.0.

| Area | Mac | Chromium | Why |
|---|---|---|---|
| Fonts | SF Pro (`system`) | the platform's UI font through CSS `system-ui` | No SF Pro off Apple platforms. Sizes, weights and line heights follow the Mac's. |
| Window buttons | traffic lights in the sidebar's top row | Linux: close / minimize / maximize icons in the same place (`#window-controls`); Windows: the native frame's | Platform window controls. The sidebar toggle sits right after them and back / forward / reload at the row's end, as on the Mac. |
| Card inset on Linux | 8 pt on every side | 4 px (`ui::kCardBorder`) on Linux; 8 on Windows | The frameless Linux window's visible border is also Chromium's 4 px edge-resize zone (2026-11-29, `cx-ui-fixes`). Owner may choose 8 instead. |
| Window corners | 16 pt, with the system shadow | X11: 16 px hard-edged shape; Wayland: square | Owner decision 2026-11-30 (BUGS.md). |
| Card line | 0.5 pt border drawn inside the card, over the page's outermost half point | the same line drawn just outside the card (native backdrop strips and corner masks, and the pinned sidebar's canvas) | A CEF browser view can't be drawn over; the line lands half a point further out. |
| Vibrancy | `NSVisualEffectView` materials (command bar, find bar, switcher, Settings) | flat `--surface` colours, or the patched CEF's see-through overlays | No behind-window blur in CEF. |
| Scrollbars, menus, text cursors, standard controls' insides | AppKit's | Chromium's / GTK's | Platform chrome; the README already leaves these out of the dump. |
| Bundled-page icon | `sparkles` symbol at 55 % | Birch leaf | Different icon sets; same slot, size and tint. |
| Floating sidebar corners on stock CEF | 8 pt on all four corners | left corners rounded (the card's corner masks), right corners square; all four rounded on the patched see-through CEF | An opaque CEF browser view can't show the page through its corners. |
| Floating sidebar shadow | grows and fades with the slide | appears when the reveal lands, goes when the hide starts | A native image overlay; redrawing it every frame of a slide would cost more than it shows. |
| Floating sidebar inset on Linux | 8 pt | 4 px, the card's Linux inset | Follows the card's inset (above). |
