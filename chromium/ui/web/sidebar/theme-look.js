// BirchThemeLook: the Mac's look for a space's colours (ThemeLook.swift), for
// drawing previews in the Space editor: preset swatches and the colour wheel.
// The sidebar's own gradient still comes from the app (core/theme), so this
// only draws pictures of themes; it never decides what a space looks like.
//   gradient(theme, dark)      a CSS linear-gradient() for a swatch
//   soften(hex, intensity, dark, brightness) -> [r, g, b] 0..255
//   hexToHsv / hsvToHex        the Mac's NSColor hue/saturation/brightness
"use strict";
(function () {
  function lin(v) { return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); }
  function enc(x) {
    const v = Math.max(0, Math.min(1, x));
    return v <= 0.0031308 ? 12.92 * v : 1.055 * Math.pow(v, 1 / 2.4) - 0.055;
  }

  function hexRgb(hex) {
    const m = /^#?([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(String(hex || ""));
    return m ? [1, 2, 3].map((i) => parseInt(m[i], 16) / 255) : null;
  }

  // sRGB 0..1 -> OKLab {L, a, b}.
  function toLab([r0, g0, b0]) {
    const r = lin(r0), g = lin(g0), b = lin(b0);
    const l = Math.cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const m = Math.cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const s = Math.cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {
      L: 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
      a: 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
      b: 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s,
    };
  }

  function linearRgb({ L, a, b }) {
    const l = Math.pow(L + 0.3963377774 * a + 0.2158037573 * b, 3);
    const m = Math.pow(L - 0.1055613458 * a - 0.0638541728 * b, 3);
    const s = Math.pow(L - 0.0894841775 * a - 1.2914855480 * b, 3);
    return [4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
      -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
      -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s];
  }

  // OKLab -> sRGB 0..255. Out-of-gamut colours lose chroma, not hue.
  function fromLab(lab0) {
    const lab = { L: Math.max(0, Math.min(1, lab0.L)), a: lab0.a, b: lab0.b };
    let rgb = linearRgb(lab);
    for (let tries = 0; tries < 24 && rgb.some((v) => v < -0.0005 || v > 1.0005); tries++) {
      lab.a *= 0.92;
      lab.b *= 0.92;
      rgb = linearRgb(lab);
    }
    return rgb.map((v) => Math.round(enc(v) * 255));
  }

  function mix(p, q, t) {
    return { L: p.L + (q.L - p.L) * t, a: p.a + (q.a - p.a) * t, b: p.b + (q.b - p.b) * t };
  }

  const LIGHT_BASE = { L: 1, a: 0, b: 0 };
  const DARK_BASE = toLab([0.12, 0.12, 0.14]);

  // One chosen colour as a space draws it (Theme.soften): chroma through a
  // soft knee, sunk to a deep tone in dark mode, brightness restoring the
  // original, then mixed toward the light or dark base by the strength.
  function softLab(rgb, intensity, dark, brightness = 0) {
    let lab = toLab(rgb);
    const original = { ...lab };
    const c = Math.hypot(lab.a, lab.b);
    if (c > 0.0001) {
      const cap = 0.15;
      const soft = cap * Math.tanh(c / cap) * 0.9;
      lab.a *= soft / c;
      lab.b *= soft / c;
    }
    if (dark) lab.L = Math.min(lab.L, 0.3 + 0.2 * lab.L);
    lab = mix(lab, original, Math.max(0, Math.min(1, brightness)));
    return mix(dark ? DARK_BASE : LIGHT_BASE, lab, Math.max(0, Math.min(1, intensity)));
  }

  function soften(hex, intensity, dark, brightness) {
    const rgb = hexRgb(hex);
    return rgb ? fromLab(softLab(rgb, intensity, dark, brightness)) : [128, 128, 128];
  }

  // Theme.gradientStops: 16 stops in OKLab on a half-linear, half-smoothstep
  // curve; one colour gets a faint tonal lift.
  function stops(theme, dark) {
    const rgbs = (theme.colors || []).map(hexRgb).filter(Boolean);
    let labs = rgbs.map((rgb) => softLab(rgb, theme.intensity ?? 0.8, dark, theme.brightness ?? 0));
    if (!labs.length) labs = [dark ? DARK_BASE : LIGHT_BASE];
    if (labs.length === 1) {
      labs = [{ ...labs[0], L: Math.min(1, labs[0].L + 0.025) }, { ...labs[0], L: Math.max(0, labs[0].L - 0.025) }];
    }
    const n = 16, segments = labs.length - 1, out = [];
    for (let k = 0; k < n; k++) {
      const u = (k / (n - 1)) * segments;
      const i = Math.min(Math.floor(u), labs.length - 2);
      const f = u - i;
      const eased = 0.5 * f + 0.5 * (f * f * (3 - 2 * f));
      out.push(fromLab(mix(labs[i], labs[i + 1], eased)));
    }
    return out;
  }

  // AppKit draws gradients at `angle` counter-clockwise from the x axis; CSS
  // measures clockwise from "to top".
  function gradient(theme, dark) {
    const list = stops(theme, dark).map(([r, g, b]) => `rgb(${r}, ${g}, ${b})`);
    return `linear-gradient(${90 - (theme.angle ?? 315)}deg, ${list.join(", ")})`;
  }

  function hexToHsv(hex) {
    const rgb = hexRgb(hex) || [0.5, 0.5, 0.5];
    const max = Math.max(...rgb), min = Math.min(...rgb), d = max - min;
    let h = 0;
    if (d > 0) {
      if (max === rgb[0]) h = ((rgb[1] - rgb[2]) / d) % 6;
      else if (max === rgb[1]) h = (rgb[2] - rgb[0]) / d + 2;
      else h = (rgb[0] - rgb[1]) / d + 4;
      h /= 6;
      if (h < 0) h += 1;
    }
    return { h, s: max ? d / max : 0, v: max };
  }

  function hsvToRgb(h, s, v) {
    const i = Math.floor(h * 6), f = h * 6 - i;
    const p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    return [[v, t, p], [q, v, p], [p, v, t], [p, q, v], [t, p, v], [v, p, q]][((i % 6) + 6) % 6];
  }

  function hsvToHex(h, s, v) {
    return "#" + hsvToRgb(h, s, v).map((x) => Math.round(Math.max(0, Math.min(1, x)) * 255)
      .toString(16).padStart(2, "0")).join("");
  }

  window.BirchThemeLook = Object.freeze({ soften, stops, gradient, hexToHsv, hsvToHex, hsvToRgb, hexRgb, softLab, fromLab });
})();
