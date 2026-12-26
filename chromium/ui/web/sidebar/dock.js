// Cards that stand under the tab list (a question, Clear Browsing Data,
// running downloads, the media player) take their room from the list. Without
// this the list's bottom edge and the cards above would jump there in one
// frame. BirchDock.change(fn) runs a change to those cards and then:
//   - the list's lower edge glides to its new place (a clip over a list that
//     keeps its old height meanwhile: nothing is laid out again on the way);
//   - cards that moved glide from where they were;
//   - rows glide if the list had to scroll back.
// Reduce Motion: the change alone.
"use strict";
(() => {
  const list = document.getElementById("tabs");
  const CARDS = "#ask-card, #clear-card, #downloads-strip, #media-player";
  let held = null;  // the glide under way

  function settle() {
    if (!held) return;
    const was = held;
    held = null;
    list.style.removeProperty("margin-bottom");
    was.cancel?.();
  }

  function change(mutate) {
    if (BirchMotion.reduced()) { mutate(); return; }
    settle();
    const cards = [...document.querySelectorAll(CARDS)].filter((card) => !card.hidden);
    const was = cards.map((card) => card.getBoundingClientRect().top);
    const height = list.offsetHeight;
    const rows = BirchMotion.rows(list);
    mutate();
    const taken = height - list.offsetHeight;
    cards.forEach((card, i) => {
      if (card.hidden) return;
      const by = was[i] - card.getBoundingClientRect().top;
      if (Math.abs(by) >= 0.5) {
        BirchMotion.release(BirchMotion.animate(card, [
          { translate: `0 ${by}px` }, { translate: "0 0" },
        ], "settle"), card);
      }
    });
    if (!taken) return;
    const cut = (px) => ({ clipPath: `inset(0 0 ${px}px 0)` });
    if (taken > 0) list.style.marginBottom = `${-taken}px`;
    else rows.play();
    held = BirchMotion.animate(list, taken > 0 ? [cut(0), cut(taken)] : [cut(-taken), cut(0)], "settle");
    const mine = held;
    held.finished.then(() => { if (held === mine) settle(); }, () => {});
  }

  window.BirchDock = Object.freeze({ change });
})();
