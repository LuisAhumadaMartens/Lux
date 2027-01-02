import { STROKES } from "./generated/icons/strokes.mjs";
import { SKIP_STYLE as SKIP } from "./generated/skip_style.mjs";

const SVG = "http://www.w3.org/2000/svg";
const TIERS = Object.freeze([
  { below: 240, size: 40, side: .17 },
  { below: 340, size: 40, side: .2 },
  { below: 480, size: 56, side: .2 },
  { below: 620, size: 62, side: .2 },
]);
const SMALL_CENTRE = .41;
const MINIMAL_CENTRE = .46;

const curve = (name) => `cubic-bezier(${SKIP.easings[name].join(", ")})`;

export const SKIP_FEEDBACK_STYLE = `.skip-feedback {
  position: absolute;
  z-index: var(--lux-layer-controls);
  width: max-content;
  transform: translate(-50%, -50%);
  color: var(--lux-skip-color);
  pointer-events: none;
  direction: ltr;
}
.skip-face {
  box-sizing: border-box;
  position: relative;
  display: grid;
  place-items: center;
  flex: none;
  width: max-content;
  font-weight: 700;
  font-variant-numeric: tabular-nums;
  letter-spacing: var(--lux-skip-tracking);
  white-space: nowrap;
  line-height: 1;
  text-shadow: var(--lux-skip-edge-shadow), var(--lux-skip-shadow);
  transition: opacity ${SKIP.times.fade}ms;
  animation: skip-arrive ${SKIP.times.arrive}ms ${curve("arrive")};
}
.skip-feedback[data-leaving] .skip-face { opacity: 0; }
.skip-feedback[data-menu="list"][data-side="forward"] { --skip-arrival: translateX(var(--lux-skip-list-arrival)); }
.skip-feedback[data-menu="list"][data-side="back"] { --skip-arrival: translateX(var(--lux-skip-list-arrival-back)); }
.skip-feedback[data-menu="sheet"] { --skip-arrival: scale(${SKIP.sheetScale}); }
.skip-feedback[data-menu="drawer"][data-side="forward"] { --skip-arrival: translateX(var(--lux-skip-drawer-arrival)); }
.skip-feedback[data-menu="drawer"][data-side="back"] { --skip-arrival: translateX(var(--lux-skip-drawer-arrival-back)); }
@keyframes skip-arrive { from { opacity: 0; transform: var(--skip-arrival, none); } }
.skip-face b { font: inherit; }
.skip-feedback[data-look="number"] .skip-face { font-size: calc(var(--skip-size) * ${SKIP.number}); }
.skip-feedback[data-look="number"] b { font-weight: var(--skip-number-weight); }
.skip-feedback[data-look="arrow"] .skip-face {
  width: var(--skip-size);
  height: var(--skip-size);
  font-size: calc(var(--skip-size) * ${SKIP.inner});
}
.skip-feedback[data-look="arrow"] b { position: relative; }
.skip-feedback[data-look="arrow"] b[data-long] { font-size: var(--lux-skip-long-number-size); }
.skip-ring {
  position: absolute;
  inset: 0;
}
.skip-ring > svg {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  overflow: visible;
  translate: 0 -${(SKIP.ringLift * 100).toFixed(4)}%;
}
.skip-halo {
  fill: none;
  stroke: var(--lux-skip-halo-color);
  stroke-linecap: round;
  stroke-linejoin: round;
}
.skip-feedback:is([data-material="disc"], [data-material="glass"]) .skip-face {
  width: var(--skip-size);
  height: var(--skip-size);
  border-radius: var(--lux-radius-scale-pill);
  background: var(--lux-skip-disc-color);
  text-shadow: none;
}
.skip-feedback:is([data-material="disc"], [data-material="glass"]) .skip-halo { display: none; }
.skip-feedback:is([data-material="disc"], [data-material="glass"])[data-look="arrow"] .skip-face {
  font-size: calc(var(--skip-size) * ${SKIP.discInner});
}
.skip-feedback:is([data-material="disc"], [data-material="glass"])[data-look="arrow"] .skip-ring > svg {
  inset: ${(1 - SKIP.discRing) * 50}%;
  width: ${SKIP.discRing * 100}%;
  height: ${SKIP.discRing * 100}%;
}
.skip-feedback:is([data-material="disc"], [data-material="glass"])[data-look="number"] .skip-face {
  font-size: calc(var(--skip-size) * ${SKIP.discNumber});
}
.skip-feedback[data-material="glass"] .skip-face {
  border: var(--lux-skip-glass-border);
  backdrop-filter: blur(var(--lux-skip-glass-blur));
  -webkit-backdrop-filter: blur(var(--lux-skip-glass-blur));
}
.root[data-motion="reduced"] .skip-face { animation: none; transition: none; }
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .skip-face { animation: none; transition: none; }
}
@media (forced-colors: active) {
  .skip-face { color: CanvasText; text-shadow: none; }
  .skip-halo { display: none; }
}
`;

export function skipStroke(barHeight) {
  const { ring, weight } = SKIP.strokes.find(({ barUpTo }) => barUpTo === null || barHeight <= barUpTo);
  return { ring, weight };
}

export function skipText(look, side, seconds) {
  if (look === "arrow") return String(seconds);
  return `${side === "back" ? "\u2212" : "+"}${seconds}`;
}

export function skipPlace({
  side, width, height, upright, edge, material, playSize, playTop, captionRest, clearBottom, statistics,
}) {
  const tier = upright ? undefined : TIERS.find(({ below }) => width < below);
  const sideRatio = upright ? SKIP.uprightSide : tier?.side ?? .2;
  const wide = edge ? SKIP.edge : SKIP.wide;
  let size = tier?.size ?? wide;
  if (material !== "bare" && playSize > 0) size = playSize;
  const x = width * (side === "back" ? sideRatio : 1 - sideRatio);
  let y = height * (playSize > 0 ? playTop : .5);
  if (!upright && width < 240) y = height * MINIMAL_CENTRE;
  else if (!upright && width < 340) y = (height - captionRest - SKIP.narrowClearance) / 2;
  else if (width < 480 && playSize <= 0 && !upright) y = height * SMALL_CENTRE;
  if (statistics) {
    if (width < 480 && !upright) return null;
    size = SKIP.statistics;
    const top = height * (upright ? SKIP.uprightStatisticsTop : SKIP.statisticsTop);
    y = (top + height - captionRest + SKIP.statisticsOverlap) / 2;
  }
  if (clearBottom < y + size / 2) {
    size = Math.min(size, clearBottom);
    y = clearBottom - size / 2;
  }
  return size < SKIP.smallest ? null : { x, y, size };
}

export class SkipFeedback {
  #document;
  #root;
  #node = null;
  #face = null;
  #text = null;
  #sequence = null;
  #leaving = new Set();

  constructor({ document, root }) {
    this.#document = document;
    this.#root = root;
  }

  get node() {
    return this.#node;
  }

  clear() {
    this.#node?.remove();
    this.#node = null;
    this.#sequence = null;
    for (const node of this.#leaving) node.remove();
    this.#leaving.clear();
  }

  render({ skip, look, material, menu, barHeight, player }) {
    if (skip === undefined || (look !== "number" && look !== "arrow")) {
      this.#leave();
      return;
    }
    const stroke = skipStroke(barHeight);
    if (this.#node !== null && (this.#node.dataset.side !== skip.side || this.#node.dataset.look !== look)) {
      this.#node.remove();
      this.#node = null;
    }
    const arrived = this.#node === null;
    if (arrived) this.#build(skip.side, look, stroke.ring);
    const node = this.#node;
    node.dataset.material = material;
    node.dataset.menu = menu;
    node.style.setProperty("--skip-number-weight", String(stroke.weight));
    this.#text.textContent = skipText(look, skip.side, skip.seconds);
    this.#text.toggleAttribute("data-long", skip.seconds > SKIP.longAbove);
    this.place(player, material);
    if (arrived ? look === "arrow" : this.#sequence !== skip.sequence) this.#beat(skip.side, look);
    this.#sequence = skip.sequence;
  }

  place(player, material = this.#node?.dataset.material) {
    const node = this.#node;
    if (node === null) return;
    const spot = skipPlace({ ...player, side: node.dataset.side, material });
    node.hidden = spot === null;
    node.style.display = spot === null ? "none" : "";
    if (spot === null) return;
    node.style.left = `${spot.x}px`;
    node.style.top = `${spot.y}px`;
    node.style.setProperty("--skip-size", `${spot.size}px`);
  }

  #element(name, attributes) {
    const node = this.#document.createElement(name);
    for (const [key, value] of Object.entries(attributes)) node.setAttribute(key, value);
    return node;
  }

  #shape(attributes) {
    const node = this.#document.createElementNS(SVG, "path");
    for (const [key, value] of Object.entries(attributes)) node.setAttribute(key, value);
    return node;
  }

  #ring(width, side) {
    const { arc, tip } = side === "back" ? STROKES.skip_ring_back : STROKES.skip_ring_forward;
    const svg = this.#document.createElementNS(SVG, "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    const halo = this.#document.createElementNS(SVG, "g");
    halo.setAttribute("transform", "translate(0 .9)");
    for (let layer = 0; layer < SKIP.halo.layers; layer += 1) {
      halo.append(this.#shape({
        class: "skip-halo",
        d: `${arc}${tip}`,
        "stroke-width": (width + SKIP.halo.widening - layer * SKIP.halo.step).toFixed(2),
        opacity: (SKIP.halo.opacity + layer * SKIP.halo.opacityStep).toFixed(4),
      }));
    }
    svg.append(
      halo,
      this.#shape({ d: arc, fill: "none", stroke: "currentColor", "stroke-width": width, "stroke-linecap": "round" }),
      this.#shape({
        d: tip,
        fill: "currentColor",
        stroke: "currentColor",
        "stroke-width": (width * .65).toFixed(2),
        "stroke-linejoin": "round",
      }),
    );
    return svg;
  }

  #build(side, look, ring) {
    this.#node = this.#element("div", {
      class: "skip-feedback", part: "skip-feedback", "aria-hidden": "true", "data-side": side, "data-look": look,
    });
    this.#face = this.#element("div", { class: "skip-face" });
    if (look === "arrow") {
      const turn = this.#element("span", { class: "skip-ring" });
      turn.append(this.#ring(ring, side));
      this.#face.append(turn);
    }
    this.#text = this.#element("b", {});
    this.#face.append(this.#text);
    this.#node.append(this.#face);
    this.#root.append(this.#node);
  }

  #reduced() {
    const motion = this.#root.dataset.motion;
    return motion === "reduced"
      || (motion === undefined && this.#document.defaultView.matchMedia("(prefers-reduced-motion: reduce)").matches);
  }

  #beat(side, look) {
    if (this.#reduced()) return;
    const easing = curve("beat");
    if (look === "arrow") {
      const turn = side === "back" ? -SKIP.turnDegrees : SKIP.turnDegrees;
      this.#face.querySelector(".skip-ring").animate?.(
        [{ rotate: "0deg" }, { rotate: `${turn}deg`, offset: SKIP.beatPeak }, { rotate: "0deg" }],
        { duration: SKIP.times.turn, easing });
      return;
    }
    const nudge = `${side === "back" ? -SKIP.nudge : SKIP.nudge}px`;
    this.#face.animate?.([{ translate: "0" }, { translate: nudge, offset: SKIP.beatPeak }, { translate: "0" }],
      { duration: SKIP.times.nudge, easing });
  }

  #leave() {
    const node = this.#node;
    if (node === null) return;
    this.#node = null;
    this.#sequence = null;
    node.setAttribute("data-leaving", "");
    const fade = this.#face.getAnimations?.().find((animation) => animation.transitionProperty === "opacity");
    if (fade === undefined) {
      node.remove();
      return;
    }
    this.#leaving.add(node);
    const remove = () => {
      node.remove();
      this.#leaving.delete(node);
    };
    fade.finished.then(remove, remove);
  }
}
