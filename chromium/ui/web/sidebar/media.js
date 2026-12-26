// The sidebar media player (the Mac's SidebarMediaPlayer): the tab playing
// audible media, its play/pause, mute and 15 s seek. The app chooses the
// source tab and sends "media.state"; the buttons send media.* messages that
// carry nothing but a direction. Never shown in a private window.
"use strict";

(function () {
  const $ = (id) => document.getElementById(id);
  const card = $("media-player");
  const art = $("media-art");
  let shown = false;
  let current = null;
  let icons = new Map();

  function setIcon(button, name, label) {
    button.querySelector("use").setAttribute("href", "shared/icons.svg#" + name);
    button.title = label;
    button.setAttribute("aria-label", label);
  }

  function drawArt() {
    if (!current) return;
    const address = icons.get(current.host);
    art.replaceChildren(address ? BirchIcons.siteIcon(address, current.host, current.title)
                                : BirchIcons.icon("waveform"));
  }

  function show(state) {
    const visible = Boolean(state && state.shown);
    if (visible) {
      current = state;
      $("media-title").textContent = String(state.title || "Media");
      const site = String(state.site || "Media");
      $("media-detail").textContent = state.muted ? "Muted \u00b7 " + site : state.playing ? site : "Paused \u00b7 " + site;
      setIcon($("media-play"), state.playing ? "pause" : "play", state.playing ? "Pause" : "Play");
      setIcon($("media-mute"), state.muted ? "speaker-off" : "speaker", state.muted ? "Unmute Tab" : "Mute Tab");
      card.title = String(state.title || "");
      drawArt();
    }
    if (visible && !shown) {
      if (card.hidden) BirchDock.change(() => { card.hidden = false; });
      BirchMotion.enter(card);
    } else if (!visible && shown) {
      BirchMotion.fadeOut(card, () => {
        if (!shown && !card.hidden) BirchDock.change(() => { card.hidden = true; });
      });
    }
    shown = visible;
  }

  Birch.on("media.state", (state) => {
    if (!state || typeof state !== "object") return;
    show(state);
  });
  // The same site icons the rows use.
  Birch.on("icons", (msg) => {
    if (!msg || typeof msg !== "object") return;
    if (msg.reset) icons = new Map();
    for (const [host, address] of Object.entries(msg.icons || {})) {
      if (BirchIcons.validIcon(address)) icons.set(host, address);
    }
    drawArt();
  });

  $("media-source").addEventListener("click", () => Birch.send("media.select", {}));
  $("media-play").addEventListener("click", () => Birch.send("media.toggle", {}));
  $("media-mute").addEventListener("click", () => Birch.send("media.mute", {}));
  $("media-back").addEventListener("click", () => Birch.send("media.seek", { forward: false }));
  $("media-forward").addEventListener("click", () => Birch.send("media.seek", { forward: true }));
})();
