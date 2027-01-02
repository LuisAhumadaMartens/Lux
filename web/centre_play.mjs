const TV_SCALE = 1.5;
const BLUR_PX = 16;
const HIDDEN_PHASES = new Set(["ended", "error", "loading"]);
const APPEARANCE = {
  "--centre-play-shadow": "0 3px 10px rgb(0 0 0 / 35%)",
  "--centre-play-disc": "rgb(16 18 30 / 62%)",
  "--centre-play-border": "1px solid rgb(255 255 255 / 16%)",
};
const SIZES = Object.freeze([
  { below: 340, box: 0, bare: 0, disc: 0, top: 50 },
  { below: 480, box: 56, bare: 52, disc: 28, top: 41 },
  { below: 620, box: 56, bare: 54, disc: 30, top: 50 },
  { below: Number.POSITIVE_INFINITY, box: 72, bare: 72, disc: 36, top: 50 },
]);
const EDGE_ICON = 60;

export const MINIMAL_DISC = Object.freeze({
  "--minimal-play-disc": APPEARANCE["--centre-play-disc"],
  "--minimal-play-disc-icon": "28px",
});

export const CENTRE_GLASS = Object.freeze({
  "--replay-disc-border": APPEARANCE["--centre-play-border"],
  "--replay-disc-filter": `blur(${BLUR_PX}px)`,
});

export const CENTRE_PLAY_STYLE = `.centre-play {
  position: absolute;
  top: var(--centre-play-top);
  left: 50%;
  display: grid;
  place-items: center;
  width: var(--centre-play-size);
  height: var(--centre-play-size);
  box-sizing: border-box;
  border-radius: 50%;
  color: var(--lux-color-neutral-0);
  transform: translate(-50%, -50%);
  transition: opacity 200ms, transform 200ms, visibility 200ms;
  cursor: pointer;
}
.centre-play[hidden] {
  display: none;
}
.centre-play > .icon {
  width: var(--centre-play-icon);
  height: var(--centre-play-icon);
}
.centre-play[data-kind="bare"] > .icon {
  filter: drop-shadow(var(--centre-play-shadow));
}
.centre-play:not([data-kind="bare"]) {
  isolation: isolate;
  background-color: var(--centre-play-disc);
}
.centre-play[data-kind="glass"] {
  border: var(--centre-play-border);
}
.root:is([data-controls="hidden"], [data-sliding]) .centre-play,
.root[data-touch-input]:has(.seekbar[data-scrub]) .centre-play,
.root:not([data-touch-input]) .centre-play[data-playing] {
  opacity: 0;
  visibility: hidden;
  pointer-events: none;
}
.root:not([data-touch-input]) .centre-play[data-playing] {
  transform: translate(-50%, -50%) scale(.85);
}
.root:is([data-controls="hidden"], [data-sliding]) .centre-play {
  transition-duration: 110ms;
}
.root[data-layout="tv"] .centre-play {
  pointer-events: none;
}
.root[data-minimal-disc] .minimal-play button {
  border-radius: 50%;
  background: var(--minimal-play-disc);
}
.root[data-minimal-disc] .minimal-play .icon {
  width: var(--minimal-play-disc-icon);
  height: var(--minimal-play-disc-icon);
}
.root[data-motion="reduced"] .centre-play {
  transition: none;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .centre-play {
    transition: none;
  }
}`;

export function centrePlaySizes(kind, { width, tv, edge, upright = false }) {
  const scale = tv ? TV_SCALE : 1;
  const tier = upright ? SIZES.at(-1) : SIZES.find(({ below }) => width / scale < below);
  const wide = tier === SIZES.at(-1);
  const icon = kind === "bare" ? wide && edge ? EDGE_ICON : tier.bare : tier.disc;
  return { box: tier.box * scale, icon: icon * scale, top: `${tier.top}%` };
}

export class CentrePlay {
  #node;
  #icon;
  #setIcon;

  constructor({ document, setIcon, toggle }) {
    this.#node = document.createElement("button");
    this.#node.type = "button";
    this.#node.setAttribute("class", "centre-play");
    this.#node.setAttribute("part", "centre-play");
    this.#node.setAttribute("aria-hidden", "true");
    this.#node.hidden = true;
    this.#icon = document.createElement("span");
    this.#icon.setAttribute("class", "icon");
    this.#node.append(this.#icon);
    this.#setIcon = setIcon;
    for (const [property, value] of Object.entries(APPEARANCE)) {
      this.#node.style.setProperty(property, value);
    }
    this.#node.addEventListener("click", (event) => {
      if (toggle(event)) event.stopPropagation();
    });
  }

  get node() {
    return this.#node;
  }

  get icon() {
    return this.#icon;
  }

  get glass() {
    return {
      node: this.#node,
      recipe: { blur: { unit: "px", amount: BLUR_PX }, functions: [], layers: [] },
      fallback: null,
    };
  }

  render({ kind, control, label, modes, covered, player, touch, only }) {
    const sizes = kind === undefined ? null : centrePlaySizes(kind, player);
    const placed = sizes !== null && sizes.box > 0 && !covered && control?.visible === true && control.enabled
      && modes !== undefined && !modes.ad.active && !modes.pip.suspended;
    const disc = kind === "disc" || kind === "glass";
    const loading = placed && (disc || touch) && modes.spinner === true && modes.phase !== "error";
    const waiting = placed && (disc || touch) && modes.phase === "loading";
    const shown = loading || waiting || (placed && !modes.spinner && !HIDDEN_PHASES.has(modes.phase));
    const node = this.#node;
    node.hidden = !shown;
    node.setAttribute("aria-hidden", String(!only));
    node.tabIndex = only ? 0 : -1;
    node.setAttribute("aria-label", label);
    node.toggleAttribute("data-loading", loading);
    if (!shown) return;
    node.dataset.kind = kind;
    node.toggleAttribute("data-playing", control.icon_token !== "icon.play");
    node.style.setProperty("--centre-play-size", `${sizes.box}px`);
    node.style.setProperty("--centre-play-icon", `${sizes.icon}px`);
    node.style.setProperty("--centre-play-top", sizes.top);
    this.#setIcon(this.#icon, control.icon_token);
  }
}
