"use strict";

const byId = id => document.getElementById(id);

function docs() {
  const menu = byId("menu");
  const chapters = byId("chapters");
  const search = byId("query");
  const results = byId("results");
  const entries = Array.from(byId("entries").content.querySelectorAll("a"));
  const expand = open => menu.setAttribute("aria-expanded", String(open));
  menu.onclick = () => expand(menu.getAttribute("aria-expanded") !== "true");
  chapters.addEventListener("click", event => {
    if (event.target.closest("a")) expand(false);
  });
  search.oninput = () => {
    const query = search.value.trim().toLowerCase();
    byId("links").hidden = Boolean(query);
    results.hidden = !query;
    const matches = entries.filter(a => a.textContent.toLowerCase().includes(query));
    results.replaceChildren(...matches);
    if (!matches.length) results.textContent = window.luxText("No matching guides or sections.");
  };
  document.addEventListener("keydown", event => {
    if (event.key === "/" && event.target !== search && !event.metaKey && !event.ctrlKey && !event.altKey) {
      event.preventDefault();
      expand(true);
      search.focus();
    }
    if (event.key === "Escape" && (chapters.contains(event.target) || event.target === menu)) {
      const menuVisible = menu.getClientRects().length > 0;
      if (!menuVisible && event.target !== search && !results.contains(event.target)) return;
      event.preventDefault();
      search.value = "";
      search.oninput();
      if (menuVisible) {
        menu.focus();
        expand(false);
      } else {
        search.focus();
      }
    }
    if (event.key === "Enter" && event.target === search && search.value.trim()) results.querySelector("a")?.click();
  });
  for (const table of document.querySelectorAll("article table")) {
    const scroll = document.createElement("div");
    scroll.className = "scroll";
    scroll.tabIndex = 0;
    table.replaceWith(scroll);
    scroll.append(table);
  }
  for (const pre of document.querySelectorAll("article pre")) {
    const box = document.createElement("div");
    const bar = document.createElement("div");
    const copy = document.createElement("button");
    box.className = "snippet";
    bar.textContent = pre.dataset.language === "sh" ? "Terminal" : pre.dataset.language || window.luxText("Code");
    copy.textContent = window.luxText("Copy");
    copy.onclick = async () => {
      try {
        await navigator.clipboard.writeText(pre.textContent);
        copy.textContent = window.luxText("Copied");
      } catch {
        getSelection().selectAllChildren(pre);
        copy.textContent = window.luxText("Selected");
      }
      setTimeout(() => copy.textContent = window.luxText("Copy"), 1800);
    };
    pre.tabIndex = 0;
    pre.replaceWith(box);
    bar.append(copy);
    box.append(bar,pre);
  }
  const outline = Array.from(document.querySelectorAll(".outline a[href^='#']"));
  const headings = outline.map(a => byId(decodeURIComponent(a.hash.slice(1))));
  function highlight() {
    const active = headings.findLastIndex(h => h && h.getBoundingClientRect().top <= 100);
    outline.forEach((a,i) => {
      if (i === Math.max(0,active)) a.setAttribute("aria-current","location");
      else a.removeAttribute("aria-current");
    });
  }
  addEventListener("scroll",highlight,{passive:true});
  highlight();
}

function demo() {
  if (location.protocol === "file:") {
    byId("engine-status").textContent = "Serve this folder over HTTP to load Lux.";
    byId("engine-status").dataset.state = "unavailable";
  }
  const subs = byId("subtitle-row");
  const toggle = byId("captions");
  function subtitles(open) {
    subs.hidden = !open;
    toggle.setAttribute("aria-expanded",String(open));
    toggle.textContent = open ? window.luxText("Remove subtitles") : window.luxText("+ Subtitles");
    if (!open) byId("subtitle-input").value = "";
  }
  subtitles(new URLSearchParams(location.search).has("sub"));
  toggle.onclick = () => {
    subtitles(subs.hidden);
    if (!subs.hidden) byId("subtitle-input").focus();
  };
  const copy = byId("copy-link");
  const link = byId("permalink");
  copy.addEventListener("click", () => {
    link.hidden = false;
    link.select();
  });
  new MutationObserver(() => {
    if (!copy.dataset.copied) return;
    link.hidden = true;
    copy.querySelector("span").textContent = window.luxText("Copied");
    setTimeout(() => {
      copy.querySelector("span").textContent = window.luxText("Copy link");
      delete copy.dataset.copied;
    },1800);
  }).observe(copy,{attributes:true,attributeFilter:["data-copied"]});
  const filter = byId("filter");
  filter.oninput = () => {
    const term = filter.value.toLowerCase().trim();
    for (const fieldset of document.querySelectorAll("#settings fieldset")) {
      for (const row of fieldset.querySelectorAll(".lux-setting")) {
        row.hidden = !row.textContent.toLowerCase().includes(term);
      }
      fieldset.hidden = !fieldset.querySelector(".lux-setting:not([hidden])");
    }
  };
}

if (byId("query")) docs();
else demo();
