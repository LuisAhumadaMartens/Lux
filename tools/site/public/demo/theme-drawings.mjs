const loaded = new Map();
const sized = new ResizeObserver(entries => {
  for (const { target, contentRect } of entries) target.style.setProperty("--preview-scale", String(contentRect.width / Number(target.dataset.width)));
});

function load(moment) {
  const address = new URL(`../themes/drawn/${moment}.${document.documentElement.lang.split("-")[0]}.json`, import.meta.url).href;
  if (!loaded.has(address)) {
    const drawing = fetch(address).then(response => {
      if (!response.ok) throw new Error(String(response.status));
      return response.text();
    }).then(text => {
      const { width, css, themes } = JSON.parse(text.replaceAll("{site}/", new URL("../", import.meta.url).href));
      const sheet = new CSSStyleSheet();
      sheet.replaceSync(css + ":host,.frame,.root,.surface{background:none!important}.seekbar input{opacity:0!important}*{animation:none!important;transition:none!important}");
      return { width, sheet, themes };
    });
    drawing.catch(() => loaded.delete(address));
    loaded.set(address, drawing);
  }
  return loaded.get(address);
}

function build({ width, sheet }, drawing, extra = "") {
  const player = document.createElement("div");
  const own = new CSSStyleSheet();
  own.replaceSync(drawing.css + extra);
  player.className = "drawn";
  player.inert = true;
  player.lang = document.documentElement.lang;
  Object.assign(player.style, { width: `${width}px`, height: `${width * 9 / 16}px` });
  const root = player.attachShadow({ mode: "open" });
  root.innerHTML = drawing.html;
  root.adoptedStyleSheets = [sheet, own];
  return player;
}

export async function drawThemes(hosts, moment) {
  for (const host of hosts) host.dataset.moment = moment;
  const { lang } = document.documentElement;
  const drawn = await load(moment);
  if (lang !== document.documentElement.lang) return;
  for (const host of hosts) {
    const drawing = drawn.themes[host.dataset.preview];
    if (host.dataset.moment !== moment || !drawing) continue;
    host.dataset.width = String(drawn.width);
    const before = host.querySelector(":scope > .drawn");
    const after = build(drawn, drawing);
    host.append(after);
    if (before) {
      before.className = "leaving";
      after.animate([{ opacity: 0 }, { opacity: 1 }], 200).finished.catch(() => {}).finally(() => before.remove());
    }
    sized.unobserve(host);
    sized.observe(host);
  }
}

export async function addMenus(hosts) {
  const { lang } = document.documentElement;
  const drawn = await load("settings");
  if (lang !== document.documentElement.lang) return;
  for (const host of hosts) {
    const drawing = drawn.themes[host.dataset.preview];
    if (!drawing?.piece) continue;
    const { x, y, width, whole } = drawing.piece;
    const piece = document.createElement("div");
    const menu = build(drawn, drawing, whole ? ".menu{background:none!important}" : "");
    piece.className = "piece";
    piece.toggleAttribute("data-list", whole);
    for (const [name, value] of Object.entries({ x, y, width })) piece.style.setProperty(`--piece-${name}`, String(value));
    piece.append(menu);
    host.querySelector(".piece")?.remove();
    host.prepend(piece);
  }
}
