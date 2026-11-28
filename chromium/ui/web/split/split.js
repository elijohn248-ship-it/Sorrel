// A split view's divider (one small page per divider). Draws the gap and its
// grip, and tells the app how far the pointer has travelled while it is
// dragged (screen pixels since the press: the divider moves under the pointer
// as the panes resize, so screen coordinates are the steady ones). The app
// knows which divider and which split this is; nothing else is sent.
"use strict";

(function () {
  const divider = document.getElementById("divider");
  let stacked = false;
  let start = null;

  function travel(e) {
    return stacked ? e.screenY - start.y : e.screenX - start.x;
  }

  // split.show: how the divider runs and the colour of the gap it sits in.
  Birch.on("split.show", (msg) => {
    const root = document.documentElement;
    stacked = Boolean(msg && msg.stacked);
    root.classList.toggle("stacked", stacked);
    root.classList.toggle("private", Boolean(msg && msg.private));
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
    const delta = travel(e);
    start = null;
    divider.classList.remove("dragging");
    Birch.send("split.drag", { phase: "end", delta });
  }
  divider.addEventListener("pointerup", finish);
  divider.addEventListener("pointercancel", finish);
  divider.addEventListener("lostpointercapture", finish);

  Birch.send("ui.ready", {});
})();
