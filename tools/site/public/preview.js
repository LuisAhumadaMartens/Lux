"use strict";

const targets = [...document.querySelectorAll(".options button[aria-pressed]")];
const examples = [...document.querySelectorAll(".example")];
targets.forEach((target,index) => {
  target.onclick = () => {
    targets.forEach((t,i) => t.setAttribute("aria-pressed",String(i === index)));
    examples.forEach((el,i) => el.hidden = i !== index);
  };
});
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

const showroom = document.querySelector(".showroom");
if (showroom) {
  const motion = matchMedia("(prefers-reduced-motion: no-preference)");
  let pending = 0;
  function arrangeScreens() {
    pending = 0;
    const bounds = showroom.getBoundingClientRect();
    const centre = bounds.top + bounds.height / 2;
    const offset = Math.max(-1, Math.min(1, 1 - 2 * centre / innerHeight));
    showroom.style.setProperty("--shift", Math.sin(offset * Math.PI / 2).toFixed(4));
  }
  function scheduleScreens() {
    if (!pending) pending = requestAnimationFrame(arrangeScreens);
  }
  let visible = false;
  function followScreens() {
    if (visible && motion.matches) {
      window.addEventListener("scroll",scheduleScreens,{passive:true});
      window.addEventListener("resize",scheduleScreens);
      scheduleScreens();
    } else {
      window.removeEventListener("scroll",scheduleScreens);
      window.removeEventListener("resize",scheduleScreens);
      cancelAnimationFrame(pending);
      pending = 0;
      if (!motion.matches) showroom.style.removeProperty("--shift");
    }
  }
  motion.addEventListener("change",followScreens);
  window.addEventListener("pageshow",followScreens);
  const visibility = new IntersectionObserver(([entry]) => {
    visible = entry.isIntersecting;
    followScreens();
  }, {rootMargin:"100px"});
  visibility.observe(showroom);
}

const parade = document.querySelector(".parade");
if (parade) {
  const pause = document.getElementById("parade-pause");
  pause.onclick = () => {
    const still = pause.getAttribute("aria-pressed") !== "true";
    pause.setAttribute("aria-pressed",String(still));
    parade.classList.toggle("still",still);
  };
  new IntersectionObserver(([entry]) => parade.classList.toggle("seen",entry.isIntersecting),{rootMargin:"80px"}).observe(parade);
  if (matchMedia("(prefers-reduced-motion: reduce)").matches) parade.tabIndex = 0;
}
