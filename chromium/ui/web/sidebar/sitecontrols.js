// The per-site blocking controls: a 24 px shield button at the trailing edge
// of the address pill that opens a small menu (the shared .menu component).
// The app sends what to show for the selected tab ("sitecontrols.state": tab
// id, site key, flags); the menu's button answers with that same tab id and
// the new setting (siteblock.set). Site names go in with textContent only.
// Never a global switch: it acts on this tab's site alone. Nothing is drawn
// under the pill while blocking is on.
"use strict";
(() => {
  const el = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  };

  // #site-controls (the wrapper, hidden when there is nothing to offer),
  // #site-block, #site-note and #site-ubol keep their ids: the harness reads them.
  const row = el("span", "site-controls");
  row.id = "site-controls";
  row.hidden = true;
  const shield = el("button", "shield motion-glide");
  shield.id = "site-shield";
  shield.type = "button";
  shield.setAttribute("aria-haspopup", "menu");
  shield.setAttribute("aria-expanded", "false");
  shield.append(BirchIcons.icon("shield"));
  // The installed extension's button, as the Mac shows switched-on extensions
  // at the right end of the address box. Birch ships one, uBlock Origin Lite
  // (the app says so with `ubol`), and a click opens its settings: no new
  // message, no extension pop-up, nothing fetched (the sprite's puzzle piece
  // stands in for its own icon, as the Mac does when an extension has none).
  const ext = el("button", "ext-icon motion-glide");
  ext.id = "site-ext-ubol";
  ext.type = "button";
  ext.hidden = true;
  ext.title = "uBlock Origin Lite";
  ext.setAttribute("aria-label", "uBlock Origin Lite: open its settings");
  ext.append(BirchIcons.icon("puzzle"));
  const menu = el("div", "menu site-menu fades-out");
  menu.id = "site-menu";
  menu.setAttribute("role", "menu");
  menu.hidden = true;
  const button = el("button", "motion-glide site-block");
  button.id = "site-block";
  button.type = "button";
  button.setAttribute("role", "menuitem");
  const note = el("small", "site-note");
  note.id = "site-note";
  // uBlock Origin Lite's own switch lives in its settings page (normal windows).
  const ubol = el("button", "motion-glide site-ubol", "Open uBlock Origin Lite settings");
  ubol.id = "site-ubol";
  ubol.type = "button";
  ubol.setAttribute("role", "menuitem");
  ubol.hidden = true;
  menu.append(button, note, ubol);
  row.append(ext, shield, menu);

  let current = null;

  function items() {
    return Array.from(menu.querySelectorAll("button")).filter((b) => !b.hidden);
  }
  function setOpen(open, focus) {
    if (open === !menu.hidden) return;
    if (open) menu.hidden = false;
    else BirchMotion.hide(menu);
    shield.setAttribute("aria-expanded", String(open));
    if (open) {
      if (window.BirchMotion) BirchMotion.release(BirchMotion.enter(menu), menu);
      if (focus) items()[0]?.focus();
    } else if (focus) {
      shield.focus();
    }
  }

  function render(state) {
    if (!state || typeof state !== "object") return;
    current = state;
    const show = Boolean(state.canToggle && state.id && state.site);
    row.hidden = !show;
    ubol.hidden = !(show && state.ubol);
    ext.hidden = !(show && state.ubol);
    if (!show) {
      setOpen(false, false);
      return;
    }
    button.textContent = state.off
      ? `Blocking is off for ${state.site}. Turn on`
      : `Blocking is on for ${state.site}. Turn off`;
    button.setAttribute("aria-pressed", String(!state.off));
    button.dataset.off = String(Boolean(state.off));
    shield.dataset.off = String(Boolean(state.off));
    shield.replaceChildren(BirchIcons.icon(state.off ? "shield-off" : "shield"));
    const label = state.off
      ? `Blocking is off for ${state.site}. Open site controls`
      : `Blocking is on for ${state.site}. Open site controls`;
    shield.title = label;
    shield.setAttribute("aria-label", label);
    let text = "";
    if (state.off && state.private) {
      text = "Off for this site only, until you quit Birch. Not saved.";
    } else if (state.off && state.builtIn) {
      text = "Off for this site only. Birch’s built-in list skips it; every other site stays blocked.";
    } else if (state.off) {
      text = "Saved for this site only. It turns off Birch’s built-in list, which this window doesn’t use: uBlock Origin Lite keeps blocking here. To stop it, open its settings and add this site to its trusted sites.";
    }
    note.textContent = text;
    note.hidden = !text;
  }

  shield.addEventListener("click", () => setOpen(menu.hidden, true));
  row.addEventListener("keydown", (event) => {
    if (menu.hidden) return;
    if (event.key === "Escape") {
      event.preventDefault();
      event.stopPropagation();
      setOpen(false, true);
    } else if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      event.preventDefault();
      const list = items();
      const at = list.indexOf(document.activeElement);
      const step = event.key === "ArrowDown" ? 1 : -1;
      list[(at + step + list.length) % list.length]?.focus();
    }
  });
  row.addEventListener("focusout", (event) => {
    if (!menu.hidden && !row.contains(event.relatedTarget)) setOpen(false, false);
  });
  document.addEventListener("pointerdown", (event) => {
    if (!menu.hidden && !row.contains(event.target)) setOpen(false, false);
  });

  button.addEventListener("click", () => {
    if (!current || !current.id) return;
    // Turning blocking off sends enabled=false.
    Birch.send("siteblock.set", { id: current.id, enabled: Boolean(current.off) });
    setOpen(false, true);
  });

  ext.addEventListener("click", () => {
    if (current && current.id) Birch.send("ubol.open", { id: current.id });
  });

  ubol.addEventListener("click", () => {
    // Opens uBlock Origin Lite's own settings page in a new tab; the message
    // names only this tab, never a page.
    if (current && current.id) Birch.send("ubol.open", { id: current.id });
    setOpen(false, true);
  });

  Birch.on("sitecontrols.state", render);
  const pill = document.getElementById("address-pill");
  if (pill) pill.append(row);
})();
