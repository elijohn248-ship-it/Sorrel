// The command bar page. Talks to the app only through Birch.send / Birch.on
// (names fixed in core/ui_channel.cc). App data goes in with textContent.
"use strict";

(function () {
  const bar = document.getElementById("bar");
  const text = document.getElementById("text");
  const results = document.getElementById("results");
  const switcher = document.getElementById("switcher");
  const tiles = document.getElementById("tiles");

  let mode = "none"; // none | new | edit | switch
  let rows = []; // [{key, kind, title, subtitle, hint}] as last drawn
  let chosen = -1; // index of the arrowed row, -1 = none
  let haveFocus = false;
  let modifier = "Control";
  let switcherTabs = [];
  let selectedTab = "";
  let nextRowId = 0;
  // Site icons by host ("icons" from the app; replaced with each list).
  let siteIcons = new Map();

  function setColors(msg) {
    const root = document.documentElement;
    BirchTheme.apply(msg);
  }

  const ICON = { search: "search", bang: "bang", address: "arrow-up-right", url: "arrow-up-right", command: "command" };

  function renderRow(r) {
    const li = document.createElement("li");
    li.id = `result-${++nextRowId}`;
    li.className = "row";
    li.setAttribute("role", "option");
    li.dataset.key = r.key;
    const icon = document.createElement("span");
    icon.className = "icon";
    li.appendChild(icon);
    const body = document.createElement("span");
    body.className = "text";
    const title = document.createElement("span");
    title.className = "title";
    const sub = document.createElement("span");
    sub.className = "subtitle";
    body.append(title, sub);
    li.appendChild(body);
    const hint = document.createElement("span");
    hint.className = "hint";
    li.appendChild(hint);
    li.addEventListener("mousedown", (e) => e.preventDefault()); // keep typing focus
    li.addEventListener("click", () => Birch.send("commandbar.pick", { key: r.key }));
    return li;
  }

  function fillRow(li, r) {
    const icon = li.querySelector(".icon");
    icon.textContent = "";
    if ((r.kind === "tab" || r.kind === "url") && siteIcons.has(r.host)) {
      icon.append(BirchIcons.siteIcon(siteIcons.get(r.host), r.host, r.title));
    } else if (r.kind === "tab") icon.append(BirchIcons.monogram(r.host, r.title));
    else if (ICON[r.kind]) icon.append(BirchIcons.icon(ICON[r.kind]));
    li.querySelector(".title").textContent = r.title;
    li.querySelector(".subtitle").textContent = r.subtitle;
    li.querySelector(".hint").textContent = r.hint;
  }

  // Rows are matched by key between keystrokes: kept rows update in place,
  // new ones arrive, others leave (never a wholesale rebuild).
  function draw(list) {
    const previousKey = chosen >= 0 && rows[chosen] ? rows[chosen].key : null;
    const existing = new Map();
    for (const li of results.children) {
      if (!li.classList.contains("leaving")) existing.set(li.dataset.key, li);
    }
    const keep = new Set(list.map((r) => r.key));
    const order = [...existing.keys()];
    const moves = order.length !== list.length || list.some((r, i) => r.key !== order[i]);
    const motion = moves ? BirchMotion.rows(results) : null;
    for (const [key, li] of existing) {
      if (!keep.has(key)) {
        existing.delete(key);
        // Going rows no longer count as rows (a key that comes back gets a new one).
        li.classList.add("leaving");
        li.removeAttribute("data-key");
        motion.leave(li);
      }
    }
    let prev = null;
    for (const r of list) {
      let li = existing.get(r.key);
      if (!li) {
        li = renderRow(r);
        BirchMotion.release(BirchMotion.enter(li, BirchMotion.timings.row, "out"), li);
      }
      fillRow(li, r);
      let before = li.previousElementSibling;
      while (before && before.classList.contains("leaving")) before = before.previousElementSibling;
      if (before !== prev || !li.parentNode) {
        results.insertBefore(li, prev ? prev.nextSibling : results.firstChild);
      }
      prev = li;
    }
    motion?.play();
    rows = list;
    chosen = previousKey ? list.findIndex((r) => r.key === previousKey) : -1;
    // The Mac keeps the first row chosen (Return runs it) unless the person
    // has arrowed to another. Typing clears the choice until the answer for
    // the new text arrives, so Return in between submits the text itself.
    if (chosen < 0 && list.length) chosen = 0;
    paintChosen();
    text.setAttribute("aria-expanded", list.length ? "true" : "false");
  }

  function paintChosen() {
    let active = null;
    for (const li of results.children) {
      const selected = Boolean(li.dataset.key && li.dataset.key === rows[chosen]?.key);
      li.classList.toggle("chosen", selected);
      li.setAttribute("aria-selected", String(selected));
      if (selected) active = li;
    }
    if (active) {
      text.setAttribute("aria-activedescendant", active.id);
      active.scrollIntoView({ block: "nearest" });
    } else {
      text.removeAttribute("aria-activedescendant");
    }
  }

  function move(delta) {
    if (!rows.length) return;
    chosen = chosen < 0 ? (delta > 0 ? 0 : rows.length - 1) : (chosen + delta + rows.length) % rows.length;
    paintChosen();
  }

  function query() {
    Birch.send("commandbar.query", { text: text.value });
  }

  text.addEventListener("input", () => {
    chosen = -1;
    paintChosen();
    query();
  });
  text.addEventListener("focus", () => (haveFocus = true));
  text.addEventListener("blur", () => {
    if (mode === "new" || mode === "edit") {
      if (haveFocus) Birch.send("commandbar.cancel", {});
    }
  });
  text.addEventListener("keydown", (e) => {
    if (e.isComposing || e.keyCode === 229) return; // the input method's key, not ours
    if (e.key === "ArrowDown") {
      e.preventDefault();
      move(1);
    } else if (e.key === "ArrowUp") {
      e.preventDefault();
      move(-1);
    } else if (e.key === "Escape") {
      e.preventDefault();
      Birch.send("commandbar.cancel", {});
    } else if (e.key === "Enter") {
      e.preventDefault();
      if (chosen >= 0 && rows[chosen]) Birch.send("commandbar.pick", { key: rows[chosen].key });
      else if (text.value.trim()) Birch.send("commandbar.submit", { text: text.value });
    }
  });

  // ---- the Control+Tab switcher --------------------------------------------------------
  function makeTile(id) {
    const li = document.createElement("li");
    li.className = "tile";
    li.dataset.id = id;
    li.id = "tile-" + id;
    li.setAttribute("role", "option");
    const name = document.createElement("span");
    name.className = "name";
    const host = document.createElement("span");
    host.className = "host";
    li.append(name, host);
    li.addEventListener("click", () => Birch.send("switcher.pick", { id }));
    return li;
  }

  function fillTile(li, t) {
    const icon = siteIcons.get(t.host);
    const look = JSON.stringify([t.host, t.title, icon || ""]);
    if (li._look === look) return;
    li._look = look;
    li.querySelector(".avatar")?.remove();
    const av = BirchIcons.siteIcon(icon, t.host, t.title);
    av.classList.add("avatar");
    av.setAttribute("aria-hidden", "true");
    li.prepend(av);
    li.querySelector(".name").textContent = t.title || t.host;
    li.querySelector(".host").textContent = t.host;
  }

  // Tiles are kept by tab: a further press only moves the choice.
  function drawSwitcher() {
    const old = new Map([...tiles.children].map((li) => [li.dataset.id, li]));
    const list = switcherTabs.map((t) => {
      const li = old.get(t.id) || makeTile(t.id);
      fillTile(li, t);
      li.classList.toggle("chosen", t.id === selectedTab);
      li.setAttribute("aria-selected", String(t.id === selectedTab));
      return li;
    });
    if (list.length !== tiles.children.length || list.some((li, i) => li !== tiles.children[i])) {
      tiles.replaceChildren(...list);
    }
    const on = tiles.querySelector(".chosen");
    if (on) tiles.setAttribute("aria-activedescendant", on.id);
    else tiles.removeAttribute("aria-activedescendant");
    if (on && on.scrollIntoView) on.scrollIntoView({ block: "nearest", inline: "center" });
    // The Mac's caption: the chosen tab's title and its place in the order.
    const index = switcherTabs.findIndex((t) => t.id === selectedTab);
    const current = switcherTabs[index];
    document.getElementById("switch-caption").textContent = current
      ? `${current.title || current.host}  \u00b7  ${index + 1} of ${switcherTabs.length}` : "";
  }

  document.addEventListener("keyup", (e) => {
    if (mode === "switch" && e.key === modifier) Birch.send("switcher.release", {});
  });
  document.addEventListener("keydown", (e) => {
    if (mode === "switch" && e.key === "Escape") {
      e.preventDefault();
      Birch.send("switcher.cancel", {});
    }
  });
  window.addEventListener("blur", () => {
    if (mode === "switch") Birch.send("switcher.release", {});
  });

  // ---- from the app ------------------------------------------------------------------------
  // See-through page: the panel is drawn here and arrives like the Mac's
  // (popIn: from 95 % and 6 px up, 0.3 s on the settle curve).
  let glass = false;
  Birch.on("bar.glass", (msg) => {
    glass = Boolean(msg && msg.glass);
    document.documentElement.classList.toggle("floating", glass);
  });
  // The command bar over 300 ms, the switcher over 220 (TabSwitcher.swift).
  let going = null;  // the closing fade under way
  function arrive(el) {
    going?.cancel?.();
    going = null;
    if (glass) {
      BirchMotion.release(BirchMotion.animate(el, [
        { opacity: 0, transform: "translateY(-6px) scale(0.95)" },
        { opacity: 1, transform: "none" },
      ], "settle", el === switcher ? BirchMotion.timings.switcher : 300), el);
    } else {
      BirchMotion.fadeIn(el);
    }
  }
  Birch.on("bar.show", (msg) => {
    mode = msg.mode === "edit" ? "edit" : "new";
    setColors(msg);
    document.body.classList.toggle("edit", mode === "edit");
    text.placeholder = mode === "edit" ? "Search or enter address" : "Search, enter an address, or type !bang";
    switcher.hidden = true;
    bar.hidden = false;
    // The card's top edge never moves: it fades in (typing is not held up),
    // or, drawn as a floating panel, scales in.
    if (window.BirchMotion) arrive(bar);
    haveFocus = false;
    text.value = msg.text || "";
    rows = [];
    chosen = -1;
    results.textContent = "";
    text.focus();
    if (document.activeElement === text && document.hasFocus()) haveFocus = true;
    if (msg.text) text.select();
    query();
  });
  Birch.on("bar.results", (msg) => {
    if (mode !== "new" && mode !== "edit") return;
    if (msg.text !== text.value) return; // an answer to older typing
    draw(Array.isArray(msg.results) ? msg.results : []);
  });
  Birch.on("icons", (msg) => {
    if (!msg || typeof msg !== "object") return;
    const next = new Map();
    for (const [host, address] of Object.entries(msg.icons || {})) {
      if (BirchIcons.validIcon(address)) next.set(host, address);
    }
    siteIcons = next;
    if (mode === "switch") drawSwitcher();
    else if (mode === "new" || mode === "edit") {
      for (const li of results.children) {
        const r = rows.find((row) => row.key === li.dataset.key);
        if (r) fillRow(li, r);
      }
    }
  });
  function clear() {
    going = null;
    bar.hidden = true;
    switcher.hidden = true;
    results.textContent = "";
    text.value = "";
  }
  // Closed at once for the app and the keyboard; the picture leaves over the
  // Mac's time (the app takes the overlay away after it).
  Birch.on("bar.hide", () => {
    mode = "none";
    haveFocus = false;
    text.blur();
    rows = [];
    chosen = -1;
    const card = !bar.hidden ? bar : !switcher.hidden ? switcher : null;
    if (!card) { clear(); return; }
    const ms = card === switcher ? BirchMotion.timings.switcherClose : BirchMotion.timings.barClose;
    const a = BirchMotion.animate(card, [
      { opacity: 1, transform: "none" },
      { opacity: 0, transform: glass ? "translateY(-4px) scale(0.97)" : "none" },
    ], "leave", ms);
    going = a;
    // By the clock: the app hides this view as the fade ends, and a view out
    // of sight draws no more frames to finish an animation with.
    setTimeout(() => { if (going === a) { clear(); a.cancel?.(); } }, ms);
  });
  Birch.on("switcher.show", (msg) => {
    const opening = mode !== "switch";  // a held Control sends this at every press
    mode = "switch";
    setColors(msg);
    bar.hidden = true;
    switcher.hidden = false;
    if (opening) arrive(switcher);
    modifier = msg.modifier || "Control";
    switcherTabs = Array.isArray(msg.tabs) ? msg.tabs : [];
    selectedTab = msg.selected || "";
    drawSwitcher();
    window.focus();
    tiles.focus({ preventScroll: true });
  });
  Birch.send("ui.ready", {});
})();
