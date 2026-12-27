// A split view's divider (one small page per divider). Draws the gap and its
// grip, and tells the app how far the pointer has travelled while it is
// dragged (screen pixels since the press: the divider moves under the pointer
// as the panes resize, so screen coordinates are the steady ones). The app
// knows which divider and which split this is; nothing else is sent.
// A key press is a whole drag of a fixed distance; Escape and Return give the
// keyboard back to the page (address.cancel).
"use strict";

(function () {
  const divider = document.getElementById("divider");
  let stacked = false;
  let sidebar = false;
  let start = null;

  function travel(e) {
    return stacked ? e.screenY - start.y : e.screenX - start.x;
  }

  // split.show: how the divider runs and the colour of the gap it sits in.
  Birch.on("split.show", (msg) => {
    const root = document.documentElement;
    stacked = Boolean(msg && msg.stacked);
    sidebar = Boolean(msg?.sidebar);
    root.classList.toggle("stacked", stacked);
    root.classList.toggle("sidebar-resize", sidebar);
    root.classList.toggle("glass", Boolean(msg?.glass));
    divider.setAttribute("aria-label", sidebar ? "Resize sidebar" : "Resize split panes");
    if (sidebar && /^[A-Za-z0-9+/]+={0,2}$/.test(msg.backdrop || "")) {
      root.style.setProperty("--resize-backdrop", `url("data:image/png;base64,${msg.backdrop}")`);
    }
    BirchTheme.apply(msg);
    divider.setAttribute("aria-orientation", stacked ? "horizontal" : "vertical");
    // Where it stands: the sidebar's width in pixels, or the first pane's
    // share of the two panes in percent.
    for (const [name, value] of [["now", msg?.value], ["min", msg?.min], ["max", msg?.max]]) {
      if (Number.isFinite(value)) divider.setAttribute("aria-value" + name, String(Math.round(value)));
    }
    if (Number.isFinite(msg?.value)) {
      divider.setAttribute("aria-valuetext", Math.round(msg.value) + (sidebar ? " pixels" : " percent"));
    }
    if (msg && /^#[0-9a-fA-F]{6}$/.test(msg.background || "")) {
      root.style.setProperty("--gap", msg.background);
    }
  });

  divider.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    start = { x: e.screenX, y: e.screenY };
    divider.classList.add("dragging");
    try { divider.setPointerCapture(e.pointerId); } catch (err) { /* synthetic pointer */ }
    Birch.send("split.drag", { phase: "start", delta: 0 });
    e.preventDefault();
  });
  divider.addEventListener("pointermove", (e) => {
    if (!start) return;
    Birch.send("split.drag", { phase: "move", delta: travel(e) });
  });
  function finish(e) {
    if (!start) return;
    // A sidebar drag only commits on release. Losing capture restores its start width.
    const delta = sidebar && e.type !== "pointerup" ? 0 : travel(e);
    start = null;
    divider.classList.remove("dragging");
    Birch.send("split.drag", { phase: "end", delta });
  }
  divider.addEventListener("pointerup", finish);
  divider.addEventListener("pointercancel", finish);
  divider.addEventListener("lostpointercapture", finish);

  // ---- the keyboard ----------------------------------------------------------
  const STEP = 10, BIG_STEP = 50;
  const FAR = 20000; // past any window; the app stops at its own limits
  function keyDelta(e) {
    const step = e.shiftKey ? BIG_STEP : STEP;
    if (e.key === (stacked ? "ArrowUp" : "ArrowLeft")) return -step;
    if (e.key === (stacked ? "ArrowDown" : "ArrowRight")) return step;
    if (e.key === "Home") return -FAR;
    if (e.key === "End") return FAR;
    return 0;
  }
  divider.addEventListener("keydown", (e) => {
    if (start || e.ctrlKey || e.altKey || e.metaKey) return;
    if (e.key === "Escape" || e.key === "Enter") {
      e.preventDefault();
      divider.blur();
      Birch.send("address.cancel", {});
      return;
    }
    const delta = keyDelta(e);
    if (!delta) return;
    e.preventDefault();
    Birch.send("split.drag", { phase: "start", delta: 0 });
    Birch.send("split.drag", { phase: "end", delta });
  });
  // split.focus: the Resize Sidebar / Resize Split View command.
  Birch.on("split.focus", () => divider.focus({ focusVisible: true }));

  Birch.send("ui.ready", {});
})();
