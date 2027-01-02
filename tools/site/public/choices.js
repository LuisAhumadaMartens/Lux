"use strict";

(() => {
  const seen = new WeakSet();
  const sized = new ResizeObserver(entries => entries.forEach(({ target }) => place(target)));
  const pressed = new MutationObserver(records => new Set(records.map(({ target }) => target.closest(".words"))).forEach(group => group && place(group)));

  function place(group) {
    const control = group.querySelector(":checked,[aria-pressed=true]");
    const chosen = control?.closest("label") ?? control;
    const box = chosen ? [chosen.offsetLeft, chosen.offsetTop, chosen.offsetWidth, chosen.offsetHeight] : [0, 0, 0, 0];
    ["--x", "--y", "--w", "--h"].forEach((name, i) => group.style.setProperty(name, box[i] + "px"));
    group.toggleAttribute("data-placed", Boolean(chosen && box[2]));
    if (!group.hasAttribute("data-moving")) requestAnimationFrame(() => requestAnimationFrame(() => group.toggleAttribute("data-moving", group.hasAttribute("data-placed"))));
  }

  function placeAll() {
    for (const group of document.querySelectorAll(".words")) {
      place(group);
      if (seen.has(group)) continue;
      seen.add(group);
      sized.observe(group);
      pressed.observe(group, { subtree: true, childList: true, attributeFilter: ["aria-pressed"] });
    }
  }

  document.addEventListener("change", event => {
    const group = event.target.closest?.(".words");
    if (group) place(group);
  });
  window.addEventListener("luxchoices", placeAll);
  window.addEventListener("luxlanguage", placeAll);
  document.fonts?.ready.then(placeAll);
  placeAll();
})();
