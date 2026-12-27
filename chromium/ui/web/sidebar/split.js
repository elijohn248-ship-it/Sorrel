// Sidebar row context menus (tab rows, favorite tiles, split rows) matching
// the Mac's Sidebar.swift menu(for item:), splitMenuItem, and splitMenu(for:),
// plus the #toast banner. Built solely from app-sent state facts, rendered with
// textContent only, using the shared .menu component and BirchMotion.
"use strict";

(function () {
  const tabsEl = document.getElementById("tabs");
  const menu = document.getElementById("row-menu");
  const toast = document.getElementById("toast");
  let latestState = null;
  let toastTimer = 0;
  let activeSub = null;
  let activeSubTrigger = null;
  let menuAnchor = null;
  let menuRow = null;    // the row the open menu is for, if it is a row's menu
  let menuPlace = "";    // the spaces and the current one when it opened

  function action(name, id, target = "", value = 0) {
    Birch.send("sidebar.action", {
      action: name,
      id,
      target,
      index: 0,
      text: "",
      extra: "",
      value,
    });
  }

  function closeSubmenu() {
    if (!activeSub) return;
    activeSub.remove();
    if (activeSubTrigger) activeSubTrigger.setAttribute("aria-expanded", "false");
    activeSub = null;
    activeSubTrigger = null;
  }

  function closeMenu(restoreFocus = false) {
    if (menu.hidden) { closeSubmenu(); return; }
    // Its rows stay for the fade; the next menu replaces them. An open
    // submenu fades with it, then goes.
    if (activeSub) {
      const sub = activeSub;
      BirchMotion.hide(sub);
      const gone = () => sub.remove();
      Promise.all(sub.getAnimations().map((a) => a.finished)).then(gone, gone);
    }
    if (activeSubTrigger) activeSubTrigger.setAttribute("aria-expanded", "false");
    activeSub = null;
    activeSubTrigger = null;
    BirchMotion.hide(menu);
    if (restoreFocus) menuAnchor?.focus({ preventScroll: true });
    menuAnchor = null;
    menuRow = null;
  }

  // The open submenu is part of the menu, though it stands beside it in the page.
  function inMenu(node) {
    return menu.contains(node) || Boolean(activeSub && activeSub.contains(node));
  }

  function clampPosition(x, y, box) {
    const left = Math.max(4, Math.min(x, window.innerWidth - box.width - 4));
    const top = Math.max(4, Math.min(y, window.innerHeight - box.height - 4));
    return { left, top };
  }

  // Where a row of the menu stands once the menu's entrance is over.
  function restingBox(button) {
    const left = menu.offsetLeft + menu.clientLeft + button.offsetLeft;
    const top = menu.offsetTop + menu.clientTop + button.offsetTop - menu.scrollTop;
    return { left, top, right: left + button.offsetWidth };
  }

  function enabledButtons(container) {
    return Array.from(container.children).filter(
      (el) => el.tagName === "BUTTON" && !el.disabled
    );
  }

  function normalizeItems(items) {
    const out = [];
    for (const item of items) {
      if (item.type === "separator") {
        if (out.length && out[out.length - 1].type !== "separator") {
          out.push(item);
        }
      } else {
        out.push(item);
      }
    }
    if (out.length && out[out.length - 1].type === "separator") out.pop();
    return out;
  }

  function populateContainer(container, items, isSubmenu) {
    container.replaceChildren();
    for (const item of normalizeItems(items)) {
      if (item.type === "separator") {
        const sep = document.createElement("div");
        sep.className = "menu-sep";
        sep.setAttribute("role", "separator");
        container.append(sep);
        continue;
      }
      const button = document.createElement("button");
      button.type = "button";
      button.setAttribute("role", item.checked === undefined ? "menuitem" : "menuitemcheckbox");
      if (item.checked !== undefined) button.setAttribute("aria-checked", String(item.checked));
      const label = document.createElement("span");
      label.className = "menu-label";
      label.textContent = item.label;
      button.append(label);
      button.disabled = Boolean(item.disabled);
      if (item.checked) {
        const check = BirchIcons.icon("check");
        check.classList.add("menu-check");
        button.append(check);
      }
      if (Array.isArray(item.submenu) && item.submenu.length) {
        button.setAttribute("aria-haspopup", "menu");
        button.setAttribute("aria-expanded", "false");
        const arrow = BirchIcons.icon("command");
        arrow.classList.add("menu-arrow");
        button.append(arrow);
        const openSub = (focusFirst) => {
          if (button.disabled) return;
          if (activeSubTrigger === button && activeSub && !activeSub.hidden) {
            if (focusFirst) enabledButtons(activeSub)[0]?.focus();
            return;
          }
          closeSubmenu();
          const sub = document.createElement("div");
          sub.className = "menu row-menu row-submenu fades-out";
          sub.setAttribute("role", "menu");
          sub.setAttribute("aria-label", item.label);
          populateContainer(sub, item.submenu, true);
          // Beside the menu, not in it: while the menu's entrance runs, its
          // transform would be what `position: fixed` is measured from.
          document.body.append(sub);
          sub.hidden = false;
          const parentBox = restingBox(button);
          const subBox = sub.getBoundingClientRect();
          let x = parentBox.right - 2;
          if (x + subBox.width > window.innerWidth - 4) {
            x = Math.max(4, parentBox.left - subBox.width + 2);
          }
          const pos = clampPosition(x, parentBox.top - 4, subBox);
          sub.style.left = `${pos.left}px`;
          sub.style.top = `${pos.top}px`;
          button.setAttribute("aria-expanded", "true");
          activeSub = sub;
          activeSubTrigger = button;
          BirchMotion.enter(sub);
          if (focusFirst) enabledButtons(sub)[0]?.focus();
        };
        button.addEventListener("mouseenter", () => openSub(false));
        button.addEventListener("click", (e) => {
          e.stopPropagation();
          openSub(true);
        });
      } else {
        if (!isSubmenu) {
          button.addEventListener("mouseenter", closeSubmenu);
        }
        button.addEventListener("click", () => {
          closeMenu(true);
          item.run?.();
        });
      }
      container.append(button);
    }
  }

  // What every menu here is about: the space on screen, and which spaces exist.
  function placeOf(state) {
    return JSON.stringify([
      state?.currentSpace || "",
      (state?.spaces || []).map((space) => space.id),
    ]);
  }

  function openMenu(x, y, items, anchor = null, row = null) {
    closeSubmenu();
    populateContainer(menu, items, false);
    if (!menu.children.length) return;
    menuAnchor = anchor;
    menuRow = row;
    menuPlace = placeOf(latestState);
    menu.hidden = false;
    menu.tabIndex = -1;
    const box = menu.getBoundingClientRect();
    const pos = clampPosition(x, y, box);
    menu.style.left = `${pos.left}px`;
    menu.style.top = `${pos.top}px`;
    BirchMotion.enter(menu);
    menu.focus({ preventScroll: true });
  }

  window.BirchSidebarMenu = {
    openAt: (x, y, items, anchor = null) => openMenu(x, y, items, anchor),
    openFrom(anchor, items, above = false) {
      const box = anchor.getBoundingClientRect();
      openMenu(box.left, above ? window.innerHeight : box.bottom + 4, items, anchor);
    },
  };

  function findRow(kind, id, target) {
    if (!latestState || !Array.isArray(latestState.rows)) return null;
    return latestState.rows.find(
      (r) => r.kind === kind && (r.id || "") === id && (r.target || "") === target
    ) || null;
  }

  function findRowForElement(li) {
    return findRow(li.dataset.kind || "", li.dataset.item || "", li.dataset.target || "");
  }

  function splitSubmenuForTab(row) {
    if (!row.canSplit || row.favorite || !latestState) return null;
    const selected = latestState.selected || "";
    const selectedCanSplit = Boolean(latestState.selectedCanSplit);
    const others = (latestState.rows || []).filter(
      (r) => r.target && r.target !== row.target && r.target !== selected && r.canSplit
    );
    const sub = [];
    if (selected && selected !== row.target && selectedCanSplit) {
      sub.push({
        label: "Beside Current Tab",
        run: () => action("split.open", row.target, "", 0),
      });
      sub.push({
        label: "Beside Current Tab, Stacked",
        run: () => action("split.open", row.target, "", 1),
      });
      if (others.length) sub.push({ type: "separator" });
    }
    for (const other of others.slice(0, 15)) {
      const title = String(other.title || "").slice(0, 40);
      sub.push({
        label: `With ${title}`,
        run: () => action("split.open", row.target, other.target, 0),
      });
    }
    if (!sub.length) return null;
    return { label: "Open in Split View", submenu: sub };
  }

  function moveToSpaceSubmenu(actionName, id) {
    if (!latestState || latestState.space?.private) return null;
    const spaces = latestState.spaces || [];
    if (spaces.length <= 1) return null;
    const current = latestState.currentSpace || "";
    const sub = [];
    for (const sp of spaces) {
      if (sp.id === current) continue;
      const icon = sp.icon ? `${sp.icon}  ` : "";
      sub.push({
        label: `${icon}${sp.name || "Space"}`,
        run: () => action(actionName, id, sp.id),
      });
    }
    return sub.length ? { label: "Move to Space", submenu: sub } : null;
  }

  function buildTabMenu(row) {
    const fav = Boolean(row.favorite);
    const pinned = Boolean(row.pinned) || row.kind === "pinned";
    const isPrivate = Boolean(latestState?.space?.private);
    const items = [];

    const splitEntry = splitSubmenuForTab(row);
    if (splitEntry) {
      items.push(splitEntry, { type: "separator" });
    }
    items.push({
      label: "Copy Link",
      disabled: row.canCopy === false,
      run: () => action("tab.copyURL", row.target),
    });
    items.push({
      label: "Duplicate",
      disabled: row.canDuplicate === false,
      run: () => action("tab.duplicate", row.target),
    });
    items.push({ type: "separator" });

    if (!isPrivate) {
      if (!fav) {
        items.push({
          label: pinned ? "Unpin Tab" : "Pin Tab",
          run: () => action("tab.pin", row.target),
        });
      }
      items.push({
        label: fav ? "Remove from Favorites" : "Add to Favorites",
        run: () => action("tab.favorite", row.target),
      });
      if (!fav) {
        const move = moveToSpaceSubmenu("tab.moveToSpace", row.target);
        if (move) items.push(move);
      }
    }
    if (!fav) {
      items.push({
        label: "Rename\u2026",
        disabled: typeof window.BirchRowRename !== "function",
        run: () => window.BirchRowRename?.(row),
      });
    }
    if ((fav || pinned) && row.pinnedUrlDiffers) {
      items.push({
        label: "Go Back to Pinned Page",
        run: () => action("tab.backToPinned", row.target),
      });
      items.push({
        label: "Pin This Page Instead",
        run: () => action("tab.pinHere", row.target),
      });
    }
    items.push({ type: "separator" });

    if (!(fav || pinned) && row.loaded && !row.onScreen) {
      items.push({
        label: "Put Tab to Sleep",
        disabled: !row.canSleep,
        run: () => action("tab.sleep", row.target),
      });
    }
    items.push({
      label: "Put Other Tabs to Sleep",
      disabled: !row.otherLoaded,
      run: () => action("tab.sleepOthers", row.target),
    });
    if (fav || pinned) {
      items.push({
        label: "Put Tab to Sleep",
        run: () => action("tab.sleep", row.target),
      });
    } else {
      items.push({
        label: "Close Tab",
        run: () => Birch.send("tab.close", { id: row.target }),
      });
    }
    if (pinned && !fav && !isPrivate) {
      items.push({
        label: "Close and Unpin",
        run: () => action("tab.closeUnpin", row.target),
      });
    }
    return items;
  }

  function buildFolderMenu(row) {
    return [
      {
        label: "New Folder Inside",
        run: () => action("folder.createInside", row.id),
      },
      {
        label: "Rename\u2026",
        disabled: typeof window.BirchRowRename !== "function",
        run: () => window.BirchRowRename?.(row),
      },
      { type: "separator" },
      {
        label: "Remove Folder (Keep Tabs)",
        run: () => action("folder.ungroup", row.id),
      },
    ];
  }

  function buildSplitMenu(row) {
    const pinned = Boolean(row.pinned);
    const stacked = Boolean(row.stacked);
    const panes = Array.isArray(row.panes) ? row.panes : [];
    const paneTitles = Array.isArray(row.paneTitles) ? row.paneTitles : [];
    const isPrivate = Boolean(latestState?.space?.private);
    const items = [
      {
        label: "Separate Split View",
        run: () => action("split.separate", row.id),
      },
      {
        label: stacked ? "Show Side by Side" : "Show Stacked",
        run: () => action("split.stacked", row.id),
      },
      {
        label: panes.length === 2 ? "Swap Panes" : "Rotate Panes",
        run: () => action(panes.length === 2 ? "split.swap" : "split.rotate", row.id),
      },
    ];
    if (panes.length) {
      const removeSub = panes.map((paneId, idx) => ({
        label: String(paneTitles[idx] || "Tab").slice(0, 40),
        run: () => action("split.removeTab", row.id, paneId),
      }));
      items.push({ label: "Remove from Split View", submenu: removeSub });
    }
    items.push({ type: "separator" });
    if (!isPrivate) {
      items.push({
        label: pinned ? "Unpin Split View" : "Pin Split View",
        run: () => action("split.pin", row.id),
      });
      const move = moveToSpaceSubmenu("split.moveToSpace", row.id);
      if (move) items.push(move);
      items.push({ type: "separator" });
    }
    if (pinned) {
      items.push({
        label: "Put Split View to Sleep",
        run: () => action("tab.sleep", row.id),
      });
    } else {
      items.push({
        label: "Close Split View",
        run: () => Birch.send("tab.close", { id: row.id }),
      });
    }
    return items;
  }

  // State arrives for any change to any tab (a title, a spinner). An open menu
  // stays, as a native one does, unless what it is about is gone: its row
  // closed or moved to another section, or the spaces changed under it.
  Birch.on("state", (state) => {
    latestState = state;
    if (menu.hidden) return;
    const rowGone = menuRow &&
      !findRow(menuRow.kind, menuRow.id || "", menuRow.target || "");
    if (rowGone || placeOf(state) !== menuPlace) closeMenu();
  });

  tabsEl.addEventListener("contextmenu", (event) => {
    const li = event.target.closest && event.target.closest("li.tab, li.folder");
    if (!li) return;
    const row = findRowForElement(li);
    if (!row) return;
    const items =
      row.kind === "folder"
        ? buildFolderMenu(row)
        : row.kind === "split"
        ? buildSplitMenu(row)
        : row.kind === "today" || row.kind === "pinned" || row.kind === "favorite"
        ? buildTabMenu(row)
        : [];
    if (!items.length) return;
    event.preventDefault();
    openMenu(event.clientX, event.clientY, items, null, row);
  });

  document.addEventListener("pointerdown", (event) => {
    if (!inMenu(event.target)) closeMenu();
  });

  document.addEventListener("keydown", (event) => {
    if (menu.hidden) return;
    const inSub = activeSub && activeSub.contains(document.activeElement);
    const current = inSub ? activeSub : menu;
    const buttons = enabledButtons(current);
    if (event.key === "Escape") {
      event.preventDefault();
      if (inSub) {
        const trigger = activeSubTrigger;
        closeSubmenu();
        trigger?.focus();
      } else {
        closeMenu(true);
      }
      return;
    }
    if (!buttons.length) return;
    const idx = buttons.indexOf(document.activeElement);
    if (event.key === "ArrowDown") {
      event.preventDefault();
      buttons[idx < 0 ? 0 : (idx + 1) % buttons.length].focus();
    } else if (event.key === "ArrowUp") {
      event.preventDefault();
      buttons[idx < 0 ? buttons.length - 1 : (idx - 1 + buttons.length) % buttons.length].focus();
    } else if (event.key === "Home") {
      event.preventDefault();
      buttons[0].focus();
    } else if (event.key === "End") {
      event.preventDefault();
      buttons[buttons.length - 1].focus();
    } else if (event.key === "ArrowRight" && !inSub) {
      const btn = idx < 0 ? buttons[0] : document.activeElement;
      if (btn && btn.getAttribute("aria-haspopup") === "menu") {
        event.preventDefault();
        btn.click();
      }
    } else if (event.key === "ArrowLeft" && inSub) {
      event.preventDefault();
      const trigger = activeSubTrigger;
      closeSubmenu();
      trigger?.focus();
    }
  });

  window.addEventListener("blur", () => closeMenu());

  // toast: {text}
  let toastCount = 0;
  Birch.on("toast", (msg) => {
    const shown = ++toastCount;
    // Only the notice that is leaving may hide the banner: one that arrived
    // while it faded out has taken its place.
    const gone = () => { if (shown === toastCount) toast.hidden = true; };
    toast.textContent = String((msg && msg.text) || "");
    toast.hidden = false;
    // The Mac's toast: 300 ms in and out (it only fades out), gone by itself
    // after 2.6 s.
    BirchMotion.enter(toast, BirchMotion.timings.toast);
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => BirchMotion.fadeOut(toast, gone, BirchMotion.timings.toast), 2600);
  });
})();
