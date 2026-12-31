const SHEET_BOTTOM = Object.freeze({ usual: 84, tall: 98 });
const SHEET_END = 20;
const TV_BAR = 1.5;
const INLINE_CHOICES = 2;
const PAGED_SECTIONS = new Set(["audio", "captions"]);
const PAIRS = Object.freeze([["picture", "codec"], ["audio", "captions"]]);
const PLACED = new Set(["quality", "speed", ...PAIRS.flat()]);
const DRAWER_LINES = Object.freeze(["picture", "codec", "audio", "captions", "speed"]);
const AUTOMATIC_QUALITY = "quality:auto";
const STATISTICS_ENTRY = "control:statistics";
const RESOLUTION_TAGS = new Map([[2160, "4K"], [1080, "HD"]]);
const FOUR_K = 2160;
const TIMES = "\u00d7";

const ROOT = ".root .menu[data-menu-sheet][data-menu-style][data-menu-style]";
const TV = `.root[data-layout="tv"] .menu[data-menu-sheet][data-menu-style][data-menu-style]`;
const px = (value) => `${value}px`;

export const SHEET_MENU_STYLE = `${ROOT} {
  position: absolute;
  inset: auto calc(var(--menu-end) * 1px) calc(var(--menu-rest) * 1px) auto;
  z-index: calc(var(--lux-layer-controls) + 1);
  display: block;
  box-sizing: border-box;
  width: ${px(424)};
  min-width: 0;
  max-width: calc(100% - ${px(40)});
  max-height: calc(100% - var(--menu-rest) * 1px - 12px);
  margin: 0;
  padding: ${px(14)} ${px(16)};
  overflow: auto;
  overscroll-behavior: contain;
  scrollbar-width: none;
  border: ${px(1)} solid rgb(255 255 255 / 16%);
  border-radius: ${px(20)};
  background: rgb(16 18 30 / 66%);
  -webkit-backdrop-filter: blur(${px(26)}) saturate(165%);
  backdrop-filter: blur(${px(26)}) saturate(165%);
  box-shadow: 0 ${px(14)} ${px(40)} rgb(0 0 0 / 45%);
  color: #fff;
  font-size: ${px(13.5)};
  font-weight: 500;
  line-height: 1.35;
  text-align: start;
}
${ROOT}[hidden] {
  display: none;
}
${ROOT}[data-touch] {
  width: ${px(470)};
  padding: ${px(12)} ${px(14)};
}
.root .controls[dir="rtl"] + .menu[data-menu-sheet] {
  direction: rtl;
}
${ROOT}[data-compact] {
  bottom: ${px(10)};
  max-height: calc(100% - ${px(20)});
}
${ROOT}[data-mirrored] {
  right: auto;
  left: calc(var(--menu-end) * 1px);
}
${ROOT}[data-menu-style="drawer"] {
  inset: 0 0 0 auto;
  width: ${px(304)};
  max-width: 100%;
  max-height: none;
  padding: ${px(14)} ${px(12)} ${px(16)};
  border: 0;
  border-radius: 0;
  background: rgb(8 10 20 / 94%);
  -webkit-backdrop-filter: none;
  backdrop-filter: none;
  box-shadow: none;
}
${ROOT}[data-menu-style="drawer"][data-mirrored] {
  inset: 0 auto 0 0;
}
${ROOT}[data-small] {
  inset: 0;
  width: auto;
  max-width: none;
  max-height: none;
  padding: ${px(10)} ${px(14)};
  border: 0;
  border-radius: inherit;
  box-shadow: none;
}
${ROOT}[data-menu-style="sheet"][data-small] {
  background: rgb(16 18 30 / 86%);
}
${ROOT}[data-portrait] {
  inset: auto ${px(8)} ${px(8)};
  width: auto;
  max-width: none;
  max-height: 84%;
  border-radius: ${px(20)};
}
@media (prefers-contrast: more), (prefers-reduced-transparency: reduce) {
  ${ROOT}[data-menu-style="sheet"] {
    background: rgb(16 18 30 / 96%);
    -webkit-backdrop-filter: none;
    backdrop-filter: none;
  }
}
${ROOT}[data-more] {
  mask-image: linear-gradient(currentcolor calc(100% - ${px(36)}), rgb(0 0 0 / 20%));
}
${ROOT} ul {
  display: block;
  margin: 0;
  padding: 0;
  overflow: visible;
  list-style: none;
}
${ROOT} .menu-blocks {
  display: grid;
  gap: ${px(10)};
}
${ROOT}[data-touch] .menu-blocks {
  gap: ${px(8)};
}
${ROOT}[data-menu-style="drawer"] .menu-blocks {
  gap: 0;
}
${ROOT} li {
  list-style: none;
}
${ROOT} :is([role^="menuitem"], .menu-back) {
  display: flex;
  align-items: center;
  justify-content: center;
  gap: ${px(6)};
  box-sizing: border-box;
  width: auto;
  min-width: 0;
  min-height: 0;
  margin: 0;
  border: 0;
  background: transparent;
  color: inherit;
  font: inherit;
  white-space: nowrap;
  cursor: pointer;
}
${ROOT} [role^="menuitem"]::after {
  content: none;
}
${ROOT} .menu-label {
  overflow: hidden;
  text-overflow: ellipsis;
}
${ROOT} .menu-lab {
  display: block;
  margin: 0 0 ${px(5)};
  font-size: ${px(11.5)};
  opacity: .68;
}
${ROOT} .menu-chips {
  display: flex;
  flex-wrap: wrap;
  gap: ${px(5)};
}
${ROOT} .menu-chips [role^="menuitem"] {
  padding: ${px(4)} ${px(9)};
  border-radius: 99px;
  background: rgb(255 255 255 / 11%);
  font-size: ${px(12.5)};
}
${ROOT}[data-touch] .menu-chips [role^="menuitem"] {
  padding: ${px(13)} ${px(13)};
}
${ROOT}[data-touch][data-portrait] .menu-chips [role^="menuitem"] {
  padding: ${px(13)} ${px(11)};
}
${ROOT}[data-portrait]:not([data-touch]) .menu-foot .menu-chips {
  flex-wrap: nowrap;
  gap: ${px(3)};
}
${ROOT}[data-portrait]:not([data-touch]) .menu-foot .menu-chips [role^="menuitem"] {
  padding: ${px(4)} ${px(6)};
  font-size: ${px(11.5)};
}
${ROOT} .menu-two {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
  gap: ${px(12)};
}
${ROOT} .menu-two > :only-child {
  grid-column: 1 / -1;
}
${ROOT}:is([data-portrait], [data-narrow]) .menu-two {
  grid-template-columns: minmax(0, 1fr);
}
${ROOT} .menu-seg {
  display: flex;
  gap: ${px(2)};
  padding: ${px(2)};
  border-radius: ${px(10)};
  background: rgb(255 255 255 / 10%);
}
${ROOT} .menu-seg > li {
  flex: 1;
  padding: ${px(4)} ${px(8)};
  border-radius: ${px(8)};
  font-size: ${px(12.5)};
}
${ROOT}[data-touch] .menu-seg > li {
  padding: ${px(13)} ${px(8)};
}
${ROOT} .menu-seg > li[aria-haspopup="menu"] {
  justify-content: space-between;
}
${ROOT} .menu-seg .icon {
  flex: none;
  width: ${px(15)};
  height: ${px(15)};
}
${ROOT} :is(.menu-chips, .menu-seg) [aria-checked="true"] {
  background: #fff;
  color: #0c1020;
}
${ROOT} .menu-foot {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: ${px(10)};
}
${ROOT}[data-portrait] .menu-foot {
  flex-wrap: wrap;
  gap: ${px(8)};
}
${ROOT} .menu-foot .menu-lab {
  margin: 0;
}
${ROOT} .menu-pills {
  display: flex;
  flex-wrap: wrap;
  gap: ${px(6)};
}
${ROOT} .menu-pills [role^="menuitem"] {
  padding: ${px(5)} ${px(11)};
  border-radius: 99px;
  background: rgb(255 255 255 / 14%);
  font-size: ${px(12.5)};
}
${ROOT}[data-touch] .menu-pills [role^="menuitem"] {
  min-height: ${px(44)};
  padding: ${px(11)} ${px(14)};
}
${ROOT} .menu-pills .icon {
  width: ${px(16)};
  height: ${px(16)};
}
${ROOT} .menu-rows > li {
  justify-content: flex-start;
  gap: ${px(10)};
  min-height: ${px(29)};
  padding: ${px(4)} ${px(10)};
  border-radius: ${px(9)};
}
${ROOT}[data-menu-style="drawer"] .menu-rows > li {
  min-height: ${px(26)};
  padding: ${px(2)} ${px(10)};
}
${ROOT}[data-touch] .menu-rows > li {
  min-height: ${px(42)};
}
@media (hover: hover) {
  ${ROOT} .menu-rows > li:hover {
    background: rgb(255 255 255 / 10%);
  }
}
${ROOT} .menu-check {
  display: flex;
  flex: none;
  width: ${px(17)};
}
${ROOT} .menu-rows .icon {
  flex: none;
  width: ${px(17)};
  height: ${px(17)};
}
${ROOT} .menu-value {
  margin-inline-start: auto;
  opacity: .72;
}
${ROOT} .menu-tag {
  flex: none;
  padding: ${px(2)} ${px(5)};
  border-radius: ${px(5)};
  background: rgb(255 255 255 / 16%);
  font-size: ${px(10)};
  font-weight: 700;
  letter-spacing: .03em;
  line-height: 1.1;
}
${ROOT} .menu-quality .menu-lab {
  margin-top: ${px(6)};
  padding: 0 ${px(10)};
}
${ROOT} .menu-rule {
  height: 1px;
  margin: ${px(6)} ${px(10)};
  background: rgb(255 255 255 / 13%);
}
${ROOT} .menu-line {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: ${px(12)};
  padding: ${px(3)} ${px(10)};
}
${ROOT} .menu-line .menu-lab {
  margin: 0;
}
${ROOT} .menu-line .menu-seg {
  flex: none;
  width: ${px(200)};
  max-width: 75%;
}
${ROOT} .menu-line .menu-seg > li {
  padding: ${px(3)} ${px(4)};
}
${ROOT}[data-touch] .menu-line .menu-seg > li {
  padding: ${px(13)} ${px(4)};
}
${ROOT} .menu-page {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
  gap: ${px(2)};
}
${ROOT}[data-menu-style="drawer"] .menu-page,
${ROOT}[data-portrait] .menu-page {
  grid-template-columns: minmax(0, 1fr);
}
${ROOT} :is(.menu-back, .menu-title) {
  justify-content: flex-start;
  gap: ${px(8)};
  height: ${px(32)};
  margin: 0;
  padding: 0 ${px(4)};
  font: inherit;
  font-weight: 600;
}
${ROOT}[data-touch] :is(.menu-back, .menu-title) {
  height: ${px(42)};
}
${ROOT} .menu-back .icon {
  width: ${px(18)};
  height: ${px(18)};
}
.root .controls[dir="rtl"] + .menu[data-menu-sheet] .icon-mirrors {
  transform: scaleX(-1);
}
${ROOT} .menu-title {
  display: none;
  align-items: center;
}
${ROOT}[data-menu-style="drawer"] :is(.menu-back, .menu-title) {
  padding: 0 ${px(10)};
}
${ROOT}:is([data-menu-style="drawer"], [data-compact]) .menu-title {
  display: flex;
}
${ROOT} .menu-close {
  display: none;
}
${ROOT}:is([data-menu-style="drawer"], [data-compact]) .menu-close {
  position: absolute;
  display: grid;
  place-items: center;
  top: ${px(14)};
  inset-inline-end: ${px(14)};
  z-index: 1;
  width: ${px(26)};
  height: ${px(26)};
  min-width: 0;
  min-height: 0;
  margin: 0;
  padding: 0;
  background: transparent;
  color: inherit;
}
${ROOT} .menu-close::before {
  content: "";
  position: absolute;
  inset: -10px;
}
${ROOT} .menu-close .icon {
  width: ${px(22)};
  height: ${px(22)};
}
${ROOT} :is([role^="menuitem"], .menu-back, .menu-close):focus-visible {
  outline: ${px(2)} solid var(--lux-player-focus-ring);
  outline-offset: ${px(3)};
}
${ROOT} [data-highlighted]:not(:focus-visible) {
  outline: none;
}
${TV} [data-highlighted] {
  outline: none;
  background: #fff;
  color: #0c1020;
}
${TV} .menu-seg [aria-checked="true"]:not([data-highlighted]) {
  background: rgb(255 255 255 / 30%);
  color: #fff;
}
${TV} :is(.menu-chips, .menu-pills) [data-highlighted] {
  scale: 1.07;
}
${TV} [data-highlighted] .menu-tag {
  background: rgb(12 16 32 / 14%);
}`;

export function isSheetStyle(style) {
  return style === "sheet" || style === "drawer";
}

export function opensPage(node) {
  return node.kind === "submenu" && PAGED_SECTIONS.has(node.id) && node.children.length > INLINE_CHOICES;
}

const shownInline = (node) => node !== undefined && node.kind === "submenu" && node.children.length > 0 && !opensPage(node);

export function sheetView(menu) {
  let node = menu.root;
  for (const index of menu.path) {
    node = node.children[index];
    if (node === undefined) return null;
  }
  const first = menu.plugin !== true
    && (menu.path.length === 0 || (menu.path.length === 1 && shownInline(menu.root.children[menu.path[0]])));
  return first ? { node: menu.root, paged: false } : { node, paged: menu.path.length > 0 || menu.plugin === true };
}

export function applySheetMenu(menu, style, context) {
  menu.setAttribute("data-menu-style", style);
  menu.setAttribute("data-menu-sheet", "");
  const small = context.small && !context.portrait;
  const flags = {
    portrait: context.portrait, touch: context.touch, small, compact: context.compact && !context.portrait,
    narrow: context.narrow, mirrored: context.mirrored,
  };
  for (const [name, applies] of Object.entries(flags)) menu.toggleAttribute(`data-${name}`, applies);
  const bar = context.tv ? TV_BAR : 1;
  const bottom = context.rows >= 2 && !context.fixedLive ? SHEET_BOTTOM.tall : SHEET_BOTTOM.usual;
  menu.style.setProperty("--menu-rest", String(bottom * bar));
  menu.style.setProperty("--menu-end", String(SHEET_END * bar));
}

export function clearSheetMenu(menu) {
  menu.removeAttribute("data-menu-sheet");
}

const rangeOf = (video) => video.range === "sdr" ? "SDR" : "HDR";

function choiceLabel(node, section, style, label) {
  if (style === "sheet" && section.id === "quality" && node.id !== AUTOMATIC_QUALITY && node.video?.height === FOUR_K) {
    return "4K";
  }
  const text = label(node);
  return style === "drawer" && section.id === "speed" && text.endsWith(TIMES) ? text.slice(0, -1) : text;
}

export function sheetContent(root, commands, { style, element, icon, label, text }) {
  const at = (id) => root.children.findIndex((node) => node.kind === "submenu" && node.id === id);
  const item = (role, properties, children) => element("li", { role, tabindex: "-1", ...properties }, children);
  const radio = (node, section, index) => item("menuitemradio", {
    "data-section": String(section), "data-index": String(index), "aria-checked": String(node.selected),
  }, [element("span", { class: "menu-label", text: choiceLabel(node, root.children[section], style, label) })]);
  const group = (section, name) => element("ul", { role: "group", class: name, "aria-label": label(root.children[section]) },
    root.children[section].children.map((node, index) => radio(node, section, index)));
  const opener = (section) => {
    const node = root.children[section];
    const chosen = node.children.find(({ selected }) => selected);
    const chevron = icon("icon.chevron");
    chevron.classList.add("icon-mirrors");
    return element("ul", { role: "group", class: "menu-seg", "aria-label": label(node) }, [
      item("menuitem", { "data-index": String(section), "aria-haspopup": "menu", "aria-label": `${label(node)}, ${chosen === undefined ? "" : label(chosen)}` }, [
        element("span", { class: "menu-label", text: chosen === undefined ? label(node) : label(chosen) }), chevron,
      ]),
    ]);
  };
  const field = (section) => opensPage(root.children[section]) ? opener(section) : group(section, "menu-seg");
  const lab = (words) => element("span", { class: "menu-lab", "aria-hidden": "true", text: words });
  const block = (name, children) => element("li", { role: "presentation", class: name }, children);
  const extra = root.children.map((node, index) => ({ node, index }))
    .filter(({ node }) => node.kind === "submenu" && !PLACED.has(node.id));
  const quality = at("quality");
  const entries = root.children.flatMap((node, index) => {
    if (node.kind === "submenu") return [];
    const statistics = node.id === STATISTICS_ENTRY;
    return [{
      index, kind: node.kind === "toggle" ? "toggle" : "command", icon: statistics ? "icon.stats" : undefined,
      label: statistics && style === "sheet" ? text("statistics.short") : label(node), selected: node.selected,
    }];
  });
  const button = (command, leading) => item(command.kind === "toggle" ? "menuitemcheckbox" : "menuitem", {
    ...(command.index === undefined
      ? { "data-menu-control": String(command.control) } : { "data-index": String(command.index) }),
    ...(command.kind === "toggle" ? { "aria-checked": String(command.selected) } : {}),
  }, [...leading, element("span", { class: "menu-label", text: command.label })]);
  const symbols = (command) => command.icon === undefined ? [] : [icon(command.icon)];
  const pill = (command) => button(command, symbols(command));
  const entryRow = (command) => button(command, [element("span", { class: "menu-check", "aria-hidden": "true" }, symbols(command))]);
  const pills = (list) => element("ul", { role: "group", class: "menu-pills" }, list.map(pill));
  const blocks = [];
  if (style === "drawer") {
    if (quality >= 0) {
      const section = root.children[quality];
      const rows = section.children.map((node, index) => {
        const height = node.video?.height ?? 0;
        const automatic = node.id === AUTOMATIC_QUALITY;
        const tag = automatic ? undefined : RESOLUTION_TAGS.get(height);
        const mark = element("span", { class: "menu-check", "aria-hidden": "true" }, node.selected ? [icon("icon.check")] : []);
        const row = radio(node, quality, index);
        row.prepend(mark);
        if (tag !== undefined) row.append(element("span", { class: "menu-tag", text: tag }));
        if (automatic && height > 0) row.append(element("span", { class: "menu-value", text: `${height}p` }));
        return row;
      });
      blocks.push(block("menu-quality", [lab(label(section)),
        element("ul", { role: "group", class: "menu-rows", "aria-label": label(section) }, rows)]));
      blocks.push(block("menu-rule", []));
    }
    for (const section of [...DRAWER_LINES.map(at), ...extra.map(({ index }) => index)]) {
      if (section >= 0) blocks.push(block("menu-line", [lab(label(root.children[section])), field(section)]));
    }
    const added = [...entries, ...commands];
    if (added.length > 0) {
      blocks.push(block("menu-rule", []));
      blocks.push(block("menu-commands", [element("ul", { role: "group", class: "menu-rows" }, added.map(entryRow))]));
    }
    return blocks;
  }
  const chips = (section, heading) => block("menu-chosen", [lab(heading), group(section, "menu-chips")]);
  if (quality >= 0) {
    const section = root.children[quality];
    const video = section.children[0]?.video;
    blocks.push(chips(quality, video?.height > 0
      ? text("menu.quality.now", { value: `${video.height}p ${rangeOf(video)}` }) : label(section)));
  }
  for (const pair of PAIRS) {
    const present = pair.map(at).filter((section) => section >= 0);
    if (present.length > 0) {
      blocks.push(block("menu-two", present.map((section) =>
        element("div", {}, [lab(label(root.children[section])), field(section)]))));
    }
  }
  for (const { index } of extra) blocks.push(chips(index, label(root.children[index])));
  const speed = at("speed");
  if (speed >= 0 || entries.length > 0) {
    const chosen = speed >= 0 ? [lab(label(root.children[speed])), group(speed, "menu-chips")] : [];
    blocks.push(block("menu-foot", [...chosen, entries.length > 0 ? pills(entries) : element("span")]));
  }
  if (commands.length > 0) {
    blocks.push(block("menu-commands", [pills(commands)]));
  }
  return blocks;
}

export function sheetPageContent(node, { element, icon, label }) {
  return [element("li", { role: "presentation" }, [element("ul", { role: "group", class: "menu-page menu-rows", "aria-label": label(node) },
    node.children.map((child, index) => {
      const submenu = child.kind === "submenu";
      return element("li", {
        role: submenu ? "menuitem" : "menuitemradio", tabindex: "-1", "data-index": String(index),
        ...(submenu ? { "aria-haspopup": "menu" } : { "aria-checked": String(child.selected) }),
      }, [
        element("span", { class: "menu-check", "aria-hidden": "true" }, child.selected ? [icon("icon.check")] : []),
        element("span", { class: "menu-label", text: label(child) }),
      ]);
    }))])];
}

export function sheetHighlight(list, menu, view) {
  if (view.paged || menu.path.length === 0) {
    return list.querySelector(`[data-index="${menu.highlighted}"]:not([data-section])`);
  }
  return list.querySelector(`[data-section="${menu.path[0]}"][data-index="${menu.highlighted}"]`);
}

export function sheetCommandStep(list, menu, target, { direction, mirrored, style }) {
  const commands = [...list.querySelectorAll("[data-menu-control]")];
  if (commands.length === 0 || menu.plugin === true) return null;
  const forwards = direction === 1 || direction === (mirrored ? 2 : 3);
  const at = commands.indexOf(target);
  if (at >= 0) {
    if (forwards) return commands[at + 1] ?? target;
    return commands[at - 1] ?? "engine";
  }
  const stop = menu.path.length === 0 ? menu.highlighted : menu.path[0];
  const view = sheetView(menu);
  if (view === null || view.paged || stop !== menu.root.children.length - 1 || !forwards) return null;
  const section = menu.root.children[stop];
  const stacked = style === "drawer" && section.id === "quality";
  const deepest = menu.path.length === 0 || menu.highlighted === section.children.length - 1
    || (direction === 1 && !stacked);
  return deepest ? commands[0] : null;
}
