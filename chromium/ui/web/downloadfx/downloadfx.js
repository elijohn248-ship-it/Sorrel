// The download feedback page: the flying file icon and the capsule (see
// index.html). Talks to the app only through Birch.send / Birch.on; the one
// message it sends beyond ui.ready is library.show {section: "downloads"}
// when a capsule row is clicked. App data goes in with textContent.
"use strict";

(function () {
  const flight = document.getElementById("flight");
  const sprite = document.getElementById("sprite");
  const capsule = document.getElementById("capsule");
  const rowsBox = document.getElementById("capsule-rows");
  // The Mac's flight (DownloadFlight.fly): 860 ms in all, 170 ms lift.
  const DURATION = 860;
  const el = (tag, cls, text) => {
    const n = document.createElement(tag);
    if (cls) n.className = cls;
    if (text !== undefined) n.textContent = text;
    return n;
  };

  function look(msg) {
    BirchTheme.apply(msg || {});
    const colors = Array.isArray(msg && msg.colors) ? msg.colors.slice(0, 6) : [];
    const root = document.documentElement.style;
    const a = colors[0] || "";
    const b = colors[colors.length - 1] || a;
    const set = (k, v) => (v ? root.setProperty(k, v) : root.removeProperty(k));
    set("--fx-a", a);
    set("--fx-b", b);
    set("--fx-gradient", colors.length > 1 ? `linear-gradient(165deg, ${colors.join(",")})`
      : (msg && msg.background) || "");
  }
  Birch.on("fx.look", look);

  // ---- flight -----------------------------------------------------------------
  // The animation itself is CSS (downloadfx.css, the Mac's numbers); this only
  // starts it. A test run holds the flight part-way (at: 0..1) for a screenshot.
  Birch.on("fx.fly", (msg) => {
    sprite.replaceChildren(BirchIcons.icon("document"));
    flight.classList.remove("go", "held");
    flight.hidden = false;
    const held = msg && typeof msg.at === "number";
    flight.style.setProperty("--fx-delay", held ? `${-msg.at * DURATION}ms` : "0ms");
    void flight.offsetWidth; // restart the animation
    flight.classList.add("go");
    if (held) flight.classList.add("held");
  });
  Birch.on("fx.end", () => {
    flight.hidden = true;
    flight.classList.remove("go", "held");
  });

  // ---- capsule ----------------------------------------------------------------
  function formatBytes(n) {
    if (!(n > 0)) return "0 KB";
    const units = ["bytes", "KB", "MB", "GB", "TB"];
    let i = 0, v = n;
    while (v >= 1000 && i < units.length - 1) { v /= 1000; i++; }
    return (i === 0 ? String(Math.round(v)) : v.toFixed(v < 10 ? 1 : 0)) + " " + units[i];
  }
  const nodes = new Map();
  const lingering = new Map();
  const dropped = new Set();

  function drop(id) {
    const node = nodes.get(id);
    if (!node) return;
    nodes.delete(id);
    BirchMotion.leave(node, () => node.remove(), BirchMotion.timings.downloadOut);
  }

  function render(row) {
    let node = nodes.get(row.id);
    if (!node) {
      node = el("button", "strip-row");
      node.type = "button";
      node.setAttribute("role", "listitem");
      const track = el("div", "bar");
      track.append(el("div", "bar-fill"));
      node.append(el("span", "lib-title"), el("span", "lib-sub"), track);
      node.addEventListener("click", () => Birch.send("library.show", { section: "downloads" }));
      rowsBox.append(node);
      nodes.set(row.id, node);
      BirchMotion.enter(node, BirchMotion.timings.downloadIn);
      // The bar's first growth takes its time (the Mac's 550 ms), later ones 300.
      const fresh = node;
      fresh.classList.add("fresh");
      setTimeout(() => fresh.classList.remove("fresh"), BirchMotion.timings.downloadFirst);
      track.firstChild.getBoundingClientRect();  // from empty, not at once full
    }
    node.classList.toggle("finished", row.state !== "running");
    node.dataset.state = row.state;
    node.children[0].textContent = row.name;
    node.children[1].textContent = row.state === "running"
      ? (row.fraction >= 0 ? Math.round(row.fraction * 100) + "%" : formatBytes(row.received))
      : (row.state === "done" ? "Finished" : "Didn't finish");
    const bar = node.children[2];
    // The same fill between updates: its width glides, and an unknown size's
    // loop runs on.
    const fill = bar.firstChild;
    const known = row.state !== "running" || row.fraction >= 0;
    bar.classList.toggle("unknown", !known);
    if (known) fill.style.setProperty("--p", String(Math.round((row.state === "done" ? 1 : Math.max(0, row.fraction)) * 100)));
    else fill.style.removeProperty("--p");
  }

  // Same rows the sidebar's strip gets; a finished one stays 2.6 s, as there.
  Birch.on("downloads.state", (state) => {
    if (!state || typeof state !== "object") return;
    const rows = Array.isArray(state.rows) ? state.rows : [];
    const seen = new Set();
    for (const row of rows.slice(0, 3)) {
      seen.add(row.id);
      if (dropped.has(row.id)) continue;
      render(row);
      if (row.state !== "running" && !lingering.has(row.id)) {
        lingering.set(row.id, setTimeout(() => { lingering.delete(row.id); dropped.add(row.id); drop(row.id); }, 2600));
      }
    }
    for (const id of [...nodes.keys()]) if (!seen.has(id)) drop(id);
  });

  // fx.capsule {show}: pop in (0.18 s fade, 0.4 s settle from .86 and 10 px
  // low) or out (0.2 s leave), as the Mac's DownloadsCapsule.
  let capsuleGoing = null;
  Birch.on("fx.capsule", (msg) => {
    const show = Boolean(msg && msg.show);
    if (show) {
      capsuleGoing?.cancel?.();
      capsuleGoing = null;
      capsule.hidden = false;
      BirchMotion.release(BirchMotion.animate(capsule, [
        { opacity: 0, transform: "translateY(10px) scale(.86)", transformOrigin: "0 100%" },
        { opacity: 1, transform: "none", transformOrigin: "0 100%" },
      ], "settle", BirchMotion.timings.capsuleIn), capsule);
    } else if (!capsule.hidden && !capsuleGoing) {
      const a = capsuleGoing = BirchMotion.animate(capsule, [
        { opacity: 1, transform: "none" }, { opacity: 0, transform: "scale(.94)" },
      ], "leave", BirchMotion.timings.downloadOut);
      a.finished.then(() => {
        if (capsuleGoing !== a) return;  // shown again meanwhile
        capsuleGoing = null;
        capsule.hidden = true;
        a.cancel?.();
      }, () => {});
    }
  });

  Birch.on("fx.role", (msg) => {
    const role = msg && msg.role;
    flight.hidden = true;
    capsule.hidden = true;
    document.documentElement.dataset.role = role === "capsule" ? "capsule" : "flight";
  });

  Birch.send("ui.ready", {});
})();
