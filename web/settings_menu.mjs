import { GROUP_COLOURS, GROUP_SIZES, GROUP_TOUCH_SIZES, MENU_GROUPS_STYLE, megabitsText } from "./menu_groups.mjs";

export const MENU_TV_SCALE = 1.5;

export function menuTransitionScale({ tv, style }) {
  return tv && style !== "list" && style !== "sheet" && style !== "drawer" ? MENU_TV_SCALE : 1;
}
const STYLES = new Set(["panel", "list", "sheet", "drawer"]);
const PANEL = Object.freeze({
  font: 13.5, corner: 16, "portrait-corner": 20, width: 286, end: 16, top: 12, padding: 6, row: 29, "row-y": 4, "row-x": 10, gap: 10, radius: 9,
  icon: 17, "value-gap": 6, header: 32, "header-gap": 8, "header-icon": 18, "break": 13, "break-line": 7,
  "tag-text": 10, "tag-y": 2, "tag-x": 5, "tag-corner": 5,
  ring: 2, "ring-offset": 3, "back-ring": 5, "close-reach": 10,
});
const PANEL_BOTTOM = Object.freeze({ usual: 72, threeRows: 94, fixedLive: 52 });
const ASIDE = Object.freeze({ panel: 300, sheet: 444, drawer: 304, margin: 12 });
const TOUCH = Object.freeze({ row: 42, header: 42 });
const PORTRAIT_INSET = 8;
const PORTRAIT_HEIGHT = "84%";
const COLOURS = Object.freeze({
  "--menu-small-fill": "color-mix(in srgb, var(--lux-color-surface-overlay) 42%, transparent)",
  "--menu-line": "rgb(255 255 255 / 13%)",
  "--menu-tag-fill": "rgb(255 255 255 / 16%)",
  "--menu-tag-focus-fill": "rgb(12 16 32 / 14%)",
  "--menu-focus-fill": "#fff",
  "--menu-focus-ink": "#0c1020",
});

const AUTOMATIC_QUALITY = "quality:auto";
const AUTOMATIC_PICTURE = "picture:auto";
const USUAL_SPEED = "speed:1";
const RESOLUTION_TAGS = new Map([[2160, "4K"], [1080, "HD"]]);

export const SETTINGS_MENU_STYLE = `.menu[data-menu-style="panel"] {
  --menu-pad-block: var(--menu-padding);
  --menu-pad-inline: var(--menu-padding);
  font-size: var(--menu-font);
  font-weight: 500;
  line-height: 1.35;
}
.menu[data-menu-style="panel"] > .menu-scroll {
  scrollbar-width: thin;
}
.root:not([data-width-compact]) .menu[data-menu-style="panel"] {
  --menu-corner-radius: var(--menu-corner);
  right: var(--menu-end);
  bottom: var(--menu-rest);
  width: var(--menu-panel-width);
  min-width: 0;
  max-width: calc(100% - var(--menu-end) * 2);
  max-height: calc(100% - var(--menu-rest) - var(--menu-top));
  box-sizing: border-box;
}
.root:not([data-width-compact]) .controls[dir="rtl"] + .menu[data-menu-style="panel"] {
  right: auto;
  left: var(--menu-end);
}
.root .menu[data-menu-style="panel"][data-portrait] {
  --menu-corner-radius: var(--menu-portrait-corner);
  inset: auto var(--menu-portrait-inset) var(--menu-portrait-inset);
  width: auto;
  max-width: none;
  max-height: var(--menu-portrait-height);
  border-radius: var(--menu-corner-radius);
}
.root[data-touch-input][data-touch-menu-width]:not([data-ad]):has(.menu:is([data-menu-style="panel"], [data-menu-style="sheet"]):not([hidden], [inert], [data-portrait])) :is(.controls, .region-host, .captions, .minimal-chrome) {
  visibility: hidden;
}
.root[data-touch-input][data-touch-menu-width]:not([data-ad]) .menu:is([data-menu-style="panel"], [data-menu-style="sheet"]):not([data-portrait]) {
  bottom: var(--touch-menu-inset);
  max-height: calc(100% - var(--touch-menu-inset) * 2);
  z-index: calc(var(--lux-layer-controls) + 1);
}
.menu[data-menu-style="panel"] :is([role^="menuitem"], .menu-back) {
  gap: var(--menu-gap);
  justify-content: flex-start;
  box-sizing: border-box;
  min-width: 0;
  min-height: var(--menu-row);
  padding: var(--menu-row-y) var(--menu-row-x);
  border-radius: var(--menu-radius);
  font-weight: inherit;
}
.menu[data-menu-style="panel"] [aria-haspopup="menu"]::after {
  content: none;
}
.root .menu[data-menu-style="panel"] :is([role^="menuitem"], .menu-back, .menu-close):focus-visible {
  outline: var(--menu-ring) solid var(--lux-player-focus-ring);
  outline-offset: var(--menu-ring-offset);
}
.menu[data-menu-style="panel"] [data-highlighted]:not(:focus-visible, :hover) {
  background: transparent;
}
.menu[data-menu-style="panel"] .icon {
  flex: none;
  width: var(--menu-icon);
  height: var(--menu-icon);
}
.menu-label {
  overflow: hidden;
  text-overflow: ellipsis;
}
.menu-value {
  display: flex;
  align-items: center;
  gap: var(--menu-value-gap);
  margin-inline-start: auto;
  overflow: hidden;
  opacity: .72;
  white-space: nowrap;
}
.menu-tag {
  flex: none;
  padding: var(--menu-tag-y) var(--menu-tag-x);
  border-radius: var(--menu-tag-corner);
  background: var(--menu-tag-fill);
  font-size: var(--menu-tag-text);
  font-weight: 700;
  line-height: 1.1;
  letter-spacing: calc(.03 * var(--menu-tag-text));
}
.menu[data-menu-style="panel"] [data-break] {
  position: relative;
  margin-top: var(--menu-break);
}
.menu[data-menu-style="panel"] [data-break]::before {
  content: "";
  position: absolute;
  inset: calc(var(--menu-break-line) * -1) var(--menu-row-x) auto;
  height: 1px;
  background: var(--menu-line);
}
.menu[data-menu-style="panel"] :is(.menu-back, .menu-title) {
  gap: var(--menu-header-gap);
  height: var(--menu-header);
  min-height: 0;
  margin: 0;
  font: inherit;
  font-weight: 600;
}
.menu-title {
  display: none;
  align-items: center;
}
.root[data-width-compact] .menu[data-menu-style="panel"] .menu-title {
  display: flex;
  padding: 0 var(--menu-row-x);
}
.menu[data-menu-style="panel"] .menu-back .icon {
  width: var(--menu-header-icon);
  height: var(--menu-header-icon);
}
.controls[dir="rtl"] + .menu[data-menu-style="panel"] :is(.menu-back .icon, .menu-value .icon) {
  transform: scaleX(-1);
}
.root[data-width-compact]:not([data-ad]) .menu[data-menu-style="panel"] .menu-close {
  position: absolute;
  top: calc(var(--menu-close-top) - var(--menu-scroll-inset));
  inset-inline-end: calc(var(--menu-close-end) - var(--menu-scroll-side, var(--lux-spacing-none)));
  width: var(--lux-width-small-menu-close-size);
  min-width: 0;
  height: var(--lux-width-small-menu-close-size);
  min-height: 0;
  margin: 0;
  padding: 0;
  background: transparent;
}
.root[data-width-compact]:not([data-ad]) .menu[data-menu-style="panel"]:not([data-portrait]) .menu-back {
  width: calc(100% - var(--lux-width-small-menu-close-size) - var(--menu-close-reach) * 2);
}
.menu[data-menu-style="panel"] .menu-close::before {
  content: "";
  position: absolute;
  inset: calc(var(--menu-close-reach) * -1);
}
.root[data-width-small] .menu[data-menu-style="panel"]:not([data-portrait]) {
  background-image: linear-gradient(var(--menu-small-fill), var(--menu-small-fill));
}
.root[data-width-small]:not([data-ad]) .menu[data-menu-style="panel"]:not([data-portrait]),
.root[data-width-small][data-touch-input][data-touch-menu-width]:not([data-ad]) .menu[data-menu-style="sheet"]:not([data-portrait]) {
  --menu-corner-radius: var(--lux-width-small-touch-panel-corner);
  border-radius: var(--menu-corner-radius);
}
.root[data-width-small][data-width-narrow]:not([data-ad]) .menu[data-menu-style="panel"]:not([data-portrait]),
.root[data-width-small][data-width-narrow][data-touch-input][data-touch-menu-width]:not([data-ad]) .menu[data-menu-style="sheet"]:not([data-portrait]) {
  --menu-corner-radius: var(--lux-width-narrow-touch-panel-corner);
}
.root[data-width-compact] .menu[data-menu-style="panel"] .menu-close .icon {
  width: var(--lux-width-small-menu-close-icon-size);
  height: var(--lux-width-small-menu-close-icon-size);
}
.root[data-width-compact] .menu[data-menu-style="panel"][data-portrait] .menu-title,
.root[data-width-compact]:not([data-ad]) .menu[data-menu-style="panel"][data-portrait] .menu-close {
  display: none;
}
.root[data-layout="tv"][data-keyboard-focus] .menu[data-menu-style="panel"] [data-highlighted] {
  outline: none;
  background: var(--menu-focus-fill);
  color: var(--menu-focus-ink);
}
.root[data-layout="tv"][data-keyboard-focus] .menu[data-menu-style="panel"] [data-highlighted] .menu-tag {
  background: var(--menu-tag-focus-fill);
}
.root[data-layout="tv"] .menu[data-menu-style="panel"] .menu-back:focus-visible {
  outline: none;
}
.root[data-layout="tv"] .menu[data-menu-style="panel"] .menu-back:focus-visible .icon {
  border-radius: 50%;
  background: var(--menu-focus-fill);
  color: var(--menu-focus-ink);
  box-shadow: 0 0 0 var(--menu-back-ring) var(--menu-focus-fill);
}
.root[data-layout="tv"][data-keyboard-focus] .menu[data-menu-style="panel"] [data-highlighted] .menu-value {
  opacity: .8;
}
${MENU_GROUPS_STYLE}`;

export function menuStyle(name) {
  return STYLES.has(name) ? name : null;
}

const chosenOf = (node) => node?.children?.find(({ kind, selected, group }) =>
  kind === "choice" && selected && (group === undefined || group === "menu.quality"));
const resolutionOf = (video) => video?.height > 0 ? `${video.height}p` : undefined;
const rangeOf = (video) => video === undefined ? undefined : video.range === "sdr" ? "SDR" : "HDR";

export function menuRowText(node, level, { label, automatic, usualSpeed, detailed }, plugin = false) {
  if (plugin) {
    const chosen = node.children?.find(({ kind, selected }) => kind === "choice" && selected);
    return { label: label(node), value: chosen === undefined ? undefined : label(chosen) };
  }
  if (node.kind === "choice") {
    return node.id === AUTOMATIC_QUALITY
      ? { label: label(node), value: resolutionOf(node.video) }
      : {
        label: label(node), tag: RESOLUTION_TAGS.get(node.video?.height),
        value: detailed === true ? megabitsText(node.video?.bitrate_bps) : undefined,
      };
  }
  const chosen = chosenOf(node);
  if (chosen === undefined) {
    return { label: label(node) };
  }
  const playing = chosenOf(level.children.find(({ id }) => id === "quality"))?.video;
  const range = rangeOf(playing);
  const now = chosen.id === AUTOMATIC_QUALITY ? resolutionOf(playing) : chosen.id === AUTOMATIC_PICTURE ? range : undefined;
  const choice = chosen.id === USUAL_SPEED ? usualSpeed() : label(chosen);
  return {
    label: label(node), value: now === undefined ? choice : automatic(now),
    tag: node.id === "quality" && range === "HDR" ? range : undefined,
  };
}

export function panelSizes({ tv, touch, portrait, rows, fixedLive }) {
  const scale = tv ? MENU_TV_SCALE : 1;
  const bottom = rows > 2 ? PANEL_BOTTOM.threeRows
    : rows === 2 && fixedLive ? PANEL_BOTTOM.fixedLive : PANEL_BOTTOM.usual;
  const sizes = { ...PANEL, ...GROUP_SIZES, rest: bottom };
  if (touch) Object.assign(sizes, TOUCH, GROUP_TOUCH_SIZES);
  if (portrait) sizes["portrait-inset"] = PORTRAIT_INSET;
  return Object.fromEntries(Object.entries(sizes).map(([name, value]) => [name, value * scale]));
}

export function captionsBeside(style, { tv, rtl }) {
  if (style === null || ASIDE[style] === undefined) return null;
  const scale = tv ? MENU_TV_SCALE : 1;
  const free = ASIDE.margin * scale;
  const taken = (ASIDE[style] + ASIDE.margin) * scale;
  return rtl ? { left: taken, right: free } : { left: free, right: taken };
}

export function applyMenuStyle(node, style, context) {
  if (style === null) {
    node.removeAttribute("data-menu-style");
    node.removeAttribute("data-portrait");
    return;
  }
  node.setAttribute("data-menu-style", style);
  node.toggleAttribute("data-portrait", context.portrait);
  for (const [name, value] of Object.entries(panelSizes(context))) {
    node.style.setProperty(name === "width" ? "--menu-panel-width" : `--menu-${name}`, `${value}px`);
  }
  node.style.setProperty("--menu-portrait-height", PORTRAIT_HEIGHT);
  for (const [property, value] of Object.entries({ ...COLOURS, ...GROUP_COLOURS })) node.style.setProperty(property, value);
}
