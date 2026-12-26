// BirchMotion: the three curves (settle, leave, glide) for scripted
// animation, and Reduce Motion. Mirrors motion.css; the Mac's Motion enum
// (Support.swift) is the reference.
//   BirchMotion.enter(el)            a row/card arriving (rise + fade in)
//   BirchMotion.leave(el, done)      going (sink + fade out), then done()
//   BirchMotion.fadeIn(el) / fadeOut(el)   opacity only (the fade durations)
//     An arrival takes over from a going still under way and lets go of the
//     element once it is there; a going does once done() has hidden it.
//   BirchMotion.animate(el, frames, "settle"|"leave"|"glide"|"spring", ms, delay)
//   BirchMotion.slide(outgoing, incoming, direction)  a page sliding to the next
//   BirchMotion.rows(list)           rows added, removed or moved: neighbours glide
//   BirchMotion.release(animation)   lets go of the element once it has arrived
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
    barClose: 130, switcherClose: 140, swipeReturn: 560,
    downloadIn: 360, downloadOut: 200, downloadFirst: 550, capsuleIn: 400,
    // The import card: its ring and tick drawing themselves, a shake, rows one after another.
    importRing: 420, importTick: 320, importShake: 260, importStagger: 40,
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

  // What is on its way out, so that an arrival can take over from it: that
  // going never gets to its done().
  const going = new WeakMap();
  function arriving(el, a) {
    const was = going.get(el);
    going.delete(el);
    was?.cancel?.();
    return release(a, el);
  }
  function leaving(el, a, done) {
    going.set(el, a);
    const end = () => {
      if (going.get(el) !== a) return;
      done?.();
      // Hidden: held, its last frame would keep the element out of sight the
      // next time it shows. One still in place (the app takes its view away)
      // keeps it.
      if (el.hidden || !el.isConnected) a.cancel?.();
      if (el.hidden) going.delete(el);
    };
    a.finished.then(end, end);
    return a;
  }

  // |ms|: a Mac timing from `timings` instead of the curve's own duration;
  // |curve|: another curve (rows use "out", as AppKit's table does).
  function enter(el, ms, curve = "settle") {
    return arriving(el, animate(
      el,
      [
        { opacity: 0, transform: "translateY(-4px) scale(0.98)" },
        { opacity: 1, transform: "none" },
      ],
      curve,
      ms
    ));
  }

  function leave(el, done, ms, curve = "leave") {
    return leaving(el, animate(
      el,
      [
        { opacity: 1, transform: "none" },
        { opacity: 0, transform: "scale(0.97)" },
      ],
      curve,
      ms
    ), done);
  }

  // Opacity only: movement never enters, so Reduce Motion changes nothing.
  function fadeIn(el) {
    return arriving(el, animate(el, [{ opacity: 0 }, { opacity: 1 }], "settle", fades.in));
  }

  // |ms|: a Mac timing (the toast's) instead of the fade's own.
  function fadeOut(el, done, ms) {
    return leaving(el, animate(el, [{ opacity: 1 }, { opacity: 0 }], "leave", ms || fades.out), done);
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

  // Animations hold their last frame, which beats the element's own style (a
  // press, a fade as it goes). For one that ends where the element rests:
  // drop it as it ends, or when the dialog it brought in closes first.
  function release(a, el) {
    const drop = () => a.cancel?.();
    a.finished.then(drop, () => {});
    if (el instanceof HTMLDialogElement) el.addEventListener("close", drop, { once: true });
    return a;
  }

  // Hides a `.fades-out` card at once for everything but the eye.
  function hide(el) {
    for (const a of el.getAnimations()) if (!(a instanceof CSSTransition)) a.cancel();
    el.hidden = true;
  }

  // Rows of |list| (`.motion-rows`) about to be added, removed or moved, as
  // AppKit's table animates them (200 ms, easeOut). Before the change:
  //   const rows = BirchMotion.rows(list)
  // then rows.leave(row) for each that goes (it fades where it stands, out of
  // the flow, sliding up as the table's rows do) and, once the list is as it
  // will be, rows.play(): every kept row glides from where it was seen.
  const gliding = new WeakMap();
  function rows(list) {
    const box = list.getBoundingClientRect();
    const was = new Map();
    for (const el of list.children) {
      if (!el.classList.contains("row-leaving")) was.set(el, el.getBoundingClientRect());
    }
    return {
      leave(el, done) {
        const r = was.get(el);
        was.delete(el);
        if (!r) { el.remove(); return; }
        gliding.get(el)?.cancel?.();
        for (const [name, value] of [["top", r.top - box.top - list.clientTop + list.scrollTop],
          ["left", r.left - box.left - list.clientLeft + list.scrollLeft], ["width", r.width], ["height", r.height]]) {
          el.style.setProperty(`--row-${name}`, `${value}px`);
        }
        el.classList.add("row-leaving");
        el.inert = true;
        const gone = () => { el.remove(); done?.(); };
        animate(el, [
          { opacity: 1, transform: "none" },
          { opacity: 0, transform: `translateY(${-r.height}px)` },
        ], "out", timings.row).finished.then(gone, gone);
      },
      play() {
        if (reduced()) return;
        for (const el of was.keys()) gliding.get(el)?.cancel?.();
        const moves = [];
        for (const [el, r] of was) {
          if (!el.isConnected) continue;
          const now = el.getBoundingClientRect();
          const dx = r.left - now.left, dy = r.top - now.top;
          if (Math.abs(dx) >= 0.5 || Math.abs(dy) >= 0.5) moves.push([el, dx, dy]);
        }
        for (const [el, dx, dy] of moves) {
          const a = release(animate(el, [
            { transform: `translate(${dx}px, ${dy}px)` }, { transform: "none" },
          ], "out", timings.row), el);
          gliding.set(el, a);
          const forget = () => { if (gliding.get(el) === a) gliding.delete(el); };
          a.finished.then(forget, forget);
        }
      },
    };
  }

  window.BirchMotion = Object.freeze({
    rows,
    release,
    hide,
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
