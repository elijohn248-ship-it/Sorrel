// Clear Browsing Data (the Mac's ⇧⌘⌫, here Ctrl+Shift+Delete or the sidebar actions menu)
// and Forget This Site. A small card in the sidebar: a time range, three
// boxes, Clear. The app does the clearing and answers with one line of text
// ("clear.result"), shown as text. The card sends only the range's name, the
// three boxes and, for Forget This Site, the id of the tab it was shown for
// (clear.run / clear.forget); no address or path ever leaves the page.
// Not offered in private windows (the app tells us with canClear).
"use strict";
(() => {
  const el = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  };

  const ranges = [
    ["hour", "Last hour"],
    ["day", "Last 24 hours"],
    ["week", "Last 7 days"],
    ["fourweeks", "Last 4 weeks"],
    ["all", "All time"],
  ];

  const card = el("section", "clear-card");
  card.id = "clear-card";
  card.hidden = true;
  card.setAttribute("role", "dialog");
  card.setAttribute("aria-label", "Clear Browsing Data");
  const title = el("strong", "clear-title", "Clear Browsing Data");
  const range = el("select", "clear-range");
  range.id = "clear-range";
  range.setAttribute("aria-label", "Time range");
  for (const [value, label] of ranges) {
    const option = el("option", "", label);
    option.value = value;
    range.append(option);
  }

  function box(id, label, checked) {
    const row = el("label", "clear-box");
    const input = el("input");
    input.type = "checkbox";
    input.id = id;
    input.checked = checked;
    row.append(input, el("span", "", label));
    return { row, input };
  }
  const history = box("clear-history", "History (pages, downloads list, archived tabs)", true);
  const siteData = box("clear-site-data", "Cookies and site data", false);
  const cache = box("clear-cache", "Cached images and files", true);

  const result = el("p", "clear-result");
  result.id = "clear-result";
  result.setAttribute("role", "status");
  result.hidden = true;
  const cancel = el("button", "motion-glide clear-cancel", "Close");
  cancel.id = "clear-close";
  cancel.type = "button";
  const run = el("button", "motion-glide clear-run", "Clear Now");
  run.id = "clear-run";
  run.type = "button";
  const actions = el("div", "clear-actions");
  actions.append(cancel, run);

  const forget = el("button", "motion-glide clear-forget");
  forget.id = "clear-forget";
  forget.type = "button";
  const forgetNote = el("small", "clear-note",
    "Removes this site’s history, archived tabs, cookies and site data, and empties the cache.");
  forgetNote.id = "clear-forget-note";
  const forgetRow = el("div", "clear-forget-row");
  forgetRow.append(forget, forgetNote);

  card.append(title, range, history.row, siteData.row, cache.row, actions, result, forgetRow);

  let state = null;       // the last sitecontrols.state
  let armed = false;      // Forget This Site waits for a second click
  let working = false;
  let fromArchive = false;
  let shown = false;      // wanted on screen (the card itself stays for its exit)
  let opener = null;      // where the keyboard goes back to; none: the page

  function refresh() {
    const any = history.input.checked || siteData.input.checked || cache.input.checked;
    run.disabled = !any || working;
    const site = state && state.canToggle && state.id && state.site ? state.site : "";
    forgetRow.hidden = !site;
    forget.disabled = working;
    forget.textContent = armed ? `Click again to forget ${site}` : "Forget This Site…";
    forget.classList.toggle("armed", armed);
  }

  function disarm() {
    armed = false;
    refresh();
  }

  function open(archive = false, from = null) {
    if (!state || !state.canClear || working) return;
    if (!shown) opener = from;
    // From Archive: only History (which holds the archived tabs) starts
    // ticked. The time range is left as it is: an all-time wipe of every
    // page visited is never the default, the person picks it on purpose.
    if (archive || fromArchive) {
      history.input.checked = true;
      siteData.input.checked = false;
      cache.input.checked = !archive;
    }
    fromArchive = archive;
    result.hidden = true;
    result.textContent = "";
    armed = false;
    refresh();
    if (!shown) {
      shown = true;
      // Also takes over from an exit still playing.
      if (card.hidden) BirchDock.change(() => { card.hidden = false; });
      BirchMotion.enter(card);
    }
    card.scrollIntoView({ block: "nearest" });
    // Never Clear Now: a Return still on its way must not clear anything.
    range.focus();
  }

  function close() {
    armed = false;
    if (!shown) return;
    shown = false;
    giveKeyboardBack();
    BirchMotion.leave(card, () => {
      // Opened again meanwhile: it stays.
      if (!shown && !card.hidden) BirchDock.change(() => { card.hidden = true; });
    });
  }

  // To what opened the card; the page, if a shortcut did.
  function giveKeyboardBack() {
    if (!card.contains(document.activeElement)) return;
    if (opener?.isConnected) {
      opener.focus({ preventScroll: true });
      return;
    }
    const had = document.hasFocus();
    document.activeElement.blur();
    if (had) Birch.send("address.cancel", {});
  }

  run.addEventListener("click", () => {
    if (run.disabled) return;
    working = true;
    result.textContent = "Clearing…";
    result.hidden = false;
    refresh();
    Birch.send("clear.run", {
      range: range.value,
      history: history.input.checked,
      siteData: siteData.input.checked,
      cache: cache.input.checked,
    });
  });
  forget.addEventListener("click", () => {
    if (forget.disabled || !state || !state.id) return;
    if (!armed) {
      armed = true;
      refresh();
      return;
    }
    armed = false;
    working = true;
    result.textContent = "Clearing…";
    result.hidden = false;
    refresh();
    Birch.send("clear.forget", { id: state.id });
  });
  cancel.addEventListener("click", close);
  document.getElementById("archive-clear-data").addEventListener("click", () => {
    if (!state?.canClear || working) return;
    // The existing history option includes archived tabs. The same review
    // and confirmation screen still discloses all three history lists.
    document.getElementById("archive").close();
    open(true, document.getElementById("library-button"));
  });
  for (const control of [history.input, siteData.input, cache.input, range]) {
    control.addEventListener("change", disarm);
  }
  card.addEventListener("keydown", (event) => {
    if (event.key === "Escape") {
      event.preventDefault();
      close();
    }
  });

  Birch.on("sitecontrols.state", (next) => {
    if (!next || typeof next !== "object") return;
    state = next;
    if (!state.canClear && !card.hidden) {
      shown = false;
      card.hidden = true;
    }
    if (!state.id || !state.canToggle) armed = false;
    refresh();
    clearEntry.hidden = !state.canClear;
  });
  Birch.on("clear.show", () => open());
  Birch.on("clear.result", (data) => {
    working = false;
    if (data && typeof data.text === "string") {
      result.textContent = data.text;
      result.hidden = false;
    }
    refresh();
  });

  // The sidebar actions menu's entry.
  const clearEntry = el("button", "", "Clear Browsing Data…");
  clearEntry.id = "clear-data";
  clearEntry.type = "button";
  clearEntry.hidden = true;
  clearEntry.addEventListener("click", () => {
    const menu = document.getElementById("sidebar-menu");
    if (menu) menu.open = false;
    open(false, menu?.querySelector("summary"));
  });
  const menu = document.querySelector("#sidebar-menu .menu");
  if (menu) menu.append(clearEntry);

  document.getElementById("tabs").after(card);
  refresh();

  // Forget This Site confirmation dialog (site.forget command, Library.swift).
  const forgetDialog = document.getElementById("forget-site");
  const forgetTitle = document.getElementById("forget-site-title");
  const forgetInfo = document.getElementById("forget-site-info");
  let pendingForgetSite = "";

  Birch.on("forget.show", (data) => {
    const site = data && typeof data.site === "string" ? data.site : "";
    if (!site) return;
    pendingForgetSite = site;
    forgetTitle.textContent = "Forget " + site + "?";
    forgetInfo.textContent =
      "Aureo removes its history, archived tabs, cookies, site data, cached files and zoom level, in every space. You will be signed out of it. Open tabs stay open.";
    forgetDialog.showModal();
    BirchMotion.release(BirchMotion.enter(forgetDialog), forgetDialog);
  });
  document.getElementById("cancel-forget-site").addEventListener("click", () => {
    pendingForgetSite = "";
    forgetDialog.close();
  });
  document.getElementById("confirm-forget-site").addEventListener("click", () => {
    const site = pendingForgetSite;
    pendingForgetSite = "";
    forgetDialog.close();
    if (site) Birch.send("site.forget", { site });
  });
  forgetDialog.addEventListener("close", () => {
    if (!forgetDialog.open) pendingForgetSite = "";
  });
})();
