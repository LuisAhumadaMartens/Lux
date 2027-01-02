import { playerWidthMetrics, playerWidthThresholds } from "./generated/player_widths.mjs";

const TV_SCALE = 1.5;
const DRAWING = 24;
export const RING = Object.freeze({ radius: 7, line: 2.4, arc: 288 });
export const RING_FADE_MS = 160;
export const REDUCED_TURN_MS = 3000;
export const RING_TEXT_GAP = 10;
const RING_SPAN = (RING.radius + RING.line / 2) * 2;
const COMPACT_DISC = 46;
const DISC_KINDS = new Set(["disc", "glass"]);
const TIERS = Object.freeze([
  {
    below: playerWidthThresholds.minimal,
    bare: playerWidthMetrics.minimalPlayIconSize,
    disc: 28,
    box: playerWidthMetrics.minimalPlaySize,
    top: playerWidthMetrics.minimalPlayCentreRatio * 100,
  },
  { below: playerWidthThresholds.narrow, bare: 42, disc: 28, box: 0, top: 37, tallTop: 28 },
  { below: playerWidthThresholds.small, bare: 52, disc: 28, box: 56, top: 41 },
  { below: playerWidthThresholds.compact, bare: 54, disc: 30, box: 56, top: 50 },
  { below: Number.POSITIVE_INFINITY, bare: 72, edge: 60, disc: 36, box: 72, top: 50 },
]);
const SHADOW = Object.freeze({ offset: 3, blur: 5, colour: "rgb(0 0 0 / 35%)" });
const NOTE_GAP_EM = 0.4;

export function ringPath() {
  const end = (RING.arc * Math.PI) / 180;
  const x = DRAWING / 2 + RING.radius * Math.sin(end);
  const y = DRAWING / 2 - RING.radius * Math.cos(end);
  const round = (value) => Number(value.toFixed(4));
  return `M${DRAWING / 2} ${DRAWING / 2 - RING.radius}A${RING.radius} ${RING.radius} 0 1 1 ${round(x)} ${round(y)}`;
}

export function loadingRingPlacement(kind, { width, tv = false, upright = false, edge = false, tallBar = false, compactMessages = false }) {
  const scale = tv ? TV_SCALE : 1;
  const across = width / scale;
  const tier = upright ? TIERS.at(-1) : TIERS.find(({ below }) => across < below);
  const disc = DISC_KINDS.has(kind);
  const area = disc ? tier.disc : edge && tier.edge !== undefined ? tier.edge : tier.bare;
  const top = tier.tallTop !== undefined && tallBar ? tier.tallTop : tier.top;
  return {
    area: area * scale,
    height: (area * RING_SPAN) / DRAWING * scale,
    line: (area * RING.line) / DRAWING * scale,
    top: top / 100,
    disc: disc ? (compactMessages && !tv ? COMPACT_DISC : tier.box) * scale : 0,
    gap: RING_TEXT_GAP * scale,
  };
}

export function tallRingBar({ glass = "full", rows = 0, live = "none" }) {
  const glassBar = glass !== "full";
  return (glassBar && rows >= 2) || (live === "rewind" && (glassBar || rows >= 3));
}

export const LOADING_RING_STYLE = `.root[data-loading-ring] .spinner {
  top: calc(var(--ring-top) * 100%);
  width: var(--ring-area);
  height: var(--ring-area);
  margin: calc(var(--ring-area) / -2) 0 0 calc(var(--ring-area) / -2);
  transition: opacity ${RING_FADE_MS}ms linear, display ${RING_FADE_MS}ms allow-discrete;
}
.root[data-loading-ring] .spinner[hidden] {
  opacity: 0;
}
@starting-style {
  .root[data-loading-ring] .spinner:not([hidden]) {
    opacity: 0;
  }
}
.ring-shadow {
  position: absolute;
  top: calc(var(--ring-top) * 100%);
  left: 50%;
  width: var(--ring-area);
  height: var(--ring-area);
  margin: calc(var(--ring-area) / -2) 0 0 calc(var(--ring-area) / -2);
  pointer-events: none;
  transform: translateY(var(--ring-shadow-offset));
  filter: blur(var(--ring-shadow-blur));
  z-index: var(--lux-layer-controls);
  transition: opacity ${RING_FADE_MS}ms linear, display ${RING_FADE_MS}ms allow-discrete;
}
.ring-shadow[hidden] {
  opacity: 0;
}
@starting-style {
  .ring-shadow:not([hidden]) {
    opacity: 0;
  }
}
.ring-shadow > svg {
  display: block;
  width: 100%;
  height: 100%;
}
.root[data-loading-ring][data-reconnecting]:has(.stats:not([hidden])) .ring-shadow {
  left: calc(var(--lux-reconnect-statistics-spinner-centre) * 100%);
}
@container (width < 620px) {
  .root[data-loading-ring]:has(.stats:not([hidden])) .ring-shadow {
    display: none;
  }
}
.root[data-loading-ring][data-reconnecting] .spinner.spinner {
  top: calc(var(--ring-top) * 100%);
  width: var(--ring-area);
  height: var(--ring-area);
  margin: calc(var(--ring-area) / -2) 0 0 calc(var(--ring-area) / -2);
}
.root[data-loading-ring] .reconnecting.reconnecting {
  top: calc(var(--ring-top) * 100% + var(--ring-reach) / 2 + var(--ring-gap));
}
.root[data-loading-ring][data-ring-glass][data-width-small] .reconnecting small:not([hidden]) {
  display: inline;
  margin-inline-start: var(--ring-note-gap);
}
.root[data-loading-ring][data-reconnecting][data-width-minimal] [data-control="live"] {
  visibility: hidden;
}
.root[data-loading-ring]:has(> .spinner:not([hidden])) .minimal-play .icon {
  opacity: 0;
}
.centre-play[data-loading] > .icon {
  opacity: 0;
}
.centre-play > .icon {
  transition: opacity ${RING_FADE_MS}ms linear;
}
.root .centre-play.centre-play[data-loading][data-loading] {
  opacity: 1;
  visibility: visible;
  pointer-events: none;
  transform: translate(-50%, -50%);
  transition: opacity ${RING_FADE_MS}ms linear, visibility ${RING_FADE_MS}ms;
}
.root[data-touch-input]:not([data-controls="hidden"], [data-sliding], :has(.seekbar[data-scrub])) .centre-play[data-loading][data-loading] {
  pointer-events: auto;
}
.root[data-motion="reduced"] .centre-play.centre-play[data-loading][data-loading] {
  transition: none;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .centre-play.centre-play[data-loading][data-loading] {
    transition: none;
  }
}
@keyframes lux-ring-turn {
  to {
    transform: rotate(360deg);
  }
}
.root[data-loading-ring][data-motion="reduced"] .spinner > svg {
  animation: lux-ring-turn ${REDUCED_TURN_MS}ms linear infinite;
}
@media (prefers-reduced-motion: reduce) {
  .root[data-loading-ring]:not([data-motion]) .spinner > svg {
    animation: lux-ring-turn ${REDUCED_TURN_MS}ms linear infinite;
  }
}`;

export class LoadingRing {
  #shadow;

  constructor({ document }) {
    const namespace = "http://www.w3.org/2000/svg";
    this.#shadow = document.createElement("div");
    this.#shadow.setAttribute("class", "ring-shadow");
    this.#shadow.setAttribute("aria-hidden", "true");
    this.#shadow.hidden = true;
    const svg = document.createElementNS(namespace, "svg");
    svg.setAttribute("viewBox", `0 0 ${DRAWING} ${DRAWING}`);
    const circle = document.createElementNS(namespace, "circle");
    circle.setAttribute("cx", String(DRAWING / 2));
    circle.setAttribute("cy", String(DRAWING / 2));
    circle.setAttribute("r", String(RING.radius));
    circle.setAttribute("fill", "none");
    circle.setAttribute("stroke", SHADOW.colour);
    circle.setAttribute("stroke-width", String(RING.line));
    svg.append(circle);
    this.#shadow.append(svg);
  }

  get shadow() {
    return this.#shadow;
  }

  place(root, placement) {
    root.toggleAttribute("data-loading-ring", placement !== null);
    if (placement === null) {
      for (const name of ["top", "area", "height", "reach", "gap", "shadow-offset", "shadow-blur", "note-gap"]) root.style.removeProperty(`--ring-${name}`);
      root.removeAttribute("data-ring-disc");
      return;
    }
    root.style.setProperty("--ring-top", String(placement.top));
    root.style.setProperty("--ring-area", `${placement.area}px`);
    root.style.setProperty("--ring-height", `${placement.height}px`);
    root.style.setProperty("--ring-reach", `${Math.max(placement.height, placement.disc)}px`);
    root.style.setProperty("--ring-gap", `${placement.gap}px`);
    root.style.setProperty("--ring-shadow-offset", `${SHADOW.offset}px`);
    root.style.setProperty("--ring-shadow-blur", `${SHADOW.blur}px`);
    root.style.setProperty("--ring-note-gap", `${NOTE_GAP_EM}em`);
    root.toggleAttribute("data-ring-disc", placement.disc > 0);
  }

  render({ placement, spinning, disc }) {
    this.#shadow.hidden = placement === null || !spinning || disc;
  }
}
