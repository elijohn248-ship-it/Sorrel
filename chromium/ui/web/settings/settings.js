// The Settings page (the Mac's SettingsWindow: Sources/Sorrel/SettingsWindow.swift).
// Talks to the app only through Birch.send / Birch.on:
//   settings.bool {setting, enabled}, settings.number {setting, value},
//   settings.search {name, template}, settings.blocked.remove {site},
//   settings.list.add / .remove {list, site} (the site lists of Ad Blocking and Privacy), settings.zoom.resetall {},
//   settings.close / .clear / .import / .ubol / .freememory / .history /
//   .cache.empty / .defaultbrowser {}, settings.section {section},
//   shortcut.set {command, stroke}, shortcut.reset {command}, shortcut.resetall {},
//   shortcut.record {enabled}, update.check {} / update.install {} / update.automatic {enabled}
// (names and types are fixed in core/ui_channel.cc; the app checks every
// value again). It never sends an address except the search template, a path
// or a script. App data goes in with textContent.
//
// Motion (the Mac's, motion.css --*-settings-*): a page's sections rise into
// place one after another and its title with them; the header crossfades;
// the selection glides to the page; hover washes fade in and out; a search
// match's row takes an accent wash. Reduce Motion keeps the fades only.
"use strict";

(function () {
  const $ = (id) => document.getElementById(id);
  const card = $("card");
  const T = BirchMotion.timings;
  const SECTIONS = ["general", "privacy", "blocking", "websites", "tabs", "sidebar", "memory", "extensions", "shortcuts", "updates"];

  let state = null;
  let section = "";
  let recording = "";   // the command whose shortcut is being recorded
  let chosen = "";      // the selected row of the shortcuts table
  let shortcutsKey = "";
  let blockedKey = "";
  let excludedKey = "";
  let popupsKey = "";
  let scriptsKey = "";
  let query = "";

  // The Mac's menus (spec/saved-data.md ▸ Settings UI choices).
  const ENGINES = [
    ["DuckDuckGo", "https://duckduckgo.com/?q=%s"],
    ["Google", "https://www.google.com/search?q=%s"],
    ["Kagi", "https://kagi.com/search?q=%s"],
    ["Brave Search", "https://search.brave.com/search?q=%s"],
    ["Startpage", "https://www.startpage.com/do/search?q=%s"],
    ["Bing", "https://www.bing.com/search?q=%s"],
    ["Ecosia", "https://www.ecosia.org/search?q=%s"],
  ];
  const CHOICES = {
    defaultPageZoom: [0.75, 0.85, 0.9, 1, 1.1, 1.15, 1.25, 1.5, 1.75, 2].map((v) => [v, Math.round(v * 100) + "%"]),
    minimumFontSize: [0, 9, 10, 11, 12, 14, 16, 18, 20, 24].map((v) => [v, v ? v + " pt" : "None"]),
    archiveAfterHours: [[0, "Never"], [12, "After 12 hours"], [24, "After 24 hours"], [168, "After 7 days"], [720, "After 30 days"]],
    sleepTabsAfterMinutes: [[0, "Never"], [30, "After 30 minutes"], [60, "After 1 hour"], [120, "After 2 hours"], [360, "After 6 hours"]],
    removeHistoryAfterDays: [[0, "Never"], [1, "After one day"], [7, "After one week"], [14, "After two weeks"],
      [30, "After one month"], [365, "After one year"]],
  };
  // A saved value that is not on the menu still shows (and stays) as itself.
  const CUSTOM = {
    minimumFontSize: (v) => v + " pt",
    archiveAfterHours: (v) => "After " + v + " hours",
    sleepTabsAfterMinutes: (v) => "After " + v + " minutes",
    removeHistoryAfterDays: (v) => "After " + v + " days",
  };
  const PREVIEW = ["From every tab", "From pinned tabs and favorites", "Never"];
  const UNITS = { sidebarHoverEdgeWidth: [" px", 0], sidebarOvershootReach: [" px", 0],
    sidebarHideDelay: [" s", 2], sidebarAnimationDuration: [" s", 2] };

  function el(tag, className, text) {
    const e = document.createElement(tag);
    if (className) e.className = className;
    if (text !== undefined) e.textContent = text;
    return e;
  }
  function icon(name) {
    return BirchIcons.icon(name);
  }
  // One of the Mac's animations; dropped once it ends (its end is the
  // element's own style), so page visits never pile animations up.
  function play(target, frames, curve, ms, delay) {
    const a = BirchMotion.animate(target, frames, curve, ms, delay);
    if (a.cancel) a.finished.then(() => a.cancel(), () => {});
    return a;
  }
  const items = () => Array.from(document.querySelectorAll("#list .item"));
  const itemFor = (name) => document.querySelector('#list .item[data-section="' + name + '"]');
  const paneFor = (name) => document.querySelector('.pane[data-section="' + name + '"]');

  // ---- pages ------------------------------------------------------------------------------------

  // Shows a page: the selection glides to it, the header crossfades and its
  // sections rise in one after another (SettingsWindowController.select).
  function select(name, animated, tell) {
    if (!SECTIONS.includes(name)) name = "general";
    const changed = name !== section;
    if (changed && section === "shortcuts") stopRecording();
    section = name;
    for (const item of items()) {
      const on = item.dataset.section === name;
      item.setAttribute("aria-selected", String(on));
      item.tabIndex = on ? 0 : -1;
    }
    if (!changed) {
      movePill(animated);
      return;
    }
    const pane = paneFor(name);
    if (animated) play($("header"), [{ opacity: 0 }, { opacity: 1 }], "glide", T.settingsHeader);
    const tile = $("header-tile");
    tile.dataset.tint = name;
    tile.querySelector("use").setAttribute("href", "shared/icons.svg#" + pane.dataset.icon);
    $("title").textContent = pane.dataset.title;
    $("subtitle").textContent = pane.dataset.subtitle;
    for (const p of document.querySelectorAll(".pane")) p.hidden = p !== pane;
    $("scroll").scrollTop = 0;  // after the swap, so the new page starts at its top
    $("header-line").classList.remove("shown");
    movePill(animated);
    applyQuery(pane, false);
    if (animated) animateIn(pane);
    if (tell) Birch.send("settings.section", { section: name });
  }

  function animateIn(pane) {
    const parts = pane.classList.contains("fills")
      ? Array.from(pane.children)
      : Array.from(pane.querySelectorAll(":scope > .section")).filter((s) => !s.hidden && s.children.length);
    parts.forEach((part, i) => {
      play(part, [{ opacity: 0, transform: "translateY(6px)" }, { opacity: 1, transform: "none" }],
        "settle", T.settingsRise, i * T.settingsStagger);
    });
    play($("title"), [{ opacity: 0, transform: "translateY(3px)" }, { opacity: 1, transform: "none" }],
      "settle", T.settingsTitle);
  }

  // The highlight behind the selected page; it glides from one to the next.
  function movePill(animated) {
    const pill = $("pill");
    const item = itemFor(section);
    if (!item || item.hidden) {
      pill.className = animated ? "gone" : "still";
      pill.style.opacity = "0";
      return;
    }
    const appearing = pill.style.opacity !== "1";
    pill.className = animated && !appearing ? "" : "still";
    pill.style.transform = "translateY(" + item.offsetTop + "px)";
    pill.style.opacity = "1";
  }

  // Arrow keys in the list: the next visible page.
  function step(by) {
    const visible = items().filter((i) => !i.hidden).map((i) => i.dataset.section);
    if (!visible.length) return;
    const at = visible.indexOf(section);
    const next = visible[Math.max(0, Math.min(visible.length - 1, (at < 0 ? -1 : at) + by))];
    select(next, true, true);
    itemFor(next).focus({ preventScroll: true });
  }

  // ---- search (the Mac's: every word, ignoring case and accents) -----------------------------------

  const fold = (s) => String(s).normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase();
  const queryWords = () => fold(query).split(/\s+/).filter(Boolean);
  const matches = (text, words) => {
    const t = fold(text);
    return words.every((w) => t.includes(w));
  };
  function rowText(row) {
    const parts = [row.querySelector(".name") ? row.querySelector(".name").textContent : "",
      row.querySelector(".detail") ? row.querySelector(".detail").textContent : "", row.dataset.keywords || ""];
    for (const o of row.querySelectorAll("option")) parts.push(o.textContent);
    return parts.join(" ");
  }
  function paneWords(name) {
    if (name === "shortcuts" && state) return (state.shortcuts || []).map((r) => r.title);
    if (name === "extensions" && state && state.ubol) return ["uBlock Origin Lite"];
    return [];
  }
  function paneMatches(name) {
    const words = queryWords();
    if (!words.length) return true;
    const pane = paneFor(name);
    if (matches([pane.dataset.title, pane.dataset.subtitle, pane.dataset.keywords].join(" "), words)) return true;
    for (const row of pane.querySelectorAll(".row")) {
      if (!row.hidden && matches(rowText(row), words)) return true;
    }
    return paneWords(name).some((w) => matches(w, words));
  }

  function searchChanged() {
    query = $("finder").value.trim();
    $("finder-clear").hidden = $("finder").value === "";
    const matched = SECTIONS.filter(paneMatches);
    for (const item of items()) {
      const show = matched.includes(item.dataset.section);
      if (show && item.hidden) {
        item.hidden = false;
        play(item, [{ opacity: 0 }, { opacity: 1 }], "glide", T.settingsMatch);
      } else if (!show) {
        item.hidden = true;
      }
    }
    const none = $("no-results");
    if (!matched.length && none.hidden) {
      none.hidden = false;
      BirchMotion.fadeIn(none);
    } else if (matched.length) {
      none.hidden = true;
    }
    if (matched.length && !matched.includes(section)) {
      select(matched[0], true, true);
    } else {
      applyQuery(paneFor(section), true);
      movePill(true);
    }
  }

  // Marks the rows of a page that match the search and brings the first into view.
  function applyQuery(pane, animated) {
    const words = queryWords();
    let first = null;
    for (const row of pane.querySelectorAll(".row")) {
      const on = words.length > 0 && !row.hidden && matches(rowText(row), words);
      row.classList.toggle("matched", on);
      if (on && !first) first = row;
    }
    if (pane.dataset.section === "shortcuts" && $("shortcut-filter").value !== query) {
      $("shortcut-filter").value = query;
      applyFilter();
    }
    if (first && !pane.classList.contains("fills")) {
      first.scrollIntoView({ block: "nearest", behavior: animated && !BirchMotion.reduced() ? "smooth" : "auto" });
    }
  }

  // ---- values ---------------------------------------------------------------------------------------

  function fillSelect(select, list, current) {
    const signature = JSON.stringify(list);
    if (select.dataset.signature !== signature) {
      select.replaceChildren();
      for (const [value, label] of list) {
        const o = el("option", "", label);
        o.value = String(value);
        select.appendChild(o);
      }
      select.dataset.signature = signature;
    }
    if (document.activeElement !== select) select.value = String(current);
  }

  function choicesFor(key, current) {
    const list = CHOICES[key].slice();
    if (key === "defaultPageZoom") {
      // The Mac picks the nearest level on its menu.
      let best = list[0][0];
      for (const [v] of list) if (Math.abs(v - current) < Math.abs(best - current)) best = v;
      return [list, best];
    }
    if (!list.some((c) => c[0] === current)) list.push([current, CUSTOM[key](current)]);
    return [list, current];
  }

  function readout(input) {
    const out = document.querySelector('output[data-for="' + input.dataset.setting + '"]');
    if (!out) return;
    const [unit, digits] = UNITS[input.dataset.setting] || ["", 0];
    out.textContent = Number(input.value).toFixed(digits) + unit;
    input.setAttribute("aria-valuetext", out.textContent);
  }

  function engineIndex(values) {
    const i = ENGINES.findIndex((e) => e[1] === values.searchEngineURL);
    return i >= 0 ? i : ENGINES.length;
  }

  // Shows or hides a row that depends on another choice; it fades as it comes.
  function reveal(row, shown, animated) {
    if (row.hidden === !shown) return;
    row.hidden = !shown;
    if (shown && animated) play(row, [{ opacity: 0 }, { opacity: 1 }], "settle", T.settingsRow);
  }

  function renderValues(values) {
    for (const input of document.querySelectorAll("input.switch[data-setting]")) {
      input.checked = Boolean(values[input.dataset.setting]);
    }
    for (const select of document.querySelectorAll("select[data-setting]")) {
      const [list, current] = choicesFor(select.dataset.setting, Number(values[select.dataset.setting]));
      fillSelect(select, list, current);
    }
    for (const input of document.querySelectorAll('input[type="range"][data-setting]')) {
      if (document.activeElement !== input) input.value = String(values[input.dataset.setting]);
      readout(input);
    }
    const engines = ENGINES.map((e, i) => [i, e[0]]).concat([[ENGINES.length, "Custom…"]]);
    const preset = $("engine-preset");
    const index = engineIndex(values);
    // A custom choice the person has just picked stays until they save one.
    if (!(preset.value === String(ENGINES.length) && index < ENGINES.length && $("engine-url") === document.activeElement)) {
      fillSelect(preset, engines, index);
      reveal($("engine-custom-row"), Number(preset.value) === ENGINES.length, false);
    }
    const url = $("engine-url");
    if (document.activeElement !== url && index === ENGINES.length) url.value = String(values.searchEngineURL || "");
    const fallback = $("fallback-browser");
    if (document.activeElement !== fallback) fallback.value = String(values.fallbackBrowser || "");
    const mode = values.peekLinksFromAllTabs ? 0 : values.peekLinksFromPinnedTabs ? 1 : 2;
    fillSelect($("preview-mode"), PREVIEW.map((t, i) => [i, t]), mode);
    reveal($("excluded-row"), mode !== 2, false);
  }

  function renderStatus(message) {
    for (const s of document.querySelectorAll(".status")) {
      const mine = message && message.for === s.dataset.for && message.text;
      s.textContent = mine ? String(message.text) : "";
      s.classList.toggle("ok", Boolean(mine && message.ok));
    }
  }

  function token(site, label, remove) {
    const li = el("li");
    li.dataset.site = site;
    li.appendChild(el("span", "", site));
    const b = el("button");
    b.type = "button";
    b.append(icon("close-sm"));
    b.setAttribute("aria-label", label + " " + site);
    b.addEventListener("click", () => remove(site));
    li.appendChild(b);
    return li;
  }

  function renderBlocked(sites) {
    const key = JSON.stringify(sites);
    if (key === blockedKey) return;
    blockedKey = key;
    $("blocked").replaceChildren(...sites.map((s) => token(s, "Turn blocking back on for",
      (site) => Birch.send("settings.blocked.remove", { site }))));
  }

  function renderScripts(sites) {
    const key = JSON.stringify(sites);
    if (key === scriptsKey) return;
    scriptsKey = key;
    $("scripts-blocked").replaceChildren(...sites.map((s) => token(s, "Allow JavaScript again on",
      (site) => Birch.send("settings.list.remove", { list: "scriptsBlockedSites", site }))));
  }

  function renderExcluded(sites) {
    const key = JSON.stringify(sites);
    if (key === excludedKey) return;
    excludedKey = key;
    $("excluded").replaceChildren(...sites.map((s) => token(s, "Allow previews from",
      (site) => Birch.send("settings.list.remove", { list: "peekExcludedSites", site }))));
  }

  function renderPopups(sites) {
    const key = JSON.stringify(sites);
    if (key === popupsKey) return;
    popupsKey = key;
    $("popups-allowed").replaceChildren(...sites.map((s) => token(s, "Block pop-ups again on",
      (site) => Birch.send("settings.list.remove", { list: "popupAllowedSites", site }))));
  }

  function renderUpdate(update) {
    const u = update || {};
    const supported = Boolean(u.supported);
    // The title is the copy that is running; an offered update is named in the message.
    const version = u.installedVersion ? " " + String(u.installedVersion) : "";
    $("version").textContent = "Aureo" + version;
    $("update-title").textContent = "Aureo" + version;
    $("update-badge").textContent = supported ? "Linux test build" : "";
    $("update-message").textContent = !supported ? "This copy of Aureo doesn’t update itself."
      : u.status === "idle" ? "Not checked yet."
      : String(u.message || "") + (u.status === "available" && u.version ? " Version " + String(u.version) + "." : "");
    $("update-group").hidden = !supported;
    $("update-auto").checked = Boolean(u.automatic);
    const check = $("update-check");
    check.hidden = !supported || Boolean(u.canInstall);
    check.disabled = Boolean(u.busy);
    check.textContent = u.busy ? "Checking…" : "Check Now";
    $("update-install").hidden = !supported || !u.canInstall;
    $("update-install").disabled = Boolean(u.busy);
  }

  function renderStorage(msg) {
    const zooms = Number(msg.zoomSites) || 0;
    $("zoom-count").textContent = zooms === 0 ? "Every site uses the default zoom."
      : zooms + (zooms === 1 ? " site keeps its" : " sites keep their") + " own zoom level.";
    $("zoom-reset").disabled = zooms === 0;
    const pages = Number(msg.historyPages) || 0;
    $("history-pages").textContent = pages.toLocaleString("en") + (pages === 1 ? " page" : " pages");
    if (msg.siteCount === null || msg.siteCount === undefined) {
      $("site-data-count").textContent = "";
    } else {
      const sites = Number(msg.siteCount) || 0;
      $("site-data-count").textContent = sites.toLocaleString("en") + (sites === 1 ? " site" : " sites");
    }
    $("cache-status").textContent = String(msg.cache || "");
    $("empty-cache").disabled = msg.cache === "Emptying…";
    if (msg.freed) $("freed").textContent = String(msg.freed);
    $("ubol-row").hidden = !msg.ubol;
    $("no-extensions").hidden = Boolean(msg.ubol);
    $("blocking-more").hidden = !msg.ubol;
  }

  function renderDrm(info) {
    const toggle = $("drm-toggle");
    const status = $("drm-status");
    if (!toggle || !status) return;
    toggle.checked = Boolean(info && info.enabled);
    status.textContent = info && info.status ? String(info.status) : "";
  }

  function renderDefaultBrowser(info) {
    const row = $("default-browser-row");
    const status = $("default-browser-status");
    const badge = $("default-browser-badge");
    const btn = $("make-default");
    if (!info || info.supported === false) {
      row.hidden = true;
      return;
    }
    row.hidden = false;
    if (info.isDefault) {
      status.textContent = "Aureo is your default browser.";
      badge.hidden = false;
      btn.hidden = true;
    } else {
      status.textContent = info.current ? "Links currently open in " + String(info.current) + "." : "Aureo is not your default browser.";
      badge.hidden = true;
      btn.hidden = false;
    }
  }

  // ---- shortcuts ------------------------------------------------------------------------------------

  function caps(row) {
    const box = el("span", "keys");
    if (row.id === recording) {
      box.appendChild(el("span", "keycap", "Press keys…"));
      return box;
    }
    const strokes = String(row.shown || "").split(/\s{2,}/).filter(Boolean);
    if (!strokes.length) box.appendChild(el("span", "none", "—"));
    for (const s of strokes) box.appendChild(el("span", "keycap", s));
    return box;
  }

  function renderShortcuts(rows) {
    const key = JSON.stringify(rows) + "|" + recording;
    if (key === shortcutsKey) return;
    shortcutsKey = key;
    const list = $("shortcuts");
    list.replaceChildren();
    for (const r of rows) {
      const li = el("li");
      li.setAttribute("role", "option");
      li.id = "shortcut-" + r.id;
      li.dataset.command = r.id;
      li.dataset.custom = String(Boolean(r.custom));
      li.dataset.bound = String(r.strokes.length > 0);
      li.appendChild(el("span", "title", r.title));
      li.appendChild(caps(r));
      li.addEventListener("click", () => choose(r.id));
      li.addEventListener("dblclick", () => startRecording(r.id));
      list.appendChild(li);
    }
    markChosen();
    applyFilter();
  }

  // The list keeps the keyboard; this says which of its rows it is on.
  function setActive(list, row) {
    if (row && !row.hidden) list.setAttribute("aria-activedescendant", row.id);
    else list.removeAttribute("aria-activedescendant");
  }

  function markChosen() {
    for (const li of $("shortcuts").children) {
      li.setAttribute("aria-selected", String(li.dataset.command === chosen));
      li.classList.toggle("recording", li.dataset.command === recording);
    }
    const li = chosenRow();
    setActive($("shortcuts"), li);
    $("shortcut-record").disabled = !li;
    $("shortcut-remove").disabled = !li || li.dataset.bound !== "true";
    $("shortcut-reset").hidden = !li || li.dataset.custom !== "true";
  }
  function chosenRow() {
    return chosen ? document.querySelector('#shortcuts li[data-command="' + chosen + '"]') : null;
  }
  function choose(command) {
    chosen = command;
    markChosen();
    const li = chosenRow();
    if (li) li.scrollIntoView({ block: "nearest" });
  }

  function applyFilter() {
    const words = fold($("shortcut-filter").value.trim()).split(/\s+/).filter(Boolean);
    for (const li of $("shortcuts").children) {
      li.hidden = words.length > 0 && !matches(li.querySelector(".title").textContent, words);
    }
    setActive($("shortcuts"), chosenRow());
  }

  function startRecording(command) {
    if (!command || recording === command) return;
    chosen = command;
    recording = command;
    Birch.send("shortcut.record", { enabled: true });
    shortcutsKey = "";
    if (state) renderShortcuts(state.shortcuts || []);
    $("shortcuts").focus({ preventScroll: true });
  }

  function stopRecording() {
    if (!recording) return;
    recording = "";
    Birch.send("shortcut.record", { enabled: false });
    shortcutsKey = "";
    if (state) renderShortcuts(state.shortcuts || []);
  }

  const NAMED = {
    Tab: "tab", Enter: "enter", Space: "space", Backspace: "delete", Delete: "delete",
    ArrowLeft: "left", ArrowRight: "right", ArrowUp: "up", ArrowDown: "down",
    PageUp: "pageup", PageDown: "pagedown", Home: "home", End: "end", Escape: "escape",
    Comma: ",", Minus: "-", Period: ".", Equal: "=", BracketLeft: "[", BracketRight: "]",
    Backslash: "\\", Semicolon: ";", Quote: "'", Slash: "/", Backquote: "`",
  };

  // The stroke text for a key press (spec/keybindings.md grammar, normal order:
  // ctrl, alt, shift, cmd, then the key). Physical keys, so Shift+= stays "=".
  function strokeOf(e) {
    let key = "";
    const code = e.code || "";
    if (/^Key[A-Z]$/.test(code)) key = code.slice(3).toLowerCase();
    else if (/^Digit[0-9]$/.test(code)) key = code.slice(5);
    else if (/^F([1-9]|1[0-2])$/.test(code)) key = code.toLowerCase();
    else if (NAMED[code]) key = NAMED[code];
    else if (e.key && e.key.length === 1) key = e.key.toLowerCase();
    else return "";
    let out = "";
    if (e.ctrlKey) out += "ctrl+";
    if (e.altKey) out += "alt+";
    if (e.shiftKey) out += "shift+";
    if (e.metaKey) out += "cmd+";
    return out + key;
  }

  document.addEventListener("keydown", (e) => {
    if (e.key === "Control" || e.key === "Shift" || e.key === "Alt" || e.key === "Meta") return;
    if (recording) {
      e.preventDefault();
      e.stopPropagation();
      if (e.key === "Escape" && !e.ctrlKey && !e.altKey && !e.shiftKey && !e.metaKey) {
        stopRecording();
        return;
      }
      const stroke = strokeOf(e);
      const command = recording;
      recording = "";
      shortcutsKey = "";
      Birch.send("shortcut.record", { enabled: false });
      if (stroke) Birch.send("shortcut.set", { command, stroke });
      else if (state) renderShortcuts(state.shortcuts || []);
      return;
    }
    if (e.key === "Escape") {
      e.preventDefault();
      if ($("wd-confirm").open) {
        $("wd-confirm").close();
        return;
      }
      if ($("website-data").open) {
        if (document.activeElement === $("wd-search") && $("wd-search").value) {
          $("wd-search").value = "";
          filterWebsiteData();
          return;
        }
        closeWebsiteData();
        return;
      }
      // Esc in the search field clears it first, as the Mac's does.
      if (document.activeElement === $("finder") && $("finder").value) {
        $("finder").value = "";
        searchChanged();
        return;
      }
      Birch.send("settings.close", {});
      return;
    }
    const inList = document.activeElement === card || (document.activeElement && document.activeElement.closest("#list"));
    if (inList && (e.key === "ArrowDown" || e.key === "ArrowUp")) {
      e.preventDefault();
      step(e.key === "ArrowDown" ? 1 : -1);
    }
  }, true);

  $("shortcuts").addEventListener("keydown", (e) => {
    const visible = Array.from($("shortcuts").children).filter((li) => !li.hidden);
    const at = visible.findIndex((li) => li.dataset.command === chosen);
    if (e.key === "ArrowDown" || e.key === "ArrowUp") {
      e.preventDefault();
      const next = visible[Math.max(0, Math.min(visible.length - 1, at + (e.key === "ArrowDown" ? 1 : -1)))];
      if (next) choose(next.dataset.command);
    } else if (e.key === "Enter" && chosen) {
      e.preventDefault();
      startRecording(chosen);
    } else if ((e.key === "Backspace" || e.key === "Delete") && chosen) {
      e.preventDefault();
      Birch.send("shortcut.set", { command: chosen, stroke: "" });
    }
  });

  // ---- the whole page ---------------------------------------------------------------------------------

  function render(msg) {
    BirchTheme.apply(msg);
    state = msg;
    renderValues(msg.values || {});
    renderBlocked(msg.blocked || []);
    renderExcluded(msg.peekExcluded || []);
    renderPopups(msg.popupAllowed || []);
    renderScripts(msg.scriptsBlocked || []);
    renderUpdate(msg.update);
    renderDefaultBrowser(msg.defaultBrowser);
    renderDrm(msg.drm);
    renderStorage(msg);
    renderStatus(msg.message);
    renderShortcuts(msg.shortcuts || []);
    // Opening shows the page at once; a later change of page glides.
    if (msg.section && msg.section !== section) select(msg.section, section !== "", false);
  }

  Birch.on("settings.state", (msg) => {
    if (!msg) return;
    const opening = card.hidden;
    card.hidden = false;
    if (opening) {
      recording = "";
      section = "";
    }
    render(msg);
    if (opening) {
      if (!section) select(msg.section || "general", false, false);
      if (query) searchChanged();
      // The card itself is there with its first frame (its ground is opaque);
      // only the page's sections rise in.
      animateIn(paneFor(section));
      // Focus the window, not a control: the Mac shows no ring until the
      // keyboard moves (arrow keys go through the pages, Tab reaches the
      // search field first).
      card.focus({ preventScroll: true });
    }
  });

  Birch.on("settings.hide", () => {
    recording = "";
    if ($("wd-confirm").open) $("wd-confirm").close();
    if ($("website-data").open) $("website-data").close();
    card.hidden = true;  // the app takes the card away at once
  });

  // ---- Manage Website Data (WebsiteDataPanel) ------------------------------------------------------

  const wdDialog = $("website-data");
  const wdConfirm = $("wd-confirm");
  let wdAll = [];
  let wdShown = [];
  let wdSelected = new Set();
  let wdAnchor = -1;
  let wdLoading = false;
  let wdRemoving = false;
  let wdPendingConfirm = [];

  function renderWebsiteRows() {
    const ul = $("wd-rows");
    const rows = wdShown.map((entry, idx) => {
      const li = el("li");
      li.setAttribute("role", "option");
      li.id = "wd-row-" + idx;
      li.dataset.site = entry.site;
      li.dataset.index = String(idx);
      li.setAttribute("aria-selected", wdSelected.has(entry.site) ? "true" : "false");
      const wrap = el("span", "wd-site-wrap");
      const ic = icon("globe");
      ic.classList.add("wd-icon");
      wrap.append(ic, el("span", "wd-site", entry.site));
      li.append(wrap, el("span", "wd-stored", entry.summary));
      return li;
    });
    ul.replaceChildren(...rows);
    setActive(ul, rows[wdAnchor]);
  }

  function updateWebsiteButtons() {
    const q = $("wd-search").value.trim();
    $("wd-search-clear").hidden = !q;
    const picked = wdShown.filter((e) => wdSelected.has(e.site));
    $("wd-remove").disabled = wdRemoving || picked.length === 0;
    $("wd-remove-all").disabled = wdRemoving || wdShown.length === 0;
    $("wd-remove-all").textContent = q ? "Remove All Shown" : "Remove All";
    if (wdRemoving) {
      $("wd-status").textContent = "Removing…";
    } else if (wdLoading) {
      $("wd-status").textContent = "Loading…";
    } else {
      const n = wdAll.length;
      $("wd-status").textContent = n === 0 ? "No website data" : n + (n === 1 ? " website" : " websites");
    }
  }

  function filterWebsiteData() {
    const q = $("wd-search").value.trim().toLowerCase();
    wdShown = q ? wdAll.filter((e) => e.site.toLowerCase().includes(q)) : wdAll.slice();
    const visible = new Set(wdShown.map((e) => e.site));
    for (const s of [...wdSelected]) {
      if (!visible.has(s)) wdSelected.delete(s);
    }
    if (wdAnchor >= wdShown.length) wdAnchor = wdShown.length - 1;
    renderWebsiteRows();
    updateWebsiteButtons();
  }

  function openWebsiteData() {
    if (!wdDialog.open) {
      $("wd-search").value = "";
      wdSelected.clear();
      wdAnchor = -1;
      wdLoading = true;
      filterWebsiteData();
      wdDialog.showModal();
      BirchMotion.release(BirchMotion.enter(wdDialog), wdDialog);
      $("wd-search").focus();
    }
    Birch.send("websitedata.list", {});
  }

  function closeWebsiteData() {
    if (wdConfirm.open) wdConfirm.close();
    if (!wdDialog.open) return;
    wdDialog.close();  // fades out (motion.css)
    card.focus({ preventScroll: true });
  }

  function removeSites(sites) {
    if (!sites.length || wdRemoving) return;
    wdRemoving = true;
    updateWebsiteButtons();
    for (const site of sites) {
      Birch.send("websitedata.remove", { site });
    }
  }

  $("wd-search").addEventListener("input", filterWebsiteData);
  $("wd-search-clear").addEventListener("click", () => {
    $("wd-search").value = "";
    filterWebsiteData();
    $("wd-search").focus();
  });

  $("wd-rows").addEventListener("click", (e) => {
    const li = e.target.closest("li[data-site]");
    if (!li) return;
    const idx = Number(li.dataset.index);
    const site = li.dataset.site;
    if (e.shiftKey && wdAnchor >= 0 && wdAnchor < wdShown.length) {
      const lo = Math.min(wdAnchor, idx);
      const hi = Math.max(wdAnchor, idx);
      if (!e.ctrlKey && !e.metaKey) wdSelected.clear();
      for (let i = lo; i <= hi; i++) wdSelected.add(wdShown[i].site);
    } else if (e.ctrlKey || e.metaKey) {
      if (wdSelected.has(site)) wdSelected.delete(site);
      else wdSelected.add(site);
      wdAnchor = idx;
    } else {
      wdSelected.clear();
      wdSelected.add(site);
      wdAnchor = idx;
    }
    renderWebsiteRows();
    updateWebsiteButtons();
    $("wd-rows").focus();
  });

  $("wd-rows").addEventListener("keydown", (e) => {
    if (e.key !== "ArrowDown" && e.key !== "ArrowUp") return;
    if (!wdShown.length) return;
    e.preventDefault();
    const base = wdAnchor >= 0 && wdAnchor < wdShown.length ? wdAnchor : (e.key === "ArrowDown" ? -1 : wdShown.length);
    const next = Math.max(0, Math.min(wdShown.length - 1, base + (e.key === "ArrowDown" ? 1 : -1)));
    wdAnchor = next;
    wdSelected.clear();
    wdSelected.add(wdShown[next].site);
    renderWebsiteRows();
    updateWebsiteButtons();
    const row = $("wd-rows").children[next];
    if (row) row.scrollIntoView({ block: "nearest" });
  });

  $("wd-remove").addEventListener("click", () => {
    const picked = wdShown.filter((e) => wdSelected.has(e.site)).map((e) => e.site);
    removeSites(picked);
  });

  $("wd-remove-all").addEventListener("click", () => {
    const targets = wdShown.map((e) => e.site);
    if (!targets.length || wdRemoving) return;
    wdPendingConfirm = targets;
    $("wd-confirm-title").textContent = targets.length === wdAll.length
      ? "Remove data stored by all websites?"
      : "Remove data stored by " + targets.length + " website" + (targets.length === 1 ? "" : "s") + "?";
    wdConfirm.showModal();
    BirchMotion.release(BirchMotion.enter(wdConfirm), wdConfirm);
  });

  $("wd-confirm-cancel").addEventListener("click", () => {
    wdPendingConfirm = [];
    wdConfirm.close();
  });
  $("wd-confirm-run").addEventListener("click", () => {
    const targets = wdPendingConfirm.slice();
    wdPendingConfirm = [];
    wdConfirm.close();
    removeSites(targets);
  });
  $("wd-done").addEventListener("click", closeWebsiteData);

  Birch.on("websitedata.show", () => openWebsiteData());
  Birch.on("websitedata.state", (msg) => {
    if (!msg) return;
    wdLoading = Boolean(msg.loading);
    wdRemoving = Boolean(msg.removing);
    if (Array.isArray(msg.sites)) {
      wdAll = msg.sites;
    }
    filterWebsiteData();
  });

  // ---- events ------------------------------------------------------------------------------------------

  for (const item of items()) {
    item.addEventListener("click", () => select(item.dataset.section, true, true));
  }
  $("close").addEventListener("click", () => Birch.send("settings.close", {}));
  $("finder").addEventListener("input", searchChanged);
  $("finder-clear").addEventListener("click", () => {
    $("finder").value = "";
    searchChanged();
    $("finder").focus();
  });
  $("scroll").addEventListener("scroll", () => {
    $("header-line").classList.toggle("shown", $("scroll").scrollTop > 2);
  }, { passive: true });

  for (const input of document.querySelectorAll("input.switch[data-setting]")) {
    input.addEventListener("change", () => Birch.send("settings.bool", { setting: input.dataset.setting, enabled: input.checked }));
  }
  for (const select of document.querySelectorAll("select[data-setting]")) {
    select.addEventListener("change", () => Birch.send("settings.number", { setting: select.dataset.setting, value: Number(select.value) }));
  }
  for (const input of document.querySelectorAll('input[type="range"][data-setting]')) {
    input.addEventListener("input", () => readout(input));
    input.addEventListener("change", () => Birch.send("settings.number", { setting: input.dataset.setting, value: input.valueAsNumber }));
  }

  // Search engine: a choice from the menu is saved at once; Custom… shows the
  // address field, saved with Return or when it loses focus (the Mac's field).
  $("engine-preset").addEventListener("change", () => {
    const i = Number($("engine-preset").value);
    if (i < ENGINES.length) {
      reveal($("engine-custom-row"), false, true);
      Birch.send("settings.search", { name: ENGINES[i][0], template: ENGINES[i][1] });
    } else {
      reveal($("engine-custom-row"), true, true);
      $("engine-url").focus();
    }
  });
  // The same rules as the app (core/settings_edit.cc); the app checks again.
  function templateProblem(t) {
    if (t.length > 512 || /[\s"<>\\`\u0000-\u001f\u007f-￿]/.test(t)) return "The address may only use plain characters, with no spaces.";
    if (!t.startsWith("https://")) return "The address must start with https://";
    const authority = t.slice(8).split(/[/?#]/)[0];
    if (!authority) return "The address needs a website name.";
    if (!/^[A-Za-z0-9.:-]+$/.test(authority)) return authority.includes("%") && t.includes("%s")
      ? "The search cannot go in the website name." : "The website name has characters it cannot have.";
    if (!t.includes("%s")) return "The address must contain %s where the search goes.";
    return "";
  }
  function saveEngine() {
    const t = $("engine-url").value.trim();
    if (!t || (state && state.values && t === state.values.searchEngineURL)) return;
    const problem = templateProblem(t);
    if (problem) {
      renderStatus({ for: "search", text: problem, ok: false });
      return;
    }
    // The name is the address's website, as on the Mac.
    const host = t.slice(8).split(/[/?#:]/)[0].toLowerCase().slice(0, 48);
    Birch.send("settings.search", { name: host, template: t });
  }
  $("engine-url").addEventListener("keydown", (e) => { if (e.key === "Enter" && !e.isComposing) { e.preventDefault(); saveEngine(); } });
  $("engine-url").addEventListener("change", saveEngine);

  // Backup browser: a name, saved with Return or when the field loses focus.
  function saveFallback() {
    const name = $("fallback-browser").value.trim();
    if (!name || (state && state.values && name === state.values.fallbackBrowser)) return;
    if (/[\/\\:"<>|*?\u0000-\u001f]/.test(name)) {
      renderStatus({ for: "fallback", text: "Use the browser's name, such as Firefox.", ok: false });
      return;
    }
    Birch.send("settings.fallback", { name });
  }
  $("fallback-browser").addEventListener("keydown", (e) => { if (e.key === "Enter") { e.preventDefault(); saveFallback(); } });
  $("fallback-browser").addEventListener("change", saveFallback);

  // Link Previews: the Mac's one menu is two settings.
  $("preview-mode").addEventListener("change", () => {
    const i = Number($("preview-mode").value);
    Birch.send("settings.bool", { setting: "peekLinksFromAllTabs", enabled: i === 0 });
    Birch.send("settings.bool", { setting: "peekLinksFromPinnedTabs", enabled: i <= 1 });
    reveal($("excluded-row"), i !== 2, true);
  });
  // A comma, space or Return finishes a site (the Mac's token field).
  function addExcluded() {
    const input = $("excluded-add");
    const sites = input.value.split(/[\s,]+/).map((s) => s.trim().toLowerCase()).filter(Boolean);
    input.value = "";
    for (const site of sites) {
      if (/^[a-z0-9-][a-z0-9.-]{0,252}$/.test(site) && !site.endsWith(".")) {
        Birch.send("settings.list.add", { list: "peekExcludedSites", site });
      } else {
        renderStatus({ for: "peekExcludedSites", text: "“" + site + "” is not a site name.", ok: false });
      }
    }
  }
  $("excluded-add").addEventListener("keydown", (e) => {
    if (e.isComposing || e.keyCode === 229) return; // the input method's key, not ours
    if (e.key === "Enter" || e.key === "," || e.key === " ") {
      e.preventDefault();
      addExcluded();
    } else if (e.key === "Backspace" && !$("excluded-add").value && state && (state.peekExcluded || []).length) {
      const list = state.peekExcluded;
      Birch.send("settings.list.remove", { list: "peekExcludedSites", site: list[list.length - 1] });
    }
  });
  $("excluded-add").addEventListener("change", addExcluded);

  // The other site lists: the same token field, the same list messages.
  // |shown|: the list as the app last sent it.
  function tokenField(id, list, shown) {
    const input = $(id);
    const add = () => {
      const sites = input.value.split(/[\s,]+/).map((s) => s.trim().toLowerCase()).filter(Boolean);
      input.value = "";
      for (const site of sites) {
        if (/^[a-z0-9-][a-z0-9.-]{0,252}$/.test(site) && !site.endsWith(".")) {
          Birch.send("settings.list.add", { list, site });
        } else {
          renderStatus({ for: list, text: "“" + site + "” is not a site name.", ok: false });
        }
      }
    };
    input.addEventListener("keydown", (e) => {
      const sites = (state && state[shown]) || [];
      if (e.key === "Enter" || e.key === "," || e.key === " ") {
        e.preventDefault();
        add();
      } else if (e.key === "Backspace" && !input.value && sites.length) {
        Birch.send("settings.list.remove", { list, site: sites[sites.length - 1] });
      }
    });
    input.addEventListener("change", add);
  }
  tokenField("popups-add", "popupAllowedSites", "popupAllowed");
  tokenField("blocked-add", "blockingDisabledSites", "blocked");
  tokenField("scripts-add", "scriptsBlockedSites", "scriptsBlocked");

  $("zoom-reset").addEventListener("click", () => Birch.send("settings.zoom.resetall", {}));
  $("drm-toggle").addEventListener("change", (e) => Birch.send("settings.drm", { enabled: e.target.checked }));
  $("update-auto").addEventListener("change", (e) => Birch.send("update.automatic", { enabled: e.target.checked }));
  $("update-check").addEventListener("click", () => Birch.send("update.check", {}));
  $("update-install").addEventListener("click", () => Birch.send("update.install", {}));
  $("open-import").addEventListener("click", () => Birch.send("settings.import", {}));
  $("make-default").addEventListener("click", () => Birch.send("settings.defaultbrowser", {}));
  $("open-clear").addEventListener("click", () => Birch.send("settings.clear", {}));
  $("open-clear-2").addEventListener("click", () => Birch.send("settings.clear", {}));
  $("open-manage").addEventListener("click", openWebsiteData);
  $("open-manage-2").addEventListener("click", openWebsiteData);
  $("open-ubol").addEventListener("click", () => Birch.send("settings.ubol", {}));
  $("open-ubol-2").addEventListener("click", () => Birch.send("settings.ubol", {}));
  $("open-history").addEventListener("click", () => Birch.send("settings.history", {}));
  $("empty-cache").addEventListener("click", () => Birch.send("settings.cache.empty", {}));
  $("free-memory").addEventListener("click", () => Birch.send("settings.freememory", {}));
  $("shortcut-filter").addEventListener("input", applyFilter);
  $("shortcut-record").addEventListener("click", () => startRecording(chosen));
  $("shortcut-remove").addEventListener("click", () => { if (chosen) Birch.send("shortcut.set", { command: chosen, stroke: "" }); });
  $("shortcut-reset").addEventListener("click", () => { if (chosen) Birch.send("shortcut.reset", { command: chosen }); });
  $("shortcuts-reset-all").addEventListener("click", () => Birch.send("shortcut.resetall", {}));

  Birch.send("ui.ready", {});
})();
