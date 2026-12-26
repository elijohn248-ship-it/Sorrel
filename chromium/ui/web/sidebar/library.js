// The Library's sections (Downloads, History; the Archive's rows are drawn by
// sidebar.js) inside the sidebar's dialog, and the downloads ring and strip.
// App data goes into the page only as textContent / properties. Rows are
// named to the app by the ids it sent (library.*, history.*, download.*
// messages in core/ui_channel.cc); no address or path ever leaves the page.
"use strict";
(() => {
  const $ = (id) => document.getElementById(id);
  const dialog = $("archive");
  const sections = ["downloads", "history", "archive"];
  let isPrivate = false;
  let current = "";

  const el = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  };
  // |text| is the label, or {icon: name} for a sprite icon.
  const button = (className, text, label) => {
    const node = el("button", className, typeof text === "string" ? text : undefined);
    if (text && text.icon) node.append(BirchIcons.icon(text.icon));
    node.type = "button";
    if (label) {
      node.title = label;
      node.setAttribute("aria-label", label);
    }
    return node;
  };

  function formatBytes(n) {
    if (!(n > 0)) return "0 KB";
    const units = ["bytes", "KB", "MB", "GB", "TB"];
    let i = 0;
    let v = n;
    while (v >= 1000 && i < units.length - 1) { v /= 1000; i++; }
    return (i === 0 ? String(Math.round(v)) : v.toFixed(v < 10 ? 1 : 0)) + " " + units[i];
  }

  function formatWhen(group, seconds) {
    const d = new Date(seconds * 1000);
    if (group === "Today" || group === "Yesterday") {
      return d.toLocaleTimeString([], { hour: "numeric", minute: "2-digit" });
    }
    return d.toLocaleDateString([], { month: "short", day: "numeric" });
  }

  // ---- sections ------------------------------------------------------------------

  function show(section) {
    if (!sections.includes(section) || (isPrivate && section !== "downloads")) return;
    const navigationFocused = dialog.querySelector(".library-tabs").contains(document.activeElement);
    current = section;
    for (const name of sections) {
      $("lib-" + name).hidden = name !== section;
      const tab = $("lib-tab-" + name);
      tab.setAttribute("aria-selected", String(name === section));
      tab.tabIndex = name === section ? 0 : -1;
      tab.hidden = isPrivate && name !== "downloads";
    }
    if (!dialog.open) {
      dialog.showModal();
      BirchMotion.release(BirchMotion.enter(dialog, BirchMotion.timings.library), dialog);
    }
    if (navigationFocused) $("lib-tab-" + section).focus();
    else if (section === "history") $("history-search").focus();
  }

  for (const name of sections) {
    $("lib-tab-" + name).addEventListener("click", () => Birch.send("library.show", { section: name }));
  }
  dialog.querySelector(".library-tabs").addEventListener("keydown", (event) => {
    if (isPrivate || (event.key !== "ArrowLeft" && event.key !== "ArrowRight")) return;
    event.preventDefault();
    const step = event.key === "ArrowRight" ? 1 : -1;
    const next = (sections.indexOf(event.target.dataset.section) + step + sections.length) % sections.length;
    Birch.send("library.show", { section: sections[next] });
  });
  $("library-button").addEventListener("click", () => {
    if (dialog.open && current === "downloads") dialog.close();
    else Birch.send("library.show", { section: "downloads" });
  });

  // ---- Downloads ---------------------------------------------------------------------

  function downloadStatus(row) {
    switch (row.state) {
      case "running":
        return row.fraction >= 0
          ? Math.round(row.fraction * 100) + "% · " + formatBytes(row.received) + " of " + formatBytes(row.total)
          : formatBytes(row.received) + " so far";
      case "done": return formatBytes(row.received) + " · " + formatWhen(row.group, row.finished);
      case "missing": return "Moved or deleted";
      default: return "Didn't finish";
    }
  }

  function barFor(row) {
    const bar = el("div", "bar");
    const fill = el("div", "bar-fill");
    if (row.fraction >= 0) fill.style.setProperty("--p", String(Math.round(row.fraction * 100)));
    else bar.classList.add("unknown");
    bar.append(fill);
    return bar;
  }

  // Rows are matched by key between updates (the Mac diffs rows by key): a
  // kept row keeps its node (hover, focus, an open menu) and updates in
  // place, new ones arrive and others leave, singly; nothing is rebuilt.
  // The first fill of an empty list is not animated.
  function reconcile(list, entries) {
    const animate = list.querySelector("[data-key]:not(.leaving)") !== null;
    const present = new Map();
    for (const node of list.children) {
      if (node.dataset.key && !node.classList.contains("leaving")) present.set(node.dataset.key, node);
    }
    const keep = new Set(entries.map((entry) => entry.key));
    const order = [...present.keys()];
    const moves = animate && (order.length !== entries.length || entries.some((entry, i) => entry.key !== order[i]));
    const motion = moves ? BirchMotion.rows(list) : null;
    for (const node of [...list.children]) {
      if (node.classList.contains("leaving")) continue;
      if (!node.dataset.key || !keep.has(node.dataset.key)) {
        node.classList.add("leaving");
        node.removeAttribute("data-key");
        if (motion) motion.leave(node);
        else node.remove();
      }
    }
    let prev = null;
    for (const entry of entries) {
      let node = present.get(entry.key);
      if (!node) {
        node = entry.make();
        node.dataset.key = entry.key;
        if (animate) BirchMotion.release(BirchMotion.enter(node, BirchMotion.timings.row, "out"), node);
      }
      entry.update(node);
      let before = node.previousElementSibling;
      while (before && before.classList.contains("leaving")) before = before.previousElementSibling;
      if (before !== prev || !node.parentNode) {
        list.insertBefore(node, prev ? prev.nextSibling : list.firstChild);
      }
      prev = node;
    }
    motion?.play();
  }

  // One downloads row, as the Library's list and the hover preview draw it.
  function makeDownloadItem(row, onOpened) {
    const item = el("div", "lib-row");
    item.setAttribute("role", "listitem");
    item.classList.add("download-row");
    const fileIcon = el("span", "download-icon");
    fileIcon.setAttribute("aria-hidden", "true");
    fileIcon.append(BirchIcons.icon("document"));
    const main = button("lib-main");
    main.append(el("span", "lib-title"), el("span", "lib-sub"));
    main.addEventListener("click", () => {
      Birch.send("download.open", { id: row.id });
      if (onOpened) onOpened();
    });
    item.append(fileIcon, main);
    return item;
  }

  function updateDownloadItem(item, row, onOpened) {
    item.dataset.state = row.state;
    const main = item.querySelector(".lib-main");
    main.children[0].textContent = row.name;
    main.children[1].textContent = downloadStatus(row);
    const bar = main.querySelector(".bar");
    if (row.state === "running") {
      if (!bar) main.append(barFor(row));
      else {
        bar.classList.toggle("unknown", !(row.fraction >= 0));
        const fill = bar.firstChild;
        if (row.fraction >= 0) fill.style.setProperty("--p", String(Math.round(row.fraction * 100)));
        else fill.style.removeProperty("--p");
      }
    } else if (bar) {
      bar.remove();
    }
    main.disabled = !row.canOpen;
    main.title = row.canOpen ? "Open " + row.name : row.name;
    // The side buttons: rebuilt only when the row's shape changes.
    const shape = (row.canOpen ? "o" : "-") + (row.state === "running" ? "r" : "-");
    if (item.dataset.shape !== shape) {
      item.dataset.shape = shape;
      for (const old of item.querySelectorAll(".lib-act")) old.remove();
      if (row.canOpen) {
        const show = button("lib-act", { icon: "folder-open" }, "Show " + row.name + " in the file manager");
        show.addEventListener("click", () => {
          Birch.send("download.show", { id: row.id });
          if (onOpened) onOpened();
        });
        item.append(show);
      }
      const remove = button("lib-act", { icon: "close-sm" },
        (row.state === "running" ? "Cancel and remove " : "Remove from list: ") + row.name);
      remove.addEventListener("click", () => Birch.send("download.remove", { id: row.id }));
      item.append(remove);
    }
  }

  function renderDownloads(data) {
    const list = $("downloads-rows");
    const rows = Array.isArray(data.rows) ? data.rows : [];
    $("downloads-message").textContent = typeof data.message === "string" ? data.message : "";
    const entries = [];
    if (!rows.length) {
      entries.push({ key: "empty", make: () => el("p", "lib-empty", "No downloads"), update: () => {} });
    }
    let group = null;
    for (const row of rows) {
      if (row.group !== group) {
        group = row.group;
        const name = String(group);
        entries.push({ key: "g:" + name, make: () => el("div", "lib-group", name), update: () => {} });
      }
      entries.push({
        key: "d:" + row.id,
        make: () => makeDownloadItem(row),
        update: (item) => updateDownloadItem(item, row),
      });
    }
    reconcile(list, entries);
  }

  Birch.on("library.downloads.open", (data) => { renderDownloads(data || {}); show("downloads"); });
  Birch.on("library.downloads", (data) => { renderDownloads(data || {}); });

  // ---- History ---------------------------------------------------------------------------

  const search = $("history-search");
  let searchTimer = 0;
  search.addEventListener("input", () => {
    clearTimeout(searchTimer);
    searchTimer = setTimeout(() => Birch.send("history.search", { text: search.value }), 120);
  });

  function renderHistory(data, opening) {
    const list = $("history-rows");
    const rows = Array.isArray(data.rows) ? data.rows : [];
    if (opening) {
      search.value = "";
      list.replaceChildren();
    }
    $("history-message").textContent = typeof data.message === "string" ? data.message : "";
    const entries = [];
    if (!rows.length) {
      const text = data.query ? "No matches" : "No history yet";
      entries.push({
        key: "empty:" + text,
        make: () => el("p", "lib-empty", text),
        update: () => {},
      });
    }
    let group = null;
    for (const row of rows) {
      if (row.group !== group) {
        group = row.group;
        const name = String(group);
        entries.push({ key: "g:" + name, make: () => el("div", "lib-group", name), update: () => {} });
      }
      entries.push({
        key: "h:" + row.id,
        make: () => {
          const wrap = el("div", "lib-row-wrap");
          wrap.setAttribute("role", "listitem");
          const item = el("div", "lib-row");
          const main = el("div", "lib-main");
          main.append(el("span", "lib-title"), el("span", "lib-sub"));
          // Click (or Enter) opens that page in a new tab; the app looks the
          // address up from this row's id.
          main.tabIndex = 0;
          main.setAttribute("role", "button");
          main.addEventListener("click", () => {
            Birch.send("history.open", { id: row.id });
            if (dialog.open) dialog.close();
          });
          main.addEventListener("keydown", (event) => {
            if (event.key === "Enter" || event.key === " ") { event.preventDefault(); main.click(); }
          });
          const more = button("lib-act", {icon: "more"}, "More for " + (row.site || "this page"));
          const remove = button("lib-act", {icon: "close-sm"}, "Remove from history: " + (row.title || row.url));
          remove.addEventListener("click", () => Birch.send("history.remove", { id: row.id }));
          item.append(main, more, remove);
          wrap.append(item);
          if (row.site) {
            const forget = button("lib-forget", "Forget This Site: " + row.site + "\u2026");
            forget.hidden = true;
            let armed = false;
            const toggle = () => {
              forget.hidden = !forget.hidden;
              item.classList.toggle("menu-open", !forget.hidden);
              armed = false;
              forget.classList.remove("armed");
              forget.textContent = "Forget This Site: " + row.site + "\u2026";
            };
            more.addEventListener("click", toggle);
            item.addEventListener("contextmenu", (event) => { event.preventDefault(); toggle(); });
            forget.addEventListener("click", () => {
              if (!armed) {
                armed = true;
                forget.classList.add("armed");
                forget.textContent = "Click again to forget " + row.site;
                return;
              }
              Birch.send("history.forget", { id: row.id });
            });
            wrap.append(forget);
          }
          return wrap;
        },
        update: (wrap) => {
          const main = wrap.querySelector(".lib-main");
          main.children[0].textContent = row.title || row.url;
          main.children[1].textContent = row.url;
          main.title = row.url;
        },
      });
    }
    reconcile(list, entries);
  }

  Birch.on("library.history.open", (data) => { renderHistory(data || {}, true); show("history"); });
  Birch.on("library.history", (data) => { renderHistory(data || {}, false); });

  // ---- the Library button's ring and the strip -----------------------------------------------

  const libButton = $("library-button");
  const strip = $("downloads-strip");
  const stripRows = new Map();
  let lastRunning = 0;

  function updateRing(state) {
    const running = Number(state.running) || 0;
    libButton.dataset.running = String(running);
    if (running > 0) {
      const known = state.fraction >= 0;
      libButton.dataset.fraction = known ? String(Math.round(state.fraction * 100)) : "unknown";
      libButton.style.setProperty("--ring", String(known ? Math.round(state.fraction * 100) : 30));
    } else {
      delete libButton.dataset.fraction;
      libButton.style.removeProperty("--ring");
    }
    libButton.title = running > 0 ? running + (running === 1 ? " download" : " downloads") + " in progress"
                                  : "Library: Downloads, History, Archive";
    if (running > lastRunning) {
      // Released: held, its last frame would stop the button giving when pressed.
      BirchMotion.release(BirchMotion.animate(libButton, [
        { transform: "scale(1)" }, { transform: "scale(1.2)" }, { transform: "scale(1)" },
      ], "settle"), libButton);
    }
    lastRunning = running;
  }

  function stripRow(row) {
    let node = stripRows.get(row.id);
    if (!node) {
      node = button("strip-row");
      node.setAttribute("role", "listitem");
      node.dataset.id = row.id;
      const bar = el("div", "bar");
      bar.append(el("div", "bar-fill"));
      node.append(el("span", "lib-title"), el("span", "lib-sub"), bar);
      node.addEventListener("click", () => Birch.send("library.show", { section: "downloads" }));
      BirchDock.change(() => {
        strip.hidden = false;
        strip.append(node);
      });
      stripRows.set(row.id, node);
      BirchMotion.enter(node, BirchMotion.timings.downloadIn);
      // The bar's first growth takes its time (the Mac's 550 ms), later ones 300.
      node.classList.add("fresh");
      setTimeout(() => node.classList.remove("fresh"), BirchMotion.timings.downloadFirst);
      bar.firstChild.getBoundingClientRect();  // from empty, not at once full
    }
    node.dataset.state = row.state;
    node.classList.toggle("finished", row.state !== "running");
    node.children[0].textContent = row.name;
    node.children[1].textContent = row.state === "running"
      ? (row.fraction >= 0 ? Math.round(row.fraction * 100) + "%" : formatBytes(row.received))
      : (row.state === "done" ? "Finished" : "Didn't finish");
    const bar = node.children[2];
    // The same fill between updates: its width glides, and an unknown size's
    // loop runs on.
    const fill = bar.firstChild;
    const known = row.state !== "running" || row.fraction >= 0;
    bar.classList.toggle("unknown", !known);
    if (known) fill.style.setProperty("--p", String(Math.round((row.state === "done" ? 1 : Math.max(0, row.fraction)) * 100)));
    else fill.style.removeProperty("--p");
    return node;
  }

  function dropStripRow(id) {
    const node = stripRows.get(id);
    if (!node) return;
    stripRows.delete(id);
    BirchMotion.leave(node, () => {
      BirchDock.change(() => {
        node.remove();
        strip.hidden = !strip.firstChild;
      });
    }, BirchMotion.timings.downloadOut);
  }

  const lingering = new Map();
  const dropped = new Set();
  Birch.on("downloads.state", (state) => {
    if (!state || typeof state !== "object") return;
    updateRing(state);
    const rows = Array.isArray(state.rows) ? state.rows : [];
    const seen = new Set();
    for (const row of rows) {
      seen.add(row.id);
      if (dropped.has(row.id)) continue;
      stripRow(row);
      if (row.state !== "running" && !lingering.has(row.id)) {
        // Finished rows stay a moment (full bar), then go, as the Mac's strip.
        lingering.set(row.id, setTimeout(() => {
          lingering.delete(row.id);
          dropped.add(row.id);
          dropStripRow(row.id);
        }, 2600));
      }
    }
    for (const id of [...stripRows.keys()]) {
      if (!seen.has(id)) dropStripRow(id);
    }
    // The strip goes with its last row, once that has left (dropStripRow).
  });

  // ---- the Library button: landing catch and the hover preview -------------------------

  // downloads.land: the file icon arrived (Mac: DownloadsButton.catchLanding):
  // the button gives under it (0.5 s glide) and two rings of the space's
  // colour spread (0.6 s settle).
  Birch.on("downloads.land", () => {
    if (BirchMotion.reduced()) return;
    BirchMotion.release(BirchMotion.animate(libButton, [
      { transform: "scale(1)" }, { transform: "scale(.82)", offset: 0.3 },
      { transform: "scale(1.1)", offset: 0.65 }, { transform: "scale(1)" },
    ], "glide", 500), libButton);
    for (const delay of [0, 110]) {
      const ring = el("span", "land-ring");
      ring.setAttribute("aria-hidden", "true");
      libButton.append(ring);
      const a = BirchMotion.animate(ring, [
        { opacity: 0.85, transform: "scale(.6)" }, { opacity: 0, transform: "scale(2.1)" },
      ], "settle", 600, delay);
      a.finished.then(() => ring.remove(), () => ring.remove());
    }
  });

  // downloads.recent: the newest downloads (this window's kind only), newest
  // first, sent by the app on every change. Resting on the button for 0.45 s
  // shows them; leaving (the cursor may cross into the preview) hides them
  // after 0.3 s; a click opens the Library and cancels a pending preview.
  const PREVIEW_DELAY = 450, PREVIEW_LEAVE = 300;
  const preview = $("downloads-preview");
  const previewList = $("preview-rows");
  let recent = [];
  let showTimer = 0, hideTimer = 0;

  function previewEntries() {
    return recent.map((row) => ({
      key: "d:" + row.id,
      make: () => makeDownloadItem(row, hidePreview),
      update: (item) => updateDownloadItem(item, row, hidePreview),
    }));
  }

  function placePreview() {
    const r = libButton.getBoundingClientRect();
    const width = Math.min(280, window.innerWidth - 12);
    preview.style.width = width + "px";
    preview.style.left = Math.max(6, Math.min(r.left, window.innerWidth - width - 6)) + "px";
    preview.style.bottom = Math.max(6, window.innerHeight - r.top + 6) + "px";
  }

  function showPreview() {
    showTimer = 0;
    if (!recent.length || dialog.open || !preview.hidden) return;
    reconcile(previewList, previewEntries());
    placePreview();
    preview.hidden = false;
    BirchMotion.release(BirchMotion.animate(preview, [
      { opacity: 0, transform: "translateY(6px) scale(.97)" }, { opacity: 1, transform: "none" },
    ], "settle"), preview);
  }

  let previewGoing = null;  // the fade out under way
  function hidePreview() {
    clearTimeout(showTimer); showTimer = 0;
    clearTimeout(hideTimer); hideTimer = 0;
    if (preview.hidden || previewGoing) return;
    const fade = previewGoing = BirchMotion.fadeOut(preview, () => {
      if (previewGoing !== fade) return;  // the pointer came back
      previewGoing = null;
      preview.hidden = true;
    });
  }

  function armHide() {
    clearTimeout(showTimer); showTimer = 0;
    if (preview.hidden) return;
    clearTimeout(hideTimer);
    hideTimer = setTimeout(() => { hideTimer = 0; hidePreview(); }, PREVIEW_LEAVE);
  }
  function holdPreview() {
    clearTimeout(hideTimer); hideTimer = 0;
    // Back while it fades: it stays, whole again.
    const fade = previewGoing;
    previewGoing = null;
    fade?.cancel?.();
  }

  libButton.addEventListener("mouseenter", () => {
    holdPreview();
    if (!preview.hidden || showTimer) return;
    showTimer = setTimeout(showPreview, PREVIEW_DELAY);
  });
  libButton.addEventListener("mouseleave", armHide);
  libButton.addEventListener("click", hidePreview, true);
  preview.addEventListener("mouseenter", holdPreview);
  preview.addEventListener("mouseleave", armHide);

  Birch.on("downloads.recent", (data) => {
    recent = data && Array.isArray(data.rows) ? data.rows.slice(0, 5) : [];
    if (!preview.hidden) {
      if (!recent.length || dialog.open) { preview.hidden = true; return; }
      reconcile(previewList, previewEntries());
      placePreview();
    }
  });
  new MutationObserver(() => { if (dialog.open) hidePreview(); })
    .observe(dialog, { attributes: true, attributeFilter: ["open"] });

  window.BirchLibrary = Object.freeze({
    show,
    setPrivate(value) {
      isPrivate = Boolean(value);
      for (const name of sections) $("lib-tab-" + name).hidden = isPrivate && name !== "downloads";
    },
  });
})();
