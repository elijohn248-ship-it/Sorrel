// The strip above a Peek preview, a mini window's page and a sign-in pop-up. Talks to the app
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
  const address = document.getElementById("mini-address");
  let mode = "peek";
  let shown = false;

  function apply(msg) {
    const root = document.documentElement;
    BirchTheme.apply(msg);
    mode = ["mini", "popup", "private"].includes(msg.mode) ? msg.mode : "peek";
    document.body.dataset.mode = mode;
    // The rail sits on the dimmed sheet around the card: paint it the colour
    // the sheet has there (PeekHost::CornerColor at full dim: the surround
    // darkened to 0.6, at 0xDB over an assumed light page), so the buttons
    // float on the dim as the Mac's do instead of on a strip of their own.
    const surround = /^#([0-9a-f]{6})$/i.exec(String(msg.background || ""));
    // A private window's strip sits on the window's own surround colour.
    if (surround) root.style.setProperty("--surround", "#" + surround[1]);
    if (surround) {
      const v = parseInt(surround[1], 16), a = 0xDB / 255;
      const part = (shift) => Math.round(((v >> shift) & 0xFF) * 0.6 * a + 0xB0 * (1 - a));
      root.style.setProperty("--peek-rail", `rgb(${part(16)}, ${part(8)}, ${part(0)})`);
    }
    host.textContent = String(msg.host || "");
    host.title = msg.secure === false ? "Not secure · " + host.textContent : host.textContent;
    title.textContent = String(msg.title || "");
    title.title = title.textContent;
    lock.hidden = mode === "mini" && !host.textContent;
    lock.classList.toggle("insecure", msg.secure === false);
    spinner.hidden = !msg.loading;
    split.hidden = !(mode === "peek" && msg.split);
    expand.hidden = mode !== "peek";
    miniExpand.hidden = mode !== "mini";
    const typing = mode === "mini" || mode === "private";
    address.hidden = !typing;
    document.getElementById("private-badge").hidden = mode !== "private";
    document.getElementById("captions").hidden = !(mode === "private" && msg.windowControls);
    address.placeholder = host.textContent || "Search or enter address";
    address.title = host.title || "Search or enter address (Ctrl+L)";
    // A sign-in pop-up's strip only shows where it is: the window's own
    // close button (and the page's window.close()) end it.
    document.getElementById("close").hidden = mode !== "peek";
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
  // A private window's caption buttons (Linux frameless window): the same
  // window.* actions the sidebar's buttons send.
  for (const button of document.querySelectorAll("#captions button")) {
    button.addEventListener("click", () => Birch.send("sidebar.action", {
      action: button.dataset.command, id: "", target: "", text: "", extra: "", index: 0, value: 0,
    }));
  }
  Birch.on("address.focus", (msg) => {
    if (mode !== "mini" && mode !== "private") return;
    address.value = msg?.full || "";
    address.focus();
    address.select();
  });
  address.addEventListener("blur", () => { address.value = ""; });
  address.addEventListener("keydown", (e) => {
    if (e.isComposing || (mode !== "mini" && mode !== "private")) return;
    if (e.key === "Enter" || e.key === "Escape") {
      e.preventDefault();
      const text = address.value.trim();
      address.value = "";
      Birch.send(e.key === "Enter" && text ? "address.submit" : "address.cancel",
                 e.key === "Enter" && text ? { text } : {});
    }
  });
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && mode === "peek") Birch.send("peek.close", {});
  });

  Birch.send("ui.ready", {});
})();
