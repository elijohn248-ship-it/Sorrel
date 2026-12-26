"use strict";
(() => {
  const dialog = document.getElementById("test-update");
  const menu = document.getElementById("sidebar-menu");
  const summary = menu.querySelector("summary");
  const open = document.getElementById("open-update");
  const message = document.getElementById("update-message");
  const version = document.getElementById("update-version");
  const check = document.getElementById("update-check");
  const install = document.getElementById("update-install");
  Birch.on("update.state", (state) => {
    if (!state || typeof state !== "object") return;
    open.hidden = !state.supported;
    const available = Boolean(state.supported && state.canInstall);
    menu.toggleAttribute("data-update-available", available);
    summary.setAttribute("aria-label", available ? "Sidebar Actions, Linux update available" : "Sidebar Actions");
    if (!state.supported && dialog.open) dialog.close();
    document.getElementById("update-auto").checked = Boolean(state.automatic);
    message.textContent = String(state.message || "");
    message.hidden = !message.textContent || state.status === "idle";
    version.textContent = String(state.version || "");
    version.hidden = !version.textContent;
    check.disabled = Boolean(state.busy);
    install.hidden = !state.canInstall;
    install.disabled = Boolean(state.busy);
    check.textContent = state.busy ? "Please wait…" : "Check for updates";
  });
  open.addEventListener("click", () => {
    menu.open = false;
    dialog.showModal();
    BirchMotion.release(BirchMotion.enter(dialog), dialog);
  });
  document.getElementById("close-update").addEventListener("click", () => dialog.close());
  dialog.addEventListener("close", () => summary.focus());
  document.getElementById("update-auto").addEventListener("change", (event) =>
    Birch.send("update.automatic", {enabled: event.target.checked}));
  check.addEventListener("click", () => Birch.send("update.check", {}));
  install.addEventListener("click", () => Birch.send("update.install", {}));
})();
