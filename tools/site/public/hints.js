"use strict";

(() => {
  const hint = document.getElementById("hint");
  if (!hint?.showPopover) return;
  const root = document.documentElement;
  const wait = 350;
  const grace = 160;
  let owner = null;
  let words = "";
  let room = 0;
  let over = false;
  let timer;

  const isOpen = () => hint.matches(":popover-open");
  const isCut = element => element.scrollWidth > element.clientWidth;

  function take() {
    words = owner.title;
    owner.removeAttribute("title");
  }

  function place() {
    const box = owner.getBoundingClientRect();
    const { offsetWidth: width, offsetHeight: height } = hint;
    const menu = owner.closest("#select-menu")?.getBoundingClientRect();
    const around = menu ?? box;
    let left = box.left + (box.width - width) / 2;
    let top = around.top - height - room;
    if (menu && menu.right + room + width <= innerWidth - 8) [left,top] = [menu.right + room,box.top + (box.height - height) / 2];
    else if (menu && menu.left - room - width >= 8) [left,top] = [menu.left - room - width,box.top + (box.height - height) / 2];
    else if (top < 8) top = around.bottom + room;
    hint.style.left = Math.max(8,Math.min(left,innerWidth - width - 8)) + "px";
    hint.style.top = Math.max(8,Math.min(top,innerHeight - height - 8)) + "px";
  }

  function show() {
    if (!owner?.isConnected || !words || (owner.textContent.trim() === words && !isCut(owner))) return;
    hint.textContent = words;
    if (owner.getAttribute("aria-label") !== words && !owner.hasAttribute("aria-describedby")) owner.setAttribute("aria-describedby",hint.id);
    hint.showPopover();
    place();
  }

  function ask() {
    clearTimeout(timer);
    timer = setTimeout(show,wait);
  }

  function hide() {
    clearTimeout(timer);
    over = true;
    if (isOpen()) hint.hidePopover();
  }

  function leave() {
    if (!owner) return;
    hide();
    if (owner.getAttribute("aria-describedby") === hint.id) owner.removeAttribute("aria-describedby");
    if (!owner.hasAttribute("title")) owner.title = words;
    owner = null;
  }

  function arrive(element, distance) {
    if (element === owner) return clearTimeout(timer);
    leave();
    owner = element;
    room = distance;
    over = false;
    take();
    ask();
  }

  const leaveSoon = () => {
    clearTimeout(timer);
    timer = setTimeout(leave,isOpen() ? grace : 0);
  };

  document.addEventListener("pointerover",event => {
    if (event.pointerType !== "mouse") return;
    if (hint.contains(event.target)) return clearTimeout(timer);
    if (owner?.contains(event.target)) return isOpen() && clearTimeout(timer);
    const element = event.target.closest?.("[title]");
    if (element) arrive(element,9);
    else if (owner) leaveSoon();
  });
  root.addEventListener("pointerleave",leave);
  document.addEventListener("focusin",event => {
    if (!root.classList.contains("pointing") && event.target.title) arrive(event.target,24);
  });
  document.addEventListener("focusout",event => event.target === owner && leave());
  window.addEventListener("pointerdown",hide,true);
  window.addEventListener("click",() => owner?.title && take());
  window.addEventListener("keydown",event => event.key === "Escape" && hide(),true);
  window.addEventListener("scroll",() => {
    if (isOpen()) hide();
    else if (owner && !over) ask();
  },{ passive:true, capture:true });
  window.addEventListener("resize",hide);
  window.addEventListener("luxlanguage",leave);
})();
