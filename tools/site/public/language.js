"use strict";

(() => {
  const kept = new Set(["class","hidden","style","disabled","checked","value","selected","inert","aria-pressed","aria-disabled","aria-expanded","aria-invalid","data-state","data-size"]);
  const pages = new Map();
  let latest = 0;

  const limit = 40;

  function load(address) {
    const url = new URL(address);
    const key = url.origin + url.pathname;
    if (!pages.has(key)) {
      if (pages.size >= limit) pages.delete(pages.keys().next().value);
      const page = fetch(key).then(response => {
        if (!response.ok) throw new Error(String(response.status));
        return response.text();
      });
      page.catch(() => pages.delete(key));
      pages.set(key,page);
    }
    return pages.get(key);
  }

  const read = async address => new DOMParser().parseFromString(await load(address),"text/html");

  function matches(before, after) {
    return before.length === after.length &&
      [...before].every((node,i) => node.nodeType === after[i].nodeType && node.nodeName === after[i].nodeName);
  }

  function update(before, after) {
    if (before.nodeType !== Node.ELEMENT_NODE) {
      if (before.data !== after.data) before.data = after.data;
      return;
    }
    for (const { name, value } of after.attributes) {
      if (!kept.has(name) && before.getAttribute(name) !== value) before.setAttribute(name,value);
    }
    for (const name of ["aria-current","lang"]) {
      if (before.hasAttribute(name) && !after.hasAttribute(name)) before.removeAttribute(name);
    }
    if (before.localName === "lux-player" || after.hasAttribute("data-live")) return;
    if (before.localName === "template") {
      before.innerHTML = after.innerHTML;
      return;
    }
    if (matches(before.childNodes,after.childNodes)) {
      [...before.childNodes].forEach((node,i) => update(node,after.childNodes[i]));
    } else {
      before.replaceChildren(...[...after.childNodes].map(node => document.importNode(node,true)));
    }
  }

  function updateHead(after) {
    document.title = after.title;
    for (const selector of ['link[rel="canonical"]','meta[name="description"]','meta[property^="og:"]','meta[name^="twitter:"]']) {
      const replacements = after.head.querySelectorAll(selector);
      document.head.querySelectorAll(selector).forEach((node,i) => replacements[i] && update(node,replacements[i]));
    }
    const related = 'link[rel="alternate"],script[type="application/ld+json"]';
    for (const node of document.head.querySelectorAll(related)) node.remove();
    document.head.append(...[...after.head.querySelectorAll(related)].map(node => document.importNode(node,true)));
  }

  function reading() {
    const headings = () => [...document.querySelectorAll("main article :is(h2,h3,h4)")];
    const before = headings();
    const at = before.findLastIndex(heading => heading.getBoundingClientRect().top <= 100);
    if (at < 0) return undefined;
    const top = before[at].getBoundingClientRect().top;
    return () => {
      const after = headings();
      if (after.length === before.length) scrollBy({ top: Math.round(after[at].getBoundingClientRect().top - top), behavior: "instant" });
    };
  }

  async function change(address, remember) {
    const current = ++latest;
    let after;
    try {
      after = await read(address);
    } catch {
      if (current === latest) location.assign(address);
      return;
    }
    if (current !== latest) return;
    const message = document.getElementById("message");
    if (message) {
      message.hidden = true;
      message.textContent = "";
    }
    const place = reading();
    document.documentElement.lang = after.documentElement.lang;
    updateHead(after);
    update(document.body,after.body);
    place?.();
    if (remember) history.pushState(null,"",address);
    window.dispatchEvent(new Event("luxlanguage"));
  }

  const guide = /\/guides\/[^/]+\/$/;
  const rootOf = pathname => pathname.replace(guide,"/");

  function isGuide(url) {
    return url.origin === location.origin && guide.test(url.pathname) && guide.test(location.pathname) && rootOf(url.pathname) === rootOf(location.pathname);
  }

  function show(after, url, place) {
    for (const selector of ["#main",".outline"]) document.querySelector(selector).replaceWith(document.importNode(after.querySelector(selector),true));
    updateHead(after);
    update(document.body,after.body);
    const search = document.getElementById("query");
    search.value = "";
    document.getElementById("links").hidden = false;
    document.getElementById("results").hidden = true;
    window.dispatchEvent(new Event("luxlanguage"));
    const main = document.getElementById("main");
    main.tabIndex = -1;
    main.focus({ preventScroll:true });
    const heading = url.hash && document.getElementById(window.luxAnchor(url.hash));
    if (place === undefined && heading) heading.scrollIntoView({ behavior:"instant" });
    else scrollTo({ top:place ?? 0, behavior:"instant" });
  }

  async function turn(address, remember, place) {
    const current = ++latest;
    const url = new URL(address);
    let after;
    try {
      after = await read(address);
    } catch {
      if (current === latest) location.assign(address);
      return;
    }
    if (current !== latest) return;
    if (remember) {
      history.replaceState({ place:scrollY },"");
      history.pushState(null,"",address);
    }
    const still = matchMedia("(prefers-reduced-motion: reduce)").matches;
    const draw = () => current === latest && show(after,url,place);
    if (document.startViewTransition && !still) document.startViewTransition(draw).ready.catch(() => {});
    else draw();
  }

  function linkOf(event) {
    const link = event.target.closest?.("a[href]");
    if (!link || link.target || link.hasAttribute("download") || link.origin !== location.origin || !link.pathname.endsWith("/")) return null;
    return link;
  }

  document.addEventListener("click",event => {
    const link = linkOf(event);
    if (!link || event.defaultPrevented || event.button || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
    if (link.pathname === location.pathname || link.closest("#languages") || !isGuide(link)) return;
    event.preventDefault();
    turn(link.href,true);
  });

  const warm = event => {
    const link = linkOf(event);
    if (link && !link.contains(event.relatedTarget) && link.pathname !== location.pathname && !navigator.connection?.saveData) load(link.href).catch(() => {});
  };
  document.addEventListener("pointerover",warm,{ passive:true });
  document.addEventListener("focusin",warm);

  window.luxSwitchLanguage = address => change(address,true);
  let path = location.pathname;
  window.addEventListener("luxlanguage",() => path = location.pathname);
  window.addEventListener("popstate",event => {
    if (location.pathname === path) {
      latest++;
      return;
    }
    const before = path;
    if (guide.test(before) && guide.test(location.pathname) && rootOf(before) === rootOf(location.pathname)) turn(location.href,false,event.state?.place);
    else change(location.href,false);
  });
  document.getElementById("language").addEventListener("click",() => {
    for (const link of document.querySelectorAll("#languages a:not([aria-current])")) load(link.href).catch(() => {});
  });
})();
