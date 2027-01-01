import { elementRect } from "./fullscreen_geometry.mjs";
const ENTER_EASING = "cubic-bezier(.2,.9,.25,1)";
const LEAVE_EASING = "cubic-bezier(.4,0,.9,.6)";
const STYLES = Object.freeze({
  panel: Object.freeze({ from: { opacity: 0, scale: ".9" }, enter: 180, to: { opacity: 0, scale: ".94" } }),
  list: Object.freeze({ from: { opacity: 0 }, enter: 130, to: { opacity: 0, translate: "18px 0" }, slides: true }),
  sheet: Object.freeze({
    from: { opacity: 0, scale: ".96", translate: "0 14px" }, enter: 180,
    to: { opacity: 0, scale: ".97", translate: "0 8px" },
  }),
  drawer: Object.freeze({ from: { translate: "100% 0" }, enter: 220, to: { translate: "100% 0" }, slides: true, edge: true }),
});
const LEAVE_MS = 110;
const GEAR = Object.freeze({ turn: 45, ms: 220 });
const CHROME = Object.freeze({ enter: 160 });
const CONTROLS = Object.freeze({ translate: "0 8px" });
const CENTRE = Object.freeze({ scale: ".86" });
const PAGE = Object.freeze({
  shift: 32, enter: 200, fade: 130, fadeDelay: 45, leaveShift: 14, leave: 50, height: 190, clip: 240,
});
const CHOICE = Object.freeze({ from: { opacity: 0, scale: ".4" }, ms: 170 });
const LATE_MS = 250;

export const MENU_MOTION_STYLE = `.menu[data-turning] > .menu-scroll {
  --menu-scroll-side: var(--menu-scroll-inset);
}
.menu-past {
  position: absolute;
  inset: 0 auto auto 0;
  width: 100%;
  box-sizing: border-box;
  padding: inherit;
}`;

export function menuMoves(style, animations, slot) {
  return Object.hasOwn(STYLES, style ?? "") && Object.hasOwn(animations ?? {}, `menu.${slot}`);
}

export class MenuMotion {
  #runs = new Set();
  #leaving = false;
  #view;
  #rect;

  constructor({ view, rect = elementRect }) {
    this.#view = view;
    this.#rect = rect;
  }

  get leaving() {
    return this.#leaving;
  }

  open({ menu, style, gear, vanished, mirrored = false }) {
    const { from, enter, edge } = STYLES[style];
    this.#pivot(menu, gear);
    this.#enter(menu, edge && mirrored ? { translate: `-${from.translate}` } : from, enter);
    this.#turnGear(gear, -GEAR.turn);
    for (const node of vanished) {
      this.#hide(node);
    }
  }

  close({ menu, style, gear, appeared, done, mirrored = false }) {
    this.#pivot(menu, gear);
    menu.inert = true;
    menu.setAttribute("data-leaving", "");
    this.#leaving = true;
    const { to, slides } = STYLES[style];
    const away = slides && mirrored ? { ...to, translate: `-${to.translate}` } : to;
    this.#run(menu, [{}, away], { duration: LEAVE_MS, easing: LEAVE_EASING, fill: "forwards" }, () => {
      this.#leaving = false;
      menu.inert = false;
      menu.removeAttribute("data-leaving");
      done();
    });
    this.#turnGear(gear, GEAR.turn);
    for (const node of appeared) {
      this.#enter(node, { opacity: 0, ...this.#rise(node) }, CHROME.enter);
    }
  }

  enter(node, from, duration, timing) {
    this.#enter(node, from, duration, timing);
  }

  drop(node, to, duration) {
    this.#run(node, [{}, to], { duration, easing: "linear", fill: "forwards" }, () => node.remove());
  }

  turn({ menu, scroller, content, past, height, forwards, mirrored, scale }) {
    const direction = (forwards === mirrored ? -1 : 1) * scale;
    for (const node of content) {
      this.#enter(node, { translate: `${direction * PAGE.shift}px 0` }, PAGE.enter);
      this.#enter(node, { opacity: 0 }, PAGE.fade, { delay: PAGE.fadeDelay, easing: "linear" });
    }
    const next = this.height(menu);
    menu.setAttribute("data-turning", "");
    scroller.append(past);
    this.#run(past, [{}, { opacity: 0, translate: `${-direction * PAGE.leaveShift}px 0` }],
      { duration: PAGE.leave, easing: "linear", fill: "forwards" }, () => past.remove());
    if (Math.abs(next - height) > 1) {
      this.#run(menu, [{ height: `${height}px` }, { height: `${next}px` }], { duration: PAGE.height, easing: ENTER_EASING });
    }
    this.#run(menu, [], { duration: PAGE.clip }, () => menu.removeAttribute("data-turning"));
  }

  centre(node, shown) {
    if (shown) {
      this.#enter(node, { opacity: 0, ...CENTRE }, CHROME.enter);
      return;
    }
    const ghost = node.cloneNode(true);
    ghost.hidden = false;
    ghost.style.pointerEvents = "none";
    node.after(ghost);
    this.#run(ghost, [{}, { opacity: 0, ...CENTRE }], { duration: LEAVE_MS, easing: LEAVE_EASING, fill: "forwards" },
      () => ghost.remove());
  }

  height(menu) {
    return Number.parseFloat(this.#view.getComputedStyle(menu).height) || 0;
  }

  choose(icon) {
    if (icon != null) this.#enter(icon, CHOICE.from, CHOICE.ms);
  }

  stop() {
    for (const finish of [...this.#runs]) {
      finish();
    }
  }

  #pivot(menu, gear) {
    const box = this.#rect(menu);
    const button = gear == null ? undefined : this.#rect(gear);
    menu.style.transformOrigin = button === undefined || button.width === 0
      ? "50% 100%" : `${Math.round(button.x + button.width / 2 - box.x)}px 100%`;
  }

  #turnGear(gear, degrees) {
    if (gear !== null) {
      this.#enter(gear, { rotate: `${degrees}deg` }, GEAR.ms);
    }
  }

  #rise(node) {
    return node.classList.contains("controls") ? CONTROLS : {};
  }

  #hide(node) {
    const held = { visibility: "visible", pointerEvents: "none" };
    this.#run(node, [{ ...held }, { ...held, opacity: 0, ...this.#rise(node) }], { duration: LEAVE_MS, easing: LEAVE_EASING });
  }

  #enter(node, from, duration, timing = {}) {
    this.#run(node, [from, {}], { duration, easing: ENTER_EASING, fill: "backwards", ...timing });
  }

  #run(node, keyframes, timing, done = () => {}) {
    const animation = node.animate(keyframes, timing);
    let late = null;
    const finish = () => {
      if (!this.#runs.delete(finish)) {
        return;
      }
      this.#view.clearTimeout(late);
      animation.onfinish = null;
      animation.oncancel = null;
      animation.cancel();
      done();
    };
    this.#runs.add(finish);
    animation.onfinish = finish;
    animation.oncancel = finish;
    late = this.#view.setTimeout(finish, (timing.delay ?? 0) + timing.duration + LATE_MS);
  }
}
