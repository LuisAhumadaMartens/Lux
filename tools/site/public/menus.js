"use strict";

(() => {
  const menu = document.getElementById("select-menu") ?? document.body.appendChild(newMenu());
  if (!menu.showPopover) return;
  const openers = new Set(["Enter"," ","ArrowDown","ArrowUp"]);
  let select = null;
  let dismissed = null;
  let typed = "";
  let typing;
  document.documentElement.classList.add("menus");

  function newMenu() {
    const list = document.createElement("div");
    list.id = "select-menu";
    list.popover = "auto";
    list.setAttribute("role","listbox");
    return list;
  }

  function nameOf(field) {
    const label = field.labels?.[0]?.cloneNode(true);
    label?.querySelector("select")?.remove();
    return field.getAttribute("aria-label") ?? label?.textContent.trim() ?? "";
  }

  const items = () => [...menu.children];
  const isOpen = () => menu.matches(":popover-open");

  function wrap(field) {
    if (field.parentElement.classList.contains("select")) return;
    const box = document.createElement("span");
    box.className = "select";
    field.replaceWith(box);
    box.append(field);
  }

  function place() {
    const field = select.getBoundingClientRect();
    const { offsetWidth: width, offsetHeight: height } = menu;
    const below = field.bottom + 6;
    const top = below + height > innerHeight - 8 && field.top - 6 - height > 8 ? field.top - 6 - height : below;
    menu.style.left = Math.max(8,Math.min(field.right - width,innerWidth - width - 8)) + "px";
    menu.style.top = Math.max(8,Math.min(top,innerHeight - height - 8)) + "px";
  }

  function open(field) {
    if (field.disabled) return;
    select = field;
    menu.setAttribute("aria-label",nameOf(field));
    menu.replaceChildren(...[...field.options].map((option,i) => {
      const item = document.createElement("button");
      item.type = "button";
      item.tabIndex = -1;
      item.disabled = option.disabled;
      item.setAttribute("role","option");
      item.setAttribute("aria-selected",String(i === field.selectedIndex));
      item.textContent = option.textContent;
      if (option.title) item.title = option.title;
      return item;
    }));
    field.focus({ preventScroll:true });
    menu.showPopover();
    place();
    (items()[field.selectedIndex] ?? menu.firstElementChild)?.focus({ preventScroll:true });
  }

  function close() {
    if (isOpen()) menu.hidePopover();
    select?.focus({ preventScroll:true });
  }

  function choose(item) {
    const index = items().indexOf(item);
    const changed = index !== select.selectedIndex;
    select.selectedIndex = index;
    close();
    if (!changed) return;
    select.dispatchEvent(new Event("input",{ bubbles:true }));
    select.dispatchEvent(new Event("change",{ bubbles:true }));
  }

  function find(letter) {
    clearTimeout(typing);
    typing = setTimeout(() => typed = "",700);
    typed += letter.toLowerCase();
    items().find(item => item.textContent.toLowerCase().startsWith(typed))?.focus();
  }

  window.addEventListener("pointerdown",event => {
    dismissed = isOpen() && !menu.contains(event.target) ? select : null;
  },true);
  document.addEventListener("click",event => {
    const box = event.target.closest?.(".select");
    const field = box?.querySelector("select") ?? event.target.closest?.("label")?.control;
    if (field?.localName !== "select" || event.target === field) return;
    event.preventDefault();
    if (dismissed !== field) open(field);
    dismissed = null;
  });
  document.addEventListener("keydown",event => {
    if (event.target.localName !== "select" || !openers.has(event.key) || event.metaKey || event.ctrlKey) return;
    event.preventDefault();
    open(event.target);
  });
  menu.addEventListener("click",event => {
    const item = event.target.closest("button");
    if (item) choose(item);
  });
  menu.addEventListener("pointermove",event => event.target.closest("button")?.focus({ preventScroll:true }));
  menu.addEventListener("keydown",event => {
    const all = items().filter(item => !item.disabled);
    const at = all.indexOf(document.activeElement);
    const next = { ArrowDown:Math.min(at + 1,all.length - 1), ArrowUp:Math.max(at - 1,0), Home:0, End:all.length - 1 }[event.key];
    if (next !== undefined) all[next].focus();
    else if (event.key === "Tab" || event.key === "Escape") close();
    else if (event.key.length === 1 && event.key !== " ") find(event.key);
    else return;
    event.preventDefault();
    event.stopPropagation();
  });
  window.addEventListener("scroll",event => {
    if (!isOpen() || event.target === menu) return;
    const { top, bottom } = select.getBoundingClientRect();
    if (bottom < 0 || top > innerHeight) menu.hidePopover();
    else place();
  },{ passive:true, capture:true });
  window.addEventListener("resize",() => isOpen() && menu.hidePopover());
  window.addEventListener("luxlanguage",() => isOpen() && menu.hidePopover());
  const wrapAll = () => document.querySelectorAll("main.wrap select").forEach(wrap);
  const main = document.querySelector("main.wrap");
  if (main) new MutationObserver(wrapAll).observe(main,{ childList:true, subtree:true });
  wrapAll();
})();
