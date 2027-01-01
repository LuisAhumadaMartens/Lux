import { elementRect } from "./fullscreen_geometry.mjs";
import { themeIcon } from "./theme_icons.mjs";

const LINE = "cubic-bezier(.4, 0, .2, 1)";
const WAVES = "cubic-bezier(.2, .9, .25, 1)";
const LENGTH_MS = 1120;
const REFIT_MS = 880;
const LINE_MS = 340;
const FADE_MS = 200;
const HEAD_START_MS = 60;
const STILL_MS = 1;
const LINE_SOLID_AT = 0.3;
const SLASH_GONE_AT = 0.4;
const WORD_FROM = 0.42;
const WORD_OFFSET = 0.29;

export function splitLabel(long, short) {
  const [full, brief] = [[...long], [...short]];
  const most = Math.min(full.length, brief.length);
  let head = 0;
  while (head < most && full[head] === brief[head]) {
    head += 1;
  }
  let tail = 0;
  while (tail < most - head && full.at(-1 - tail) === brief.at(-1 - tail)) {
    tail += 1;
  }
  const middle = (letters) => letters.slice(head, letters.length - tail).join("");
  if (head === 0 || tail === 0 || middle(full) === "" || middle(brief) === "") {
    return null;
  }
  return {
    head: full.slice(0, head).join(""), long: middle(full), short: middle(brief),
    tail: full.slice(full.length - tail).join(""),
  };
}

function soundPicture(document, { on, off }) {
  const picture = themeIcon(document, on);
  const crossed = themeIcon(document, off);
  const [parts, crossedParts] = [picture, crossed].map((svg) => [...svg?.querySelectorAll("path") ?? []]);
  if (parts.length !== 2 || crossedParts.length !== 2) {
    return { picture };
  }
  const [, waves] = parts;
  const [, cross] = crossedParts;
  waves.after(cross);
  waves.style.transformOrigin = "50% 50%";
  waves.style.transformBox = "view-box";
  return { picture, waves, cross };
}

function span(document, name, text) {
  const node = document.createElement("span");
  node.className = name;
  node.textContent = text;
  return node;
}

export class AdSound {
  #ghost = null;
  #timer = null;
  #label = null;
  #running = new Set();

  get active() {
    return this.#timer !== null;
  }

  get node() {
    return this.#ghost;
  }

  #run(node, frames, { duration, delay = 0, easing = LINE, at = 0, still = false }) {
    if (typeof node?.animate !== "function") {
      return null;
    }
    const animation = node.animate(frames, { duration: still ? STILL_MS : duration, delay, easing, fill: "both" });
    if (at > 0) {
      animation.currentTime = at;
    }
    this.#running.add(animation);
    return animation;
  }

  #settle(animation) {
    animation?.finished.then(() => {
      if (this.#running.delete(animation)) {
        animation.cancel();
      }
    }, () => {});
  }

  start(document, { icons, step, still, shrunk, done }) {
    this.cancel();
    const { picture, waves, cross } = soundPicture(document, icons);
    const icon = span(document, "icon", "");
    icon.setAttribute("data-drawn", "");
    if (picture !== null) {
      icon.append(picture);
    }
    this.#ghost = span(document, "ad-sound", "");
    this.#ghost.inert = true;
    this.#ghost.setAttribute("aria-hidden", "true");
    this.#ghost.append(icon);
    this.#run(cross, [{ opacity: 1 }, { opacity: 0 }], { duration: 100, easing: "linear", still });
    this.#run(waves, [{ opacity: 0, transform: "scale(.6)" }, { opacity: 1, transform: "none" }],
      { duration: 200, delay: 60, easing: WAVES, still });
    this.#run(icon, [{ opacity: 1 }, { opacity: 0 }], { duration: 180, delay: 700, easing: "ease-in-out", still });
    this.#run(this.#ghost, [{ marginInlineStart: "0px" }, { marginInlineStart: `${-step}px` }],
      { duration: LINE_MS, delay: 780, still });
    this.#timer = globalThis.setTimeout(() => {
      this.cancel();
      done();
    }, shrunk ? REFIT_MS : LENGTH_MS);
    return this.#ghost;
  }

  growLine(track) {
    const width = track.offsetWidth;
    this.#settle(this.#run(track, [
      { maxWidth: "0px", minWidth: "0px", opacity: 0 },
      { opacity: 1, offset: LINE_SOLID_AT },
      { maxWidth: `${width}px`, minWidth: "0px", opacity: 1 },
    ], { duration: LINE_MS, at: HEAD_START_MS }));
  }

  fadeIn(node) {
    this.#settle(this.#run(node, [{ opacity: 0 }, { opacity: 1 }], { duration: FADE_MS, at: HEAD_START_MS }));
  }

  openLabel(badge, time, { long, short, radius, early, rect = elementRect }) {
    this.closeLabel();
    const parts = splitLabel(long, short);
    if (parts === null || typeof badge.animate !== "function") {
      return;
    }
    const document = badge.ownerDocument;
    const word = span(document, "turn-long", parts.long);
    const slash = span(document, "turn-short", parts.short);
    slash.setAttribute("aria-hidden", "true");
    const turn = span(document, "turn", "");
    turn.append(word, slash);
    const tail = span(document, "turn-tail", parts.tail);
    badge.classList.add("opening");
    badge.replaceChildren(span(document, "turn-head", parts.head), turn, tail);
    const room = rect(turn).width - rect(slash).width;
    const rtl = globalThis.getComputedStyle(badge).direction === "rtl";
    const move = (part) => `translateX(${(rtl ? 1 : -1) * room * part}px)`;
    const cut = (left) => `inset(0 ${rtl ? 0 : left}px 0 ${rtl ? left : 0}px`;
    const timing = { duration: LINE_MS, at: early ? HEAD_START_MS : 0 };
    const slide = [{ transform: move(1) }, { transform: "none" }];
    const animations = [
      this.#run(badge, [{ clipPath: `${cut(room)} round ${radius}px)` }, { clipPath: `${cut(0)} round ${radius}px)` }], timing),
      this.#run(turn, [{ clipPath: `${cut(room)})` }, { clipPath: `${cut(0)})` }], timing),
      this.#run(tail, slide, timing),
      this.#run(word, [
        { opacity: 0, transform: move(1 / 2) }, { opacity: 0, transform: move(WORD_OFFSET), offset: WORD_FROM },
        { opacity: 1, transform: "none" },
      ], timing),
      this.#run(slash, [{ opacity: 1 }, { opacity: 0, offset: SLASH_GONE_AT }, { opacity: 0 }], timing),
      this.#run(time, slide, timing),
    ].filter((animation) => animation !== null);
    const label = { animations, badge, text: long };
    this.#label = label;
    animations[0].finished.then(() => this.#label === label && this.closeLabel(), () => {});
  }

  closeLabel() {
    if (this.#label === null) {
      return;
    }
    const { animations, badge, text } = this.#label;
    this.#label = null;
    for (const animation of animations) {
      this.#running.delete(animation);
      animation.cancel();
    }
    badge.classList.remove("opening");
    badge.textContent = text;
  }

  cancel() {
    this.closeLabel();
    globalThis.clearTimeout(this.#timer);
    this.#timer = null;
    this.#ghost?.remove();
    this.#ghost = null;
    for (const animation of this.#running) {
      animation.cancel();
    }
    this.#running.clear();
  }
}
