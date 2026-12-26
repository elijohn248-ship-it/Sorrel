// The address box's site button and the site panel that drops out of it (the
// Mac's SitePanel.swift): blocked pop-ups with Open / Open All / Always Allow,
// a per-site pop-ups switch, and the page's location line (this page only,
// never remembered). The app sends:
//   sitebutton.state {id, state: none|quiet|blocked|location, count, site}
//   sitepanel.show   {id, site, shown, secure, popups: [{id, label}], blocked,
//                     allowed, canSave, location: none|denied|allowed|unavailable, auto}
//   sitepanel.close  {}
// and gets sitepanel.open {} (the button, a right-click on the address box, or
// a click outside while the panel shows: the window toggles it), popup.open
// {id}, popup.openall {}, popup.allowsite {site}, popup.setsite {site, allowed}.
// Esc is the window's (a held accelerator), as for the find bar. Everything the
// page puts on screen goes in with textContent; addresses are labels only.
"use strict";
(() => {
  const el = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  };
  const reduced = () => window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const pill = document.getElementById("address-pill");
  if (!pill) return;

  // ---- the site button -----------------------------------------------------------------------------
  const button = el("button", "site-button motion-glide");
  button.id = "site-button";
  button.type = "button";
  button.hidden = true;
  button.setAttribute("aria-haspopup", "dialog");
  button.setAttribute("aria-expanded", "false");
  button.setAttribute("aria-label", "Site settings");
  button.append(BirchIcons.icon("site-sliders"));
  pill.insertBefore(button, document.getElementById("site-controls"));

  let current = { id: "", state: "none", count: 0, site: "" };
  let panelOpen = false;

  function alertState(s) { return s === "blocked" || s === "location"; }

  function renderButton(msg) {
    if (!msg || typeof msg !== "object") return;
    const was = current;
    current = { id: String(msg.id || ""), state: String(msg.state || "none"), count: Number(msg.count) || 0, site: String(msg.site || "") };
    button.dataset.state = current.state;
    const alert = alertState(current.state);
    const wasAlert = alertState(was.state);
    // "quiet" shows only while the pointer is on the address box (CSS).
    button.hidden = current.state === "none";
    button.dataset.alert = String(alert);
    let icon = "site-sliders";
    let tip = current.state === "none" ? "" : "Site settings";
    if (current.state === "blocked") {
      icon = "popup-blocked";
      tip = (current.count === 1 ? "Pop-up blocked" : current.count + " pop-ups blocked") +
        (current.site ? " on " + current.site : "");
    } else if (current.state === "location") {
      icon = "location";
      tip = "This page may use your location until you leave or reload";
    }
    button.replaceChildren(BirchIcons.icon(icon));
    button.title = tip;
    button.setAttribute("aria-label", tip || "Site settings");
    if (alert && !wasAlert) {
      BirchMotion.release(BirchMotion.animate(button, [
        { transform: "scale(0.6)", opacity: 0 }, { transform: "scale(1)", opacity: 1 },
      ], "settle", 300), button);
    }
    if (current.state === "none" && panelOpen) hidePanel();
  }

  // ---- the panel --------------------------------------------------------------------------------------
  const panel = el("div", "site-panel fades-out");
  panel.id = "site-panel";
  panel.setAttribute("role", "dialog");
  panel.tabIndex = -1;
  panel.hidden = true;
  document.body.append(panel);
  const MIN_LIST = 56;       // px: two blocked pop-ups stay in sight
  let autoTimer = 0;
  let hovered = false;
  panel.addEventListener("pointerenter", () => { hovered = true; clearTimeout(autoTimer); });
  panel.addEventListener("pointerleave", () => { hovered = false; });

  // The parts that stay are made once and changed in place, so the switch
  // slides, and the keyboard keeps its place, when the app sends a new state.
  function row(accessory, id) {
    const r = el("div", "sp-row");
    if (id) r.id = id;
    const text = el("div", "sp-text");
    const title = el("span", "sp-title"), detail = el("span", "sp-detail");
    text.append(title, detail);
    r.append(BirchIcons.icon("globe"), text);
    if (accessory) r.append(accessory);
    let shownIcon = "globe";
    return { el: r, set(icon, titleText, detailText) {
      if (icon !== shownIcon) r.firstChild.replaceWith(BirchIcons.icon(icon));
      shownIcon = icon;
      title.textContent = titleText;
      detail.textContent = detailText;
    } };
  }

  let shown = {};            // the last sitepanel.show
  let blockedCard = null, blockedList = null, blockedKey = "";
  const head = row(null, "");
  head.el.className = "sp-head";
  const sw = el("button", "sp-switch motion-glide");
  sw.id = "sp-switch";
  sw.type = "button";
  sw.setAttribute("role", "switch");
  sw.append(el("span", "sp-knob"));
  sw.addEventListener("click", () => Birch.send("popup.setsite", { site: String(shown.site), allowed: !shown.allowed }));
  const popupsRow = row(sw, "sp-popups");
  const locationRow = row(null, "sp-location");  // this page only, never remembered
  const settings = el("button", "sp-btn sp-plain motion-glide", "Pop-up Settings…");
  settings.type = "button";
  settings.addEventListener("click", () => {
    Birch.send("sidebar.action", { action: "settings.open", id: "", target: "", index: 0, text: "", extra: "", value: 0 });
  });
  panel.append(head.el, el("div", "sp-section", "Permissions for this site"), popupsRow.el, locationRow.el,
    el("div", "sp-rule"), settings);

  function blockedCardFor(msg, blocked) {
    const card = el("div", "sp-card");
    card.id = "sp-blocked";
    const title = el("div", "sp-card-title");
    title.append(BirchIcons.icon("popup-blocked"),
      el("span", "", blocked === 1 ? "Pop-up blocked" : blocked + " pop-ups blocked"));
    card.append(title);
    card.append(el("span", "sp-detail", "This page tried to open " + (blocked === 1 ? "a window" : "windows") +
      " on its own. Allow pop-ups to let it."));
    const popups = Array.isArray(msg.popups) ? msg.popups : [];
    const list = el("div", "sp-list");
    for (const p of popups) {
      const line = el("div", "sp-popup");
      const label = el("span", "sp-label", String(p.label || ""));
      label.title = label.textContent;
      line.append(BirchIcons.icon("window"), label);
      const open = el("button", "sp-btn motion-glide sp-open", "Open");
      open.type = "button";
      open.dataset.popup = String(p.id);
      open.setAttribute("aria-label", "Open " + String(p.label || ""));
      open.addEventListener("click", () => Birch.send("popup.open", { id: String(p.id) }));
      line.append(open);
      list.append(line);
    }
    if (popups.length) card.append(list);
    const actions = el("div", "sp-actions");
    if (popups.length > 1 || blocked > 1 && popups.length > 0) {
      const all = el("button", "sp-btn motion-glide", "Open All");
      all.type = "button";
      all.id = "sp-open-all";
      all.addEventListener("click", () => Birch.send("popup.openall", {}));
      actions.append(all);
    }
    const allow = el("button", "sp-btn sp-primary motion-glide", "Always Allow");
    allow.type = "button";
    allow.id = "sp-always";
    allow.title = (msg.canSave === false ? "Until you quit Aureo, " : "From now on, ") +
      "let " + String(msg.shown || "this site") + " open pop-ups, and open what was blocked";
    allow.addEventListener("click", () => Birch.send("popup.allowsite", { site: String(msg.site) }));
    actions.append(allow);
    card.append(actions);
    blockedList = popups.length ? list : null;
    return card;
  }

  // Only the blocked list is rebuilt, and only when it changed; a button in
  // it that had the keyboard hands it to the same one, or the next in line.
  function renderBlocked(msg) {
    const blocked = Number(msg.blocked) || 0;
    const key = blocked > 0 ? JSON.stringify([blocked, msg.popups, msg.canSave, msg.shown, msg.site]) : "";
    if (key === blockedKey) return;
    blockedKey = key;
    const focused = blockedCard && blockedCard.contains(document.activeElement) ? document.activeElement : null;
    const at = focused ? [...blockedCard.querySelectorAll(".sp-open")].indexOf(focused) : -1;
    const scrolled = blockedList ? blockedList.scrollTop : 0;
    blockedCard?.remove();
    blockedCard = blockedList = null;
    if (blocked > 0) {
      blockedCard = blockedCardFor(msg, blocked);
      head.el.after(blockedCard);
      if (blockedList) blockedList.scrollTop = scrolled;
    }
    if (!focused) return;
    const opens = blockedCard ? [...blockedCard.querySelectorAll(".sp-open")] : [];
    const next = (focused.id && document.getElementById(focused.id)) ||
      opens.find((b) => b.dataset.popup === focused.dataset.popup) ||
      (at >= 0 && opens[Math.min(at, opens.length - 1)]) ||
      document.getElementById("sp-always") || sw;
    next.focus({ preventScroll: true });
  }

  // Under the address box, never past the window's bottom: a long list of
  // blocked pop-ups scrolls by itself, so the switch below it stays in sight;
  // a window too short even for that scrolls the panel.
  function place() {
    const rect = pill.getBoundingClientRect();
    const page = document.documentElement;
    const width = Math.min(304, Math.max(220, page.clientWidth - 16));
    panel.style.width = width + "px";
    const left = Math.max(8, Math.min(rect.left, page.clientWidth - width - 8));
    const top = Math.round(rect.bottom + 6);
    const room = Math.max(80, page.clientHeight - top - 8);
    panel.style.left = left + "px";
    panel.style.top = top + "px";
    if (blockedList) blockedList.style.maxHeight = "";
    panel.style.maxHeight = "";
    const over = panel.offsetHeight - room;
    if (over > 0 && blockedList) {
      blockedList.style.maxHeight = Math.max(MIN_LIST, blockedList.offsetHeight - over) + "px";
    }
    panel.style.maxHeight = room + "px";
  }

  function render(msg) {
    if (!msg || typeof msg !== "object" || !msg.id) return;
    const wasOpen = panelOpen;
    panelOpen = true;
    shown = msg;
    button.setAttribute("aria-expanded", "true");
    panel.dataset.site = String(msg.site || "");
    const site = String(msg.shown || "");
    panel.setAttribute("aria-label", "Site settings for " + site);
    head.set(msg.secure ? "shield" : "globe", site, msg.secure ? "Secure connection" : "Connection not secure");
    renderBlocked(msg);
    // pop-ups switch
    sw.setAttribute("aria-checked", String(Boolean(msg.allowed)));
    sw.setAttribute("aria-label", "Allow pop-ups on " + site);
    const detail = msg.allowed ? "Allowed on " + site : "Blocked unless you click";
    popupsRow.set("window", "Pop-ups and new windows",
      msg.canSave === false && msg.allowed ? detail + " (until you quit)" : detail);
    locationRow.set(msg.location === "denied" || msg.location === "unavailable" ? "location-off" : "location", "Location",
      msg.location === "denied" ? "Not allowed this time"
        : msg.location === "allowed" ? "Allowed until you leave or reload"
        : msg.location === "unavailable" ? "Not available in this edition yet" : "Asks every time");
    panel.hidden = false;
    place();
    if (!wasOpen) {
      if (!reduced()) BirchMotion.release(BirchMotion.enter(panel), panel);
      // Asked for, the panel takes the keyboard; one that opened by itself
      // (a pop-up was blocked) leaves it where it is.
      if (!msg.auto) panel.focus({ preventScroll: true });
    }
    clearTimeout(autoTimer);
    if (msg.auto && !wasOpen) {
      // Opened by a block: it leaves again after a while unless used or hovered.
      autoTimer = setTimeout(() => {
        if (panelOpen && !hovered && !panel.contains(document.activeElement)) requestToggle();
      }, 12000);
    }
  }

  function hidePanel() {
    clearTimeout(autoTimer);
    panelOpen = false;
    const held = panel.contains(document.activeElement);
    BirchMotion.hide(panel);
    if (held && !button.hidden) button.focus({ preventScroll: true });
    button.setAttribute("aria-expanded", "false");
  }

  // The window owns whether the panel shows (it also holds Esc): the page asks
  // it to flip and hides on sitepanel.close.
  function requestToggle() { Birch.send("sitepanel.open", {}); }

  button.addEventListener("click", () => { if (current.state !== "none") requestToggle(); });
  pill.addEventListener("contextmenu", (event) => {
    if (current.state === "none") return;
    event.preventDefault();
    requestToggle();
  });
  document.addEventListener("pointerdown", (event) => {
    if (!panelOpen || panel.contains(event.target) || button.contains(event.target)) return;
    if (pill.contains(event.target) && event.button === 2) return;  // the right-click handler decides
    requestToggle();
  });
  window.addEventListener("resize", () => { if (panelOpen) place(); });

  Birch.on("sitebutton.state", renderButton);
  Birch.on("sitepanel.show", render);
  Birch.on("sitepanel.close", hidePanel);
})();
