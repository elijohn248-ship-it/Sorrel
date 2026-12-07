// A split view's divider (one small page per divider). Draws the gap and its
// grip, and tells the app how far the pointer has travelled while it is
// dragged (screen pixels since the press: the divider moves under the pointer
// as the panes resize, so screen coordinates are the steady ones). The app
// knows which divider and which split this is; nothing else is sent.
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

  Birch.send("ui.ready", {});
})();
