// Test-only stand-in for the native `birchUI` object (never compiled in).
// send() records what a page sends in window.__previewSent. The state script
// the server appends calls __previewReplay([{name, data}, ...]) in order.
// ?dark=1 adds .dark; ?private=1 marks every message private. Reduce Motion
// is the OS media query: emulate it in the browser, it is not faked here.
"use strict";
(function () {
  const params = new URLSearchParams(location.search);
  let handler = null;
  window.__previewSent = [];
  window.birchUI = {
    send(name, args) {
      window.__previewSent.push({ name, args });
      console.debug("birchUI.send", name, JSON.stringify(args));
    },
    onMessage(fn) { handler = fn; },
  };
  function markPrivate(data) {
    if (!data || typeof data !== "object") return data;
    if ("private" in data) data.private = true;
    if (data.space && typeof data.space === "object") data.space.private = true;
    return data;
  }
  window.__previewReplay = function (messages) {
    for (const m of messages) {
      const data = params.get("private") === "1" ? markPrivate(m.data) : m.data;
      if (handler) handler(m.name, data);
    }
    // After the messages: a page takes light or dark from the space's colours.
    if (params.get("dark") === "1") document.documentElement.classList.add("dark");
  };
  document.addEventListener("DOMContentLoaded", () => {
    const page = location.pathname.split("/")[1] || "";
    const state = params.get("state") || "default";
    const s = document.createElement("script");
    s.src = "__preview/state.js?page=" + encodeURIComponent(page) + "&state=" + encodeURIComponent(state);
    document.head.append(s);
  });
})();
