"use strict";

const get = id => document.getElementById(id);
const targets = [...document.querySelectorAll(".options button[aria-pressed]")];
const examples = [...document.querySelectorAll(".example")];
const copy = get("copy");
targets.forEach((target,index) => {
  target.onclick = () => {
    targets.forEach((t,i) => t.setAttribute("aria-pressed",String(i === index)));
    examples.forEach((el,i) => el.hidden = i !== index);
    copy.textContent = window.luxText("Copy");
  };
});
copy.onclick = async () => {
  const code = examples.find(el => !el.hidden).querySelector("code");
  try {
    await navigator.clipboard.writeText(code.textContent);
    copy.textContent = window.luxText("Copied");
  } catch {
    const range = document.createRange();
    range.selectNodeContents(code);
    getSelection().removeAllRanges();
    getSelection().addRange(range);
    copy.textContent = window.luxText("Selected");
  }
};
const clock = seconds => Math.floor(seconds/60) + ":" + String(Math.floor(seconds%60)).padStart(2,"0");

const adToggle = get("ad-toggle");
const spot = document.querySelector(".spot");
const progress = document.querySelector(".timeline progress");
const total = document.querySelector(".timeline span:last-child");
let adInterval;
function resumeFilm() {
  clearInterval(adInterval);
  spot.hidden = true;
  adToggle.textContent = window.luxText("Simulate a 5s break");
  get("marker").textContent = window.luxText("Resumed · 1:12");
  progress.max = 198;
  progress.value = 72;
  total.textContent = "3:18";
}
adToggle.onclick = () => {
  if (!spot.hidden) {
    resumeFilm();
    return;
  }
  spot.hidden = false;
  adToggle.textContent = window.luxText("Return to film");
  progress.max = 5;
  progress.value = 0;
  total.textContent = "0:05";
  get("marker").textContent = window.luxText("Ad")+" · 0:00";
  const start = performance.now();
  adInterval = setInterval(() => {
    const seconds = (performance.now()-start)/1000;
    if (seconds >= 5) {
      resumeFilm();
      return;
    }
    progress.value = seconds;
    get("marker").textContent = window.luxText("Ad")+" · "+clock(seconds);
  },100);
};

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
