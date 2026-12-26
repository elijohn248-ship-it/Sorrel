// The question card: another app, a download nobody clicked for, a page's
// JavaScript dialog, and a page's wish to use the camera, microphone or
// location (the Mac's wording; q.site is the host that asks, q.top the page
// it is part of when that differs). The app sends one question at a time ("asks.show") as
// JSON; every word from the page or the site goes in with textContent. The
// answer carries back only the question's id and the person's choice
// (ask.answer); what it acts on (which app, which file, the dialog's
// callback) never leaves the app.
"use strict";
(() => {
  const el = (tag, className, text) => {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  };

  const card = el("section", "ask-card");
  card.id = "ask-card";
  card.hidden = true;
  card.setAttribute("role", "alertdialog");
  card.setAttribute("aria-live", "assertive");
  card.setAttribute("aria-labelledby", "ask-title");
  card.setAttribute("aria-describedby", "ask-body ask-note");
  card.tabIndex = -1;
  const title = el("strong", "ask-title");
  title.id = "ask-title";
  const body = el("p", "ask-body");
  body.id = "ask-body";
  const input = el("input", "ask-input");
  input.id = "ask-input";
  input.type = "text";
  input.autocomplete = "off";
  input.spellcheck = false;
  input.hidden = true;
  input.setAttribute("aria-labelledby", "ask-title ask-body");
  const silenceRow = el("label", "ask-silence");
  silenceRow.id = "ask-silence-row";
  const silence = el("input");
  silence.id = "ask-silence";
  silence.type = "checkbox";
  silenceRow.append(silence, el("span", "", "Don’t let this page show more dialogs"));
  silenceRow.hidden = true;
  const note = el("small", "ask-note");
  note.id = "ask-note";
  const deny = el("button", "motion-glide ask-deny");
  deny.id = "ask-deny";
  deny.type = "button";
  const allow = el("button", "motion-glide ask-allow");
  allow.id = "ask-allow";
  allow.type = "button";
  const actions = el("div", "ask-actions");
  actions.append(deny, allow);
  card.append(title, body, input, silenceRow, note, actions);

  let current = null; // the question showing: {id, kind, dialog, ...}

  function describe(q) {
    const site = q.site || "This page";
    if (q.kind === "app") {
      return {
        title: "Open another app?",
        body: `${site} wants to open a “${q.scheme}” link in another app on this computer.`,
        allow: "Open", deny: "Don’t Open",
        note: q.remembers ? `Aureo remembers a yes for ${site} and this kind of link until you quit.` : "Private window: Aureo asks every time.",
      };
    }
    if (q.kind === "download") {
      return {
        title: `Allow ${site} to download files?`,
        body: `It wants to save “${q.file || "a file"}” to your Downloads folder. You didn’t click a download link.`,
        allow: "Allow", deny: "Don’t Allow",
        note: q.remembers ? `Aureo remembers a yes for ${site} until you quit.` : "Private window: Aureo asks every time.",
      };
    }
    if (q.kind === "permission") {
      const location = q.what === "location";
      const part = q.top && q.top !== q.site ? `It is part of ${q.top}. ` : "";
      return {
        title: `Allow ${site} to use your ${location ? "location" : String(q.what || "camera or microphone")}?`,
        body: part + (location
          ? "It can use your location until you leave or reload the page. Aureo will ask again next time."
          : q.remembers ? "Aureo remembers this choice until you quit." : "In a private window Aureo asks every time."),
        allow: "Allow", deny: "Don’t Allow",
        note: "",
      };
    }
    return {
      title: `${site} says`,
      body: q.message || "",
      allow: "OK", deny: q.dialog === "alert" ? "" : "Cancel",
      note: "",
    };
  }

  function show(q) {
    if (!q || typeof q !== "object" || typeof q.id !== "string") return;
    current = q;
    const d = describe(q);
    title.textContent = d.title;
    body.textContent = d.body;
    body.classList.toggle("ask-message", q.kind === "dialog");
    note.textContent = d.note;
    note.hidden = !d.note;
    allow.textContent = d.allow;
    deny.textContent = d.deny;
    deny.hidden = !d.deny;
    input.hidden = !(q.kind === "dialog" && q.dialog === "prompt");
    input.value = input.hidden ? "" : String(q.default || "");
    silenceRow.hidden = !(q.kind === "dialog" && q.canSilence);
    silence.checked = false;
    card.hidden = false;
    BirchMotion.enter(card); // also cancels a leave still playing
    // The sidebar already has the keyboard (its Reload was just clicked):
    // the card takes it from there, unless a name or address is being typed.
    if (document.hasFocus() && !document.activeElement?.matches("input, textarea")) takeKeyboard();
  }

  // The keyboard goes back to the page if the card had it (not if the person
  // has moved on, say to the address box).
  function giveKeyboardBack() {
    if (!card.contains(document.activeElement)) return;
    const had = document.hasFocus();
    document.activeElement.blur();
    if (had) Birch.send("address.cancel", {});
  }

  function hide() {
    current = null;
    giveKeyboardBack();
    if (card.hidden) return;
    BirchMotion.leave(card, () => {
      if (!current) card.hidden = true;
    });
  }

  function answer(yes) {
    if (!current) return;
    const q = current;
    const silenced = q.kind === "dialog" && q.canSilence && silence.checked;
    const text = q.kind === "dialog" && q.dialog === "prompt" && yes ? input.value : "";
    current = null;
    Birch.send("ask.answer", { id: q.id, allow: yes, silence: silenced, text });
    hide();
  }

  // Return and Esc answer a page's own dialog, so the card takes the keyboard
  // for one: the field of a prompt, otherwise OK. For the other questions
  // (another app, a download, the camera...) the card itself is focused, so a
  // screen reader announces it, and never a button: a page could time one to
  // catch a Return meant for its text. Tab goes on to the buttons.
  function takeKeyboard() {
    if (!current) return;
    if (current.kind !== "dialog") {
      card.focus({ preventScroll: true });
    } else if (input.hidden) {
      allow.focus({ preventScroll: true });
    } else {
      input.focus({ preventScroll: true });
      input.select();
    }
  }

  allow.addEventListener("click", () => answer(true));
  deny.addEventListener("click", () => answer(false));
  card.addEventListener("keydown", (event) => {
    if (event.isComposing) return;
    if (event.key === "Enter" && event.repeat) {
      event.preventDefault(); // a Return still held from the page is no answer
    } else if (event.key === "Enter" && (event.target === input || event.target === silence)) {
      event.preventDefault();
      answer(true);
    } else if (event.key === "Escape") {
      event.preventDefault();
      answer(false);
    }
  });

  Birch.on("asks.show", show);
  Birch.on("asks.clear", hide);
  Birch.on("asks.focus", takeKeyboard);
  document.getElementById("tabs").after(card);
})();
