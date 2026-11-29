// Birch.icon(name): an <svg class="ic"> that draws a symbol from the one
// same-origin sprite, shared/icons.svg (16 px box, currentColor). Built with
// createElementNS, never innerHTML. Static pages write the same markup by hand:
//   <svg class="ic"><use href="shared/icons.svg#name"/></svg>
"use strict";
(function () {
  const NS = "http://www.w3.org/2000/svg";
  function icon(name) {
    const svg = document.createElementNS(NS, "svg");
    svg.setAttribute("class", "ic");
    svg.setAttribute("viewBox", "0 0 16 16");
    svg.setAttribute("aria-hidden", "true");
    const use = document.createElementNS(NS, "use");
    use.setAttribute("href", "shared/icons.svg#" + name);
    svg.append(use);
    return svg;
  }
  // The registrable name of a host: "docs.example.co.uk" -> "example".
  const SECOND_LEVEL = new Set(["co", "com", "org", "net", "gov", "edu", "ac"]);
  function siteName(host) {
    const labels = String(host || "").toLowerCase().replace(/^www\./, "").split(".").filter(Boolean);
    if (labels.length < 2) return labels[0] || "";
    const second = labels[labels.length - 2];
    return labels.length > 2 && SECOND_LEVEL.has(second) ? labels[labels.length - 3] : second;
  }

  // A 16 px monogram tile: the first letter of the site name on one of eight
  // fixed hues (--mono-1..8), chosen by a hash so a site always looks the same.
  function monogram(host, fallback) {
    const name = siteName(host) || String(fallback || "").trim().toLowerCase();
    let hash = 0;
    for (const ch of name) hash = (hash * 31 + ch.codePointAt(0)) >>> 0;
    const tile = document.createElement("span");
    tile.className = "mono";
    tile.dataset.hue = String((hash % 8) + 1);
    tile.setAttribute("aria-hidden", "true");
    tile.textContent = (Array.from(name)[0] || "?").toLocaleUpperCase();
    return tile;
  }

  window.BirchIcons = Object.freeze({ icon, monogram, siteName });
})();
