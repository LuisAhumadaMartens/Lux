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
const SHEET_VALUES = Object.freeze({
  "clearance": "12px",
  "width": "424px",
  "max-width": "calc(100% - 40px)",
  "pad-block": "14px",
  "pad-inline": "16px",
  "border": "1px solid rgb(255 255 255 / 16%)",
  "radius": "20px",
  "glass": "rgb(16 18 30 / 66%)",
  "blur": "blur(26px) saturate(165%)",
  "shadow": "0 14px 40px rgb(0 0 0 / 45%)",
  "ink": "#fff",
  "font": "13.5px",
  "touch-width": "470px",
  "touch-pad-block": "12px",
  "touch-pad-inline": "14px",
  "compact-bottom": "10px",
  "compact-height": "calc(100% - 20px)",
  "drawer-width": "304px",
  "drawer-pad-block": "14px",
  "drawer-pad-inline": "12px",
  "drawer-pad-bottom": "16px",
  "drawer-fill": "rgb(8 10 20 / 94%)",
  "small-pad-block": "10px",
  "small-pad-inline": "14px",
  "small-glass": "rgb(16 18 30 / 86%)",
  "portrait-inset": "auto 8px 8px",
  "solid-glass": "rgb(16 18 30 / 96%)",
  "more-mask": "linear-gradient(currentcolor calc(100% - 36px), rgb(0 0 0 / 20%))",
  "gap": "10px",
  "small-gap": "8px",
  "item-gap": "6px",
  "label-margin": "0 0 5px",
  "label-font": "11.5px",
  "chip-gap": "5px",
  "chip-pad": "4px 9px",
  "round": "99px",
  "chip-fill": "rgb(255 255 255 / 11%)",
  "choice-font": "12.5px",
  "touch-chip-pad": "13px 13px",
  "portrait-chip-pad": "13px 11px",
  "tight-gap": "3px",
  "tight-pad": "4px 6px",
  "column-gap": "12px",
  "hair-gap": "2px",
  "segments-pad": "2px",
  "segments-radius": "10px",
  "faint-fill": "rgb(255 255 255 / 10%)",
  "segment-pad": "4px 8px",
  "segment-radius": "8px",
  "touch-segment-pad": "13px 8px",
  "chevron": "15px",
  "chosen-fill": "#fff",
  "chosen-ink": "#0c1020",
  "pill-pad": "5px 11px",
  "pill-fill": "rgb(255 255 255 / 14%)",
  "touch-pill-height": "44px",
  "touch-pill-pad": "11px 14px",
  "pill-icon": "16px",
  "row-height": "29px",
  "row-pad": "4px 10px",
  "row-radius": "9px",
  "drawer-row-height": "26px",
  "drawer-row-pad": "2px 10px",
  "touch-row-height": "42px",
  "row-icon": "17px",
  "tag-pad": "2px 5px",
  "tag-radius": "5px",
  "tag-fill": "rgb(255 255 255 / 16%)",
  "tag-font": "10px",
  "tag-tracking": ".03em",
  "inline-pad": "0 10px",
  "rule-margin": "6px 10px",
  "rule-fill": "rgb(255 255 255 / 13%)",
  "line-pad": "3px 10px",
  "line-width": "200px",
  "line-segment-pad": "3px 4px",
  "touch-line-segment-pad": "13px 4px",
  "back-height": "32px",
  "back-pad": "0 4px",
  "back-icon": "18px",
  "close-edge": "14px",
  "close": "26px",
  "close-reach": "-10px",
  "close-icon": "22px",
  "ring": "2px solid var(--lux-player-focus-ring)",
  "ring-offset": "3px",
  "tv-chosen-fill": "rgb(255 255 255 / 30%)",
  "tv-tag-fill": "rgb(12 16 32 / 14%)",
});

export const SHEET_MENU_STYLE = `${ROOT} {
  --menu-pad-block: var(--sheet-pad-block);
  --menu-pad-inline: var(--sheet-pad-inline);
  --menu-corner-radius: var(--sheet-radius);
  position: absolute;
  inset: auto var(--menu-end) var(--menu-rest) auto;
  z-index: calc(var(--lux-layer-controls) + 1);
  box-sizing: border-box;
  width: var(--sheet-width);
  min-width: 0;
  max-width: var(--sheet-max-width);
  max-height: calc(100% - var(--menu-rest) - var(--sheet-clearance));
  margin: 0;
  border: var(--sheet-border);
  border-radius: var(--menu-corner-radius);
  background: var(--sheet-glass);
  -webkit-backdrop-filter: var(--sheet-blur);
  backdrop-filter: var(--sheet-blur);
  box-shadow: var(--sheet-shadow);
  color: var(--sheet-ink);
  font-size: var(--sheet-font);
  font-weight: 500;
  line-height: 1.35;
  text-align: start;
}
${ROOT} > .menu-scroll {
  scrollbar-width: none;
}
${ROOT}[hidden] {
  display: none;
}
${ROOT}[data-touch] {
  --menu-pad-block: var(--sheet-touch-pad-block);
  --menu-pad-inline: var(--sheet-touch-pad-inline);
  width: var(--sheet-touch-width);
}
.root .controls[dir="rtl"] + .menu[data-menu-sheet] {
  direction: rtl;
}
${ROOT}[data-compact] {
  bottom: var(--sheet-compact-bottom);
  max-height: var(--sheet-compact-height);
}
${ROOT}[data-mirrored] {
  right: auto;
  left: var(--menu-end);
}
${ROOT}[data-menu-style="drawer"] {
  --menu-pad-block: var(--sheet-drawer-pad-block);
  --menu-pad-inline: var(--sheet-drawer-pad-inline);
  --menu-pad-bottom: var(--sheet-drawer-pad-bottom);
  --menu-corner-radius: var(--lux-spacing-none);
  inset: 0 0 0 auto;
  width: var(--sheet-drawer-width);
  max-width: 100%;
  max-height: none;
  border: 0;
  background: var(--sheet-drawer-fill);
  -webkit-backdrop-filter: none;
  backdrop-filter: none;
  box-shadow: none;
}
${ROOT}[data-menu-style="drawer"][data-mirrored] {
  inset: 0 auto 0 0;
}
${ROOT}[data-small] {
  --menu-pad-block: var(--sheet-small-pad-block);
  --menu-pad-inline: var(--sheet-small-pad-inline);
  --menu-pad-bottom: var(--menu-pad-block);
  --menu-corner-radius: var(--lux-spacing-none);
  inset: 0;
  width: auto;
  max-width: none;
  max-height: none;
  border: 0;
  border-radius: inherit;
  box-shadow: none;
}
${ROOT}[data-menu-style="sheet"][data-small] {
  background: var(--sheet-small-glass);
}
${ROOT}[data-portrait] {
  --menu-corner-radius: var(--sheet-radius);
  inset: var(--sheet-portrait-inset);
  width: auto;
  max-width: none;
  max-height: 84%;
  border-radius: var(--menu-corner-radius);
}
@media (prefers-contrast: more), (prefers-reduced-transparency: reduce) {
  ${ROOT}[data-menu-style="sheet"] {
    background: var(--sheet-solid-glass);
    -webkit-backdrop-filter: none;
    backdrop-filter: none;
  }
}
${ROOT} > .menu-scroll[data-more] {
  mask-image: var(--sheet-more-mask);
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
  gap: var(--sheet-gap);
}
${ROOT}[data-touch] .menu-blocks {
  gap: var(--sheet-small-gap);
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
  gap: var(--sheet-item-gap);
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
  margin: var(--sheet-label-margin);
  font-size: var(--sheet-label-font);
  opacity: .68;
}
${ROOT} .menu-chips {
  display: flex;
  flex-wrap: wrap;
  gap: var(--sheet-chip-gap);
}
${ROOT} .menu-chips [role^="menuitem"] {
  padding: var(--sheet-chip-pad);
  border-radius: var(--sheet-round);
  background: var(--sheet-chip-fill);
  font-size: var(--sheet-choice-font);
}
${ROOT}[data-touch] .menu-chips [role^="menuitem"] {
  padding: var(--sheet-touch-chip-pad);
}
${ROOT}[data-touch][data-portrait] .menu-chips [role^="menuitem"] {
  padding: var(--sheet-portrait-chip-pad);
}
${ROOT}[data-portrait]:not([data-touch]) .menu-foot .menu-chips {
  flex-wrap: nowrap;
  gap: var(--sheet-tight-gap);
}
${ROOT}[data-portrait]:not([data-touch]) .menu-foot .menu-chips [role^="menuitem"] {
  padding: var(--sheet-tight-pad);
  font-size: var(--sheet-label-font);
}
${ROOT} .menu-two {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
  gap: var(--sheet-column-gap);
}
${ROOT} .menu-two > :only-child {
  grid-column: 1 / -1;
}
${ROOT}:is([data-portrait], [data-narrow]) .menu-two {
  grid-template-columns: minmax(0, 1fr);
}
${ROOT} .menu-seg {
  display: flex;
  gap: var(--sheet-hair-gap);
  padding: var(--sheet-segments-pad);
  border-radius: var(--sheet-segments-radius);
  background: var(--sheet-faint-fill);
}
${ROOT} .menu-seg > li {
  flex: 1;
  padding: var(--sheet-segment-pad);
  border-radius: var(--sheet-segment-radius);
  font-size: var(--sheet-choice-font);
}
${ROOT}[data-touch] .menu-seg > li {
  padding: var(--sheet-touch-segment-pad);
}
${ROOT} .menu-seg > li[aria-haspopup="menu"] {
  justify-content: space-between;
}
${ROOT} .menu-seg .icon {
  flex: none;
  width: var(--sheet-chevron);
  height: var(--sheet-chevron);
}
${ROOT} :is(.menu-chips, .menu-seg) [aria-checked="true"] {
  background: var(--sheet-chosen-fill);
  color: var(--sheet-chosen-ink);
}
${ROOT} .menu-foot {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: var(--sheet-gap);
}
${ROOT}[data-portrait] .menu-foot {
  flex-wrap: wrap;
  gap: var(--sheet-small-gap);
}
${ROOT} .menu-foot .menu-lab {
  margin: 0;
}
${ROOT} .menu-pills {
  display: flex;
  flex-wrap: wrap;
  gap: var(--sheet-item-gap);
}
${ROOT} .menu-pills [role^="menuitem"] {
  padding: var(--sheet-pill-pad);
  border-radius: var(--sheet-round);
  background: var(--sheet-pill-fill);
  font-size: var(--sheet-choice-font);
}
${ROOT}[data-touch] .menu-pills [role^="menuitem"] {
  min-height: var(--sheet-touch-pill-height);
  padding: var(--sheet-touch-pill-pad);
}
${ROOT} .menu-pills .icon {
  width: var(--sheet-pill-icon);
  height: var(--sheet-pill-icon);
}
${ROOT} .menu-rows > li {
  justify-content: flex-start;
  gap: var(--sheet-gap);
  min-height: var(--sheet-row-height);
  padding: var(--sheet-row-pad);
  border-radius: var(--sheet-row-radius);
}
${ROOT}[data-menu-style="drawer"] .menu-rows > li {
  min-height: var(--sheet-drawer-row-height);
  padding: var(--sheet-drawer-row-pad);
}
${ROOT}[data-touch] .menu-rows > li {
  min-height: var(--sheet-touch-row-height);
}
@media (hover: hover) {
  ${ROOT} .menu-rows > li:hover {
    background: var(--sheet-faint-fill);
  }
}
${ROOT} .menu-check {
  display: flex;
  flex: none;
  width: var(--sheet-row-icon);
}
${ROOT} .menu-rows .icon {
  flex: none;
  width: var(--sheet-row-icon);
  height: var(--sheet-row-icon);
}
${ROOT} .menu-value {
  margin-inline-start: auto;
  opacity: .72;
}
${ROOT} .menu-tag {
  flex: none;
  padding: var(--sheet-tag-pad);
  border-radius: var(--sheet-tag-radius);
  background: var(--sheet-tag-fill);
  font-size: var(--sheet-tag-font);
  font-weight: 700;
  letter-spacing: var(--sheet-tag-tracking);
  line-height: 1.1;
}
${ROOT} .menu-quality .menu-lab {
  margin-top: var(--sheet-item-gap);
  padding: var(--sheet-inline-pad);
}
${ROOT} .menu-rule {
  height: 1px;
  margin: var(--sheet-rule-margin);
  background: var(--sheet-rule-fill);
}
${ROOT} .menu-line {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: var(--sheet-column-gap);
  padding: var(--sheet-line-pad);
}
${ROOT} .menu-line .menu-lab {
  margin: 0;
}
${ROOT} .menu-line .menu-seg {
  flex: none;
  width: var(--sheet-line-width);
  max-width: 75%;
}
${ROOT} .menu-line .menu-seg > li {
  padding: var(--sheet-line-segment-pad);
}
${ROOT}[data-touch] .menu-line .menu-seg > li {
  padding: var(--sheet-touch-line-segment-pad);
}
${ROOT} .menu-page {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
  gap: var(--sheet-hair-gap);
}
${ROOT}[data-menu-style="drawer"] .menu-page,
${ROOT}[data-portrait] .menu-page {
  grid-template-columns: minmax(0, 1fr);
}
${ROOT} :is(.menu-back, .menu-title) {
  justify-content: flex-start;
  gap: var(--sheet-small-gap);
  height: var(--sheet-back-height);
  margin: 0;
  padding: var(--sheet-back-pad);
  font: inherit;
  font-weight: 600;
}
${ROOT}[data-touch] :is(.menu-back, .menu-title) {
  height: var(--sheet-touch-row-height);
}
${ROOT} .menu-back .icon {
  width: var(--sheet-back-icon);
  height: var(--sheet-back-icon);
}
.root .controls[dir="rtl"] + .menu[data-menu-sheet] .icon-mirrors {
  transform: scaleX(-1);
}
${ROOT} .menu-title {
  display: none;
  align-items: center;
}
${ROOT}[data-menu-style="drawer"] :is(.menu-back, .menu-title) {
  padding: var(--sheet-inline-pad);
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
  top: calc(var(--sheet-close-edge) - var(--menu-scroll-inset));
  inset-inline-end: calc(var(--sheet-close-edge) - var(--menu-scroll-side, var(--lux-spacing-none)));
  z-index: 1;
  width: var(--sheet-close);
  height: var(--sheet-close);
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
  inset: var(--sheet-close-reach);
}
${ROOT} .menu-close .icon {
  width: var(--sheet-close-icon);
  height: var(--sheet-close-icon);
}
${ROOT} :is([role^="menuitem"], .menu-back, .menu-close):focus-visible {
  outline: var(--sheet-ring);
  outline-offset: var(--sheet-ring-offset);
}
${ROOT} [data-highlighted]:not(:focus-visible) {
  outline: none;
}
${TV} [data-highlighted]:focus-visible {
  outline: none;
  background: var(--sheet-chosen-fill);
  color: var(--sheet-chosen-ink);
}
${TV} .menu-seg [aria-checked="true"]:not([data-highlighted]) {
  background: var(--sheet-tv-chosen-fill);
  color: var(--sheet-ink);
}
${TV} :is(.menu-chips, .menu-pills) [data-highlighted]:focus-visible {
  scale: 1.07;
}
${TV} [data-highlighted]:focus-visible .menu-tag {
  background: var(--sheet-tv-tag-fill);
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
  for (const [name, value] of Object.entries(SHEET_VALUES)) menu.style.setProperty(`--sheet-${name}`, value);
  menu.style.setProperty("--menu-rest", `${bottom * bar}px`);
  menu.style.setProperty("--menu-end", `${SHEET_END * bar}px`);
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
  const chips = (section, heading, style = "menu-chosen") =>
    block(style, [lab(heading), group(section, "menu-chips")]);
  if (quality >= 0) {
    const section = root.children[quality];
    const video = section.children[0]?.video;
    const heading = video?.height > 0
      ? text("menu.quality.now", { value: `${video.height}p ${rangeOf(video)}` }) : label(section);
    blocks.push(chips(quality, heading, "menu-chosen menu-quality-line"));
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

export function sheetPageContent(node, { element, icon, label, text }) {
  return [element("li", { role: "presentation" }, [element("ul", { role: "group", class: "menu-page menu-rows", "aria-label": label(node) },
    node.children.map((child, index) => {
      const submenu = child.kind === "submenu";
      const action = child.action === true;
      const answer = child.answer === undefined ? [] : [
        element("span", {
          class: "menu-answer", "data-answer": child.answer,
          text: text(`menu.plugin.${child.answer}`),
        }),
      ];
      const properties = {
        role: submenu || action ? "menuitem" : child.kind === "toggle" ? "menuitemcheckbox" : "menuitemradio",
        tabindex: "-1", "data-index": String(index),
      };
      if (submenu) {
        properties["aria-haspopup"] = "menu";
      } else if (!action) {
        properties["aria-checked"] = String(child.selected);
      }
      if (child.disabled) {
        properties["aria-disabled"] = "true";
      }
      if (child.answer !== undefined) {
        properties["aria-label"] = `${label(child)}, ${text(`menu.plugin.${child.answer}`)}`;
      }
      return element("li", {
        ...properties,
        ...(action ? { "data-action": "" } : {}),
      }, [
        element("span", { class: "menu-check", "aria-hidden": "true" }, child.selected ? [icon("icon.check")] : []),
        element("span", { class: "menu-label", text: label(child) }),
        ...answer,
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
