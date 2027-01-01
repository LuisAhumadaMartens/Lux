import { elementRect } from "./fullscreen_geometry.mjs";
const WIDE = Object.freeze({
  font: 16, "row-gap": 3, "row-y": 4, "row-x": 10, lead: 10, gap: 34, reach: 34, "pad-y": 20, "pad-start": 40, "pad-end": 40,
  width: 200, "min-height": 230, dot: 7, "dot-gap": 9, radius: 11, close: 26, "close-end": 14,
  "close-top": 14, "close-icon": 22, "close-reach": 10, fade: 34, ring: 2, "ring-offset": 3, inset: 5,
});
const SMALL = Object.freeze({
  font: 14, "row-gap": 1, "row-y": 3, gap: 18, "pad-y": 12, "pad-start": 14, "pad-end": 44,
  width: 140, "min-height": 0, "close-end": 10, "close-top": 8,
});
const NARROW = Object.freeze({ gap: 4, "pad-start": 4, "pad-end": 4, "category-max": 90 });
const PORTRAIT = Object.freeze({ gap: 20, "pad-start": 20, "pad-end": 20, width: 140 });
const TOUCH = Object.freeze({ "row-y": 9 });
const SMALL_TOUCH = Object.freeze({ "row-y": 8 });
const TELEVISION = Object.freeze({ "row-y": 5, "row-x": 13, lead: 0, gap: 16 });
const SHADE = "4 6 14";
const COLOURS = Object.freeze({
  "--menu-list-ink": "#fff",
  "--menu-list-focus-fill": "#fff",
  "--menu-list-focus-ink": "#0c1020",
  "--menu-list-shown-fill": "rgb(255 255 255 / 16%)",
});
export const LIST_SHADE = Object.freeze([
  [0, .93], [20, .925], [30, .905], [40, .85], [50, .76], [62, .62], [75, .42], [88, .22], [100, .1],
]);
const shadeStops = LIST_SHADE.map(([at, opacity]) => `rgb(${SHADE} / ${Math.round(opacity * 1000) / 10}%) ${at}%`).join(", ");
const OVER = Object.freeze({
  wide: `linear-gradient(to left, ${shadeStops})`,
  mirrored: `linear-gradient(to right, ${shadeStops})`,
  portrait: `rgb(${SHADE} / 86%)`,
  small: `rgb(${SHADE} / 90%)`,
});
const FOUR_K = 2160;
const AUTOMATIC_QUALITY = "quality:auto";
const SLIDE = Object.freeze({ categories: 22, options: 34, ms: 200, delay: 20 });
const TURN = Object.freeze({ shift: 18, past: 8, leave: 50, ms: 170, delay: 25, step: 9, spread: 50, category: 140 });
const DIMMED = .62;
const DOT_MS = 190;

const SELECTOR = '.menu[data-menu-style="list"]';
const STRONG = `${SELECTOR}[data-menu-style][data-menu-style][data-menu-style]`;
const ROOT = `.root ${STRONG}`;
const TV = `.root[data-layout="tv"] ${STRONG}`;

export const LIST_MENU_STYLE = `${ROOT} {
  --menu-pad-block: var(--menu-list-pad-y);
  --menu-pad-inline: var(--menu-list-pad-start);
  --menu-pad-end: var(--menu-list-pad-end);
  --menu-corner-radius: var(--lux-spacing-none);
  position: absolute;
  inset: 0;
  z-index: calc(var(--lux-layer-controls) + 1);
  box-sizing: border-box;
  width: auto;
  min-width: 0;
  max-width: none;
  max-height: none;
  margin: 0;
  border-radius: inherit;
  background: var(--menu-list-over);
  box-shadow: none;
  color: var(--menu-list-ink);
  font-size: var(--menu-list-font);
  font-weight: 500;
  line-height: 1.35;
}
${ROOT} > .menu-scroll {
  display: flex;
  align-items: center;
  justify-content: flex-end;
  gap: var(--menu-list-gap);
  overflow: hidden;
}
${ROOT}[data-list-narrow] > .menu-scroll {
  justify-content: flex-start;
}
${ROOT}[data-list-narrow] ul:not(.menu-options):has(+ .menu-options) {
  box-sizing: content-box;
  flex: none;
  max-width: var(--menu-list-category-max);
}
${ROOT}[data-list-narrow] .menu-options {
  flex: 1;
  width: auto;
  margin-inline-end: calc(var(--menu-list-inset) * -1);
}
${ROOT}[hidden] {
  display: none;
}
.controls[dir="rtl"] + ${SELECTOR} {
  direction: rtl;
}
${SELECTOR} ul {
  display: grid;
  align-content: safe center;
  gap: var(--menu-list-row-gap);
  min-width: 0;
  max-height: 100%;
  margin: calc(var(--menu-list-inset) * -1);
  padding: var(--menu-list-inset);
  overflow: auto;
  overscroll-behavior: contain;
  scrollbar-width: none;
}
${SELECTOR} ul:not(.menu-options):has(+ .menu-options) {
  justify-items: end;
  margin-inline: calc(var(--menu-list-reach) * -1) calc((var(--menu-list-inset) + var(--menu-list-lead)) * -1);
  padding-inline-start: var(--menu-list-reach);
}
${ROOT}[data-plugin] > .menu-scroll[data-more],
${SELECTOR} ul[data-more] {
  mask-image: linear-gradient(currentcolor calc(100% - var(--menu-list-fade)), transparent);
}
${ROOT}[data-plugin] > .menu-scroll {
  align-items: safe center;
  overflow: auto;
  scrollbar-width: none;
}
${SELECTOR}[data-plugin] .menu-options {
  max-height: none;
  overflow: visible;
}
${SELECTOR}[data-plugin] .menu-back {
  margin-inline-end: calc(var(--menu-list-lead) * -1);
}
${SELECTOR}[data-plugin] .menu-back .icon {
  flex: none;
  width: var(--menu-list-close-icon);
  height: var(--menu-list-close-icon);
}
.controls[dir="rtl"] + ${SELECTOR} .menu-back .icon {
  transform: scaleX(-1);
}
${SELECTOR} .menu-options {
  position: relative;
  flex: none;
  box-sizing: border-box;
  width: calc(var(--menu-list-width) + var(--menu-list-inset) * 2);
  min-height: min(var(--menu-list-min-height) + var(--menu-list-inset) * 2, 100% + var(--menu-list-inset) * 2);
  margin-inline: calc((var(--menu-list-inset) + var(--menu-list-lead)) * -1) calc(var(--menu-list-lead) - var(--menu-list-inset));
}
${ROOT} :is([role^="menuitem"], .menu-back) {
  display: flex;
  align-items: center;
  justify-content: flex-start;
  gap: var(--menu-list-dot-gap);
  box-sizing: border-box;
  width: auto;
  min-width: 0;
  min-height: 0;
  margin: 0;
  padding: var(--menu-list-row-y) var(--menu-list-row-x);
  border-radius: var(--menu-list-radius);
  background: transparent;
  color: inherit;
  font: inherit;
  text-align: start;
  white-space: nowrap;
}
${ROOT} :where(ul:has(+ .menu-options)) > [role^="menuitem"] {
  position: relative;
  justify-content: flex-end;
  max-width: 100%;
  opacity: .62;
}
${ROOT} :where(ul:has(+ .menu-options)) > [role^="menuitem"]::before {
  content: "";
  position: absolute;
  inset: 0;
  inset-inline-start: calc(var(--menu-list-reach) * -1);
}
${ROOT} [role^="menuitem"][data-index] {
  opacity: .72;
}
${ROOT} :is([role="menuitem"][data-shown], [aria-checked="true"]) {
  opacity: 1;
  font-weight: 600;
}
${ROOT} [role^="menuitem"]::after {
  content: none;
}
${ROOT} :is([role^="menuitem"], .menu-back, .menu-close):focus-visible {
  outline: var(--menu-list-ring) solid var(--lux-player-focus-ring);
  outline-offset: calc(var(--menu-list-ring) * -1);
}
${ROOT} .menu-close:focus-visible {
  outline-offset: var(--menu-list-ring-offset);
}
${SELECTOR} .menu-dot {
  flex: none;
  width: var(--menu-list-dot);
  height: var(--menu-list-dot);
  border-radius: 50%;
}
${SELECTOR} [aria-checked="true"] .menu-dot {
  background: var(--lux-player-seekbar-played);
}
${SELECTOR} .menu-label {
  overflow: hidden;
  text-overflow: ellipsis;
}
${SELECTOR} .menu-title {
  display: none;
}
${ROOT} .menu-close {
  position: absolute;
  display: grid;
  place-items: center;
  top: var(--menu-list-close-top);
  inset-inline-end: var(--menu-list-close-end);
  z-index: 1;
  width: var(--menu-list-close);
  height: var(--menu-list-close);
  min-width: 0;
  min-height: 0;
  margin: 0;
  padding: 0;
  background: transparent;
  color: inherit;
}
${SELECTOR} .menu-close::before {
  content: "";
  position: absolute;
  inset: calc(var(--menu-list-close-reach) * -1);
}
${ROOT} .menu-close .icon {
  width: var(--menu-list-close-icon);
  height: var(--menu-list-close-icon);
}
${SELECTOR} .menu-past {
  position: absolute;
  inset: auto;
  box-sizing: border-box;
  max-height: none;
  margin: 0;
  padding: var(--menu-list-inset);
}
.root:not([data-ad]):has(${SELECTOR}:not([hidden], [inert])) :is(.controls, .region-host, .captions, .minimal-chrome) {
  visibility: hidden;
}
${TV} [data-highlighted] {
  outline: none;
  background: var(--menu-list-focus-fill);
  color: var(--menu-list-focus-ink);
  opacity: 1;
  font-weight: 600;
}
${TV} [data-shown]:not([data-highlighted]) {
  background: var(--menu-list-shown-fill);
}
${TV} [data-highlighted] .menu-dot {
  color: var(--menu-list-focus-ink);
}
${TV} [data-highlighted][aria-checked="true"] .menu-dot {
  background: var(--menu-list-focus-ink);
}`;

export function listSizes({ tv, touch, portrait, small, narrow }) {
  const compact = small && !portrait;
  const sizes = { ...WIDE, ...(compact ? SMALL : {}), ...(portrait ? PORTRAIT : {}) };
  if (tv) Object.assign(sizes, TELEVISION);
  else if (touch) Object.assign(sizes, compact ? SMALL_TOUCH : TOUCH);
  if (narrow && !portrait) Object.assign(sizes, NARROW);
  return sizes;
}

export function applyListMenu(node, context) {
  node.toggleAttribute("data-list-narrow", context.narrow && !context.portrait);
  for (const [name, value] of Object.entries(listSizes(context))) {
    node.style.setProperty(`--menu-list-${name}`, `${value}px`);
  }
  for (const [property, value] of Object.entries(COLOURS)) node.style.setProperty(property, value);
  const over = context.portrait ? OVER.portrait
    : context.small ? OVER.small : context.mirrored ? OVER.mirrored : OVER.wide;
  node.style.setProperty("--menu-list-over", over);
}

export function listColumns(menu, level) {
  const inside = level.trail.length > 0;
  const wanted = inside ? menu.path[0] : menu.category ?? 0;
  const shown = menu.root.children[wanted] === undefined ? 0 : wanted;
  return { shown, category: menu.root.children[shown], inside };
}

export function listChoiceLabel(node, label) {
  if (node.video?.height === FOUR_K) return "4K";
  if (node.id === AUTOMATIC_QUALITY && node.video?.height > 0) return `${label(node)}, ${node.video.height}p`;
  return label(node);
}

export function openList(motion, { categories, options, mirrored }) {
  const way = mirrored ? -1 : 1;
  motion.enter(categories, { opacity: 0, translate: `${way * SLIDE.categories}px 0` }, SLIDE.ms);
  motion.enter(options, { opacity: 0, translate: `${way * SLIDE.options}px 0` }, SLIDE.ms, { delay: SLIDE.delay });
}

export function takeOptions(options) {
  const past = options.cloneNode(true);
  past.classList.add("menu-past");
  past.setAttribute("aria-hidden", "true");
  past.inert = true;
  for (const node of past.querySelectorAll("[data-index]")) node.removeAttribute("data-index");
  Object.assign(past.style, {
    left: `${options.offsetLeft}px`, top: `${options.offsetTop}px`,
    width: `${options.offsetWidth}px`, height: `${options.offsetHeight}px`,
  });
  return past;
}

export function turnList(motion, { scroller, categories, options, past, down, from }) {
  const way = down ? 1 : -1;
  scroller.append(past);
  motion.drop(past, { opacity: 0, translate: `0 ${-way * TURN.past}px` }, TURN.leave);
  const rows = [...options.children];
  const step = Math.min(TURN.step, TURN.spread / rows.length);
  rows.forEach((row, index) => {
    const order = down ? index : rows.length - 1 - index;
    motion.enter(row, { opacity: 0, translate: `0 ${way * TURN.shift}px` }, TURN.ms,
      { delay: TURN.delay + order * step });
  });
  const shown = categories.querySelector("[data-shown]");
  if (shown !== null) motion.enter(shown, { opacity: DIMMED }, TURN.category);
  const before = categories.children[from];
  if (before !== undefined && before !== shown) motion.enter(before, { opacity: 1 }, TURN.category);
}

export function chosenDot(options, rect = elementRect) {
  const dot = options.querySelector('[aria-checked="true"] .menu-dot');
  return dot === null ? null : { dot, top: rect(dot).top };
}

export function moveDot(motion, options, previous, rect = elementRect) {
  const next = chosenDot(options, rect);
  if (next !== null && previous !== null && Math.abs(previous - next.top) >= 1) {
    motion.enter(next.dot, { translate: `0 ${previous - next.top}px` }, DOT_MS);
  }
}
