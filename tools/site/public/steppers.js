"use strict";

(() => {
  const main = document.querySelector("main.wrap");
  const signs = { less:"M5 12h14", more:"M5 12h14M12 5v14" };
  let holding;

  function stepOf(field) {
    const size = Math.abs(field.valueAsNumber) || 0;
    const power = Math.floor(Math.log10(size || 1));
    if (Number.isInteger(Number(field.step))) return Math.max(Number(field.step) || 1,10 ** (power - 1));
    if (size >= 1) return Number.isInteger(size) ? 1 : .1;
    return size ? 10 ** power : .1;
  }

  function change(field,direction) {
    const step = stepOf(field);
    const limit = (text,other) => text === "" ? other : Number(text);
    const places = Math.max(0,-Math.floor(Math.log10(step)));
    const wanted = Number(((field.valueAsNumber || 0) + step * direction).toFixed(places));
    const next = Math.min(limit(field.max,Infinity),Math.max(limit(field.min,-Infinity),wanted));
    if (next === field.valueAsNumber) return;
    field.value = String(next);
    field.dispatchEvent(new Event("input",{ bubbles:true }));
    field.dispatchEvent(new Event("change",{ bubbles:true }));
  }

  function release() {
    clearTimeout(holding);
  }

  function hold(field,direction,wait) {
    holding = setTimeout(() => {
      change(field,direction);
      hold(field,direction,70);
    },wait);
  }

  function button(field,name) {
    const element = document.createElement("button");
    const direction = name === "more" ? 1 : -1;
    element.type = "button";
    element.tabIndex = -1;
    element.dataset.step = name;
    element.setAttribute("aria-hidden","true");
    element.innerHTML = '<svg viewBox="0 0 24 24"><path d="' + signs[name] + '"/></svg>';
    element.addEventListener("click",event => {
      event.preventDefault();
      if (event.detail === 0 || !element.hasAttribute("data-held")) change(field,direction);
      delete element.dataset.held;
    });
    element.addEventListener("pointerdown",event => {
      event.preventDefault();
      delete element.dataset.held;
      release();
      holding = setTimeout(() => {
        element.dataset.held = "";
        hold(field,direction,0);
      },420);
    });
    element.addEventListener("contextmenu",event => event.preventDefault());
    return element;
  }

  function wrap(field) {
    if (field.parentElement.classList.contains("stepper")) return;
    const box = document.createElement("span");
    box.className = "stepper";
    field.replaceWith(box);
    box.append(field,button(field,"less"),button(field,"more"));
  }

  ["pointerup","pointercancel","blur"].forEach(name => window.addEventListener(name,release,true));
  const wrapAll = () => main.querySelectorAll("input[type=number]").forEach(wrap);
  new MutationObserver(wrapAll).observe(main,{ childList:true, subtree:true });
  wrapAll();
})();
