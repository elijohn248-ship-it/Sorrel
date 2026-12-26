// The import card page. Talks to the app only through Birch.send / Birch.on
// (names fixed in core/ui_channel.cc: import.source {source}, import.toggle
// {id}, import.run, import.back, import.close). It never sends a path or an
// address: the app opens the file chooser and reads the files itself. App data
// goes in with textContent.
"use strict";

(function () {
  const $ = (id) => document.getElementById(id);
  const card = $("card");
  const stepEl = $("step");
  const actions = $("actions");
  const SVG = "http://www.w3.org/2000/svg";

  let state = null;
  let lastStep = "";
  let flyFrom = null; // where the chosen browser's icon was, for the fly into the header

  const ORDER = { pick: 0, choose: 1, done: 2, error: 1, working: 1 };

  function el(tag, className, text) {
    const e = document.createElement(tag);
    if (className) e.className = className;
    if (text !== undefined) e.textContent = text;
    return e;
  }

  function svg(tag, attrs) {
    const e = document.createElementNS(SVG, tag);
    for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
    return e;
  }

  function look(msg) {
    const root = document.documentElement;
    BirchTheme.apply(msg);
  }

  function wash(colors) {
    const root = document.documentElement;
    if (Array.isArray(colors) && colors.length) {
      const a = colors[0];
      const b = colors[colors.length - 1];
      root.style.setProperty("--wash-a", a + "33");
      root.style.setProperty("--wash-b", b + "1f");
    } else {
      root.style.removeProperty("--wash-a");
      root.style.removeProperty("--wash-b");
    }
  }

  function button(label, className, onClick, disabled) {
    const b = el("button", className || "", label);
    b.type = "button";
    b.disabled = Boolean(disabled);
    b.addEventListener("click", onClick);
    return b;
  }

  function checkIcon() {
    const s = svg("svg", { viewBox: "0 0 16 16", "aria-hidden": "true" });
    s.appendChild(svg("path", { d: "m3.5 8.5 3 3 6-7" }));
    return s;
  }

  // ---- steps -------------------------------------------------------------------------

  function renderPick(msg) {
    stepEl.replaceChildren();
    stepEl.appendChild(el("p", "", "Bring bookmarks, pinned tabs and spaces from another browser."));
    const list = el("ul", "list");
    for (const s of msg.sources || []) {
      const li = el("li");
      const row = el("button", "row");
      row.type = "button";
      row.dataset.source = s.id;
      row.disabled = !s.found;
      row.appendChild(el("span", "glyph", s.icon));
      const text = el("span", "text");
      text.appendChild(el("span", "name", s.name));
      let sub = "Bookmarks from every profile";
      if (s.kind === "arc") sub = "Choose StorableSidebar.json";
      else if (s.kind === "html") sub = "Choose an exported bookmarks file";
      if (!s.found) sub = "Not found on this computer";
      text.appendChild(el("span", "sub", sub));
      row.appendChild(text);
      row.addEventListener("click", () => {
        const glyph = row.querySelector(".glyph");
        flyFrom = glyph ? glyph.getBoundingClientRect() : null;
        Birch.send("import.source", { source: s.id });
      });
      li.appendChild(row);
      list.appendChild(li);
    }
    stepEl.appendChild(list);
    actions.replaceChildren(button("Cancel", "", () => Birch.send("import.close", {})));
  }

  // A tick changes the rows in place: the one with the keyboard keeps it.
  function updateChoose(msg) {
    const entries = msg.entries || [];
    const rows = [...stepEl.querySelectorAll("[data-entry]")];
    if (rows.length !== entries.length || rows.some((row, i) => row.dataset.entry !== String(entries[i].id))) return false;
    rows.forEach((row, i) => row.setAttribute("aria-checked", String(Boolean(entries[i].checked))));
    actions.querySelector(".primary").disabled = !entries.some((e) => e.checked);
    return true;
  }

  function renderChoose(msg) {
    if (lastStep === msg.step && updateChoose(msg)) return;
    stepEl.replaceChildren();
    stepEl.appendChild(el("p", "", "Choose what to bring in. Pages you already have are skipped."));
    const list = el("ul", "list");
    for (const e of msg.entries || []) {
      const li = el("li");
      const row = el("button", "row");
      row.type = "button";
      row.setAttribute("role", "checkbox");
      row.setAttribute("aria-checked", String(Boolean(e.checked)));
      row.dataset.entry = e.id;
      const box = el("span", "box");
      box.appendChild(checkIcon());
      row.appendChild(box);
      const text = el("span", "text");
      text.appendChild(el("span", "name", e.title));
      text.appendChild(el("span", "sub", e.detail));
      row.appendChild(text);
      row.addEventListener("click", () => Birch.send("import.toggle", { id: e.id }));
      li.appendChild(row);
      list.appendChild(li);
    }
    stepEl.appendChild(list);
    const any = (msg.entries || []).some((e) => e.checked);
    actions.replaceChildren(
      button("Cancel", "", () => Birch.send("import.close", {})),
      button("Import", "primary", () => Birch.send("import.run", {}), !any)
    );
    $("title").dataset.step = "choose";
  }

  function renderDone(msg) {
    stepEl.replaceChildren();
    const box = el("div", "done");
    const ring = svg("svg", { class: "ring", viewBox: "0 0 72 72", "aria-hidden": "true" });
    const circle = svg("circle", { cx: "36", cy: "36", r: "32", pathLength: "100", "stroke-dasharray": "100", "stroke-dashoffset": "0" });
    const tick = svg("path", { d: "m24 37 9 9 16-19", pathLength: "100", "stroke-dasharray": "100", "stroke-dashoffset": "0" });
    ring.appendChild(circle);
    ring.appendChild(tick);
    box.appendChild(ring);
    box.appendChild(el("p", "summary", msg.summary || ""));
    if (msg.detail) box.appendChild(el("p", "detail", msg.detail));
    stepEl.appendChild(box);
    actions.replaceChildren(button("Done", "primary", () => Birch.send("import.close", {})));
    // The ring draws itself (Reduce Motion: it simply shows complete).
    BirchMotion.animate(circle, [{ strokeDashoffset: 100 }, { strokeDashoffset: 0 }], "settle", BirchMotion.timings.importRing);
    BirchMotion.animate(tick, [{ strokeDashoffset: 100 }, { strokeDashoffset: 0 }], "settle", BirchMotion.timings.importTick);
    BirchMotion.fadeIn(ring);
  }

  function renderError(msg) {
    stepEl.replaceChildren();
    stepEl.appendChild(el("p", "fail", msg.message || "That did not work."));
    actions.replaceChildren(
      button("Cancel", "", () => Birch.send("import.close", {})),
      button("Back", "primary", () => Birch.send("import.back", {}))
    );
    // An error shakes the card.
    BirchMotion.release(BirchMotion.animate(
      card,
      [{ transform: "translateX(0)" }, { transform: "translateX(-8px)" }, { transform: "translateX(7px)" },
       { transform: "translateX(-4px)" }, { transform: "translateX(0)" }],
      "glide", BirchMotion.timings.importShake
    ), card);
  }

  // ---- the whole card ------------------------------------------------------------------

  function render(msg) {
    const previous = lastStep;
    const hadKeyboard = stepEl.contains(document.activeElement) || actions.contains(document.activeElement) ||
      document.activeElement === $("back");
    const step = msg.step || "pick";
    look(msg);
    wash(step === "done" ? msg.wash : null);
    $("note").textContent = step === "done" ? "" : msg.note || "";
    $("back").hidden = step === "pick" || step === "done";
    $("title").textContent = step === "pick" ? "Import from Another Browser" :
      step === "done" ? "Imported" : msg.chosen && msg.chosen.name ? msg.chosen.name : "Import";
    const icon = $("head-icon");
    icon.textContent = step === "pick" ? "" : (msg.chosen && msg.chosen.icon) || "";

    if (step === "pick") renderPick(msg);
    else if (step === "choose" || step === "working") renderChoose(msg);
    else if (step === "done") renderDone(msg);
    else renderError(msg);

    if (previous && previous !== step) {
      // Steps slide by direction: forward from the right, back from the left.
      const dir = (ORDER[step] || 0) >= (ORDER[previous] || 0) ? 1 : -1;
      BirchMotion.release(BirchMotion.animate(stepEl, [{ opacity: 0, transform: "translateX(" + 18 * dir + "px)" },
                                                       { opacity: 1, transform: "none" }], "settle"), stepEl);
      if (step === "choose" && icon.textContent && flyFrom) {
        // The chosen browser's icon flies from its row into the header.
        const to = icon.getBoundingClientRect();
        BirchMotion.release(BirchMotion.animate(icon, [
          { transform: "translate(" + (flyFrom.left - to.left) + "px," + (flyFrom.top - to.top) + "px) scale(1.2)" },
          { transform: "none" },
        ], "glide"), icon);
        flyFrom = null;
      }
      if (step === "choose" && previous !== "choose") {
        // Rows rise in sequence.
        stepEl.querySelectorAll(".row").forEach((row, i) => {
          BirchMotion.release(BirchMotion.animate(row, [
            { opacity: 0, transform: "translateY(-4px) scale(0.98)" }, { opacity: 1, transform: "none" },
          ], "settle", undefined, BirchMotion.timings.importStagger * i), row);
        });
      }
    }
    // What had the keyboard went with its step: the next one's first row, or
    // its button, gets it.
    if (hadKeyboard && !(card.contains(document.activeElement) && document.activeElement.checkVisibility())) {
      (stepEl.querySelector(".row:not(:disabled)") || actions.querySelector(".primary:not(:disabled)") || $("close"))
        .focus({ preventScroll: true });
    }
    lastStep = step;
    state = msg;
  }

  Birch.on("import.state", (msg) => {
    if (!msg) return;
    const opening = card.hidden;
    if (opening) lastStep = "";
    card.hidden = false;
    render(msg);
    if (opening) $("close").focus();
  });

  // import.hide: the app takes the card away at once.
  Birch.on("import.hide", () => {
    lastStep = "";
    card.hidden = true;
  });

  $("close").addEventListener("click", () => Birch.send("import.close", {}));
  $("back").addEventListener("click", () => Birch.send("import.back", {}));
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape") {
      e.preventDefault();
      Birch.send("import.close", {});
    }
  });

  Birch.send("ui.ready", {});
})();
