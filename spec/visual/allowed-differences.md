# Intended differences: Chromium edition vs the Mac reference

The Mac files in this folder are the reference (`README.md`). This list is the Chromium side's: differences that are meant to be there. Anything else a comparison finds is a bug. Started 2026-12-05 (`cx-visual-match`), against visual version 1.0.0.

| Area | Mac | Chromium | Why |
|---|---|---|---|
| Fonts | SF Pro (`system`) | the platform's UI font through CSS `system-ui` | No SF Pro off Apple platforms. Sizes, weights and line heights follow the Mac's. |
| Window buttons | traffic lights in the sidebar's top row | Linux: close / minimize / maximize icons in the same place (`#window-controls`); Windows: the native frame's | Platform window controls. The sidebar toggle sits right after them and back / forward / reload at the row's end, as on the Mac. |
| Card inset on Linux | 8 pt on every side | 4 px (`ui::kCardBorder`) on Linux; 8 on Windows | The frameless Linux window's visible border is also Chromium's 4 px edge-resize zone (2026-11-29, `cx-ui-fixes`). Owner may choose 8 instead. |
| Secondary and faint labels | `secondaryLabelColor` / `tertiaryLabelColor` (50 / 26 %, dark 55 / 25 %) | stronger: 74 / 70 % in the sidebar (dark 80 / 78 %), 65 / 60 % on overlays | 4.5:1 text contrast on every preset theme (2026-12-26, `cx-accessibility`). |
| "Not secure" | orange text | a filled badge | An orange readable on every space colour does not exist; the badge brings its own ground. |
| Sidebar Actions (⋯) | no button | always shown beside the space's name | It has to be findable without a pointer. |
| Window corners | 16 pt, with the system shadow | X11: 16 px hard-edged shape; Wayland: square | Owner decision 2026-11-30 (BUGS.md). |
| Card line | 0.5 pt border drawn inside the card, over the page's outermost half point | the same line drawn just outside the card (native backdrop strips and corner masks, and the pinned sidebar's canvas) | A CEF browser view can't be drawn over; the line lands half a point further out. |
| Vibrancy | `NSVisualEffectView` materials (command bar, find bar, switcher, Settings) | flat `--surface` colours, or the patched CEF's see-through overlays | No behind-window blur in CEF. |
| Scrollbars, menus, text cursors, standard controls' insides | AppKit's | Chromium's / GTK's | Platform chrome; the README already leaves these out of the dump. |
| Bundled-page icon | `sparkles` symbol at 55 % | birch sprite glyph | Different icon sets; same slot, size and tint. |
| Floating sidebar corners on stock CEF | 8 pt on all four corners | left corners rounded (the card's corner masks), right corners square; all four rounded on the patched see-through CEF | An opaque CEF browser view can't show the page through its corners. |
| Floating sidebar shadow | grows and fades with the slide | appears when the reveal lands, goes when the hide starts | A native image overlay; redrawing it every frame of a slide would cost more than it shows. |
| Floating sidebar inset on Linux | 8 pt | 4 px, the card's Linux inset | Follows the card's inset (above). |
| Settings window | its own 820 x 600 pt window (16 pt corners, the system shadow, traffic lights) | an 820 x 600 card in an overlay of the Aureo window (smaller when the window is), square corners, a 1 px line; one close button where the traffic lights sit | CEF Views has no child windows that follow a main window; the overlay is the existing card (2026-12-05, `cx-settings-redesign`). |
| Settings sidebar | `NSVisualEffectView` `.sidebar` material | the flat colour the Mac's screenshots show (`--set-sidebar`) | No behind-window blur (see Vibrancy). |
| Settings page tiles | SF Symbols, filled, white | the Aureo sprite's line glyphs, white, on the same colours, sizes and corners | Different icon sets (see Bundled-page icon). |
| Settings switches | the capture shows "on" switches grey (the window was not key when captured) | the accent colour when on | The JSON says on; an active window's switch is the accent. |
| Settings version line | "Aureo 0.7.0" | "Aureo", with the version only when the Linux test updater reports one | The Chromium build carries no version number of its own yet. |
| Settings ▸ Keyboard Shortcuts | ⌘-style key caps; "Reset All…" asks first | PC strokes (Ctrl+T); "Reset All" resets at once (as Chromium's did), plus a Reset button for a changed row | Platform keys; behaviour kept from the Chromium window. |
| Settings search | hidden pages collapse with the list; the first match scrolls in on the settle curve | hidden pages leave at once (shown ones fade in, the selection glides); the scroll is Chromium's smooth scroll | A collapsing list would need a layout animation the shared helpers don't have; CSS cannot time `scrollIntoView`. |
| Settings text | Mac wording, ⌘ keys, "pt" | Chromium's wording where the behaviour differs (General's subtitle, Ctrl keys, the updater, extensions, sidebar strip in px) | Says what this edition does. Rows for features it lacks are left out, not shown dead. |
| Settings site lists | `NSTokenField` tokens, edited as text | the same tokens with a × each and an "Add a site" field | One site per typed message on the UI channel (`settings.list.add` / `.remove`, `settings.blocked.remove`), never a free-text list. |
| Settings ▸ Ad Blocking | a master switch, strength and extra lists | per-site exceptions, cookie notices and YouTube choices; lists and strength are in uBlock Origin Lite's own page | S7 allows no global off switch in this edition; its dashboard already has the rest. |
| Private window backdrop | a soft dark gradient with grain | one flat dark colour (#26232E) | The native backdrop paints a private window flat; the layout is the Mac's. |
| Accent under white text, and accent as text | `controlAccentColor` (#007AFF) | a darker accent under white text (`--accent-strong`), a darker or, in dark, lighter one as text (`--accent-ink`) | #007AFF and white are 4.0:1; the rule here is 4.5:1 (2026-12-26, `cx-ui-findings`). Owner may choose the Mac's blue instead. |
| Folders opening and closing, tabs dropped in a new place | rows are simply in their new places | rows glide there over 200 ms | The same row motion as opening and closing a tab; kept on purpose. |
| Sidebar's top row under about 227 px | room for everything at 190 pt | buttons stand closer and are 22 px wide | The window's three buttons take more room than traffic lights. |
| Extension icon in the address box beside "Not secure" | no such icon | hidden until the box is pointed at or focused | The badge and both icons leave about 70 px, too little for most domains. |
| Sheet behind a link preview | lets the page show through | opaque once it is in | The card's corner masks and button rail are opaque views that must match what is behind them. |
| Settings, Import and Find closing | fade | Settings and Import go at once; Find folds down while it fades | An opaque CEF view would stand there as an empty box while its content fades. |
