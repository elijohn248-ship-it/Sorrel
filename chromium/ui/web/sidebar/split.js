// Split view in the sidebar: the tab rows' context menu ("Open in Split View",
// "Separate Split View") and the short message ("toast") the app shows when a
// split is refused. App text goes in with textContent. Messages are the
// sidebar's own `sidebar.action` (split.open / split.separate, each with one
// tab or split id), nothing else.
"use strict";

(function () {
  const tabsEl = document.getElementById("tabs");
  const menu = document.getElementById("row-menu");
  const toast = document.getElementById("toast");
  let toastTimer = 0;

  function action(name, id) {
    Birch.send("sidebar.action", { action: name, id, target: "", index: 0, text: "", extra: "", value: 0 });
  }

  function closeMenu() {
    if (menu.hidden) return;
    menu.hidden = true;
    menu.replaceChildren();
  }

  function openMenu(x, y, items) {
    menu.replaceChildren();
    for (const item of items) {
      const button = document.createElement("button");
      button.type = "button";
      button.setAttribute("role", "menuitem");
      button.textContent = item.label;
      button.disabled = Boolean(item.disabled);
      button.addEventListener("click", () => {
        closeMenu();
        item.run();
      });
      menu.append(button);
    }
    menu.hidden = false;
    const box = menu.getBoundingClientRect();
    menu.style.left = `${Math.max(4, Math.min(x, window.innerWidth - box.width - 4))}px`;
    menu.style.top = `${Math.max(4, Math.min(y, window.innerHeight - box.height - 4))}px`;
    if (window.BirchMotion) BirchMotion.enter(menu);
    menu.querySelector("button:not(:disabled)")?.focus();
  }

  tabsEl.addEventListener("contextmenu", (event) => {
    const li = event.target.closest && event.target.closest("li.tab");
    if (!li) return;
    const kind = li.dataset.kind;
    let items = [];
    if (kind === "split") {
      items = [{ label: "Separate Split View", run: () => action("split.separate", li.dataset.item) }];
    } else if (kind === "today" || kind === "pinned") {
      // The tab joins the one on screen, so it cannot join itself.
      items = [{
        label: "Open in Split View",
        disabled: li.classList.contains("selected"),
        run: () => action("split.open", li.dataset.target),
      }];
    }
    if (!items.length) return;
    event.preventDefault();
    openMenu(event.clientX, event.clientY, items);
  });
  document.addEventListener("pointerdown", (event) => {
    if (!menu.contains(event.target)) closeMenu();
  });
  document.addEventListener("keydown", (event) => {
    if (event.key === "Escape") closeMenu();
  });
  window.addEventListener("blur", closeMenu);

  // toast: {text}
  Birch.on("toast", (msg) => {
    toast.textContent = String((msg && msg.text) || "");
    toast.hidden = false;
    // The Mac's toast: 300 ms in and out, gone by itself after 2.6 s.
    if (window.BirchMotion) BirchMotion.enter(toast, BirchMotion.timings.toast);
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => {
      if (window.BirchMotion) BirchMotion.leave(toast, () => { toast.hidden = true; }, BirchMotion.timings.toast);
      else toast.hidden = true;
    }, 2600);
  });
})();
