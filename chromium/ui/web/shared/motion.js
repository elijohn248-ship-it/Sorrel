// BirchMotion: the three curves (settle, leave, glide) for scripted
// animation, and Reduce Motion. Mirrors motion.css; the Mac's Motion enum
// (Support.swift) is the reference.
//   BirchMotion.enter(el)            a row/card arriving (rise + fade in)
//   BirchMotion.leave(el, done)      going (sink + fade out), then done()
//   BirchMotion.fadeIn(el) / fadeOut(el)   opacity only (the fade durations)
//   BirchMotion.animate(el, frames, "settle"|"leave"|"glide"|"spring", ms, delay)
//   BirchMotion.slide(outgoing, incoming, direction)  a page sliding to the next
// With Reduce Motion, transforms are dropped and only opacity animates.
"use strict";

(function () {
  const curves = {
    settle: "cubic-bezier(0.22, 1, 0.36, 1)",
    leave: "cubic-bezier(0.4, 0, 1, 1)",
    glide: "cubic-bezier(0.4, 0, 0.2, 1)",
    // motion.css --ease-spring: a critically damped spring for page moves.
    // AppKit's easeOut (motion.css --ease-out): rows added or removed.
    out: "cubic-bezier(0, 0, 0.58, 1)",
    spring: "linear(0, 0.048, 0.155, 0.282, 0.407, 0.521, 0.619, 0.701, 0.768, 0.821, 0.863, 0.896, 0.921, 0.941, 0.956, 0.967, 0.975, 0.982, 0.986, 0.99, 0.993, 0.995, 0.996, 0.997, 1)",
  };
  const durations = { settle: 220, leave: 140, glide: 180, spring: 560 };
  // The Mac's own timings for some interactions (motion.css, spec/visual/motion.md).
  const timings = { space: 300, library: 280, toast: 300, row: 200, switcher: 220,
    siteAlert: 300, // the site button when a pop-up is blocked (MiniWindow.swift popIn)
    // The Settings window (motion.css --*-settings-*).
    settingsRise: 340, settingsTitle: 300, settingsPill: 300, settingsRow: 260,
    settingsHeader: 180, settingsMatch: 220, settingsStagger: 40 };
  const fades = { in: 140, out: 120, glide: 160, theme: 420 }; // motion.css --fade-*
  const query = window.matchMedia("(prefers-reduced-motion: reduce)");

  function reduced() {
    return query.matches;
  }

  // |delay|: ms before it starts, holding the first frame meanwhile.
  function animate(el, frames, curve, ms, delay = 0) {
    const kind = curves[curve] ? curve : "glide";
    let list = frames;
    if (reduced()) {
      // Keep fades, drop movement.
      list = frames.map((f) => {
        const out = {};
        if ("opacity" in f) out.opacity = f.opacity;
        if ("offset" in f) out.offset = f.offset;
        return out;
      });
      if (!list.some((f) => "opacity" in f)) {
        return { finished: Promise.resolve() };
      }
    }
    if (!el.animate) {
      return { finished: Promise.resolve() };
    }
    return el.animate(list, {
      duration: ms || durations[kind],
      delay: delay > 0 ? delay : 0,
      easing: curves[kind],
      fill: "both",
    });
  }

  // |ms|: a Mac timing from `timings` instead of the curve's own duration;
  // |curve|: another curve (rows use "out", as AppKit's table does).
  function enter(el, ms, curve = "settle") {
    return animate(
      el,
      [
        { opacity: 0, transform: "translateY(-4px) scale(0.98)" },
        { opacity: 1, transform: "none" },
      ],
      curve,
      ms
    );
  }

  function leave(el, done, ms, curve = "leave") {
    const a = animate(
      el,
      [
        { opacity: 1, transform: "none" },
        { opacity: 0, transform: "scale(0.97)" },
      ],
      curve,
      ms
    );
    a.finished.then(done, done);
    return a;
  }

  // Opacity only: movement never enters, so Reduce Motion changes nothing.
  function fadeIn(el) {
    return animate(el, [{ opacity: 0 }, { opacity: 1 }], "settle", fades.in);
  }

  function fadeOut(el, done) {
    const a = animate(el, [{ opacity: 1 }, { opacity: 0 }], "leave", fades.out);
    if (done) a.finished.then(done, done);
    return a;
  }

  // One page replaces another sideways (spaces): the old one leaves toward
  // -direction while the new one arrives from +direction, on the spring.
  // Reduce Motion: a crossfade.
  // `incoming` is one element or a list (the rows of a page whose other
  // rows hold still); `width` is the page's width in px when it is a list.
  // |settle|: a switch by click or key, the Mac's 300 ms on the settle
  // curve; otherwise (a swipe let go) the spring.
  function slide(outgoing, incoming, direction, offset = 0, width = 0, settle = false) {
    const d = direction < 0 ? -1 : 1;
    const travel = (sign) => (width ? `${sign * width}px` : `${sign * 100}%`);
    const curve = settle ? "settle" : "spring";
    const ms = settle ? timings.space : undefined;
    const out = animate(outgoing, [
      { opacity: 1, transform: `translateX(${offset}px)` },
      { opacity: 0, transform: `translateX(${travel(-d)})` },
    ], curve, ms);
    const list = Array.isArray(incoming) ? incoming : [incoming];
    const into = list.map((el) => animate(el, [
      { opacity: 0.4, transform: `translateX(calc(${travel(d)} + ${offset}px))` },
      { opacity: 1, transform: "none" },
    ], curve, ms));
    return Promise.all([out.finished, ...into.map((a) => a.finished)]).then(() => {
      for (const a of into) a.cancel?.();
    }, () => {});
  }

  window.BirchMotion = Object.freeze({
    slide,
    curves: Object.freeze(curves),
    durations: Object.freeze(durations),
    timings: Object.freeze(timings),
    fades: Object.freeze(fades),
    fadeIn,
    fadeOut,
    reduced,
    animate,
    enter,
    leave,
  });
})();
