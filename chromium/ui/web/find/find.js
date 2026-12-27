// The find bar page. Talks to the app only through Birch.send / Birch.on
// (names fixed in core/ui_channel.cc); the app counts and highlights with
// Chromium's own search. App data goes in with textContent.
"use strict";

(function () {
  const bar = document.getElementById("bar");
  const text = document.getElementById("text");
  const count = document.getElementById("count");
  const MAX_BYTES = 256; // the channel's limit for a query
  const DEBOUNCE_MS = 120; // search shortly after typing
  let timer = 0;
  let hideAnimation = null;

  // Typed text only: no control characters, at most MAX_BYTES of UTF-8.
  function cleanQuery(value) {
    let chars = Array.from(String(value).replace(/[\u0000-\u001f\u007f]/g, ""));
    const encoder = new TextEncoder();
    while (chars.length && encoder.encode(chars.join("")).length > MAX_BYTES) chars.pop();
    return chars.join("");
  }

  function setLook(msg) {
    const root = document.documentElement;
    BirchTheme.apply(msg);
  }

  function sendQuery() {
    clearTimeout(timer);
    timer = 0;
    const clean = cleanQuery(text.value);
    if (clean !== text.value) text.value = clean;
    Birch.send("find.query", { text: clean });
  }

  function focusField() {
    text.focus();
    text.select();
  }

  // find.show: {private, colors, background, text}: slide up.
  Birch.on("find.show", (msg) => {
    if (hideAnimation) {
      hideAnimation.cancel();
      hideAnimation = null;
    }
    setLook(msg || {});
    text.value = cleanQuery((msg && msg.text) || "");
    count.textContent = "";
    count.classList.remove("none");
    bar.hidden = false;
    if (window.BirchMotion) {
      BirchMotion.release(BirchMotion.animate(
        bar,
        [
          // Not from nothing: the bar's own ground is there from the first
          // frame, and would stand empty meanwhile.
          { transform: "translateY(14px)" },
          { transform: "none" },
        ],
        "settle"
      ), bar);
    }
    focusField();
  });

  // find.focus: Ctrl+F while open selects the field text.
  Birch.on("find.focus", () => focusField());

  // find.result: {active, total, label}
  Birch.on("find.result", (msg) => {
    const label = String((msg && msg.label) || "");
    count.textContent = label;
    count.classList.toggle("none", Boolean(msg) && msg.total === 0 && label !== "");
  });

  // find.hide: slide down; the app folds the overlay away meanwhile (FindBar::Leave).
  Birch.on("find.hide", () => {
    clearTimeout(timer);
    timer = 0;
    if (!window.BirchMotion) {
      bar.hidden = true;
      return;
    }
    hideAnimation = BirchMotion.animate(
      bar,
      [
        { opacity: 1, transform: "none" },
        { opacity: 0, transform: "translateY(14px)" },
      ],
      "leave"
    );
    hideAnimation.finished.then(
      () => {
        if (hideAnimation) bar.hidden = true;
      },
      () => {}
    );
  });

  text.addEventListener("input", () => {
    clearTimeout(timer);
    timer = setTimeout(sendQuery, DEBOUNCE_MS);
  });
  text.addEventListener("keydown", (e) => {
    if (e.isComposing || e.keyCode === 229) return; // the input method's key, not ours
    if (e.key === "Escape") {
      e.preventDefault();
      Birch.send("find.close", {});
    } else if (e.key === "Enter") {
      e.preventDefault();
      if (timer) {
        sendQuery(); // typed, not yet searched: search it now
      } else {
        Birch.send(e.shiftKey ? "find.previous" : "find.next", {});
      }
    }
  });
  for (const id of ["previous", "next", "done"]) {
    const button = document.getElementById(id);
    button.addEventListener("mousedown", (e) => e.preventDefault()); // keep typing focus
    button.addEventListener("click", () => {
      if (id === "done") Birch.send("find.close", {});
      else if (timer) sendQuery();
      else Birch.send(id === "next" ? "find.next" : "find.previous", {});
    });
  }

  Birch.send("ui.ready", {});
})();
