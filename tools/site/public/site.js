"use strict";

(() => {
  const accent = new URLSearchParams(location.search).get("accent");
  if (accent === "solid" || accent === "all") document.documentElement.dataset.accent = accent;
  let strings;
  let source;
  window.luxAnchor = hash => {
    try {
      return decodeURIComponent(hash.slice(1));
    } catch {
      return hash.slice(1);
    }
  };
  window.luxText = value => {
    const ui = document.body?.dataset?.ui;
    if (ui && ui !== source) {
      source = ui;
      strings = JSON.parse(ui);
    }
    return strings?.[value] ?? value;
  };
  const root = document.documentElement;
  const moves = new Set(["Tab","ArrowUp","ArrowDown","ArrowLeft","ArrowRight","Home","End","PageUp","PageDown"]);
  for (const name of ["pageswap","pagereveal"]) window.addEventListener(name,event => event.viewTransition?.ready.catch(() => {}));
  root.classList.add("pointing");
  window.addEventListener("pointerdown",() => root.classList.add("pointing"),true);
  window.addEventListener("keydown",event => {
    if (moves.has(event.key) && !event.metaKey && !event.ctrlKey && !event.altKey) root.classList.remove("pointing");
  },true);
  const key = "lux-proposal-light";
  function apply(light) {
    if (root.classList.contains("light") !== light) {
      root.classList.add("recolouring");
      root.classList.toggle("light",light);
      requestAnimationFrame(() => requestAnimationFrame(() => root.classList.remove("recolouring")));
    }
    const toggle = document.getElementById("scheme");
    if (toggle) {
      const action = window.luxText(light ? "Switch to dark mode" : "Switch to light mode");
      toggle.setAttribute("aria-label",action);
      toggle.title = action;
    }
  }
  function sync() {
    let light = matchMedia("(prefers-color-scheme: light)").matches;
    try { light = JSON.parse(localStorage.getItem(key)) ?? light; } catch {}
    apply(light);
  }
  sync();
  window.addEventListener("luxlanguage",sync);
  window.addEventListener("pageshow",sync);
  window.addEventListener("storage",sync);
  matchMedia("(prefers-color-scheme: light)").addEventListener?.("change",sync);

  function setup() {
    sync();
    document.getElementById("scheme").onclick = () => {
      const next = !document.documentElement.classList.contains("light");
      apply(next);
      try { localStorage.setItem(key,JSON.stringify(next)); } catch {}
    };

    const languages = document.querySelector("#languages");
    if (languages) languages.onclick = event => {
      const link = event.target.closest("a");
      if (!link) return;
      if (link.hasAttribute("aria-current") && !event.metaKey && !event.ctrlKey && !event.shiftKey && !event.altKey) {
        event.preventDefault();
        languages.hidePopover();
        return;
      }
      link.search = location.search;
      if (!document.body.classList.contains("docs")) link.hash = location.hash;
      languages.hidePopover();
      if (window.luxSwitchLanguage && !event.metaKey && !event.ctrlKey && !event.shiftKey && !event.altKey) {
        event.preventDefault();
        window.luxSwitchLanguage(link.href);
      }
    };
    enableLight();
  }

  function enableLight() {
    const sky = document.querySelector(".sky");
    if (!sky) return;
    const motion = matchMedia("(hover: hover) and (pointer: fine) and (prefers-reduced-motion: no-preference)");
    let pending = false;
    const clear = () => sky.classList.remove("lit");
    const move = event => {
      if (pending) return;
      pending = true;
      requestAnimationFrame(() => {
        pending = false;
        const rect = sky.getBoundingClientRect();
        const y = event.clientY - rect.top;
        if (y < 0 || y > rect.height || !motion.matches) return clear();
        sky.style.setProperty("--x",event.clientX-rect.left+"px");
        sky.style.setProperty("--y",y+"px");
        sky.classList.add("lit");
      });
    };
    function listen() {
      if (motion.matches) window.addEventListener("pointermove",move);
      else {
        window.removeEventListener("pointermove",move);
        clear();
      }
    }
    document.documentElement.addEventListener("pointerleave",clear);
    motion.addEventListener("change",listen);
    listen();
  }

  document.addEventListener("click",event => {
    const field = event.target.closest?.(".clear")?.parentElement.querySelector("input");
    if (!field) return;
    field.value = "";
    field.dispatchEvent(new Event("input",{ bubbles:true }));
    field.focus();
  });

  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded",setup);
  else setup();
})();
