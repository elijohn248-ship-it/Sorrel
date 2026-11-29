// Light/dark for the overlay pages, with the sidebar's rule (sidebar.js
// applyColours): private windows are dark; otherwise dark when the mean
// luminance of the space's colours is under 0.55, or, with no colours, when
// the OS is dark. Every overlay's show/state message already carries
// `private` and `colors` (the split grip only has `background`).
"use strict";
(function () {
  const darkMode = window.matchMedia("(prefers-color-scheme: dark)");

  function luminance(hex) {
    const m = /^#([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2})/.exec(String(hex || ""));
    if (!m) return null;
    const [r, g, b] = [m[1], m[2], m[3]].map((h) => parseInt(h, 16) / 255);
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
  }

  // apply({private, colors, background}) sets .private and .dark on <html>.
  function apply(msg) {
    const root = document.documentElement;
    const isPrivate = Boolean(msg && msg.private);
    let colors = msg && Array.isArray(msg.colors) ? msg.colors : [];
    if (!colors.length && msg && msg.background) colors = [msg.background];
    const stops = colors.map(luminance).filter((v) => v !== null);
    const dark = isPrivate || (stops.length ? stops.reduce((a, b) => a + b, 0) / stops.length < 0.55 : darkMode.matches);
    root.classList.toggle("private", isPrivate);
    root.classList.toggle("dark", dark);
    return dark;
  }

  window.BirchTheme = Object.freeze({ apply, luminance });
})();
