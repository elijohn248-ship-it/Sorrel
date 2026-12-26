// The sidebar. Draws what the app sends ("state"), and turns clicks and
// typing into channel messages. App data goes into the page only as
// textContent / properties, never as HTML.
"use strict";

(function () {
  const $ = (id) => document.getElementById(id);
  const tabsEl = $("tabs");
  const spacesEl = $("spaces");
  const spaceScroll = $("space-scroll");
  const sidebar = $("sidebar-surface");
  const menu = $("sidebar-menu");
  const darkMode = matchMedia("(prefers-color-scheme: dark)");
  const input = $("address");
  const pill = $("address-pill");
  const addressText = $("address-text");
  const addressHost = $("address-host");
  const copyButton = $("copy-link");
  const copyField = $("clipboard-copy");
  const notSecure = $("not-secure");
  let state = null;
  let editing = false;
  let newTabMode = false;
  let pillHovered = false;
  let canCopy = false;
  let copyAnim = null;
  let copyGen = 0;
  let copyClearTimer = 0;
  let drag = null;
  let dropIndicator = null;
  let hideTimer = 0;
  let pendingMode = "";
  let hiddenAt = 0;
  let spaceDirection = 0;

  function action(action, { id = "", target = "", index = 0, text = "", extra = "", value = 0 } = {}) {
    Birch.send("sidebar.action", { action, id, target, index, text, extra, value });
  }

  // ---- colours ---------------------------------------------------------------

  function hexToRgb(hex) {
    const m = /^#([0-9a-f]{6})$/i.exec(hex || "");
    if (!m) return null;
    const v = parseInt(m[1], 16);
    return [(v >> 16) & 255, (v >> 8) & 255, v & 255];
  }
  function mix(hex, base, amount) {
    const c = hexToRgb(hex);
    if (!c) return null;
    const out = c.map((v, i) => Math.round(v * amount + base[i] * (1 - amount)));
    return `rgb(${out[0]}, ${out[1]}, ${out[2]})`;
  }
  function clamp(value, min = 0, max = 1) {
    return Math.min(max, Math.max(min, value));
  }

  function applyColours(space, theme) {
    const root = document.documentElement;
    const isPrivate = Boolean(space.private);
    const look = theme && (isPrivate || darkMode.matches ? theme.dark : theme.light);
    const stops = look?.stops || [];
    const locations = look?.locations || [];
    const gradient = stops.map(({ r, g, b, a }, index) => {
      const rgb = [r, g, b].map((channel) => Math.round(clamp(channel) * 255));
      return `rgba(${rgb.join(",")},${clamp(a ?? 1)}) ${100 * clamp(locations[index])}%`;
    });
    if (gradient.length > 1 && Number.isFinite(theme.angle)) {
      // The Mac's angle is measured from the right in a y-up coordinate system.
      root.style.setProperty("--space-gradient", `linear-gradient(${90 - theme.angle}deg, ${gradient.join(",")})`);
    } else {
      root.style.removeProperty("--space-gradient");
    }
    const luminance = stops.reduce((sum, { r, g, b }) => sum + 0.2126 * r + 0.7152 * g + 0.0722 * b, 0);
    root.classList.toggle("private", isPrivate);
    root.classList.toggle("dark", isPrivate || (stops.length ? luminance / stops.length < 0.55 : darkMode.matches));
    const colors = Array.isArray(space.colors) ? space.colors : [];
    const base = isPrivate ? [38, 35, 46] : [247, 245, 250];
    const strength = isPrivate ? 0.12 : 0.45;
    const a = mix(colors[0], base, strength);
    const b = mix(colors[1] || colors[0], base, strength * 0.8);
    if (a) root.style.setProperty("--tint-a", a);
    if (b) root.style.setProperty("--tint-b", b);
    if (hexToRgb(space.background)) {
      root.style.setProperty("--surround", space.background);
    }
    root.style.setProperty("--grain-opacity", String(0.32 * clamp(look?.grain ?? 0)));
    if (look?.grain) paintGrain();
    // A private window's backdrop is its one flat colour (ui/main_window.cc).
    const flat = hexToRgb(space.background);
    backdropLook = isPrivate && flat
      ? { stops: [flat, flat].map(([r, g, b]) => ({ r: r / 255, g: g / 255, b: b / 255 })), angle: 0, grain: 0 }
      : { stops, angle: Number.isFinite(theme?.angle) ? theme.angle : 0, grain: clamp(look?.grain ?? 0) };
    paintBackdrop();
  }

  const grain = $("grain");
  let grainTile;

  function makeGrainTile() {
    if (!grainTile) {
      grainTile = document.createElement("canvas");
      grainTile.width = grainTile.height = 256;
      const tileContext = grainTile.getContext("2d");
      const image = tileContext.createImageData(256, 256);
      let seed = 0x5eed50ffe1n;
      const random = () => {
        seed = BigInt.asUintN(64, seed * 6364136223846793005n + 1442695040888963407n);
        return Number(seed >> 11n) / (2 ** 53);
      };
      for (let i = 0; i < image.data.length; i += 4) {
        const noise = clamp(((random() + random() + random() + random()) / 4 - 0.5) * 3.2, -1, 1);
        const shade = noise > 0 ? 255 : 0;
        image.data[i] = image.data[i + 1] = image.data[i + 2] = shade;
        image.data[i + 3] = Math.trunc(255 * Math.abs(noise));
      }
      tileContext.putImageData(image, 0, 0);
    }
    return grainTile;
  }

  function paintGrain() {
    const width = Math.round(grain.clientWidth * devicePixelRatio);
    const height = Math.round(grain.clientHeight * devicePixelRatio);
    if (!width || !height || (grainTile && grain.width === width && grain.height === height)) return;
    grain.width = width;
    grain.height = height;
    const context = grain.getContext("2d");
    if (!context) return;
    const pattern = context.createPattern(makeGrainTile(), "repeat");
    pattern.setTransform(new DOMMatrix().scale(devicePixelRatio / 2));
    context.fillStyle = pattern;
    context.fillRect(0, 0, width, height);
  }

  // ---- the window's backdrop (ui/backdrop.h) --------------------------------
  // The app says where this page sits on the window ("sidebar.backdrop"):
  // in window space it paints its part of the window-wide gradient and grain,
  // drawn as the Mac's CAGradientLayer does (unit square of the window, y up,
  // stops evenly from start to end, end colours beyond), so it meets the
  // native strips around the page card without a seam.
  const backdrop = $("backdrop");
  let backdropPlace = null;
  let backdropLook = null;

  function paintBackdrop() {
    const place = backdropPlace;
    const inWindow = place?.space === "window";
    document.body.dataset.backdrop = inWindow ? "window" : "own";
    const look = backdropLook;
    if (!inWindow || !look || look.stops.length < 2) return;
    const dpr = devicePixelRatio;
    const width = Math.round(backdrop.clientWidth * dpr);
    const height = Math.round(backdrop.clientHeight * dpr);
    const W = place.window.width, H = place.window.height;
    if (!width || !height || !(W > 0) || !(H > 0)) return;
    backdrop.width = width;
    backdrop.height = height;
    const context = backdrop.getContext("2d");
    if (!context) return;
    const ox = place.origin.x, oy = place.origin.y;
    // Window unit square (v up) -> this canvas's pixels.
    context.setTransform(W * dpr, 0, 0, -H * dpr, -ox * dpr, (H - oy) * dpr);
    const radians = (look.angle * Math.PI) / 180;
    const c = Math.cos(radians), s = Math.sin(radians);
    const gradient = context.createLinearGradient(0.5 - c / 2, 0.5 - s / 2, 0.5 + c / 2, 0.5 + s / 2);
    look.stops.forEach(({ r, g, b }, index) => {
      const rgb = [r, g, b].map((channel) => Math.round(clamp(channel) * 255));
      gradient.addColorStop(index / (look.stops.length - 1), `rgb(${rgb.join(",")})`);
    });
    context.fillStyle = gradient;
    context.fillRect(-1, -1, 3, 3);
    context.setTransform(1, 0, 0, 1, 0, 0);
    if (look.grain > 0.001) {
      // The spec's tile, 256 px per 128 pt, anchored at the window's top left.
      const pattern = context.createPattern(makeGrainTile(), "repeat");
      pattern.setTransform(new DOMMatrix().translate(-ox * dpr, -oy * dpr).scale(dpr / 2));
      context.imageSmoothingEnabled = false;
      context.globalAlpha = 0.32 * look.grain;
      context.fillStyle = pattern;
      context.fillRect(0, 0, width, height);
      context.globalAlpha = 1;
    }
    // The page card's 0.5 pt line (the Mac's ContentCard border) where the
    // card's left edge meets this page's right edge, between its corners
    // (the native corner masks draw the rounded part).
    const card = place.card;
    if (card && card.bottom - card.top > 2 * card.radius) {
      const line = getComputedStyle(document.documentElement).getPropertyValue("--card-line").trim();
      const top = Math.round((card.top + card.radius - oy) * dpr);
      const bottom = Math.round((card.bottom - card.radius - oy) * dpr);
      const lineWidth = 0.5 * dpr;
      context.fillStyle = line;
      if (lineWidth >= 1) {
        context.fillRect(width - Math.round(lineWidth), top, Math.round(lineWidth), bottom - top);
      } else {
        // Under 2x the band covers part of the last pixel column.
        context.globalAlpha = lineWidth;
        context.fillRect(width - 1, top, 1, bottom - top);
        context.globalAlpha = 1;
      }
    }
  }

  Birch.on("sidebar.backdrop", (place) => {
    backdropPlace = place;
    paintBackdrop();
  });

  new ResizeObserver(() => { if (grainTile) paintGrain(); }).observe(grain);
  new ResizeObserver(() => paintBackdrop()).observe(backdrop);
  darkMode.addEventListener("change", () => { if (state) applyColours(state.space || {}, state.theme); });

  // ---- address box -------------------------------------------------------------

  function showAddress() {
    if (editing || !state) return;
    const text = typeof state.address.text === "string" ? state.address.text : "";
    input.value = text;
    // What shows at rest (CSS): the same host, cut at the front.
    addressHost.textContent = text;
    addressText.title = text;
  }

  input.addEventListener("focus", () => {
    if (!editing) {
      editing = true;
      input.value = newTabMode || !state ? "" : state.address.full || "";
    }
    input.select();
  });
  input.addEventListener("keydown", (e) => {
    if (e.isComposing || e.keyCode === 229) return; // the input method's key, not ours
    if (e.key === "Enter") {
      e.preventDefault();
      const text = input.value.trim();
      editing = false;
      newTabMode = false;
      Birch.send("address.submit", { text });
      showAddress();
    } else if (e.key === "Escape") {
      e.preventDefault();
      editing = false;
      newTabMode = false;
      showAddress();
      Birch.send("address.cancel", {});
    }
  });
  input.addEventListener("blur", () => {
    if (!editing) return;
    editing = false;
    newTabMode = false;
    showAddress();
    Birch.send("address.blur", {});
    if (!sidebar.matches(":hover")) scheduleHide();
  });

  Birch.on("address.dismiss", () => {
    editing = false;
    newTabMode = false;
    input.blur();
    showAddress();
  });

  Birch.on("address.focus", (msg) => {
    newTabMode = Boolean(msg && msg.newTab);
    editing = true;
    input.value = newTabMode ? "" : String((msg && msg.full) || "");
    input.focus();
    input.select();
  });

  function updateCopyButton(animate) {
    const want = Boolean(pillHovered && canCopy);
    if (want === !copyButton.hidden && !copyAnim) return;
    ++copyGen;
    if (copyAnim) {
      copyAnim.cancel?.();
      copyAnim = null;
    }
    if (!animate || !window.BirchMotion || BirchMotion.reduced()) {
      copyButton.hidden = !want;
      return;
    }
    const gen = copyGen;
    if (want) {
      copyButton.hidden = false;
      copyAnim = BirchMotion.fadeIn(copyButton);
      copyAnim.finished.then(() => {
        if (copyGen === gen) {
          copyAnim?.cancel?.();
          copyAnim = null;
        }
      }, () => {});
    } else {
      if (copyButton.hidden) return;
      copyAnim = BirchMotion.fadeOut(copyButton, () => {
        if (copyGen === gen) {
          copyAnim?.cancel?.();
          copyAnim = null;
          copyButton.hidden = true;
        }
      });
    }
  }

  pill.addEventListener("mouseenter", () => {
    pillHovered = true;
    updateCopyButton(true);
  });
  pill.addEventListener("mouseleave", () => {
    pillHovered = false;
    updateCopyButton(true);
  });
  copyButton.addEventListener("click", (e) => {
    e.stopPropagation();
    Birch.send("tab.copyurl", {});
  });

  Birch.on("clipboard.copy", (msg) => {
    const text = msg && typeof msg.text === "string" ? msg.text : "";
    if (!text || !copyField) return;
    clearTimeout(copyClearTimer);
    const prev = document.activeElement;
    copyField.value = text;
    copyField.focus({ preventScroll: true });
    copyField.select();
    copyField.setSelectionRange(0, text.length);
    Birch.send("clipboard.ready", {});
    copyClearTimer = setTimeout(() => {
      copyField.value = "";
      if (document.activeElement === copyField) copyField.blur();
      if (prev && prev !== copyField && prev !== input &&
          document.contains(prev) && typeof prev.focus === "function") {
        prev.focus({ preventScroll: true });
      }
    }, 200);
  });

  // ---- tabs ----------------------------------------------------------------------

  function rowKey(row) {
    return `${row.kind}:${row.id || ""}:${row.target || ""}`;
  }

  function makeRow(row) {
    const li = document.createElement("li");
    li.dataset.key = rowKey(row);
    if (row.kind === "section") {
      li.className = "section";
      // The Mac draws no section titles: Favorites and Pinned show only while
      // a drag needs a place to drop, Today is a hairline with Clear.
      if (row.id === "today") {
        li.classList.add("divider");
        const line = document.createElement("span");
        line.className = "line";
        line.setAttribute("aria-hidden", "true");
        const clear = document.createElement("button");
        clear.type = "button";
        clear.className = "clear-today";
        clear.textContent = "Clear";
        clear.title = "Close all unpinned tabs";
        clear.addEventListener("click", clearToday);
        li.append(line, clear);
      } else {
        li.textContent = row.title;
      }
      return li;
    }
    if (row.kind === "heading") {
      li.className = "heading-row";
      li.append($("space-heading"));
      return li;
    }
    if (row.kind === "new-tab") {
      li.className = "new-tab-row";
      li.append($("new-tab-template").content.cloneNode(true));
      li.firstElementChild.addEventListener("click", () => Birch.send("tab.new", {}));
      return li;
    }
    const control = document.createElement("button");
    control.type = "button";
    control.className = "row-main";
    if (row.target || row.kind === "folder") {
      const slot = document.createElement("span");
      slot.className = "row-icon";
      slot.setAttribute("aria-hidden", "true");
      control.append(slot);
    }
    const title = document.createElement("span");
    title.className = "title";
    control.append(title);
    li.append(control);
    li.draggable = Boolean(row.id);
    if (row.target) {
      li.className = "tab";
      if (row.kind === "favorite") li.classList.add("favorite");
      li.dataset.target = row.target;
      // A split's row stands for all its panes: it selects the pane used
      // most recently (the app resolves it from the split's own id).
      const rowId = () => (li.dataset.kind === "split" ? li.dataset.item : li.dataset.target);
      li.addEventListener("click", () => {
        Birch.send("tab.select", { id: rowId() });
      });
      if (row.kind === "pinned" || row.kind === "today") {
        li.addEventListener("dblclick", (e) => {
          if (e.target.closest(".close, .rename-input")) return;
          beginRename(li);
        });
      }
      if (row.kind === "pinned" || row.kind === "today" || row.kind === "split") {
        const close = document.createElement("button");
        close.type = "button";
        close.className = "close";
        close.append(BirchIcons.icon("close-sm"));
        close.title = row.kind === "split" ? "Close Split View" : "Close";
        close.setAttribute("aria-label", close.title);
        close.addEventListener("click", (e) => {
          e.stopPropagation();
          if (close._changedAt && performance.now() - close._changedAt <= 350) return;
          const current = li._row || row;
          const id = rowId();
          if (close.dataset.mode === "unload") {
            action("tab.sleep", { id });
          } else if (current.pinned || current.kind === "pinned") {
            action("tab.closeUnpin", { id });
          } else {
            Birch.send("tab.close", { id });
          }
        });
        li.append(close);
      }
    } else if (row.kind === "folder") {
      li.className = "folder";
      li.addEventListener("click", () => action("folder.toggle", { id: row.id }));
      li.addEventListener("dblclick", (e) => {
        if (e.target.closest(".rename-input")) return;
        beginRename(li);
      });
    } else {
      control.disabled = true;
    }
    return li;
  }

  function displayRows(rows) {
    const favorite = { kind: "section", id: "favorites", title: "Favorites", empty: true };
    const pinned = { kind: "section", id: "pinned", title: "Pinned", empty: true };
    const today = { kind: "section", id: "today", title: "Today" };
    const newTab = { kind: "new-tab", id: "new-tab", section: "today" };
    const result = [favorite];
    let section = "favorites";
    for (const row of rows) {
      if (row.kind !== "favorite" && section === "favorites") {
        result.push(pinned);
        section = "pinned";
      }
      if (row.kind === "separator") {
        result.push(today, newTab);
        section = "today";
        continue;
      }
      if (section === "favorites") favorite.empty = false;
      if (section === "pinned") pinned.empty = false;
      result.push({ ...row, section: row.section || section });
    }
    if (section === "favorites") result.push(pinned);
    if (section !== "today") result.push(today, newTab);
    // The space's name sits under the favorites (shared by every space) and
    // above its own pinned tabs, as on the Mac.
    result.splice(result.indexOf(pinned), 0, { kind: "heading", id: "space-heading" });
    today.empty = !result.some((row) => row.section === "today" && row.target);
    return result;
  }

  // Clear: close every unpinned tab in this space (the Mac's clearToday), one
  // tab.close each, the same message as a row's close button.
  function clearToday() {
    let today = false;
    for (const row of state?.rows || []) {
      if (row.kind === "separator") today = true;
      if (today && (row.kind === "today" || row.kind === "split") && row.target) {
        Birch.send("tab.close", { id: row.kind === "split" ? row.id : row.target });
      }
    }
  }

  // The 16 px leading slot: a monogram for a site (an Aureo mark for a bundled
  // page, whose host is empty), a folder or split symbol, or a spinner while
  // the row's page loads. Missing asleep/loading/host fields count as false.
  // Site icons from the app ("icons": PNG data addresses by host; never in a
  // private window). A row without one keeps its monogram.
  const siteIcons = new Map();
  const iconAddress = /^data:image\/png;base64,[A-Za-z0-9+/]+={0,2}$/;
  Birch.on("icons", (msg) => {
    if (!msg || typeof msg !== "object" || state?.space?.private) return;
    if (msg.reset) siteIcons.clear();
    for (const [host, address] of Object.entries(msg.icons || {})) {
      if (typeof address === "string" && address.length <= 90000 && iconAddress.test(address)) {
        siteIcons.set(host, address);
      }
    }
    for (const li of tabsEl.children) if (li._row) updateIcon(li, li._row);
  });

  function updateIcon(li, row) {
    const slot = li.querySelector(".row-icon");
    if (!slot) return;
    li._row = row;
    const loading = row.loading === true;
    const icon = row.host ? siteIcons.get(row.host) || "" : "";
    const sig = [row.kind, row.host, row.host === undefined ? row.title : "", loading, icon.length, icon.slice(-24)].join("|");
    li.classList.toggle("asleep", row.asleep === true);
    li.classList.toggle("loading", loading);
    if (slot.dataset.sig === sig) return;
    slot.dataset.sig = sig;
    slot.replaceChildren();
    if (loading) {
      const spinner = document.createElement("span");
      spinner.className = "spinner";
      slot.append(spinner);
    } else if (row.kind === "folder") {
      slot.append(BirchIcons.icon("folder"));
    } else if (row.kind === "split") {
      slot.append(BirchIcons.icon("split"));
    } else if (row.host === "") {
      slot.append(BirchIcons.icon("birch"));
    } else if (icon) {
      const img = document.createElement("img");
      img.className = "favicon";
      img.alt = "";
      img.draggable = false;
      img.src = icon;
      // A picture the decoder refuses falls back to the monogram.
      img.addEventListener("error", () => img.replaceWith(BirchIcons.monogram(row.host, row.title)), { once: true });
      slot.append(img);
    } else {
      slot.append(BirchIcons.monogram(row.host, row.title));
    }
  }

  function updateCloseButton(li, row, fresh) {
    const close = li.querySelector(".close");
    if (!close) return;
    const isSplit = row.kind === "split";
    const isPinned = Boolean(row.pinned) || row.kind === "pinned";
    const isLoaded = row.loaded === true || (row.loaded === undefined && row.asleep === false);
    const mode = isPinned && isLoaded ? "unload" : "close";
    const prevMode = close.dataset.mode || "";
    if (!fresh && prevMode && prevMode !== mode) {
      close._changedAt = performance.now();
    }
    if (prevMode !== mode) {
      close.dataset.mode = mode;
      close.replaceChildren(BirchIcons.icon(mode === "unload" ? "minimize" : "close-sm"));
    }
    const label = isSplit
      ? (mode === "unload" ? "Unload Split View" : (isPinned ? "Close and Unpin Split View" : "Close Split View"))
      : (mode === "unload" ? "Unload Tab" : (isPinned ? "Close and Unpin" : "Close"));
    close.title = label;
    close.setAttribute("aria-label", label);
  }

  let activeRename = null;
  let renderingRows = false;

  function finishRename(commit, restoreFocus = false) {
    if (!activeRename) return;
    const { li, row, input, wasDraggable } = activeRename;
    activeRename = null;
    const value = input.value;
    li.classList.remove("renaming");
    li.draggable = wasDraggable;
    input.remove();
    updateHoverHold();
    if (commit && li.isConnected) {
      action("item.rename", { id: row.id || row.target, text: value });
    }
    if (restoreFocus && li.isConnected) {
      li.querySelector(".row-main")?.focus({ preventScroll: true });
    }
  }

  function beginRename(li) {
    const row = li?._row;
    if (!row || (row.kind !== "today" && row.kind !== "pinned" && row.kind !== "folder")) return;
    const id = row.id || row.target;
    if (!id) return;
    if (activeRename) {
      if (activeRename.li === li) {
        activeRename.input.focus();
        activeRename.input.select();
        return;
      }
      finishRename(true, false);
    }
    const main = li.querySelector(".row-main");
    if (!main) return;
    const wasDraggable = li.draggable;
    li.classList.add("renaming");
    li.draggable = false;
    const input = document.createElement("input");
    input.type = "text";
    input.className = "rename-input";
    input.spellcheck = false;
    input.autocomplete = "off";
    input.maxLength = 96;
    input.value = String(row.title || "");
    input.setAttribute("aria-label", row.kind === "folder" ? "Rename folder" : "Rename tab");
    main.after(input);
    activeRename = { li, row, input, wasDraggable };
    updateHoverHold();
    input.addEventListener("click", (e) => e.stopPropagation());
    input.addEventListener("dblclick", (e) => e.stopPropagation());
    input.addEventListener("keydown", (e) => {
      if (e.isComposing) return;
      if (e.key === "Enter") {
        e.preventDefault();
        e.stopPropagation();
        finishRename(true, true);
      } else if (e.key === "Escape") {
        e.preventDefault();
        e.stopPropagation();
        finishRename(false, true);
      }
    });
    input.addEventListener("blur", () => {
      if (renderingRows) return;
      finishRename(true, false);
    });
    li.scrollIntoView({ block: "nearest" });
    input.focus();
    input.select();
  }

  window.BirchRowRename = (row) => {
    if (!row) return;
    const li = Array.from(tabsEl.children).find(
      (el) => el.dataset.kind === row.kind &&
        (el.dataset.item || "") === (row.id || "") &&
        (el.dataset.target || "") === (row.target || "") &&
        !el.classList.contains("leaving")
    );
    if (li) beginRename(li);
  };

  Birch.on("row.rename", (msg) => {
    const id = msg && typeof msg.id === "string" ? msg.id : "";
    if (!id) return;
    const li = Array.from(tabsEl.children).find(
      (el) => (el.dataset.item || "") === id && !el.classList.contains("leaving")
    );
    if (li) beginRename(li);
  });

  function renderRows(rows, selected) {
    renderingRows = true;
    try {
    const shown = displayRows(rows);
    const existing = new Map();
    for (const li of tabsEl.children) {
      if (!li.classList.contains("leaving")) existing.set(li.dataset.key, li);
    }
    // Rows added, removed or moved: the others glide to their new places. A
    // title or an icon changing moves nothing, so nothing is measured then.
    const current = [...existing.values()];
    const moves = current.length !== shown.length || shown.some((row, i) =>
      current[i].dataset.key !== rowKey(row) ||
      current[i].classList.contains("empty-section") !== Boolean(row.empty));
    const motion = state && moves && !spaceDirection ? BirchMotion.rows(tabsEl) : null;
    // Favorites: icon tiles, as many columns as there are, up to four.
    const favorites = rows.filter((row) => row.kind === "favorite").length;
    tabsEl.style.setProperty("--cols", String(Math.max(1, Math.min(4, favorites))));
    const keep = new Set();
    let before = tabsEl.firstChild;
    for (const row of shown) {
      const key = rowKey(row);
      let li = existing.get(key);
      const fresh = !li;
      if (fresh) li = makeRow(row);
      keep.add(key);
      li.dataset.item = row.id || "";
      li.dataset.kind = row.kind;
      li.dataset.destination = row.parent || row.section || row.id;
      li.dataset.index = String(row.index ?? 0);
      li.dataset.section = row.section || "";
      li.classList.toggle("empty-section", Boolean(row.empty));
      const title = li.querySelector(".title");
      if (title) {
        const text = String(row.title || "");
        title.textContent = text;
        li.title = text;
        if (row.kind === "favorite") li.setAttribute("aria-label", text);
      }
      updateIcon(li, row);
      updateCloseButton(li, row, fresh);
      if (row.kind === "folder") {
        li.querySelector("button").setAttribute("aria-expanded", String(Boolean(row.expanded)));
        li.classList.toggle("expanded", Boolean(row.expanded));
      }
      // A split row is selected while any of its panes is.
      const onRow = Boolean(row.target) &&
        (row.target === selected || (Array.isArray(row.panes) && row.panes.includes(selected)));
      if (row.target) {
        li.querySelector("button").setAttribute("aria-current", onRow ? "page" : "false");
      }
      li.style.setProperty("--depth", String(Math.max(0, Math.min(8, row.depth | 0))));
      li.classList.toggle("selected", onRow);
      li.classList.toggle("split", row.kind === "split");
      while (before && before.classList && before.classList.contains("leaving")) {
        before = before.nextSibling;
      }
      if (li !== before) tabsEl.insertBefore(li, before);
      else before = before.nextSibling;
      if (fresh && state && !spaceDirection) {
        BirchMotion.release(BirchMotion.enter(li, BirchMotion.timings.row, "out"), li);
      }
    }
    for (const [key, li] of existing) {
      if (keep.has(key)) continue;
      if (activeRename && activeRename.li === li) {
        finishRename(false, false);
      }
      if (!motion) {
        li.remove();
        continue;
      }
      li.classList.add("leaving");
      motion.leave(li);
    }
    motion?.play();
    if (activeRename && activeRename.li.isConnected && document.activeElement !== activeRename.input) {
      activeRename.input.focus();
    }
    } finally {
      renderingRows = false;
    }
  }

  // ---- spaces, folders and dragging ----------------------------------------------

  function renderSpaces(spaces, currentSpace, isPrivate) {
    const existing = new Map(Array.from(spacesEl.children, (button) => [button.dataset.space, button]));
    for (const [index, space] of spaces.entries()) {
      let button = existing.get(space.id);
      if (!button) {
        button = document.createElement("button");
        button.className = "icon motion-glide";
        button.dataset.space = space.id;
        button.addEventListener("click", () => selectSpace(button.dataset.space));
        button.addEventListener("contextmenu", (event) => {
          const space = spaceById(button.dataset.space);
          if (!space) return;
          event.preventDefault();
          BirchSidebarMenu.openAt(event.clientX, event.clientY, spaceOptions(space), button);
        });
      }
      existing.delete(space.id);
      button.draggable = !isPrivate;
      button.dataset.index = String(index);
      if (space.icon) {
        button.textContent = space.icon;
      } else if (!button.querySelector(".ic")) {
        button.replaceChildren(BirchIcons.icon("birch"));
      }
      button.title = space.name;
      button.setAttribute("aria-label", space.name);
      button.setAttribute("aria-pressed", String(space.id === currentSpace));
      if (button !== spacesEl.children[index]) spacesEl.insertBefore(button, spacesEl.children[index] || null);
    }
    for (const button of existing.values()) button.remove();
    if (state?.currentSpace !== currentSpace) {
      spacesEl.querySelector('[aria-pressed="true"]')?.scrollIntoView({ block: "nearest", inline: "nearest" });
    }
  }

  function selectSpace(id) {
    if (!state || id === state.currentSpace) return;
    const spaces = state.spaces || [];
    const index = spaces.findIndex((space) => space.id === id);
    const previous = spaces.findIndex((space) => space.id === state.currentSpace);
    if (index < 0) return;
    spaceDirection = Math.sign(index - previous);
    action("space.select", { id });
  }

  spaceScroll.addEventListener("wheel", (event) => {
    if (event.ctrlKey) return;
    event.preventDefault();
    const delta = event.deltaX || event.deltaY;
    const unit = event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? spaceScroll.clientWidth : 1;
    spaceScroll.scrollLeft += delta * unit;
  }, { passive: false });

  // Chromium reports pixel deltas, without the Mac's gesture/momentum phases.
  // Track the stream until it goes quiet. Small swipes return to this space.
  let swipeDelta = 0;
  let swipeOffset = 0;
  let swipeReset = 0;
  let swipeReturn;

  function finishSwipe() {
    swipeReset = 0;
    const current = state?.spaces?.findIndex((space) => space.id === state.currentSpace) ?? -1;
    const destination = state?.spaces?.[current + Math.sign(swipeDelta)];
    const commit = destination && Math.abs(swipeDelta) >= 58;
    swipeDelta = 0;
    if (commit) {
      selectSpace(destination.id);
      return;
    }
    const from = swipeOffset;
    swipeOffset = 0;
    if (!from) {
      tabsEl.style.removeProperty("--swipe-offset");
      return;
    }
    // Back to this space: the rows settle home (a transition on their
    // `translate`, which the finger set directly while it moved).
    tabsEl.classList.add("swipe-return");
    tabsEl.style.removeProperty("--swipe-offset");
    clearTimeout(swipeReturn);
    swipeReturn = setTimeout(() => tabsEl.classList.remove("swipe-return"), BirchMotion.timings.swipeReturn);
  }

  tabsEl.addEventListener("wheel", (event) => {
    if ((state?.spaces?.length || 0) < 2 || drag || event.deltaMode !== 0 || event.ctrlKey || event.shiftKey) return;
    if (!swipeReset && Math.abs(event.deltaX) <= Math.abs(event.deltaY) * 1.4) return;
    event.preventDefault();
    clearTimeout(swipeReturn);
    tabsEl.classList.remove("swipe-return");
    clearTimeout(swipeReset);
    swipeReset = setTimeout(finishSwipe, 150);
    swipeDelta = clamp(swipeDelta + event.deltaX, -tabsEl.clientWidth, tabsEl.clientWidth);
    if (BirchMotion.reduced()) return;
    const current = state.spaces.findIndex((space) => space.id === state.currentSpace);
    const neighbor = state.spaces[current + Math.sign(swipeDelta)];
    swipeOffset = -swipeDelta * (neighbor ? 0.55 : 0.15);
    tabsEl.style.setProperty("--swipe-offset", `${swipeOffset}px`);
  }, { passive: false });

  const appendPosition = 1000000; // Native moves clamp a final index to the destination length.
  const bottom = sidebar.querySelector("footer");

  function clearDropIndicator() {
    if (!dropIndicator) return;
    dropIndicator.element.classList.remove(dropIndicator.className);
    dropIndicator = null;
  }

  function endDrag() {
    drag?.element.classList.remove("drag-source");
    drag = null;
    tabsEl.classList.remove("dragging-item");
    updateHoverHold();
    clearDropIndicator();
    if (!pointerInside) scheduleHide();
  }

  sidebar.addEventListener("dragstart", (event) => {
    const element = event.target.closest("[draggable='true']");
    if (!element || !state || state.space?.private) return;
    const { item, space } = element.dataset;
    if (!item && !space) return;
    drag = { element, item, space };
    tabsEl.classList.toggle("dragging-item", Boolean(item));
    updateHoverHold();
    event.dataTransfer.effectAllowed = "move";
    event.dataTransfer.setData("application/x-birch-sidebar", "move");
    element.classList.add("drag-source");
  });

  function dropAt(event) {
    const icon = event.target.closest("#spaces button");
    if (drag.space) {
      if (!icon || icon === drag.element) return null;
      const rect = icon.getBoundingClientRect();
      const after = event.clientX > rect.left + rect.width / 2;
      const boundary = Number(icon.dataset.index) + Number(after);
      const index = boundary - Number(Number(drag.element.dataset.index) < boundary);
      return { element: icon, className: after ? "drop-after" : "drop-before", name: "space.move", fields: { id: drag.space, index } };
    }
    const source = drag.element.dataset;
    const row = event.target.closest("#tabs li:not(.leaving)");
    const space = icon?.dataset.space || state.currentSpace;
    const fields = { id: drag.item, extra: space, index: 0 };
    let element = row;
    let className = "drop-inside";
    if (icon && space !== state.currentSpace) {
      fields.target = source.section === "today" ? "today" : "pinned";
      fields.index = appendPosition;
      element = icon;
    } else if (bottom.contains(event.target) && !icon) {
      fields.target = "today";
      fields.index = appendPosition;
      element = bottom;
    } else if (row && row !== drag.element) {
      const rect = row.getBoundingClientRect();
      const data = row.dataset;
      const fraction = data.kind === "favorite"
        ? (event.clientX - rect.left) / rect.width
        : (event.clientY - rect.top) / rect.height;
      const inFolder = data.kind === "folder" && fraction >= 0.28 && fraction <= 0.72;
      if (inFolder) {
        fields.target = data.item;
        fields.index = appendPosition;
      } else {
        fields.target = data.destination;
        if (data.kind !== "section" && data.kind !== "new-tab") {
          const after = fraction > 0.5;
          const boundary = Number(data.index) + Number(after);
          fields.index = boundary - Number(source.destination === fields.target && Number(source.index) < boundary);
          className = after ? "drop-after" : "drop-before";
        }
      }
    } else {
      return null;
    }
    if (source.kind === "folder" && ["favorites", "today"].includes(fields.target)) return null;
    if (source.kind === "split" && fields.target === "favorites") return null;
    return { element, className, name: "item.move", fields };
  }

  sidebar.addEventListener("dragover", (event) => {
    if (!drag) return;
    const drop = dropAt(event);
    if (!drop || drop.element !== dropIndicator?.element || drop.className !== dropIndicator?.className) clearDropIndicator();
    if (!drop) return;
    event.preventDefault();
    event.dataTransfer.dropEffect = "move";
    if (!dropIndicator) {
      dropIndicator = drop;
      drop.element.classList.add(drop.className);
    }
  });
  sidebar.addEventListener("drop", (event) => {
    if (!drag) return;
    const drop = dropAt(event);
    endDrag();
    if (!drop) return;
    event.preventDefault();
    action(drop.name, drop.fields);
  });
  sidebar.addEventListener("dragleave", (event) => {
    if (!sidebar.contains(event.relatedTarget)) clearDropIndicator();
  });
  document.addEventListener("dragend", endDrag);

  // ---- editors and sidebar visibility --------------------------------------------

  const spaceEditor = $("space-editor");
  const folderEditor = $("folder-editor");
  const deleteSpaceDialog = $("delete-space");
  const editors = [...document.querySelectorAll("dialog")];
  const colorInputs = [$("color-1"), $("color-2"), $("color-3")];
  const iconWell = $("icon-well");
  const wheel = $("color-wheel");
  const Look = window.BirchThemeLook;
  let editingSpace = "";
  let pendingCustomize = "";
  let deletingSpace = "";
  let folderSpace = "";
  // What the editor shows and sends: the Space's name, icon and theme.
  let draft = null;

  // Palette values match core::Theme::Presets (the Mac's Theme.presets).
  const presets = [
    ["Lavender and sky", ["#8978F9", "#6CBAD9"], 315, 0.8],
    ["Mint", ["#34E895"], 300, 0.8],
    ["Orange", ["#FE6F3E"], 320, 0.8],
    ["Coral", ["#F1535A"], 320, 0.8, 0.65],
    ["Sky", ["#6CBAD9"], 300, 0.85],
    ["Lime and lavender", ["#E8F978", "#8978F9"], 315, 0.85],
    ["Gold and blue", ["#F8D558", "#658AFA"], 315, 0.85],
    ["Olive", ["#DEDA31"], 300, 0.78],
    ["Midnight", ["#2B3A67", "#51407A"], 315, 0.95],
    ["Pearl", ["#F2EAE4", "#E2F1F1"], 315, 1],
  ];
  // The Mac editor's icon list (ThemeEditor.emojis), named from the catalog.
  const catalog = window.BirchEmojiCatalog || [];
  // Bare and fully qualified spellings both find the catalog's own (fully
  // qualified) form, which every emoji font draws in colour.
  const emojiForms = new Map();
  for (const [, emoji, name] of catalog) {
    const bare = emoji.replace(/\ufe0f/g, "");
    emojiForms.set(emoji, [emoji, name]);
    if (!emojiForms.has(bare)) emojiForms.set(bare, [emoji, name]);
  }
  const suggestedEmoji = Array.from((
    "🏠💼🎓📚🩺🧬🧪💊🏥🧠❤️🦷🔬📖✏️📝🗂📁📌📅⏰💡🔍⚙️🛠💻🖥⌨️📱🎧🎵🎬🎮📷🎨✈️🚗🗺🌍🏝⛰🏃🏋️⚽️🏀🎾🍎☕️" +
    "🍕🛒💰💳📈🏦🧾✉️💬📣🔒🔑⭐️✨🔥🌙☀️🌈⚡️🌊🌱🌸🍀🐶🐱🦊🐼🦉🐙😀😎🤓🥳🤔😴👋👍🙌💪🧘🎉🎁🏆🚀🧭🧳🔔🧩♻️🟥🟧🟨🟩🟦🟪⚫️⚪️")
      .matchAll(/\p{Extended_Pictographic}(?:\ufe0f|\u200d\p{Extended_Pictographic})*\ufe0f?/gu),
    ([emoji]) => emojiForms.get(emoji) || emojiForms.get(emoji.replace(/\ufe0f/g, "")) || [emoji, emoji]);

  for (const group of spaceEditor.querySelectorAll("[data-columns]")) {
    group.addEventListener("focusin", (event) => {
      for (const button of group.children) button.tabIndex = button === event.target ? 0 : -1;
    });
    group.addEventListener("keydown", (event) => {
      const columns = Number(group.dataset.columns);
      const step = { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -columns, ArrowDown: columns }[event.key];
      if (!step) return;
      const buttons = Array.from(group.children);
      event.preventDefault();
      buttons[clamp(buttons.indexOf(event.target) + step, 0, buttons.length - 1)]?.focus();
    });
  }

  function addChoices(group, choices, label, pick) {
    const first = !group.firstElementChild;
    const buttons = choices.map((choice) => {
      const button = document.createElement("button");
      button.type = "button";
      button.tabIndex = -1;
      button.setAttribute("aria-label", label(choice));
      button.title = label(choice);
      button.addEventListener("click", () => pick(choice));
      group.append(button);
      return button;
    });
    if (first && buttons.length) buttons[0].tabIndex = 0;
    return buttons;
  }

  // ---- live changes ----
  // Every change applies at once, as on the Mac: one space.edit at most every
  // 80 ms while a control moves, and a last one when it settles.
  let commitTimer = 0;
  let commitDue = false;
  let lastCommit = 0;
  function commit(now = false) {
    if (!draft || !editingSpace) return;
    commitDue = true;
    const wait = now ? 0 : Math.max(0, 80 - (performance.now() - lastCommit));
    clearTimeout(commitTimer);
    commitTimer = setTimeout(() => {
      if (!commitDue || !draft) return;
      commitDue = false;
      lastCommit = performance.now();
      const space = state?.spaces?.find((candidate) => candidate.id === editingSpace);
      const text = draft.name.trim() || space?.name || "Space";
      action("space.edit", { id: editingSpace, text, extra: JSON.stringify({
        icon: draft.icon,
        colors: draft.colors,
        angle: draft.angle,
        intensity: draft.intensity,
        brightness: draft.brightness,
        grain: draft.grain,
      }) });
    }, wait);
  }

  // ---- icon ----
  function chooseEmoji([emoji]) {
    draft.icon = emoji;
    showIcon();
    commit(true);
  }
  function showIcon() {
    iconWell.textContent = draft?.icon || "";
    if (!draft?.icon) iconWell.append(BirchIcons.icon("birch"));
    for (const button of spaceEditor.querySelectorAll(".emoji-choices button")) {
      button.setAttribute("aria-pressed", String(button.textContent === draft?.icon));
    }
  }
  function renderEmojiChoices(group, choices, pick) {
    const buttons = addChoices(group, choices, ([, name]) => name, pick);
    buttons.forEach((button, index) => { button.textContent = choices[index][0]; });
    showIcon();
    return buttons;
  }
  renderEmojiChoices($("space-emoji-choices"), suggestedEmoji, chooseEmoji);

  const emojiBrowser = $("emoji-browser");
  const allEmoji = $("all-emoji");
  const emojiSearch = $("emoji-search");
  const emojiGroup = $("emoji-group");
  const emojiResults = $("emoji-results");
  for (const group of ["", ...new Set(catalog.map(([group]) => group))]) {
    emojiGroup.add(new Option(group || "All categories", group));
  }
  const emojiPageSize = 72;
  let matches = [];
  function showMoreEmoji(focus = false) {
    const start = emojiResults.childElementCount;
    const buttons = renderEmojiChoices(emojiResults, matches.slice(start, start + emojiPageSize),
      (choice) => {
        chooseEmoji(choice);
        setEmojiBrowser(false);
        allEmoji.focus();
      });
    $("emoji-more").hidden = emojiResults.childElementCount >= matches.length;
    if (focus) buttons[0]?.focus();
  }
  function filterEmoji() {
    emojiResults.replaceChildren();
    const terms = emojiSearch.value.toLowerCase().match(/[\p{L}\p{N}]+/gu) || [];
    matches = catalog.filter(([group, , name]) => {
      if (emojiGroup.value && group !== emojiGroup.value) return false;
      if (!terms.length) return true;
      const words = (name + " " + group).toLowerCase().match(/[\p{L}\p{N}]+/gu) || [];
      return terms.every((term) => words.some((word) => word.startsWith(term)));
    }).map(([, emoji, name]) => [emoji, name]);
    $("emoji-empty").hidden = matches.length !== 0;
    showMoreEmoji();
  }
  function setEmojiBrowser(open) {
    if (open) emojiBrowser.hidden = false;
    else BirchMotion.hide(emojiBrowser);
    allEmoji.setAttribute("aria-expanded", String(open));
    iconWell.setAttribute("aria-expanded", String(open));
    if (open) {
      filterEmoji();
      BirchMotion.release(BirchMotion.enter(emojiBrowser), emojiBrowser);
      emojiSearch.focus();
    }
  }
  allEmoji.addEventListener("click", () => setEmojiBrowser(emojiBrowser.hidden));
  iconWell.addEventListener("click", () => setEmojiBrowser(emojiBrowser.hidden));
  emojiSearch.addEventListener("input", filterEmoji);
  emojiGroup.addEventListener("change", filterEmoji);
  $("emoji-more").addEventListener("click", () => showMoreEmoji(true));
  $("space-name").addEventListener("input", () => {
    if (!draft) return;
    draft.name = $("space-name").value;
    if (draft.name.trim()) commit();
  });

  // ---- presets: swatches drawn in the soft palette spaces use ----
  const presetButtons = addChoices($("space-presets"), presets, ([name]) => name,
    ([, colors, angle, intensity, grain = 0.35]) => {
      // A preset keeps the Space's brightness, as on the Mac.
      Object.assign(draft, { colors: colors.map((c) => c.toLowerCase()), angle, intensity, grain });
      fillThemeControls();
      commit(true);
    });
  function paintPresets() {
    const dark = darkMode.matches;
    presetButtons.forEach((button, index) => {
      const [, colors, angle, intensity] = presets[index];
      button.style.setProperty("--swatch", Look.gradient({ colors, angle, intensity, brightness: draft?.brightness ?? 0 }, dark));
    });
  }
  paintPresets();

  // ---- the colour wheel (ThemeLook.swift ColorWheel) ----
  const wheelSize = 136;
  const wheelRadius = wheelSize / 2 - 6;
  let wheelImage = null;
  let wheelImageBrightness = -1;
  let wheelDrag = null;   // { index, lastHue, dx, dy }
  function paintWheelImage() {
    const ratio = Math.max(1, Math.round(window.devicePixelRatio || 1));
    const brightness = draft?.brightness ?? 0;
    if (wheelImage && wheelImageBrightness === brightness && wheelImage.width === wheelSize * ratio) return;
    const px = Math.round(wheelRadius * 2 * ratio);
    const canvas = document.createElement("canvas");
    canvas.width = px;
    canvas.height = px;
    const ctx = canvas.getContext("2d");
    const data = ctx.createImageData(px, px);
    const r = px / 2;
    for (let j = 0; j < px; j++) {
      for (let i = 0; i < px; i++) {
        const dx = i + 0.5 - r, dy = r - (j + 0.5);
        const d = Math.hypot(dx, dy);
        if (d > r + 1) continue;
        let h = Math.atan2(dy, dx) / (2 * Math.PI);
        if (h < 0) h += 1;
        const raw = Look.hsvToRgb(h, Math.min(1, d / r), 1);
        const [cr, cg, cb] = Look.fromLab(Look.softLab(raw, 1, false, brightness));
        const edge = Math.max(0, Math.min(1, r + 0.5 - d));
        const k = (i + j * px) * 4;
        data.data[k] = cr; data.data[k + 1] = cg; data.data[k + 2] = cb;
        data.data[k + 3] = Math.round(255 * edge);
      }
    }
    ctx.putImageData(data, 0, 0);
    wheelImage = canvas;
    wheelImageBrightness = brightness;
  }
  function dotPoint(hex) {
    const { h, s } = Look.hexToHsv(hex);
    const angle = h * 2 * Math.PI;
    return { x: wheelSize / 2 + Math.cos(angle) * s * wheelRadius, y: wheelSize / 2 - Math.sin(angle) * s * wheelRadius };
  }
  function drawWheel() {
    if (!draft) return;
    paintWheelImage();
    const ratio = Math.max(1, Math.round(window.devicePixelRatio || 1));
    if (wheel.width !== wheelSize * ratio) {
      wheel.width = wheelSize * ratio;
      wheel.height = wheelSize * ratio;
    }
    const ctx = wheel.getContext("2d");
    ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
    ctx.clearRect(0, 0, wheelSize, wheelSize);
    ctx.drawImage(wheelImage, 6, 6, wheelRadius * 2, wheelRadius * 2);
    const style = getComputedStyle(wheel);
    ctx.strokeStyle = style.getPropertyValue("--wheel-rim");
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.arc(wheelSize / 2, wheelSize / 2, wheelRadius - 0.5, 0, 2 * Math.PI);
    ctx.stroke();
    const points = draft.colors.map(dotPoint);
    if (points.length > 1) {
      // Lines from the first dot to the others, as Arc draws its harmony.
      ctx.strokeStyle = style.getPropertyValue("--wheel-line");
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      for (const p of points.slice(1)) { ctx.moveTo(points[0].x, points[0].y); ctx.lineTo(p.x, p.y); }
      ctx.stroke();
    }
    for (let i = points.length - 1; i >= 0; i--) {
      const size = i === 0 ? 20 : 15;
      const p = points[i];
      ctx.save();
      ctx.shadowColor = style.getPropertyValue("--wheel-shadow");
      ctx.shadowBlur = 3;
      ctx.shadowOffsetY = 1;
      ctx.fillStyle = style.getPropertyValue("--wheel-knob");
      ctx.beginPath();
      ctx.arc(p.x, p.y, size / 2, 0, 2 * Math.PI);
      ctx.fill();
      ctx.restore();
      const [r, g, b] = Look.soften(draft.colors[i], 1, false, draft.brightness);
      ctx.fillStyle = `rgb(${r}, ${g}, ${b})`;
      ctx.beginPath();
      ctx.arc(p.x, p.y, size / 2 - 2.5, 0, 2 * Math.PI);
      ctx.fill();
    }
    // The slider is the first colour's hue, in degrees round the wheel.
    const first = Look.hexToHsv(draft.colors[0]);
    wheel.setAttribute("aria-valuenow", String(Math.round(first.h * 360) % 360));
    wheel.setAttribute("aria-valuetext", draft.colors.map(colourName).join(", "));
  }
  // A colour in words, for a screen reader: "Pale blue", "Dark orange", "Grey".
  const HUES = [[15, "red"], [45, "orange"], [70, "yellow"], [165, "green"], [195, "cyan"], [255, "blue"],
    [290, "purple"], [345, "pink"], [361, "red"]];
  function colourName(hex) {
    const { h, s, v } = Look.hexToHsv(hex);
    let name;
    if (v < 0.12) name = "black";
    else if (s < 0.08) name = v > 0.92 ? "white" : v < 0.4 ? "dark grey" : "grey";
    else {
      const hue = HUES.find(([end]) => h * 360 < end)[1];
      name = (v < 0.5 ? "dark " : s < 0.4 ? "pale " : s > 0.8 && v > 0.8 ? "vivid " : "") + hue;
    }
    return name[0].toUpperCase() + name.slice(1);
  }
  function wheelPoint(event) {
    const box = wheel.getBoundingClientRect();
    return { x: (event.clientX - box.left) * (wheelSize / box.width), y: (event.clientY - box.top) * (wheelSize / box.height) };
  }
  // Drag dot `index` to hue/saturation at p. The first dot turns the others
  // with it; a dot keeps its colour's brightness.
  function moveDot(index, p) {
    const dx = p.x - wheelSize / 2, dy = wheelSize / 2 - p.y;
    let h = Math.atan2(dy, dx) / (2 * Math.PI);
    if (h < 0) h += 1;
    const s = Math.min(1, Math.hypot(dx, dy) / wheelRadius);
    const keep = Look.hexToHsv(draft.colors[index]).v;
    const next = draft.colors.slice();
    next[index] = Look.hsvToHex(h, s, Math.max(keep, 0.05));
    if (index === 0) {
      const delta = h - wheelDrag.lastHue;
      for (let k = 1; k < next.length; k++) {
        const o = Look.hexToHsv(draft.colors[k]);
        next[k] = Look.hsvToHex(((o.h + delta) % 1 + 1) % 1, o.s, o.v);
      }
    }
    wheelDrag.lastHue = h;
    draft.colors = next;
    showWells();
    drawWheel();
    commit();
  }
  wheel.addEventListener("pointerdown", (event) => {
    if (!draft || event.button !== 0) return;
    const p = wheelPoint(event);
    const hits = draft.colors.map((c, i) => { const q = dotPoint(c); return [i, Math.hypot(q.x - p.x, q.y - p.y)]; })
      .filter(([, d]) => d <= 12).sort((x, y) => x[1] - y[1]);
    const index = hits.length ? hits[0][0] : 0;
    const dot = dotPoint(draft.colors[index]);
    wheelDrag = { index, lastHue: Look.hexToHsv(draft.colors[index]).h,
      dx: hits.length ? dot.x - p.x : 0, dy: hits.length ? dot.y - p.y : 0 };
    wheel.setPointerCapture(event.pointerId);
    if (!hits.length) moveDot(0, p);
  });
  wheel.addEventListener("pointermove", (event) => {
    if (!wheelDrag) return;
    const p = wheelPoint(event);
    moveDot(wheelDrag.index, { x: p.x + wheelDrag.dx, y: p.y + wheelDrag.dy });
  });
  const endWheelDrag = () => { if (wheelDrag) { wheelDrag = null; commit(true); } };
  wheel.addEventListener("pointerup", endWheelDrag);
  wheel.addEventListener("pointercancel", endWheelDrag);
  wheel.addEventListener("keydown", (event) => {
    const turn = { ArrowLeft: -1 / 72, ArrowDown: -1 / 72, ArrowRight: 1 / 72, ArrowUp: 1 / 72 }[event.key];
    if (!draft || !turn) return;
    event.preventDefault();
    draft.colors = draft.colors.map((c) => {
      const o = Look.hexToHsv(c);
      return Look.hsvToHex(((o.h + turn) % 1 + 1) % 1, o.s, o.v);
    });
    showWells();
    drawWheel();
    commit();
  });
  darkMode.addEventListener("change", () => { if (spaceEditor.open) paintPresets(); });

  // ---- colour wells and the number of colours ----
  function showWells() {
    colorInputs.forEach((input, index) => {
      input.hidden = index >= draft.colors.length;
      if (index < draft.colors.length) input.value = draft.colors[index];
    });
    $("color-add").disabled = draft.colors.length >= 3;
    $("color-remove").disabled = draft.colors.length <= 1;
  }
  colorInputs.forEach((input, index) => {
    input.addEventListener("input", () => {
      if (!draft || index >= draft.colors.length) return;
      draft.colors[index] = input.value;
      drawWheel();
      commit();
    });
  });
  // A new colour starts opposite the first (a second) or a third of the way
  // round (a third), with the first's vividness and brightness.
  $("color-add").addEventListener("click", () => {
    if (!draft || draft.colors.length >= 3) return;
    const first = Look.hexToHsv(draft.colors[0] || "#7c9cff");
    const turn = draft.colors.length === 1 ? 0.5 : 1 / 3;
    draft.colors.push(Look.hsvToHex((first.h + turn) % 1, Math.max(first.s, 0.25), first.v));
    showWells();
    drawWheel();
    commit(true);
  });
  $("color-remove").addEventListener("click", () => {
    if (!draft || draft.colors.length <= 1) return;
    draft.colors.pop();
    showWells();
    drawWheel();
    commit(true);
  });

  // ---- sliders ----
  for (const [id, key] of [["space-angle", "angle"], ["space-intensity", "intensity"],
                           ["space-brightness", "brightness"], ["space-grain", "grain"]]) {
    $(id).addEventListener("input", () => {
      if (!draft) return;
      draft[key] = $(id).valueAsNumber;
      if (key === "brightness") { paintPresets(); drawWheel(); }
      commit();
    });
    $(id).addEventListener("change", () => commit(true));
  }

  function fillThemeControls() {
    showWells();
    $("space-angle").value = String(((draft.angle % 360) + 360) % 360);
    $("space-intensity").value = String(draft.intensity);
    $("space-brightness").value = String(draft.brightness);
    $("space-grain").value = String(draft.grain);
    paintPresets();
    drawWheel();
  }

  function spaceById(id) {
    return state?.spaces?.find((candidate) => candidate.id === id);
  }

  function openSpaceEditor(focusName = false) {
    const space = spaceById(state?.currentSpace);
    if (!space || state.space?.private || spaceEditor.open) return;
    const theme = state.theme || {};
    editingSpace = space.id;
    const colors = (theme.colors || []).filter((c) => Look.hexRgb(c)).slice(0, 3);
    draft = {
      name: space.name,
      icon: space.icon || "",
      colors: colors.length ? colors.map((c) => c.toLowerCase()) : ["#8978f9", "#6cbad9"],
      angle: theme.angle ?? 315,
      intensity: theme.intensity ?? 0.8,
      brightness: theme.brightness ?? 0,
      grain: theme.grain ?? 0.35,
    };
    $("space-name").value = space.name;
    setEmojiBrowser(false);
    emojiSearch.value = "";
    emojiGroup.value = "";
    showIcon();
    fillThemeControls();
    spaceEditor.showModal();
    if (focusName) {
      $("space-name").focus();
      $("space-name").select();
    }
    BirchMotion.release(BirchMotion.enter(spaceEditor), spaceEditor);
  }

  // Done: the changes are already applied; send any that are still waiting.
  function saveSpace() {
    if (commitDue) commit(true);
    spaceEditor.close();
  }
  spaceEditor.addEventListener("close", () => {
    if (commitDue) commit(true);
  });

  function saveFolder() {
    const text = $("folder-name").value.trim();
    if (!text) {
      $("folder-name").focus();
      return;
    }
    action("folder.create", { id: folderSpace, text });
    folderEditor.close();
  }

  function requestMode(mode) {
    if (!state || state.sidebarMode === mode || pendingMode === mode) return;
    pendingMode = mode;
    action("sidebar.mode", { text: mode });
  }

  const sidebarViewport = document.documentElement;
  let pointerInside = sidebarViewport.matches(":hover");
  let overMoveArea = false;

  let leavingSidebar;
  const slide = { compositor: false, anim: null, hiding: false };  // see "sidebar.slide"
  function cancelHide() {
    clearTimeout(hideTimer);
    leavingSidebar?.cancel?.();
    leavingSidebar = null;
  }

  // Something open in a floating sidebar keeps it out: a dialog, a drag, a
  // menu, a name being typed, the Clear Browsing Data card.
  function heldOut() {
    return Boolean(drag) || menu.open || !$("row-menu").hidden || !$("clear-card").hidden ||
      Boolean(tabsEl.querySelector("li.renaming")) || editors.some((editor) => editor.open);
  }

  function scheduleHide() {
    cancelHide();
    if(state?.settings?.nativeHover) return;
    if (state?.sidebarMode !== "peeking" || heldOut()) return;
    const delay = clamp(state.settings?.sidebarHideDelay ?? 0.12, 0, 3) * 1000;
    hideTimer = setTimeout(() => {
      if (pointerInside || heldOut()) return;
      // The app slides the view away itself (its width animates), then hides it.
      requestMode("hidden");
    }, delay);
  }

  function applyMode(next) {
    const mode = next.sidebarMode || "pinned";
    const hidden = mode === "hidden";
    if (mode === pendingMode || mode !== state?.sidebarMode) pendingMode = "";
    if (mode !== state?.sidebarMode) cancelHide();
    if (state?.sidebarMode === "peeking" && mode === "hidden") hiddenAt = performance.now();
    if (mode !== "peeking") endSlide();
    document.body.dataset.mode = mode;
    document.documentElement.style.setProperty("--sidebar-w", `${clamp(next.settings?.sidebarWidth ?? 250, 190, 420)}px`);
    sidebar.inert = hidden;
    const title = mode === "peeking" ? "Pin Sidebar (Ctrl+S)" : "Enable Sidebar Auto-hide (Ctrl+S)";
    $("sidebar-mode").title = title;
    $("sidebar-mode").setAttribute("aria-label", title);
    // Revealing: the app widens the view natively, so the panel needs no CSS slide.
  }

  function customizeSpace(id) {
    if (id === state?.currentSpace) {
      openSpaceEditor();
    } else {
      pendingCustomize = id;
      selectSpace(id);
    }
  }

  function confirmSpaceDeletion(id) {
    const space = spaceById(id);
    if (!space || state.spaces.length <= 1 || state.space?.private) return;
    deletingSpace = id;
    const count = space.tabCount;
    $("delete-space-title").textContent = `Delete “${space.name}”?`;
    $("delete-space-info").textContent = count === 0 ? "This space has no tabs." :
      `Its ${count} tab${count === 1 ? "" : "s"} and folders will be removed. This can’t be undone.`;
    deleteSpaceDialog.showModal();
    BirchMotion.release(BirchMotion.enter(deleteSpaceDialog), deleteSpaceDialog);
  }

  const separator = { type: "separator" };
  const newTab = { label: "New Tab", run: () => Birch.send("tab.new", {}) };
  const newFolder = { label: "New Folder", run: () => action("folder.create") };
  const newSpace = { label: "New Space", run: () => action("space.create") };
  const customize = (id) => ({ label: "Customize Space…", run: () => customizeSpace(id) });

  function spaceOptions(space) {
    const { id } = space;
    const sleep = {
      label: "Put Tabs in This Space to Sleep",
      disabled: !space.hasLiveTabs,
      run: () => action("space.sleep", { id }),
    };
    if (state.space?.private) return [sleep];
    return [
      customize(id),
      separator,
      {
        label: "Keep Separate Logins",
        checked: Boolean(space.separateLogins),
        run: () => action("space.logins", { id, value: space.separateLogins ? 0 : 1 }),
      },
      sleep,
      separator,
      {
        label: "Delete Space…",
        disabled: state.spaces.length <= 1,
        run: () => confirmSpaceDeletion(id),
      },
    ];
  }

  $("space-title").addEventListener("click", (event) => {
    const space = spaceById(state?.currentSpace);
    if (space) BirchSidebarMenu.openFrom(event.currentTarget, spaceOptions(space));
  });
  $("new-space").addEventListener("click", (event) => {
    BirchSidebarMenu.openFrom(event.currentTarget, state?.space?.private ?
      [newTab] : [newSpace, newFolder, newTab], true);
  });
  sidebar.addEventListener("contextmenu", (event) => {
    if (event.defaultPrevented || !state?.currentSpace ||
        event.target.closest("button, input, select, label, details, .menu, dialog, li[data-item]")) return;
    event.preventDefault();
    BirchSidebarMenu.openAt(event.clientX, event.clientY, state.space?.private ?
      [newTab] : [customize(state.currentSpace), separator, newTab, newFolder, newSpace]);
  });
  $("cancel-delete-space").addEventListener("click", () => deleteSpaceDialog.close());
  $("confirm-delete-space").addEventListener("click", () => {
    const id = deletingSpace;
    deleteSpaceDialog.close();
    if (id) action("space.delete", { id });
  });
  deleteSpaceDialog.addEventListener("close", () => {
    if (!deleteSpaceDialog.open) deletingSpace = "";
  });
  Birch.on("space.customize", () => openSpaceEditor(true));
  $("new-folder").addEventListener("click", () => {
    if (!state?.currentSpace) return;
    menu.open = false;
    folderSpace = state.currentSpace;
    $("folder-name").value = "";
    folderEditor.showModal();
    BirchMotion.release(BirchMotion.enter(folderEditor), folderEditor);
  });
  $("import-browser").addEventListener("click", () => { menu.open = false; action("import.open"); });
  $("archive-now").addEventListener("click", () => { menu.open = false; action("archive.now"); });
  $("sleep-now").addEventListener("click", () => { menu.open = false; action("tabs.sleepNow"); });
  // Settings (the Sidebar section holds what used to be the Sidebar Settings dialog).
  $("open-settings").addEventListener("click", () => { menu.open = false; action("settings.open"); });
  $("sidebar-mode").addEventListener("click", () => requestMode(state?.sidebarMode === "peeking" ? "pinned" : "hidden"));
  // Wayland has no native cursor poll, so the thin strip reveals. A sidebar that
  // has just hidden ignores it for 300 ms: the view shrinking under a pointer
  // that is still at the edge must not reveal it again (an open/close loop).
  const revealFromStrip = () => {
    if (state?.sidebarMode === "hidden" && performance.now() - hiddenAt > 300) requestMode("peeking");
  };
  $("hover-strip").addEventListener("pointerenter", revealFromStrip);
  $("hover-strip").addEventListener("pointermove", revealFromStrip);
  // Patched CEF: the app widens this see-through view for a slide, and the
  // surface moves here on the compositor (BirchMotion: glide away, settle in
  // over 1.3x, the curves and times the app sends). The app narrows the view
  // again once it has landed.
  function surfaceX() {
    const t = getComputedStyle(sidebar).transform;
    return t && t !== "none" ? new DOMMatrixReadOnly(t).m41 : null;
  }
  function endSlide() {
    slide.anim?.cancel?.();
    slide.anim = null;
    slide.hiding = false;
    document.body.classList.remove("sliding");
  }
  Birch.on("sidebar.motion", (msg) => {
    slide.compositor = msg?.compositor === true;
    document.body.classList.toggle("compositor", slide.compositor);
  });
  // The app slides the sidebar natively and has no word from the display of
  // its own: while it asks (run > 0), one message per frame drawn here, with
  // the time since the first. Nothing else travels, and nothing runs at rest.
  let frameRun = 0;
  Birch.on("motion.frames", (msg) => {
    const run = Number(msg?.run) || 0;
    frameRun = run;
    if (run <= 0) return;
    let first = null;
    const tick = (now) => {
      if (frameRun !== run) return;
      first ??= now;
      const at = now - first;
      Birch.send("motion.frame", { run, at });
      if (at < 3000) requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  });
  Birch.on("sidebar.slide", (msg) => {
    if (!slide.compositor || !msg || typeof msg !== "object") return;
    if (msg.end) {
      // A reveal rests in place; a hide stays where it ended until the
      // "hidden" state arrives right after (applyMode), so no frame shows
      // the surface back in place at full width.
      if (msg.cancel || !slide.hiding) endSlide();
      else slide.anim?.finish?.();
      return;
    }
    const hide = msg.hide === true;
    const ms = clamp(Number(msg.ms) || 1, 1, 2000);
    const hiddenX = 4 - sidebar.offsetWidth;  // its right edge in the strip
    const from = (slide.anim && surfaceX()) ?? (hide ? 0 : hiddenX);
    slide.anim?.cancel?.();
    slide.hiding = hide;
    document.body.classList.add("sliding");
    slide.anim = BirchMotion.animate(sidebar, [
      { transform: `translateX(${from}px)` },
      { transform: `translateX(${hide ? hiddenX : 0}px)` },
    ], hide ? "glide" : "settle", ms);
    if (typeof msg.hold === "number" && slide.anim.pause) {
      // Test runs: the app holds its slides part way for a screenshot.
      slide.anim.pause();
      slide.anim.currentTime = ms * clamp(msg.hold, 0, 1);
    }
  });
  // Sliding away, the see-through rest of the view is the page beneath: the
  // pointer there is not back over the sidebar.
  const overPassThrough = (event) => slide.hiding && document.body.classList.contains("sliding") &&
    event.clientX >= sidebar.getBoundingClientRect().right;

  sidebarViewport.addEventListener("pointerenter", (event) => {
    if (overPassThrough(event)) return;
    pointerInside = true;
    overMoveArea = false;
    updateHoverHold();
    cancelHide();
    // Back over the panel while it is sliding away: ask the app to bring it back.
    if (pendingMode === "hidden" && state?.sidebarMode === "peeking") {
      pendingMode = "";
      action("sidebar.mode", { text: "peeking" });
    }
  });
  sidebarViewport.addEventListener("pointerleave", (event) => {
    pointerInside = false;
    // A "leave" that is still inside this page went onto the window's move
    // area (the header, handled by the window, not the page) or the resize
    // border: the pointer is still over the sidebar.
    overMoveArea = state?.sidebarMode !== "pinned" && event.clientX >= 0 && event.clientY >= 0 &&
      event.clientX < window.innerWidth && event.clientY < window.innerHeight;
    updateHoverHold();
    scheduleHide();
  });
  document.addEventListener("pointerdown", (event) => { if (!menu.contains(event.target)) menu.open = false; });
  menu.addEventListener("keydown", (event) => {
    if (event.key === "Escape") {
      menu.open = false;
      menu.querySelector("summary").focus();
    }
  });
  $("cancel-folder").addEventListener("click", () => folderEditor.close());
  $("save-space").addEventListener("click", saveSpace);
  $("save-folder").addEventListener("click", saveFolder);
  for (const [dialog, save] of [[spaceEditor, saveSpace], [folderEditor, saveFolder]]) {
    dialog.addEventListener("keydown", (event) => {
      if (!event.isComposing && event.key === "Enter" && event.target.type === "text") {
        event.preventDefault();
        save();
      }
    });
  }
  for (const editor of editors) editor.addEventListener("close", () => { if (!pointerInside) scheduleHide(); });

  const archive = $("archive");
  $("show-archive").addEventListener("click", () => {
    menu.open = false;
    action("archive.show");
  });
  $("close-archive").addEventListener("click", () => archive.close());
  for (const [button, section] of [["show-downloads", "downloads"], ["show-history", "history"]]) {
    $(button).addEventListener("click", () => {
      menu.open = false;
      Birch.send("library.show", { section });
    });
  }
  Birch.on("archive.restored", () => archive.close());
  Birch.on("archive.list", ({ rows, generation, message }) => {
    const list = $("archive-rows");
    // A removed row had the keyboard: the one that takes its place gets it,
    // on the same button.
    const had = list.contains(document.activeElement) ? document.activeElement : null;
    const at = had ? [...list.children].indexOf(had.closest("li")) : -1;
    const column = had ? [...had.parentElement.children].indexOf(had) : 0;
    const scrolled = list.scrollTop;
    list.replaceChildren();
    $("archive-message").textContent = message || (rows.length ? "" : "No archived tabs");
    for (const [index, tab] of rows.entries()) {
      const row = document.createElement("li");
      const restore = document.createElement("button");
      const title = tab.title || tab.url;
      restore.textContent = title;
      restore.title = tab.url;
      restore.disabled = !tab.canRestore;
      restore.setAttribute("aria-label", "Restore " + title);
      const details = document.createElement("small");
      const date = new Date(tab.date * 1000).toLocaleDateString();
      details.textContent = tab.space + " · " + date;
      restore.append(details);
      const remove = document.createElement("button");
      remove.append(BirchIcons.icon("close-sm"));
      remove.title = "Remove " + title + " from archive";
      remove.setAttribute("aria-label", remove.title);
      restore.onclick = () => action("archive.restore", { id: generation, index });
      remove.onclick = () => action("archive.remove", { id: generation, index });
      row.append(restore, remove);
      list.append(row);
    }
    if (window.BirchLibrary) window.BirchLibrary.show("archive");
    else if (!archive.open) archive.showModal();
    list.scrollTop = scrolled;
    if (had) {
      const row = list.children[Math.min(at, list.children.length - 1)];
      const button = row?.children[column];
      (button && !button.disabled ? button : row?.lastElementChild || $("close-archive")).focus();
    }
  });

  // Bit 1: a dialog or drag holds the sidebar out. Bit 2: the pointer is over
  // this page or its move area (the app's only report of it on Wayland).
  // Sent on every pointer crossing: the app may learn the pointer left by
  // another way (its exit strip), so a repeated value is not stale.
  function updateHoverHold() {
    const value = Number(heldOut()) | (pointerInside || overMoveArea ? 2 : 0);
    action("sidebar.hold", { value });
  }
  const editorObserver = new MutationObserver(() => {
    updateHoverHold();
    if (!pointerInside && !heldOut()) scheduleHide();
  });
  for (const editor of editors) editorObserver.observe(editor, { attributes: true, attributeFilter: ["open"] });
  const rowMenuEl = document.getElementById("row-menu");
  if (rowMenuEl) editorObserver.observe(rowMenuEl, { attributes: true, attributeFilter: ["hidden"] });
  editorObserver.observe(menu, { attributes: true, attributeFilter: ["open"] });
  editorObserver.observe($("clear-card"), { attributes: true, attributeFilter: ["hidden"] });
  // A click on the page closes the Sidebar Actions menu, as a row's menu, so
  // it does not hold a floating sidebar out for good.
  window.addEventListener("blur", () => { menu.open = false; });

  // ---- space switching -------------------------------------------------------------------

  // A still copy of the tab list where it stands, for the outgoing half of a
  // space slide (the Mac's SpacePager). Inert, unnamed, never read by tests
  // (it is not inside #tabs).
  function pageGhost() {
    const ghost = tabsEl.cloneNode(true);
    ghost.removeAttribute("id");
    for (const el of ghost.querySelectorAll("[id]")) el.removeAttribute("id");
    ghost.classList.add("page-ghost");
    ghost.inert = true;
    ghost.setAttribute("aria-hidden", "true");
    ghost.style.setProperty("--ghost-top", `${tabsEl.offsetTop}px`);
    ghost.style.setProperty("--ghost-left", `${tabsEl.offsetLeft}px`);
    ghost.style.setProperty("--ghost-width", `${tabsEl.offsetWidth}px`);
    ghost.style.setProperty("--ghost-height", `${tabsEl.offsetHeight}px`);
    tabsEl.after(ghost);
    ghost.scrollTop = tabsEl.scrollTop;
    return ghost;
  }

  // The old space's colours over the new ones, fading out: the Mac blends the
  // two themes while the page moves.
  function themeGhost() {
    const surface = $("sidebar-surface");
    if (document.body.dataset.backdrop === "window") {
      // Pinned (or hidden to its strip): the colours are the canvas's, so the
      // still picture is a copy of it, with what an earlier fade still shows.
      if (!backdrop.width || !backdrop.height) return;
      const still = document.createElement("canvas");
      still.className = "backdrop-ghost";
      still.setAttribute("aria-hidden", "true");
      still.width = backdrop.width;
      still.height = backdrop.height;
      const context = still.getContext("2d");
      if (!context) return;
      context.drawImage(backdrop, 0, 0);
      for (const old of document.querySelectorAll(".backdrop-ghost")) {
        context.globalAlpha = Number(getComputedStyle(old).opacity);
        context.drawImage(old, 0, 0, still.width, still.height);
        old.remove();
      }
      backdrop.after(still);
      BirchMotion.animate(still, [{ opacity: 1 }, { opacity: 0 }], "glide", BirchMotion.fades.theme)
        .finished.then(() => still.remove(), () => still.remove());
      return;
    }
    const veil = document.createElement("div");
    veil.className = "theme-ghost";
    veil.setAttribute("aria-hidden", "true");
    veil.style.setProperty("--ghost-theme", getComputedStyle(surface).backgroundImage);
    surface.prepend(veil);
    BirchMotion.animate(veil, [{ opacity: 1 }, { opacity: 0 }], "glide", BirchMotion.fades.theme)
      .finished.then(() => veil.remove(), () => veil.remove());
  }

  // ---- state from the app ---------------------------------------------------------------

  Birch.on("state", (next) => {
    if (!next || typeof next !== "object") return;
    const currentSpaceChanged = state && state.currentSpace !== next.currentSpace;
    const startedPeeking = next.sidebarMode === "peeking" && state?.sidebarMode !== "peeking";
    if (currentSpaceChanged && !spaceDirection) {
      const position = (id) => next.spaces?.findIndex((space) => space.id === id) ?? 0;
      spaceDirection = Math.sign(position(next.currentSpace) - position(state.currentSpace));
    }
    // Switching spaces: the old page and the old colours stay for the slide.
    const sliding = Boolean(currentSpaceChanged && spaceDirection);
    const ghost = sliding ? pageGhost() : null;
    if (currentSpaceChanged) themeGhost();
    applyColours(next.space || {}, next.theme);
    $("window-controls").hidden = !next.windowControls;
    applyMode(next);
    const current = (next.spaces || []).find((space) => space.id === next.currentSpace);
    const emoji = document.createElement("span");
    emoji.className = "space-emoji";
    emoji.setAttribute("aria-hidden", "true");
    if (current?.icon) emoji.textContent = current.icon;
    else emoji.append(BirchIcons.icon("birch"));
    const name = document.createElement("span");
    name.className = "space-name";
    name.textContent = next.space?.private ? "Private  ·  nothing saved" : current?.name || next.space?.title || "";
    $("space-title").replaceChildren(emoji, name);
    $("space-title").disabled = !next.currentSpace;
    const addLabel = next.space?.private ? "New Tab" : "New space or folder";
    $("new-space").title = addLabel;
    $("new-space").setAttribute("aria-label", addLabel);
    $("new-folder").hidden = Boolean(next.space?.private);
    $("show-archive").hidden = Boolean(next.space?.private);
    $("import-browser").hidden = Boolean(next.space?.private);
    $("show-history").hidden = Boolean(next.space?.private);
    if (window.BirchLibrary) window.BirchLibrary.setPrivate(Boolean(next.space?.private));
    $("archive-now").hidden = Boolean(next.space?.private);
    $("open-settings").hidden = Boolean(next.space?.private);
    renderSpaces(next.spaces || [], next.currentSpace, Boolean(next.space?.private));
    $("back").disabled = !next.nav.back;
    $("forward").disabled = !next.nav.forward;
    $("reload").disabled = !next.nav.reload;
    notSecure.hidden = !next.address.notSecure;
    canCopy = Boolean(next.address.canCopy);
    const copyKey = typeof next.address.copyShortcut === "string" ? next.address.copyShortcut : "";
    copyButton.title = copyKey ? `Copy link (${copyKey})` : "Copy link";
    updateCopyButton(false);
    renderRows(Array.isArray(next.rows) ? next.rows : [], next.selected || "");
    if (sliding) {
      clearTimeout(swipeReset);
      swipeReset = 0;
      swipeDelta = 0;
      tabsEl.scrollTop = 0;
      tabsEl.style.removeProperty("--swipe-offset");
      clearTimeout(swipeReturn);
      tabsEl.classList.remove("swipe-return");
      // Favorites belong to every space: they hold still while the space's
      // own rows (its name, pinned and open tabs) slide, as on the Mac.
      const rows = [...tabsEl.children].filter((li) => !li.classList.contains("favorite") && !li.classList.contains("leaving"));
      // A swipe let go lands on the spring; a click or key on the Mac's 300 ms settle.
      BirchMotion.slide(ghost, rows, spaceDirection, swipeOffset, tabsEl.clientWidth, swipeOffset === 0)
        .then(() => ghost.remove());
      swipeOffset = 0;
    }
    if (currentSpaceChanged) spaceDirection = 0;
    state = next;
    if (pendingCustomize && (state.currentSpace === pendingCustomize || !spaceById(pendingCustomize))) {
      if (state.currentSpace === pendingCustomize) openSpaceEditor();
      pendingCustomize = "";
    }
    if (deleteSpaceDialog.open && (!spaceById(deletingSpace) || state.spaces.length <= 1)) {
      deleteSpaceDialog.close();
    }
    if (spaceEditor.open && !spaceById(editingSpace)) spaceEditor.close();
    if (startedPeeking && !pointerInside) scheduleHide();
    showAddress();
  });

  // ---- buttons ---------------------------------------------------------------------------

  for (const button of $("window-controls").querySelectorAll("button")) {
    button.addEventListener("click", () => action(button.dataset.command));
  }
  $("back").addEventListener("click", () => Birch.send("nav.back", {}));
  $("forward").addEventListener("click", () => Birch.send("nav.forward", {}));
  $("reload").addEventListener("click", () => Birch.send("nav.reload", {}));

  Birch.send("ui.ready", {});

  // The native pieces (the sidebar's slide, Peek, the command bar's height)
  // follow the same Reduce Motion setting as the pages.
  const reduceMotion = window.matchMedia("(prefers-reduced-motion: reduce)");
  const reportMotion = () => action("motion.reduced", { value: Number(reduceMotion.matches) });
  reduceMotion.addEventListener("change", reportMotion);
  reportMotion();
})();
