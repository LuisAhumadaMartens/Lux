import { VOLUME_DEFAULTS } from "./generated/volume_defaults.mjs";

const COMPACT_WIDTH = 620;
const SMALL_WIDTH = 480;
const LENGTH = Object.freeze({ usual: 96, inLine: 84, compact: 72, small: 58, least: 44, step: 4 });
const LINE_KEPT = Object.freeze({ usual: 44, ad: 30 });
const SIDE = Object.freeze({ before: 13, after: 5 });
const UP = Object.freeze({ length: 96, end: 14, width: 44, capsule: 38, capsuleTouch: 48, gap: 8 });
const SPEAKER_HALF = 12;
const PULL_PX = 6;
const STAY_PX = Object.freeze({ mouse: 5.5, finger: 12 });

export const VOLUME_OPEN_MS = 80;
export const VOLUME_OPEN_RIGHT_GROUP_MS = 120;

export const VOLUME_STYLE = `.volume-frame:not([hidden]) {
  display: contents;
}
.root .volume-frame:not([hidden])[data-volume-mode] {
  --volume-rest: var(--seek-rest-height, var(--lux-spacing-tight));
  --volume-awake: var(--seek-awake-height, var(--lux-spacing-small));
  --volume-gap-before: var(--control-button-gap, var(--lux-spacing-small));
  display: block;
  flex: none;
  opacity: 0;
  pointer-events: none;
}
.root .volume-frame[data-volume-mode="off"]:not([hidden]) {
  display: none;
}
.root .volume-frame[data-volume-mode="side"]:not([hidden]) {
  position: relative;
  order: 0;
  width: 0;
  height: var(--lux-volume-side-height);
  margin: 0;
  margin-inline-start: calc(var(--volume-gap-before) * -1);
}
.root .volume-frame[data-volume-mode="side"][data-volume-motion]:not([hidden]) {
  transition: width .2s cubic-bezier(.4, 0, .2, 1), margin .2s cubic-bezier(.4, 0, .2, 1), opacity .1s;
}
.root .volume-frame[data-volume-mode="side"]:has(> [data-volume-open]) {
  width: var(--volume-length);
  margin-inline: calc(var(--lux-volume-side-before) - var(--volume-gap-before)) var(--lux-volume-side-after);
  opacity: 1;
  pointer-events: auto;
  transition-delay: 0s, 0s, .05s;
}
.root .volume-frame[data-volume-mode="up"]:not([hidden]) {
  position: absolute;
  z-index: var(--lux-layer-controls);
  width: var(--lux-volume-up-width);
  height: var(--lux-volume-up-height);
  clip-path: inset(100% 0 0 0);
}
.root .volume-frame[data-volume-mode="up"][data-volume-motion]:not([hidden]) {
  transition: clip-path .2s cubic-bezier(.4, 0, .2, 1), opacity .1s;
}
.root .volume-frame[data-volume-mode="up"]:has(> [data-volume-open]) {
  opacity: 1;
  pointer-events: auto;
  clip-path: var(--lux-volume-up-open-clip);
  transition-delay: 0s;
}
.root .volume-frame[data-volume-mode="up"][data-volume-capsule]:not([hidden]) {
  box-sizing: border-box;
  width: var(--lux-volume-capsule-width);
  border: var(--lux-volume-capsule-border);
  border-radius: var(--lux-volume-capsule-radius);
  background: var(--volume-glass-colour, var(--lux-volume-glass-fallback));
  clip-path: var(--lux-volume-capsule-closed-clip);
}
.root[data-touch-input] .volume-frame[data-volume-mode="up"][data-volume-capsule]:not([hidden]) {
  width: var(--lux-volume-capsule-touch-width);
  border-radius: var(--lux-volume-capsule-touch-radius);
  clip-path: var(--lux-volume-capsule-touch-closed-clip);
}
.root .volume-frame[data-volume-mode="up"][data-volume-capsule]:has(> [data-volume-open]) {
  clip-path: var(--lux-volume-capsule-open-clip);
}
.root[data-touch-input] .volume-frame[data-volume-mode="up"][data-volume-capsule]:has(> [data-volume-open]) {
  clip-path: var(--lux-volume-capsule-touch-open-clip);
}
.root .volume-frame[data-volume-mode] > input.volume {
  position: absolute;
  z-index: 1;
  box-sizing: border-box;
  inset: var(--lux-volume-input-side-inset);
  width: var(--lux-volume-input-side-width);
  height: var(--lux-volume-input-side-height);
  min-width: 0;
  max-width: none;
  margin: 0;
  padding: 0;
  opacity: 0;
  cursor: pointer;
  touch-action: none;
  pointer-events: none;
}
.root .volume-frame[data-volume-mode] > input.volume[data-volume-open] {
  pointer-events: auto;
}
.root .volume-frame[data-volume-mode="up"] > input.volume {
  inset: var(--lux-volume-input-up-inset);
  width: 100%;
  height: var(--lux-volume-input-up-height);
  writing-mode: vertical-lr;
  direction: rtl;
}
.root .volume-frame[data-volume-mode="up"][data-volume-capsule] > input.volume {
  inset: var(--lux-volume-input-capsule-inset);
  width: var(--lux-volume-input-capsule-width);
  height: var(--lux-volume-input-capsule-height);
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"]:has(~ .region[data-region="edge"]) .volume-frame[data-volume-mode="side"]:has(> [data-volume-open]) {
  pointer-events: none;
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"]:has(~ .region[data-region="edge"]) .volume-frame[data-volume-mode="side"] > input.volume {
  clip-path: var(--lux-volume-input-edge-clip);
}
.volume-track {
  display: none;
}
.volume-frame[data-volume-mode] > .volume-track {
  display: block;
  position: absolute;
  inset-inline: 0;
  top: 50%;
  height: var(--volume-rest);
  translate: 0 -50%;
  border-radius: var(--lux-radius-scale-pill);
  background: var(--lux-volume-track-empty);
  transition: height .16s, width .16s;
  pointer-events: none;
}
.volume-soft, .volume-fill {
  position: absolute;
  inset-block: 0;
  inset-inline-start: 0;
  border-radius: inherit;
}
.volume-soft {
  width: calc(var(--volume-soft, 0) * 100%);
  background: var(--lux-player-seekbar-played);
  opacity: .5;
}
.volume-fill {
  width: calc(var(--volume-solid, var(--volume-fraction, 0)) * 100%);
  background: var(--lux-player-seekbar-played);
  box-shadow: var(--lux-volume-fill-shadow);
}
.volume-knob {
  position: absolute;
  top: calc(50% + var(--lux-volume-knob-offset));
  inset-inline-start: calc(var(--volume-fraction, 0) * 100%);
  width: var(--lux-volume-knob-size);
  height: var(--lux-volume-knob-size);
  margin-inline-start: var(--lux-volume-knob-offset);
  border-radius: 50%;
  background: var(--lux-player-seekbar-played);
  box-shadow: var(--lux-volume-knob-shadow);
  scale: 0;
  transition: scale .15s;
}
.volume-frame:is([data-volume-knob="always"], [data-volume-knob="awake"]:is(:hover, [data-volume-drag], :has(input:focus-visible))) .volume-knob,
.root[data-touch-input] .volume-frame[data-volume-knob="awake"] .volume-knob {
  scale: 1;
}
.volume-frame[data-volume-mode="side"]:is(:hover, [data-volume-drag], :has(input:focus-visible)) > .volume-track,
.root[data-touch-input] .volume-frame[data-volume-mode="side"] > .volume-track {
  height: var(--volume-awake);
}
.volume-frame[data-volume-mode]:has(input:focus-visible) > .volume-track {
  outline: var(--lux-volume-focus-outline);
  outline-offset: var(--lux-volume-focus-outline-offset);
}
.volume-frame[data-volume-mode="up"] > .volume-track {
  inset: var(--lux-volume-up-track-inset);
  width: var(--volume-rest);
  height: auto;
  translate: -50% 0;
}
.volume-frame[data-volume-mode="up"]:not([data-volume-capsule]) > .volume-track {
  box-shadow: var(--lux-volume-bare-shadow);
}
.volume-frame[data-volume-mode="up"][data-volume-capsule] > .volume-track {
  inset-block: var(--lux-volume-capsule-track-inset-block);
}
[dir="rtl"] .volume-frame[data-volume-mode="up"] > .volume-track {
  translate: 50% 0;
}
.volume-frame[data-volume-mode="up"]:is(:hover, [data-volume-drag], :has(input:focus-visible)) > .volume-track,
.root[data-touch-input] .volume-frame[data-volume-mode="up"] > .volume-track {
  width: var(--volume-awake);
}
.volume-frame[data-volume-mode="up"] :is(.volume-soft, .volume-fill) {
  inset: auto 0 0;
  width: auto;
}
.volume-frame[data-volume-mode="up"] .volume-soft {
  height: calc(var(--volume-soft, 0) * 100%);
}
.volume-frame[data-volume-mode="up"] .volume-fill {
  height: calc(var(--volume-solid, var(--volume-fraction, 0)) * 100%);
}
.volume-frame[data-volume-mode="up"] .volume-knob {
  top: calc((1 - var(--volume-fraction, 0)) * 100% + var(--lux-volume-knob-offset));
  inset-inline-start: 50%;
}
.root[data-control-spacing]:is([data-layout="mobile"], [data-touch-input]):not([data-ad]) .controls .slot.leading > [data-control="mute"]:not(:first-child) {
  --mute-touch-gap: 23px;

  margin-inline-start: calc(max(var(--control-gap), var(--mute-touch-gap)) - var(--control-button-gap) - var(--control-button-across));
}
.root[data-control-spacing]:not([data-touch-input], [data-layout="mobile"], [data-ad]) .controls .slot.leading > [data-control="mute"]:not(:first-child) {
  --mute-across: min(var(--control-gap) - var(--control-button-across), var(--control-button-across));

  min-width: calc(var(--control-box) + var(--mute-across) * 2);
  margin-inline: calc(var(--control-gap) - var(--control-button-gap) - var(--mute-across)) calc(-1 * var(--mute-across));
}
button[data-volume-bridge]::after {
  content: "";
  position: absolute;
  left: 0;
  width: 100%;
  height: var(--volume-gap);
}
button[data-volume-bridge="up"]::after {
  bottom: 100%;
}
button[data-volume-bridge="sideways"]::after {
  inset-inline: 100% auto;
  top: 0;
  width: var(--volume-gap);
  height: 100%;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .volume-frame[data-volume-mode], .root:not([data-motion]) .volume-frame * {
    transition: none !important;
  }
}
.root[data-motion="reduced"] .volume-frame[data-volume-mode], .root[data-motion="reduced"] .volume-frame * {
  transition: none !important;
}
`;

export function withVolumeDefaults(css) {
  return css.replace(/var\(--lux-volume-([a-z-]+)\)/g, (use, name) => (
    Object.hasOwn(VOLUME_DEFAULTS, name) ? `var(--lux-volume-${name}, ${VOLUME_DEFAULTS[name]})` : use));
}

export function volumeTrack(element) {
  return element("span", { class: "volume-track", "aria-hidden": "true" }, [
    element("span", { class: "volume-soft" }), element("span", { class: "volume-fill" }), element("span", { class: "volume-knob" }),
  ]);
}

export function preferredVolumeLength({ width, inLine }) {
  if (width < SMALL_WIDTH) return LENGTH.small;
  if (width < COMPACT_WIDTH) return LENGTH.compact;
  return inLine ? LENGTH.inLine : LENGTH.usual;
}

export function fittedVolumeLength(preferred, room) {
  for (let length = preferred; length >= LENGTH.least;) {
    if (SIDE.before + length + SIDE.after <= room + .5) return length;
    if (length === LENGTH.least) return 0;
    length = Math.max(LENGTH.least, length - LENGTH.step);
  }
  return 0;
}

export function volumeOpensUpwards({ upwards, ad, width, lineWrapped, room }) {
  return upwards && !ad && width >= SMALL_WIDTH && !lineWrapped && room >= UP.length + UP.end * 2;
}

function pixels(text) {
  const value = Number.parseFloat(text);
  return Number.isFinite(value) ? value : 0;
}

function taken(node) {
  const style = getComputedStyle(node);
  const pushed = node.classList.contains("trailing") ? pixels(style.marginInlineStart) : 0;
  return node.getBoundingClientRect().width + pixels(style.marginLeft) + pixels(style.marginRight) - pushed;
}

function items(node) {
  return [...node.children].filter((child) => {
    const style = getComputedStyle(child);
    return style.display !== "none" && style.position !== "absolute";
  });
}

export function volumeRoom({ row, frame, mute, ad }) {
  const style = getComputedStyle(row);
  const gap = pixels(style.columnGap);
  const framed = frame.getAttribute("data-volume-mode") === "side";
  const own = framed ? taken(frame) + pixels(getComputedStyle(frame.parentElement).columnGap) : 0;
  const line = [...row.querySelectorAll(":scope > .progress, :scope > .ad-progress")]
    .find((node) => node.getBoundingClientRect().width > 0) ?? null;
  const middle = (node) => {
    const rect = node.getBoundingClientRect();
    return rect.top + rect.height / 2;
  };
  const shared = line !== null && Math.abs(middle(line) - middle(mute)) < 8;
  const grows = shared ? line : row.querySelector(":scope > .spacer");
  if (grows !== null && grows.getBoundingClientRect().width > 0) {
    const least = shared ? (ad ? LINE_KEPT.ad : LINE_KEPT.usual) : 0;
    return { room: grows.getBoundingClientRect().width - least + own, shared };
  }
  const inside = row.clientWidth - pixels(style.paddingLeft) - pixels(style.paddingRight);
  const used = items(row).filter((child) => Math.abs(middle(child) - middle(mute)) < 8
    && !child.classList.contains("spacer"));
  const sum = used.reduce((total, child) => total + taken(child), 0) + gap * Math.max(0, used.length - 1);
  return { room: inside - sum + own, shared };
}

export function upwardBox({ speaker, bar, capsule, touch, viewport }) {
  const width = capsule ? (touch ? UP.capsuleTouch : UP.capsule) : UP.width;
  const height = UP.length + UP.end * 2;
  const centre = speaker.left + speaker.width / 2;
  const icon = speaker.top + speaker.height / 2 - SPEAKER_HALF;
  const bottom = capsule ? Math.min(bar.top - UP.gap, icon) : icon;
  const left = Math.min(Math.max(centre - width / 2, viewport.left), Math.max(viewport.left, viewport.right - width));
  return { left, top: bottom - height, width, height };
}

export function sideLine({ frame, mute, length, trailing, rtl }) {
  const parent = frame.parentElement;
  const gap = pixels(getComputedStyle(parent).columnGap);
  const margin = (node, side) => pixels(getComputedStyle(node)[side]);
  const flowing = (node) => node !== null && getComputedStyle(node).display !== "none"
    && getComputedStyle(node).position !== "absolute";
  if (!trailing) {
    const box = mute.getBoundingClientRect();
    return rtl
      ? { start: box.left - margin(mute, "marginLeft") - SIDE.before, end: box.left - margin(mute, "marginLeft") - SIDE.before - length }
      : { start: box.right + margin(mute, "marginRight") + SIDE.before, end: box.right + margin(mute, "marginRight") + SIDE.before + length };
  }
  let next = frame.nextElementSibling;
  while (next !== null && !flowing(next)) next = next.nextElementSibling;
  const edge = parent.getBoundingClientRect();
  let far;
  if (rtl) {
    far = next === null ? edge.left : next.getBoundingClientRect().right + margin(next, "marginRight") + gap;
    far += SIDE.after;
    return { start: far + length, end: far };
  }
  far = next === null ? edge.right : next.getBoundingClientRect().left - margin(next, "marginLeft") - gap;
  far -= SIDE.after;
  return { start: far - length, end: far };
}

export function upLine(frame) {
  const box = frame.getBoundingClientRect();
  return { start: box.bottom - UP.end, end: box.top + UP.end };
}

export function levelOn(line, position) {
  const span = line.end - line.start;
  return span === 0 ? 0 : (position - line.start) / span;
}

export function pulledAway(press, event, vertical) {
  const across = Math.abs(event.clientX - press.x);
  const up = Math.abs(event.clientY - press.y);
  return vertical ? up > PULL_PX && up > across : across > PULL_PX && across > up;
}

export function stillWhereOpened(point, event, finger) {
  return point !== null && Math.hypot(event.clientX - point.x, event.clientY - point.y)
    < (finger ? STAY_PX.finger : STAY_PX.mouse);
}

export function captionsAside(captions, slider) {
  const boxes = [...captions.querySelectorAll("*")].filter((node) => node.childElementCount === 0)
    .map((node) => node.getBoundingClientRect()).filter((box) => box.width > 0 && box.height > 0);
  if (boxes.length === 0) return 0;
  const moved = pixels(captions.style.translate);
  const left = Math.min(...boxes.map((box) => box.left)) - moved;
  const right = Math.max(...boxes.map((box) => box.right)) - moved;
  const top = Math.min(...boxes.map((box) => box.top));
  const bottom = Math.max(...boxes.map((box) => box.bottom));
  if (slider.bottom < top || slider.top > bottom || slider.right + 12 <= left || slider.left - 12 >= right) return 0;
  const host = captions.getBoundingClientRect();
  return slider.left > host.left + host.width / 2
    ? Math.min(0, slider.left - 12 - right)
    : Math.max(0, slider.right + 12 - left);
}

export function volumeCanBeSet(document) {
  const probe = document.createElement("video");
  if (!("volume" in probe)) return true;
  probe.volume = .5;
  return probe.volume === .5;
}
