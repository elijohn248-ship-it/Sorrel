// The strip above a Peek preview and a mini window's page. Talks to the app
// only through Birch.send / Birch.on (names fixed in core/ui_channel.cc);
// app data goes in with textContent.
"use strict";

(function () {
  const bar = document.getElementById("bar");
  const host = document.getElementById("host");
  const title = document.getElementById("title");
  const lock = document.getElementById("lock");
  const spinner = document.getElementById("spinner");
  const split = document.getElementById("split");
  const expand = document.getElementById("expand");
  const miniExpand = document.getElementById("mini-expand");
  let mode = "peek";
  let shown = false;

  function apply(msg) {
    const root = document.documentElement;
    root.classList.toggle("private", Boolean(msg.private));
    if (Array.isArray(msg.colors) && msg.colors.length) {
      root.style.setProperty("--accent", msg.colors[msg.colors.length - 1]);
    } else {
      root.style.removeProperty("--accent");
    }
    mode = msg.mode === "mini" ? "mini" : "peek";
    document.body.dataset.mode = mode;
    host.textContent = String(msg.host || "");
    title.textContent = String(msg.title || "");
    lock.classList.toggle("insecure", msg.secure === false);
    spinner.hidden = !msg.loading;
    split.hidden = !(mode === "peek" && msg.split);
    expand.hidden = mode !== "peek";
    miniExpand.hidden = mode !== "mini";
    document.getElementById("close").hidden = mode === "mini";
  }

  // peek.show: a preview opens (the strip settles in); peek.state: a change.
  Birch.on("peek.show", (msg) => {
    apply(msg || {});
    shown = true;
    if (window.BirchMotion) BirchMotion.enter(bar);
  });
  Birch.on("peek.state", (msg) => {
    apply(msg || {});
  });
  // peek.hide: the preview is going (the strip leaves; the app hides the card).
  Birch.on("peek.hide", () => {
    if (shown && window.BirchMotion) BirchMotion.leave(bar, () => {});
    shown = false;
  });

  document.getElementById("close").addEventListener("click", () => Birch.send("peek.close", {}));
  expand.addEventListener("click", () => Birch.send("peek.expand", {}));
  split.addEventListener("click", () => Birch.send("peek.split", {}));
  miniExpand.addEventListener("click", () => Birch.send("mini.expand", {}));
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && mode === "peek") Birch.send("peek.close", {});
  });

  Birch.send("ui.ready", {});
})();
