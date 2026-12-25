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
    if (alert && !wasAlert && !reduced()) {
      // The Mac's popIn: scale 0.6, 300 ms, settle. Let go of the end state,
      // or it would keep a quiet button visible.
      const pop = window.BirchMotion?.animate(button,
        [{ transform: "scale(0.6)", opacity: 0 }, { transform: "scale(1)", opacity: 1 }],
        "settle", BirchMotion.timings.siteAlert);
      pop?.finished.then(() => pop.cancel?.(), () => {});
    }
    if (current.state === "none" && panelOpen) hidePanel();
  }

  // ---- the panel --------------------------------------------------------------------------------------
  const panel = el("div", "site-panel");
  panel.id = "site-panel";
  panel.setAttribute("role", "dialog");
  panel.hidden = true;
  document.body.append(panel);
  let autoTimer = 0;
  let hovered = false;
  panel.addEventListener("pointerenter", () => { hovered = true; clearTimeout(autoTimer); });
  panel.addEventListener("pointerleave", () => { hovered = false; });

  function row(icon, title, detail, accessory, id) {
    const r = el("div", "sp-row");
    if (id) r.id = id;
    r.append(BirchIcons.icon(icon));
    const text = el("div", "sp-text");
    text.append(el("span", "sp-title", title), el("span", "sp-detail", detail));
    r.append(text);
    if (accessory) r.append(accessory);
    return r;
  }

  function place() {
    const rect = pill.getBoundingClientRect();
    const width = Math.min(304, Math.max(220, document.documentElement.clientWidth - 16));
    panel.style.width = width + "px";
    const left = Math.max(8, Math.min(rect.left, document.documentElement.clientWidth - width - 8));
    panel.style.left = left + "px";
    panel.style.top = Math.round(rect.bottom + 6) + "px";
  }

  function render(msg) {
    if (!msg || typeof msg !== "object" || !msg.id) return;
    const wasOpen = panelOpen;
    panelOpen = true;
    button.setAttribute("aria-expanded", "true");
    panel.dataset.site = String(msg.site || "");
    panel.setAttribute("aria-label", "Site settings for " + String(msg.shown || ""));
    const kids = [];
    // header
    const head = el("div", "sp-head");
    head.append(BirchIcons.icon(msg.secure ? "shield" : "globe"));
    const name = el("div", "sp-text");
    name.append(el("span", "sp-title", String(msg.shown || "")),
      el("span", "sp-detail", msg.secure ? "Secure connection" : "Connection not secure"));
    head.append(name);
    kids.push(head);
    // blocked pop-ups
    const blocked = Number(msg.blocked) || 0;
    if (blocked > 0) {
      const card = el("div", "sp-card");
      card.id = "sp-blocked";
      const title = el("div", "sp-card-title");
      title.append(BirchIcons.icon("popup-blocked"),
        el("span", "", blocked === 1 ? "Pop-up blocked" : blocked + " pop-ups blocked"));
      card.append(title);
      card.append(el("span", "sp-detail", "This page tried to open " + (blocked === 1 ? "a window" : "windows") +
        " on its own. Allow pop-ups to let it."));
      const popups = Array.isArray(msg.popups) ? msg.popups : [];
      for (const p of popups) {
        const line = el("div", "sp-popup");
        line.append(BirchIcons.icon("window"), el("span", "sp-label", String(p.label || "")));
        const open = el("button", "sp-btn motion-glide sp-open", "Open");
        open.type = "button";
        open.setAttribute("aria-label", "Open " + String(p.label || ""));
        open.addEventListener("click", () => Birch.send("popup.open", { id: String(p.id) }));
        line.append(open);
        card.append(line);
      }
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
      allow.title = (msg.canSave === false ? "Until you quit Birch, " : "From now on, ") +
        "let " + String(msg.shown || "this site") + " open pop-ups, and open what was blocked";
      allow.addEventListener("click", () => Birch.send("popup.allowsite", { site: String(msg.site) }));
      actions.append(allow);
      card.append(actions);
      kids.push(card);
    }
    kids.push(el("div", "sp-section", "Permissions for this site"));
    // pop-ups switch
    const sw = el("button", "sp-switch motion-glide");
    sw.id = "sp-switch";
    sw.type = "button";
    sw.setAttribute("role", "switch");
    sw.setAttribute("aria-checked", String(Boolean(msg.allowed)));
    sw.setAttribute("aria-label", "Allow pop-ups on " + String(msg.shown || ""));
    sw.append(el("span", "sp-knob"));
    sw.addEventListener("click", () => Birch.send("popup.setsite", { site: String(msg.site), allowed: !msg.allowed }));
    const detail = msg.allowed
      ? "Allowed on " + String(msg.shown || "")
      : "Blocked unless you click";
    const popupsRow = row("window", "Pop-ups and new windows",
      msg.canSave === false && msg.allowed ? detail + " (until you quit)" : detail, sw, "sp-popups");
    kids.push(popupsRow);
    // location: this page only, never remembered
    kids.push(row(msg.location === "denied" || msg.location === "unavailable" ? "location-off" : "location", "Location",
      msg.location === "denied" ? "Not allowed this time"
        : msg.location === "allowed" ? "Allowed until you leave or reload"
        : msg.location === "unavailable" ? "Not available in this edition yet" : "Asks every time", null, "sp-location"));
    const settings = el("button", "sp-btn sp-plain motion-glide", "Pop-up Settings…");
    settings.type = "button";
    settings.addEventListener("click", () => {
      Birch.send("sidebar.action", { action: "settings.open", id: "", target: "", index: 0, text: "", extra: "", value: 0 });
    });
    kids.push(el("div", "sp-rule"), settings);
    panel.replaceChildren(...kids);
    place();
    panel.hidden = false;
    if (!wasOpen && window.BirchMotion && !reduced()) BirchMotion.enter(panel);
    clearTimeout(autoTimer);
    if (msg.auto && !wasOpen) {
      // Opened by a block: it leaves again after a while unless used or hovered.
      autoTimer = setTimeout(() => { if (panelOpen && !hovered) requestToggle(); }, 12000);
    }
  }

  function hidePanel() {
    clearTimeout(autoTimer);
    panelOpen = false;
    panel.hidden = true;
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
