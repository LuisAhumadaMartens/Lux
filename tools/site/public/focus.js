"use strict";

(() => {
  const canvas = document.getElementById("focus-dots");
  const pen = canvas?.getContext("2d");
  if (!pen) return;
  const root = document.documentElement;
  const still = matchMedia("(prefers-reduced-motion: reduce)");
  const gap = 4;
  const reach = 17;
  const spacing = 5;
  const margin = gap + reach * 2;
  const glideTime = 280;
  const fadeTime = 420;
  let target = null;
  let radius = 0;
  let colours = [];
  let box = null;
  let from = null;
  let moved = 0;
  let presence = 0;
  let last = 0;
  let pending = 0;
  root.classList.add("dotted");
  const sized = new ResizeObserver(() => ask());

  const ease = t => 1 - (1 - t) ** 3;
  const mix = (a,b,t) => a + (b - a) * t;

  function shapeOf(element) {
    if (element.matches(".words input")) return element.closest(".words");
    if (element.matches(".look>*")) return element.closest(".look");
    return element.closest(".stepper") ?? element;
  }

  function measure() {
    const { left, top, width, height } = target.getBoundingClientRect();
    return { x:left, y:top, w:width, h:height, r:Math.min(radius,width / 2,height / 2) };
  }

  function draw() {
    const { x, y, w, h, r } = box;
    const scale = window.devicePixelRatio || 1;
    const [width, height] = [w + margin * 2, h + margin * 2];
    canvas.width = Math.ceil(width * scale);
    canvas.height = Math.ceil(height * scale);
    canvas.style.width = canvas.width / scale + "px";
    canvas.style.height = canvas.height / scale + "px";
    canvas.style.translate = (x - margin) + "px " + (y - margin) + "px";
    pen.scale(scale,scale);
    const paint = pen.createLinearGradient(margin,0,width - margin,height);
    colours.forEach((colour,i) => paint.addColorStop(i / Math.max(1,colours.length - 1),colour));
    pen.fillStyle = paint;
    const leaving = target === null;
    const shift = leaving ? (1 - presence) * reach : 0;
    const strength = leaving ? presence ** 1.4 : 1;
    const spread = leaving ? reach : Math.max(1,reach * ease(presence));
    const first = gap + spacing / 2;
    const steps = [w,h].map(side => (side + first * 2) / Math.max(1,Math.round((side + first * 2) / spacing)));
    const rows = Math.ceil((margin - first) / spacing);
    const start = margin - first;
    for (let i = -rows; i * steps[0] <= w + first * 2 + rows * steps[0]; i++) {
      const px = start + i * steps[0];
      for (let j = -rows; j * steps[1] <= h + first * 2 + rows * steps[1]; j++) {
        const py = start + j * steps[1];
        const ax = Math.abs(px - width / 2) - w / 2 + r;
        const ay = Math.abs(py - height / 2) - h / 2 + r;
        const away = Math.hypot(Math.max(ax,0),Math.max(ay,0)) + Math.min(Math.max(ax,ay),0) - r - gap - shift;
        if (away < 1 || away > spread) continue;
        const near = 1 - away / spread;
        pen.globalAlpha = strength * near ** 1.5 * Math.min(1,(away - 1) / 1.4);
        pen.beginPath();
        pen.arc(px,py,.45 + 1.05 * near,0,7);
        pen.fill();
      }
    }
  }

  function frame(now) {
    pending = 0;
    const passed = last ? Math.min(40,now - last) : 16;
    last = now;
    if (target && !target.isConnected) leave();
    if (!box) return;
    const wanted = target ? 1 : 0;
    const step = still.matches ? 1 : passed / fadeTime;
    presence = wanted ? Math.min(1,presence + step * 1.3) : Math.max(0,presence - step);
    let gliding = false;
    if (target) {
      const end = measure();
      const part = from && !still.matches ? Math.min(1,(now - moved) / glideTime) : 1;
      gliding = part < 1;
      box = gliding ? Object.fromEntries(Object.keys(end).map(key => [key,mix(from[key],end[key],ease(Math.max(0,part)))])) : end;
      if (!gliding) from = null;
    }
    if (presence > 0) draw();
    else {
      canvas.width = canvas.height = 0;
      box = null;
    }
    if (presence !== wanted || gliding) ask();
    else last = 0;
  }

  function ask() {
    if (!pending) pending = requestAnimationFrame(frame);
  }

  function leave() {
    if (!target) return;
    sized.unobserve(target);
    target = null;
    canvas.dataset.state = "gone";
    ask();
  }

  function arrive(element) {
    if (root.classList.contains("pointing") || element === document.body || element.matches("lux-player,main,[popover] *,.skip")) return leave();
    const next = shapeOf(element);
    if (next === target) return;
    if (target) sized.unobserve(target);
    from = target ? box : null;
    moved = performance.now();
    if (!target) presence = 0;
    target = next;
    radius = Math.max(6,parseFloat(getComputedStyle(next).borderTopLeftRadius) || 0);
    colours = getComputedStyle(root).getPropertyValue("--headline").match(/oklch\([^)]*\)/g) ?? [getComputedStyle(next).color];
    box ??= measure();
    canvas.dataset.state = "on";
    sized.observe(target);
    ask();
  }

  const check = () => arrive(document.activeElement ?? document.body);
  document.addEventListener("focusin",check);
  document.addEventListener("focusout",() => setTimeout(check));
  window.addEventListener("keydown",() => requestAnimationFrame(check),true);
  window.addEventListener("pointerdown",leave,true);
  const follow = () => target && ask();
  window.addEventListener("scroll",follow,{ passive:true, capture:true });
  window.addEventListener("resize",follow);
  window.addEventListener("luxlanguage",follow);
})();
