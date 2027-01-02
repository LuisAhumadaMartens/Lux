"use strict";

const targets = [...document.querySelectorAll(".options button[aria-pressed]")];
const examples = [...document.querySelectorAll(".example")];
const guide = document.querySelector(".guide");
const options = document.querySelector(".options");
const moving = matchMedia("(prefers-reduced-motion: no-preference)");
function underline() {
  const now = options.querySelector("[aria-pressed=true]");
  options.style.setProperty("--x",now.offsetLeft + "px");
  options.style.setProperty("--y",now.offsetTop + now.offsetHeight + "px");
  options.style.setProperty("--w",now.offsetWidth + "px");
}
function open(index) {
  const before = examples.findIndex(example => !example.hidden);
  if (before === index) return;
  const from = guide.offsetHeight;
  targets.forEach((t,i) => t.setAttribute("aria-pressed",String(i === index)));
  examples.forEach((el,i) => el.hidden = i !== index);
  underline();
  if (!moving.matches) return;
  for (const running of guide.getAnimations()) running.cancel();
  guide.animate([{height:from + "px"},{height:guide.offsetHeight + "px"}],{duration:560,easing:"cubic-bezier(.3,1.3,.45,1)"});
  const side = index > before ? 1 : -1;
  examples[index].querySelectorAll("code span,.about,p").forEach((part,i) => part.animate(
    [{opacity:0,transform:`translateX(${side * 26}px)`},{opacity:1,transform:"none"}],
    {duration:420,delay:40 + i * 32,easing:"cubic-bezier(.2,.9,.3,1)",fill:"backwards"}));
}
if (options) {
  targets.forEach((target,index) => target.onclick = () => open(index));
  new ResizeObserver(underline).observe(options);
  window.addEventListener("luxlanguage",underline);
}
for (const copy of document.querySelectorAll(".copy-code")) {
  let restore;
  copy.onclick = async () => {
    const code = copy.closest(".example").querySelector("code");
    let done = "Copied";
    try {
      await navigator.clipboard.writeText(code.textContent);
    } catch {
      getSelection().selectAllChildren(code);
      done = "Selected";
    }
    copy.textContent = window.luxText(done);
    clearTimeout(restore);
    restore = setTimeout(() => copy.textContent = window.luxText("Copy"),1800);
  };
}
