// The Settings page. Talks to the app only through Birch.send / Birch.on:
//   settings.bool {setting, enabled}, settings.number {setting, value},
//   settings.search {name, template}, settings.blocked.remove {site},
//   settings.close / .clear / .import / .ubol / .freememory {},
//   settings.section {section}, shortcut.set {command, stroke},
//   shortcut.reset {command}, shortcut.resetall {}, shortcut.record {enabled},
//   update.check {} / update.install {} / update.automatic {enabled}
// (names and types are fixed in core/ui_channel.cc; the app checks every
// value again). It never sends an address except the search template, a path
// or a script. App data goes in with textContent.
"use strict";

(function () {
  const $ = (id) => document.getElementById(id);
  const card = $("card");
  const SECTIONS = ["general", "privacy", "memory", "tabs", "sidebar", "shortcuts"];

  let state = null;
  let section = "general";
  let hideAnimation = null;
  let recording = ""; // the command whose shortcut is being recorded
  let shortcutsKey = "";
  let blockedKey = "";

  const PRESETS = [
    ["DuckDuckGo", "https://duckduckgo.com/?q=%s"],
    ["Brave Search", "https://search.brave.com/search?q=%s"],
    ["Startpage", "https://www.startpage.com/do/search?q=%s"],
    ["Ecosia", "https://www.ecosia.org/search?q=%s"],
    ["Kagi", "https://kagi.com/search?q=%s"],
    ["Google", "https://www.google.com/search?q=%s"],
    ["Bing", "https://www.bing.com/search?q=%s"],
  ];
  const CHOICES = {
    sleepTabsAfterMinutes: [[0, "Never"], [15, "15 minutes"], [30, "30 minutes"], [60, "1 hour"], [120, "2 hours"],
      [240, "4 hours"], [480, "8 hours"], [1440, "1 day"]],
    archiveAfterHours: [[0, "Never"], [12, "12 hours"], [24, "24 hours"], [48, "2 days"], [168, "7 days"], [720, "30 days"]],
    removeHistoryAfterDays: [[0, "Never"], [1, "1 day"], [7, "7 days"], [30, "30 days"], [90, "90 days"], [365, "1 year"]],
  };
  const UNITS = { sidebarHoverEdgeWidth: " px", sidebarOvershootReach: " px", sidebarHideDelay: " s", sidebarAnimationDuration: " s" };

  function el(tag, className, text) {
    const e = document.createElement(tag);
    if (className) e.className = className;
    if (text !== undefined) e.textContent = text;
    return e;
  }

  function look(msg) {
    const root = document.documentElement;
    BirchTheme.apply(msg);
    const colors = Array.isArray(msg.colors) ? msg.colors : [];
    if (colors.length) {
      root.style.setProperty("--wash-a", colors[0] + "33");
      root.style.setProperty("--wash-b", colors[colors.length - 1] + "1f");
    } else {
      root.style.removeProperty("--wash-a");
      root.style.removeProperty("--wash-b");
    }
  }

  // ---- sections ------------------------------------------------------------------------

  function showSection(name, tell) {
    if (!SECTIONS.includes(name)) name = "general";
    const changed = name !== section;
    section = name;
    for (const b of document.querySelectorAll("#nav button")) {
      b.setAttribute("aria-selected", String(b.dataset.section === name));
      b.tabIndex = b.dataset.section === name ? 0 : -1;
      // The window takes the section's name, as the Mac's Settings window does.
      if (b.dataset.section === name) $("title").textContent = b.textContent;
    }
    for (const p of document.querySelectorAll(".pane")) {
      const on = p.dataset.section === name;
      p.hidden = !on;
      if (on && changed) BirchMotion.animate(p, [{ opacity: 0, transform: "translateY(6px)" }, { opacity: 1, transform: "none" }], "settle");
    }
    if (changed) stopRecording();
    if (tell && changed) Birch.send("settings.section", { section: name });
  }

  // ---- controls ------------------------------------------------------------------------

  function fillChoices(select, key, current) {
    const list = CHOICES[key].slice();
    if (!list.some((c) => c[0] === current)) list.push([current, "Custom (" + current + ")"]);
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

  function readout(input) {
    const out = document.querySelector('output[data-for="' + input.dataset.setting + '"]');
    if (!out) return;
    const v = Number(input.value);
    const unit = UNITS[input.dataset.setting] || "";
    out.textContent = (Number.isInteger(v) ? String(v) : v.toFixed(2)) + unit;
    input.setAttribute("aria-valuetext", out.textContent);
  }

  function renderValues(values) {
    for (const input of document.querySelectorAll("input.switch[data-setting]")) {
      input.checked = Boolean(values[input.dataset.setting]);
    }
    for (const select of document.querySelectorAll("select[data-setting]")) {
      fillChoices(select, select.dataset.setting, Number(values[select.dataset.setting]));
    }
    for (const input of document.querySelectorAll('input[type="range"][data-setting]')) {
      if (document.activeElement !== input) input.value = String(values[input.dataset.setting]);
      readout(input);
    }
    const name = $("engine-name");
    const url = $("engine-url");
    if (document.activeElement !== name) name.value = String(values.searchEngineName || "");
    if (document.activeElement !== url) url.value = String(values.searchEngineURL || "");
    syncPreset();
  }

  function syncPreset() {
    const preset = $("engine-preset");
    const index = PRESETS.findIndex((p) => p[1] === $("engine-url").value && p[0] === $("engine-name").value);
    preset.value = index >= 0 ? String(index) : "custom";
  }

  function buildPresets() {
    const preset = $("engine-preset");
    PRESETS.forEach((p, i) => {
      const o = el("option", "", p[0]);
      o.value = String(i);
      preset.appendChild(o);
    });
    const custom = el("option", "", "Custom");
    custom.value = "custom";
    preset.appendChild(custom);
  }

  function renderStatus(message) {
    for (const s of document.querySelectorAll(".status")) {
      const mine = message && message.for === s.dataset.for;
      s.textContent = mine ? String(message.text || "") : "";
      s.classList.toggle("ok", Boolean(mine && message.ok));
    }
  }

  function renderBlocked(sites) {
    const key = JSON.stringify(sites);
    $("blocked-empty").hidden = sites.length > 0;
    $("blocked").hidden = sites.length === 0;
    if (key === blockedKey) return;
    blockedKey = key;
    const list = $("blocked");
    list.replaceChildren();
    for (const site of sites) {
      const li = el("li");
      li.dataset.site = site;
      li.appendChild(el("span", "", site));
      const b = el("button", "", "Remove");
      b.type = "button";
      b.setAttribute("aria-label", "Turn blocking back on for " + site);
      b.addEventListener("click", () => Birch.send("settings.blocked.remove", { site }));
      li.appendChild(b);
      list.appendChild(li);
    }
  }

  function renderUpdate(update) {
    const supported = Boolean(update && update.supported);
    $("update-group").hidden = !supported;
    if (!supported) return;
    $("update-auto").checked = Boolean(update.automatic);
    const message = $("update-message");
    message.textContent = update.status === "idle" ? "" : String(update.message || "");
    $("update-check").disabled = Boolean(update.busy);
    $("update-check").textContent = update.busy ? "Please wait…" : "Check for updates";
    $("update-install").hidden = !update.canInstall;
    $("update-install").disabled = Boolean(update.busy);
  }

  // ---- shortcuts -----------------------------------------------------------------------

  function renderShortcuts(rows) {
    const key = JSON.stringify(rows);
    if (key === shortcutsKey) return;
    shortcutsKey = key;
    const list = $("shortcuts");
    list.replaceChildren();
    for (const r of rows) {
      const li = el("li");
      li.dataset.command = r.id;
      li.dataset.custom = String(Boolean(r.custom));
      li.appendChild(el("span", "title", r.title));
      const keys = el("button", "keys", r.shown);
      keys.type = "button";
      keys.dataset.record = "";
      keys.setAttribute("aria-label", "Change the shortcut for " + r.title);
      keys.addEventListener("click", () => startRecording(r.id));
      li.appendChild(keys);
      const remove = el("button", "mini");
      remove.append(BirchIcons.icon("close-sm"));
      remove.type = "button";
      remove.dataset.clear = "";
      remove.title = "Remove the shortcut";
      remove.setAttribute("aria-label", "Remove the shortcut for " + r.title);
      remove.hidden = r.strokes.length === 0;
      remove.addEventListener("click", () => Birch.send("shortcut.set", { command: r.id, stroke: "" }));
      li.appendChild(remove);
      const reset = el("button", "mini", "Reset");
      reset.type = "button";
      reset.dataset.reset = "";
      reset.setAttribute("aria-label", "Reset the shortcut for " + r.title);
      reset.addEventListener("click", () => Birch.send("shortcut.reset", { command: r.id }));
      li.appendChild(reset);
      list.appendChild(li);
    }
    applyFilter();
    markRecording();
  }

  function applyFilter() {
    const q = $("shortcut-filter").value.trim().toLowerCase();
    for (const li of $("shortcuts").children) {
      const title = li.querySelector(".title").textContent.toLowerCase();
      li.hidden = q !== "" && !title.includes(q);
    }
  }

  function markRecording() {
    for (const li of $("shortcuts").children) {
      const on = li.dataset.command === recording;
      li.classList.toggle("recording", on);
      const keys = li.querySelector(".keys");
      if (on) keys.textContent = "Press keys… (Esc to cancel)";
    }
  }

  function startRecording(command) {
    if (recording === command) return;
    recording = command;
    Birch.send("shortcut.record", { enabled: true });
    markRecording();
  }

  function stopRecording() {
    if (!recording) return;
    recording = "";
    Birch.send("shortcut.record", { enabled: false });
    shortcutsKey = ""; // draw the labels again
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
      Birch.send("settings.close", {});
    }
  }, true);

  // ---- the whole page ---------------------------------------------------------------------

  function render(msg) {
    look(msg);
    state = msg;
    renderValues(msg.values || {});
    renderBlocked(msg.blocked || []);
    renderUpdate(msg.update);
    $("ubol-row").hidden = !msg.ubol;
    if (msg.freed) $("freed").textContent = msg.freed;
    renderStatus(msg.message);
    renderShortcuts(msg.shortcuts || []);
    if (msg.section && msg.section !== section) showSection(msg.section, false);
  }

  Birch.on("settings.state", (msg) => {
    if (!msg) return;
    if (hideAnimation) {
      hideAnimation.cancel();
      hideAnimation = null;
    }
    const opening = card.hidden;
    card.hidden = false;
    if (opening) recording = "";
    render(msg);
    if (opening) {
      showSection(msg.section || "general", false);
      BirchMotion.enter(card);
      // Focus the window, not a control: the Mac shows no ring until the
      // keyboard moves (Tab reaches the section tabs first).
      card.focus({ preventScroll: true });
    }
  });

  Birch.on("settings.hide", () => {
    recording = "";
    hideAnimation = BirchMotion.animate(card, [{ opacity: 1, transform: "none" },
                                               { opacity: 0, transform: "scale(0.97)" }], "leave");
    hideAnimation.finished.then(() => { if (hideAnimation) card.hidden = true; }, () => {});
  });

  // ---- events --------------------------------------------------------------------------------

  buildPresets();
  for (const b of document.querySelectorAll("#nav button")) {
    b.addEventListener("click", () => showSection(b.dataset.section, true));
  }
  $("nav").addEventListener("keydown", (e) => {
    const i = SECTIONS.indexOf(section);
    if (["ArrowDown", "ArrowUp", "ArrowRight", "ArrowLeft"].includes(e.key)) {
      e.preventDefault();
      const forward = e.key === "ArrowDown" || e.key === "ArrowRight";
      const next = SECTIONS[(i + (forward ? 1 : SECTIONS.length - 1)) % SECTIONS.length];
      showSection(next, true);
      document.querySelector('#nav button[data-section="' + next + '"]').focus();
    }
  });
  $("close").addEventListener("click", () => Birch.send("settings.close", {}));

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

  $("engine-preset").addEventListener("change", () => {
    const p = PRESETS[Number($("engine-preset").value)];
    if (!p) return;
    $("engine-name").value = p[0];
    $("engine-url").value = p[1];
  });
  for (const id of ["engine-name", "engine-url"]) $(id).addEventListener("input", syncPreset);
  // The same rules as the app (core/settings_edit.cc); the app checks again.
  function templateProblem(t) {
    if (t.length > 512 || /[\s"<>\\`\u0000-\u001f\u007f-\uffff]/.test(t)) return "The address may only use plain characters, with no spaces.";
    if (!t.startsWith("https://")) return "The address must start with https://";
    const authority = t.slice(8).split(/[/?#]/)[0];
    if (!authority) return "The address needs a website name.";
    if (!/^[A-Za-z0-9.:-]+$/.test(authority)) return authority.includes("%") && t.includes("%s")
      ? "The search cannot go in the website name." : "The website name has characters it cannot have.";
    if (!t.includes("%s")) return "The address must contain %s where the search goes.";
    return "";
  }
  function saveEngine() {
    const name = $("engine-name").value.trim();
    const problem = !name || name.length > 48 ? "Give the search engine a name (up to 48 characters)." : templateProblem($("engine-url").value.trim());
    if (problem) {
      renderStatus({ for: "search", text: problem, ok: false });
      return;
    }
    Birch.send("settings.search", { name: $("engine-name").value.trim(), template: $("engine-url").value.trim() });
  }
  $("engine-save").addEventListener("click", saveEngine);
  for (const id of ["engine-name", "engine-url"]) {
    $(id).addEventListener("keydown", (e) => { if (e.key === "Enter") { e.preventDefault(); saveEngine(); } });
  }

  $("update-auto").addEventListener("change", (e) => Birch.send("update.automatic", { enabled: e.target.checked }));
  $("update-check").addEventListener("click", () => Birch.send("update.check", {}));
  $("update-install").addEventListener("click", () => Birch.send("update.install", {}));
  $("open-import").addEventListener("click", () => Birch.send("settings.import", {}));
  $("open-clear").addEventListener("click", () => Birch.send("settings.clear", {}));
  $("open-ubol").addEventListener("click", () => Birch.send("settings.ubol", {}));
  $("free-memory").addEventListener("click", () => Birch.send("settings.freememory", {}));
  $("shortcut-filter").addEventListener("input", applyFilter);
  $("shortcuts-reset-all").addEventListener("click", () => Birch.send("shortcut.resetall", {}));

  Birch.send("ui.ready", {});
})();
