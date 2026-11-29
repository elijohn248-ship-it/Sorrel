// The per-site blocking toggle, under the address box. The app sends what to
// show for the selected tab ("sitecontrols.state": tab id, site key, flags);
// the button answers with that same tab id and the new setting
// (siteblock.set). Site names go in with textContent only. Never a global
// switch: it acts on this tab's site alone.
"use strict";
(() => {
  const el = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  };

  const row = el("section", "site-controls");
  row.id = "site-controls";
  row.hidden = true;
  const button = el("button", "motion-glide site-block");
  button.id = "site-block";
  button.type = "button";
  const note = el("small", "site-note");
  note.id = "site-note";
  // uBlock Origin Lite's own switch lives in its settings page (normal windows).
  const ubol = el("button", "motion-glide site-ubol", "Open uBlock Origin Lite settings");
  ubol.id = "site-ubol";
  ubol.type = "button";
  ubol.hidden = true;
  row.append(button, note, ubol);

  let current = null;

  function render(state) {
    if (!state || typeof state !== "object") return;
    current = state;
    const show = Boolean(state.canToggle && state.id && state.site);
    const arriving = show && row.hidden;
    row.hidden = !show;
    // The line settles in when it first appears; changing tabs only updates it.
    if (arriving && window.BirchMotion) BirchMotion.enter(row);
    ubol.hidden = !(show && state.ubol);
    if (!show) return;
    button.textContent = state.off
      ? `Blocking is off for ${state.site}. Turn on`
      : `Blocking is on for ${state.site}. Turn off`;
    button.setAttribute("aria-pressed", String(!state.off));
    button.dataset.off = String(Boolean(state.off));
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

  button.addEventListener("click", () => {
    if (!current || !current.id) return;
    // Turning blocking off sends enabled=false.
    Birch.send("siteblock.set", { id: current.id, enabled: Boolean(current.off) });
  });

  ubol.addEventListener("click", () => {
    // Opens uBlock Origin Lite's own settings page in a new tab; the message
    // names only this tab, never a page.
    if (current && current.id) Birch.send("ubol.open", { id: current.id });
  });

  Birch.on("sitecontrols.state", render);
  const top = document.querySelector("header.top");
  if (top) top.after(row);
})();
