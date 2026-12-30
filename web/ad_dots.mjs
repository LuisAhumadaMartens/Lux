const APPEARANCE = {
  "--ad-dot-colour": "rgb(255 200 61)",
  "--ad-dot-rest": "8px",
  "--ad-dot-awake": "9px",
  "--ad-dot-held": "11px",
  "--ad-dot-growth": "1px",
};
const GAP_PX = 2.5;
const AWAKE = "[data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)";

export const AD_DOTS_STYLE = `.ad-dots {
  position: absolute;
  inset: 0;
  pointer-events: none;
  transition: opacity 160ms, translate 160ms;
}
.root[data-progress-states] .seekbar[data-ad-dots] {
  --ad-dot: calc(max(var(--ad-dot-rest), var(--seek-height)) * var(--seek-tv-scale, 1));
}
.root[data-progress-states] .seekbar[data-ad-dots]:is(${AWAKE}) {
  --ad-dot: calc(max(var(--ad-dot-awake), var(--seek-height) + var(--ad-dot-growth)) * var(--seek-tv-scale, 1));
}
.root[data-progress-states] .seekbar[data-ad-dots][data-touch-contact],
.root[data-progress-states][data-touch-input] .seekbar[data-ad-dots][data-scrub],
.root[data-progress-states][data-layout="tv"] .seekbar[data-ad-dots]:has(input:focus-visible) {
  --ad-dot: calc(max(var(--ad-dot-held), var(--seek-height) + var(--ad-dot-growth)) * var(--seek-tv-scale, 1));
}
.root[data-progress-states] .seekbar[data-ad-dots] .track {
  mask-image: var(--ad-gaps, none);
  mask-composite: intersect;
}
.root[data-width-minimal] .ad-dots {
  display: none;
}
.root[data-progress-states][data-width-minimal] .seekbar[data-ad-dots] .track {
  mask-image: none;
}
.ad-dot {
  position: absolute;
  top: 50%;
  width: var(--ad-dot);
  height: var(--ad-dot);
  border-radius: 50%;
  background: var(--ad-dot-colour);
  translate: var(--ad-dot-offset, -50%) -50%;
  transition: opacity 160ms, scale 160ms, width 160ms, height 160ms;
}
[dir="rtl"] .ad-dot {
  --ad-dot-offset: 50%;
}
.ad-dot[data-passed] {
  opacity: 0;
  scale: 0;
}
.region[data-region="edge"] .ad-dot {
  top: auto;
  bottom: 0;
  width: calc(var(--ad-dot) * 1.5);
  height: calc(var(--ad-dot) * .75);
  border-radius: var(--lux-radius-pill) var(--lux-radius-pill) 0 0;
  translate: var(--ad-dot-offset, -50%) 0;
}
.root[data-progress-states]:not([data-progress-near], [data-rest-markers], [data-layout="tv"])
  .seekbar:not(${AWAKE}) .ad-dots {
  opacity: 0;
}
.root[data-motion="reduced"] :is(.ad-dots, .ad-dot) {
  transition: none;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) :is(.ad-dots, .ad-dot) {
    transition: none;
  }
}`;

export function gapsMask(fractions, { rtl, edge }) {
  const radius = edge ? `var(--ad-dot) * .75 + ${GAP_PX}px` : `var(--ad-dot) / 2 + ${GAP_PX}px`;
  return fractions.map((fraction) => {
    const x = Math.round((rtl ? 1 - fraction : fraction) * 1e5) / 1e3;
    return `radial-gradient(circle at ${x}% ${edge ? 100 : 50}%, `
      + `rgb(0 0 0 / 0) calc(${radius} - .4px), rgb(0 0 0) calc(${radius} + .1px))`;
  }).join(", ");
}

export class AdDots {
  #seekbar;
  #node;
  #dots = [];
  #key = null;
  #last = null;

  constructor({ document, seekbar }) {
    this.#seekbar = seekbar;
    this.#node = document.createElement("div");
    this.#node.setAttribute("class", "ad-dots");
    this.#node.setAttribute("aria-hidden", "true");
    for (const [property, value] of Object.entries(APPEARANCE)) {
      seekbar.style.setProperty(property, value);
    }
  }

  get node() {
    return this.#node;
  }

  render(markers, { document, start, end }) {
    const length = end - start;
    this.#dots = length <= 0 ? [] : markers
      .filter((marker) => marker.style === "highlight" && marker.start_us >= start && marker.start_us <= end)
      .map((marker) => {
        const node = document.createElement("div");
        node.setAttribute("class", "ad-dot");
        node.setAttribute("part", "seekbar-ad-marker");
        const fraction = (marker.start_us - start) / length;
        node.style.insetInlineStart = `${fraction * 100}%`;
        return { node, fraction, start: marker.start_us, played: marker.played };
      });
    this.#node.replaceChildren(...this.#dots.map(({ node }) => node));
    this.#seekbar.toggleAttribute("data-ad-dots", this.#dots.length > 0);
    this.#key = null;
    if (this.#last !== null) this.paint(this.#last.position, this.#last.look);
  }

  paint(position, look) {
    this.#last = { position, look };
    if (this.#dots.length === 0) return;
    const ahead = this.#dots.filter((dot) => !dot.played && dot.start > position);
    const { rtl, edge } = look;
    const key = `${rtl} ${edge} ${ahead.map(({ start }) => start)}`;
    if (key === this.#key) return;
    this.#key = key;
    for (const dot of this.#dots) {
      dot.node.toggleAttribute("data-passed", !ahead.includes(dot));
    }
    if (ahead.length === 0) {
      this.#seekbar.style.removeProperty("--ad-gaps");
    } else {
      this.#seekbar.style.setProperty("--ad-gaps", gapsMask(ahead.map(({ fraction }) => fraction), look));
    }
  }
}
