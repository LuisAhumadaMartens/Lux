export const STATISTICS_CODE = Object.freeze(["up", "right", "down", "left", "up"]);
export const STATISTICS_TIMES = Object.freeze({
  reveal: 600,
  hold: 5000,
  awake: 500,
  wrong: 420,
  accepted: 560,
  idle: 4000,
  swallow: 100,
});
export const STATISTICS_DRIFT = Object.freeze({ finger: 44, pointer: 24 });
export const STATISTICS_SWIPE_PX = 26;
export const STATISTICS_WHEEL = Object.freeze({ step: 34, pause: 140, surge: 1.6, surgeFloor: 4, linePx: 16 });

const KEY_DIRECTIONS = Object.freeze({ ArrowUp: "up", ArrowRight: "right", ArrowDown: "down", ArrowLeft: "left" });
const BACK_KEYS = Object.freeze(["Escape", "Backspace", "GoBack", "BrowserBack"]);
const DEFAULT_TIMERS = Object.freeze({
  set: (callback, delay) => globalThis.setTimeout(callback, delay),
  clear: (timer) => globalThis.clearTimeout(timer),
});

const STATISTICS_VALUES = Object.freeze({
  "--statistics-code-gap": "22px",
  "--statistics-square-gap": "10px",
  "--statistics-square-size": "58px",
  "--statistics-square-size-portrait": "50px",
  "--statistics-square-radius": "16px",
  "--statistics-code-gap-small": "12px",
  "--statistics-code-gap-narrow": "5px",
  "--statistics-square-gap-small": "6px",
  "--statistics-square-size-small": "38px",
  "--statistics-square-size-narrow": "32px",
  "--statistics-square-radius-small": "11px",
  "--statistics-arrow-size-small": "22px",
  "--statistics-swipe-size-small": "12.5px",
  "--statistics-swipe-size-narrow": "11.5px",
  "--statistics-square-border": "2px",
  "--statistics-square-edge": "rgb(255 255 255 / 55%)",
  "--statistics-square-fill": "rgb(6 9 20 / 45%)",
  "--statistics-square-fill-glass": "rgb(16 18 30 / 62%)",
  "--statistics-arrow-size": "32px",
  "--statistics-mark-colour": "rgb(255 255 255)",
  "--statistics-mark-ink": "rgb(12 16 32)",
  "--statistics-hint-colour": "rgb(255 255 255 / 35%)",
  "--statistics-wrong-colour": "rgb(255 125 146)",
  "--statistics-shade-inner": "rgb(4 6 16 / 60%)",
  "--statistics-shade-outer": "rgb(4 6 16 / 28%)",
  "--statistics-swipe-size": "14px",
  "--statistics-swipe-shadow": "0 1px 4px rgb(0 0 0 / 70%)",
  "--statistics-win-lift": "-6px",
  "--statistics-win-shadow": "0 0 26px rgb(255 255 255 / 70%)",
  "--statistics-shake": "9px",
  "--statistics-shake-back": "-9px",
  "--statistics-action-size": "22px",
  "--statistics-action-icon": "17px",
  "--statistics-action-inset": "8px",
  "--statistics-action-second": "42px",
  "--statistics-action-space": "34px",
  "--statistics-copied-colour": "rgb(143 240 180)",
});

export const STATISTICS_STYLE = `
.root[data-statistics] [data-control="settings"] {
  touch-action: none;
  -webkit-touch-callout: none;
  -webkit-user-select: none;
  user-select: none;
}
.statistics-code {
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-controls);
  box-sizing: border-box;
  display: grid;
  grid-template-columns: minmax(0, 1fr);
  align-content: center;
  border-radius: inherit;
  background: radial-gradient(closest-side, var(--statistics-shade-inner), var(--statistics-shade-outer));
  color: var(--statistics-mark-colour);
  outline: none;
  touch-action: none;
  -webkit-user-select: none;
  user-select: none;
}
.statistics-code[hidden] {
  display: none;
}
.root:has(> .statistics-code:not([hidden])) :is(.centre-play, .replay-overlay, .captions) {
  visibility: hidden;
}
.statistics-content {
  display: grid;
  justify-items: center;
  gap: var(--statistics-code-gap);
  translate: 0 calc(-1 * var(--statistics-code-lift, 0%));
  transition: translate .3s cubic-bezier(.4, 0, .2, 1);
}
.root[data-motion="reduced"] .statistics-content {
  transition: none;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .statistics-content { transition: none; }
}
.statistics-squares {
  display: flex;
  justify-content: center;
  justify-self: stretch;
  gap: var(--statistics-square-gap);
  padding-inline: var(--statistics-square-gap);
}
.statistics-square {
  flex: 0 1 var(--statistics-square-size);
  min-width: 0;
  aspect-ratio: 1;
  box-sizing: border-box;
  display: grid;
  place-items: center;
  border: var(--statistics-square-border) solid var(--statistics-square-edge);
  border-radius: var(--statistics-square-radius);
  background: var(--statistics-square-fill);
}
.statistics-code[data-glass] .statistics-square {
  --statistics-square-fill: var(--statistics-square-fill-glass);
}
.statistics-square .icon {
  width: min(var(--statistics-arrow-size), 60%);
  height: auto;
  aspect-ratio: 1;
}
.statistics-square.on {
  border-color: var(--statistics-mark-colour);
  background: var(--statistics-mark-colour);
  color: var(--statistics-mark-ink);
}
.statistics-square.hint {
  color: var(--statistics-hint-colour);
}
.root[data-statistics-portrait] .statistics-squares {
  flex-direction: column;
  align-items: center;
}
.root[data-statistics-portrait] .statistics-square {
  flex: none;
  width: var(--statistics-square-size-portrait);
}
.statistics-swipe {
  font-size: var(--statistics-swipe-size);
  opacity: .75;
  text-shadow: var(--statistics-swipe-shadow);
}
.root[data-statistics-portrait] .statistics-square .icon {
  width: var(--statistics-arrow-size);
}
.root[data-width-small]:not([data-statistics-portrait]) .statistics-code {
  --statistics-code-gap: var(--statistics-code-gap-small);
  --statistics-square-gap: var(--statistics-square-gap-small);
  --statistics-square-size: var(--statistics-square-size-small);
  --statistics-square-radius: var(--statistics-square-radius-small);
  --statistics-arrow-size: var(--statistics-arrow-size-small);
  --statistics-swipe-size: var(--statistics-swipe-size-small);
}
.root[data-width-narrow]:not([data-statistics-portrait]) .statistics-code {
  --statistics-code-gap: var(--statistics-code-gap-narrow);
  --statistics-square-size: var(--statistics-square-size-narrow);
  --statistics-swipe-size: var(--statistics-swipe-size-narrow);
}
.root[data-width-small]:not([data-statistics-portrait]) .statistics-square .icon {
  width: var(--statistics-arrow-size);
}
.statistics-square.last {
  animation: lux-statistics-pop .16s;
}
.statistics-code[data-result="ok"] .statistics-square {
  animation: lux-statistics-win .5s;
}
.statistics-code[data-result="bad"] .statistics-squares {
  animation: lux-statistics-shake .32s;
}
.statistics-code[data-result="bad"] .statistics-square {
  border-color: var(--statistics-wrong-colour);
}
.root[data-statistics-hold] [data-control="settings"] .icon {
  animation: lux-statistics-turn 4.4s linear both;
}
.root[data-statistics-hold] .controls :is([data-control]:not([data-control="settings"]), .time, .seekbar) {
  animation: lux-statistics-fade 4.4s ease-in both;
}
.root[data-motion="reduced"][data-statistics-hold] [data-control="settings"] .icon,
.root[data-motion="reduced"] .statistics-code :is(.statistics-squares, .statistics-square) {
  animation: none;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion])[data-statistics-hold] [data-control="settings"] .icon,
  .root:not([data-motion]) .statistics-code :is(.statistics-squares, .statistics-square) {
    animation: none;
  }
}
@keyframes lux-statistics-turn {
  to { rotate: 1turn; }
}
@keyframes lux-statistics-fade {
  to { opacity: .18; }
}
@keyframes lux-statistics-pop {
  from { transform: scale(.8); }
}
@keyframes lux-statistics-win {
  40% { transform: translateY(var(--statistics-win-lift)); box-shadow: var(--statistics-win-shadow); }
}
@keyframes lux-statistics-shake {
  25% { transform: translateX(var(--statistics-shake-back)); }
  75% { transform: translateX(var(--statistics-shake)); }
}
.stats-action {
  position: absolute;
  top: var(--statistics-action-inset);
  right: var(--statistics-action-inset);
  width: var(--statistics-action-size);
  height: var(--statistics-action-size);
  display: grid;
  place-items: center;
  margin: 0;
  padding: 0;
  border: 0;
  border-radius: var(--lux-radius-small);
  background: transparent;
  color: var(--lux-color-text-primary);
  cursor: pointer;
}
.stats-action[hidden] {
  display: none;
}
.stats-action.copy {
  top: var(--statistics-action-second);
}
.stats-action.copy[data-copied] {
  color: var(--statistics-copied-colour);
}
.stats-action .icon {
  width: var(--statistics-action-icon);
  height: auto;
  aspect-ratio: 1;
}
`;

export function statisticsCodeLift(height, blockHeight, controlsTop) {
  const blockBottom = (height + blockHeight) / 2;
  return controlsTop == null || controlsTop - blockBottom >= 10
    ? 0 : Math.max(0, (height - controlsTop) / 2);
}

export function swipeDirection(dx, dy) {
  if (Math.max(Math.abs(dx), Math.abs(dy)) <= STATISTICS_SWIPE_PX) {
    return null;
  }
  if (Math.abs(dx) > Math.abs(dy)) {
    return dx > 0 ? "right" : "left";
  }
  return dy > 0 ? "down" : "up";
}

export class StatisticsWheel {
  #gesture = null;

  push({ deltaX, deltaY, deltaMode, momentum, timeStamp }) {
    if (momentum === true) {
      this.reset();
      return null;
    }
    const unit = deltaMode === 1 ? STATISTICS_WHEEL.linePx : 1;
    const dx = deltaX * unit;
    const dy = deltaY * unit;
    const size = Math.max(Math.abs(dx), Math.abs(dy));
    let gesture = this.#gesture;
    if (gesture === null || timeStamp - gesture.time > STATISTICS_WHEEL.pause
      || (gesture.done && size > gesture.size * STATISTICS_WHEEL.surge && size > STATISTICS_WHEEL.surgeFloor)) {
      gesture = { x: 0, y: 0, done: false };
      this.#gesture = gesture;
    }
    gesture.time = timeStamp;
    gesture.size = size;
    gesture.x -= dx;
    gesture.y -= dy;
    if (gesture.done || Math.max(Math.abs(gesture.x), Math.abs(gesture.y)) <= STATISTICS_WHEEL.step) {
      return null;
    }
    gesture.done = true;
    if (Math.abs(gesture.x) > Math.abs(gesture.y)) {
      return gesture.x > 0 ? "right" : "left";
    }
    return gesture.y > 0 ? "down" : "up";
  }

  reset() {
    this.#gesture = null;
  }
}

export class StatisticsHold {
  #timers;
  #callbacks;
  #contact = null;
  #pending = new Set();

  constructor({ reveal, complete, end, keepAwake, timers = DEFAULT_TIMERS }) {
    this.#callbacks = { reveal, complete, end, keepAwake };
    this.#timers = timers;
  }

  get contactId() {
    return this.#contact?.id ?? null;
  }

  start({ id, x = 0, y = 0, finger = false }) {
    this.cancel();
    const drift = finger ? STATISTICS_DRIFT.finger : STATISTICS_DRIFT.pointer;
    this.#contact = { id, x, y, drift, held: false };
    this.#beat();
    this.#later(this.#callbacks.reveal, STATISTICS_TIMES.reveal);
    this.#later(() => {
      this.#stop();
      this.#contact.held = true;
      this.#callbacks.complete();
    }, STATISTICS_TIMES.hold);
  }

  move(id, x, y) {
    const contact = this.#contact;
    if (contact?.id === id && !contact.held && Math.hypot(x - contact.x, y - contact.y) > contact.drift) {
      this.cancel();
    }
  }

  release(id) {
    const contact = this.#contact;
    if (contact === null || contact.id !== id) {
      return null;
    }
    this.cancel();
    return contact.held ? "held" : "early";
  }

  cancel() {
    if (this.#contact === null) {
      return;
    }
    this.#stop();
    this.#contact = null;
  }

  #beat() {
    this.#callbacks.keepAwake();
    this.#later(() => this.#beat(), STATISTICS_TIMES.awake);
  }

  #later(callback, delay) {
    const timer = this.#timers.set(() => {
      this.#pending.delete(timer);
      callback();
    }, delay);
    this.#pending.add(timer);
  }

  #stop() {
    for (const timer of this.#pending) {
      this.#timers.clear(timer);
    }
    this.#pending.clear();
    this.#callbacks.end();
  }
}

export class StatisticsCodeEntry {
  #timers;
  #changed;
  #accepted;
  #entered = [];
  #result = "";
  #timer = null;

  constructor({ changed, accepted, timers = DEFAULT_TIMERS }) {
    this.#changed = changed;
    this.#accepted = accepted;
    this.#timers = timers;
  }

  get entered() {
    return [...this.#entered];
  }

  get result() {
    return this.#result;
  }

  push(direction) {
    if (this.#result !== "") {
      return;
    }
    this.#clear();
    const expected = STATISTICS_CODE[this.#entered.length];
    this.#entered.push(direction);
    if (direction !== expected) {
      this.#result = "bad";
      this.#after(STATISTICS_TIMES.wrong, () => {
        this.reset();
        this.#changed();
      });
    } else if (this.#entered.length === STATISTICS_CODE.length) {
      this.#result = "ok";
      this.#after(STATISTICS_TIMES.accepted, () => {
        this.reset();
        this.#accepted();
      });
    } else {
      this.#after(STATISTICS_TIMES.idle, () => {
        this.reset();
        this.#changed();
      });
    }
    this.#changed();
  }

  reset() {
    this.#clear();
    this.#entered = [];
    this.#result = "";
  }

  #after(delay, callback) {
    this.#timer = this.#timers.set(() => {
      this.#timer = null;
      callback();
    }, delay);
  }

  #clear() {
    if (this.#timer !== null) {
      this.#timers.clear(this.#timer);
      this.#timer = null;
    }
  }
}

export class StatisticsEntry {
  #root;
  #host;
  #hold;
  #code;
  #squares = [];
  #content;
  #swipeHint;
  #status;
  #open = false;
  #touch = false;
  #swipe = null;
  #trigger = null;
  #wheel = new StatisticsWheel();
  #downType = "";
  #swallowUntil = -Infinity;

  #point;
  #wheelEvent;

  constructor({ root, host, point = (event) => event, wheel = (event) => event }) {
    this.#point = point;
    this.#wheelEvent = wheel;
    this.#root = root;
    this.#host = host;
    const document = root.ownerDocument;
    const create = (name, className) => {
      const node = document.createElement(name);
      node.className = className;
      return node;
    };
    this.element = create("div", "statistics-code");
    this.element.setAttribute("part", "statistics-code");
    this.element.setAttribute("role", "dialog");
    this.element.tabIndex = -1;
    this.element.hidden = true;
    const squares = create("div", "statistics-squares");
    squares.setAttribute("aria-hidden", "true");
    squares.dir = "ltr";
    this.#squares = STATISTICS_CODE.map(() => {
      const square = create("div", "statistics-square");
      const icon = create("span", "icon");
      icon.setAttribute("aria-hidden", "true");
      square.append(icon);
      return square;
    });
    squares.append(...this.#squares);
    this.#swipeHint = create("div", "statistics-swipe");
    this.#status = create("div", "sr-only");
    this.#status.setAttribute("role", "status");
    this.#content = create("div", "statistics-content");
    this.#content.append(squares, this.#swipeHint);
    this.element.append(this.#content, this.#status);
    for (const [name, value] of Object.entries(STATISTICS_VALUES)) {
      root.style.setProperty(name, value);
    }
    this.#hold = new StatisticsHold({
      reveal: () => root.setAttribute("data-statistics-hold", ""),
      end: () => root.removeAttribute("data-statistics-hold"),
      keepAwake: () => host.keepAwake(),
      complete: () => this.#complete(),
    });
    this.#code = new StatisticsCodeEntry({
      changed: () => this.#render(),
      accepted: () => {
        this.close(false);
        host.showPanel(true);
      },
    });
    const capture = { capture: true };
    root.addEventListener("pointerdown", (event) => this.#onPointerDown(event), capture);
    root.addEventListener("pointermove", (event) => {
      const { clientX, clientY } = this.#point(event);
      this.#hold.move(event.pointerId, clientX, clientY);
    }, capture);
    root.addEventListener("pointerup", (event) => this.#onPointerUp(event), capture);
    root.addEventListener("pointercancel", (event) => this.#onPointerCancel(event), capture);
    root.addEventListener("click", (event) => this.#onClick(event), capture);
    root.addEventListener("keydown", (event) => this.#onKeyDown(event), capture);
    root.addEventListener("keyup", (event) => this.#onKeyUp(event), capture);
    root.addEventListener("pointerleave", (event) => {
      if (event.pointerType !== "touch") {
        this.#hold.move(event.pointerId, Infinity, Infinity);
      }
    });
    root.addEventListener("focusout", (event) => {
      if (event.target === this.#trigger && this.#hold.contactId === "key") {
        this.#hold.cancel();
      }
    });
    root.addEventListener("contextmenu", (event) => this.#onContextMenu(event), capture);
    this.element.addEventListener("wheel", (event) => this.#onWheel(event), { passive: false });
  }

  get open() {
    return this.#open;
  }

  sync() {
    const allowed = this.#host.allowed();
    this.#root.toggleAttribute("data-statistics", allowed);
    if (!allowed) {
      this.#hold.cancel();
      this.close();
    }
  }

  place() {
    if (!this.#open) return;
    const rect = this.#host.rectReader();
    const area = rect(this.element);
    this.#root.toggleAttribute("data-statistics-portrait", area.height > area.width);
    const lift = statisticsCodeLift(area.height, rect(this.#content).height, this.#host.controlsTop(rect, area.top));
    this.#content.style.setProperty("--statistics-code-lift", `${lift}px`);
  }

  close(restoreFocus = true) {
    if (!this.#open) {
      return;
    }
    const focused = this.#root.getRootNode().activeElement === this.element;
    this.#open = false;
    this.#swipe = null;
    this.#code.reset();
    this.element.hidden = true;
    this.#content.style.removeProperty("--statistics-code-lift");
    this.#root.removeAttribute("data-statistics-portrait");
    if (focused && restoreFocus) {
      this.#host.restoreFocus(this.#trigger);
    }
  }

  dispose() {
    this.#hold.cancel();
    this.close(false);
  }

  #show() {
    if (this.#open || !this.#host.allowed()) {
      return;
    }
    this.#host.closeMenu();
    this.#open = true;
    this.#code.reset();
    this.#wheel.reset();
    this.element.hidden = false;
    this.#render();
    this.element.focus({ preventScroll: true });
  }

  #complete() {
    if (this.#host.panelOpen() && !this.#host.menuOpen()) {
      this.#host.showPanel(false);
    } else {
      this.#show();
    }
  }

  #enter(direction, touch) {
    if (!this.#open) {
      if (this.#host.panelOpen() && !this.#host.menuOpen()) {
        this.#host.showPanel(false);
        return;
      }
      this.#touch = touch;
      this.#show();
    }
    this.#touch ||= touch;
    this.#code.push(direction);
  }

  #render() {
    const entered = this.#code.entered;
    for (const [index, square] of this.#squares.entries()) {
      const direction = entered[index];
      const last = direction !== undefined && index === entered.length - 1;
      square.className = `statistics-square ${direction === undefined ? "hint" : "on"}${last ? " last" : ""}`;
      this.#host.icon(square.firstChild, `icon.arrow_${direction ?? STATISTICS_CODE[index]}`);
    }
    this.element.setAttribute("data-result", this.#code.result);
    const labels = this.#host.labels(entered.length, STATISTICS_CODE.length);
    this.element.setAttribute("aria-label", labels.code);
    this.#swipeHint.textContent = labels.swipe;
    this.#swipeHint.hidden = !this.#touch;
    this.#status.textContent = labels.progress;
    this.place();
  }

  #settingsIn(event) {
    return event.composedPath().find((node) => node.getAttribute?.("data-control") === "settings") ?? null;
  }

  #onContextMenu(event) {
    const trigger = this.#settingsIn(event);
    if (trigger !== null && this.#downType !== "touch" && this.#host.allowed() && this.#host.landed(event)) {
      event.preventDefault();
      this.#hold.cancel();
      if (!this.#open) {
        this.#trigger = trigger;
        this.#touch = true;
        this.#show();
      }
      return;
    }
    if (this.#open || this.#hold.contactId !== null) {
      event.preventDefault();
    }
  }

  #onWheel(event) {
    this.#consume(event);
    const direction = this.#wheel.push(this.#wheelEvent(event));
    if (direction !== null) {
      this.#enter(direction, this.#touch);
    }
  }

  #onPointerDown(event) {
    this.#downType = event.pointerType;
    this.#swallowUntil = -Infinity;
    if (this.#open) {
      this.#hold.release(event.pointerId);
      if (event.composedPath().includes(this.element)) {
        const { clientX: x, clientY: y } = this.#point(event);
        this.#swipe = { id: event.pointerId, x, y };
        this.#touch ||= event.pointerType === "touch";
        event.preventDefault();
      }
      return;
    }
    if (this.#hold.contactId !== null) {
      this.#hold.cancel();
      return;
    }
    const trigger = this.#settingsIn(event);
    if (trigger === null || event.button !== 0 || !event.isPrimary || !this.#host.allowed()) {
      return;
    }
    this.#trigger = trigger;
    this.#touch = event.pointerType === "touch" || this.#root.hasAttribute("data-touch-input");
    const { clientX: x, clientY: y } = this.#point(event);
    this.#hold.start({ id: event.pointerId, x, y, finger: event.pointerType === "touch" });
  }

  #onPointerUp(event) {
    if (this.#hold.release(event.pointerId) === "held") {
      this.#swallowUntil = event.timeStamp + STATISTICS_TIMES.swallow;
      return;
    }
    const swipe = this.#swipe;
    if (swipe?.id !== event.pointerId) {
      return;
    }
    this.#swipe = null;
    this.#swallowUntil = event.timeStamp + STATISTICS_TIMES.swallow;
    const { clientX, clientY } = this.#point(event);
    const direction = swipeDirection(clientX - swipe.x, clientY - swipe.y);
    if (direction !== null) {
      this.#enter(direction, this.#touch);
    } else if (this.#code.result === "") {
      this.close();
    }
  }

  #onPointerCancel(event) {
    this.#hold.release(event.pointerId);
    if (this.#swipe?.id === event.pointerId) {
      this.#swipe = null;
    }
  }

  #onClick(event) {
    const inside = event.composedPath().includes(this.element);
    if (inside || event.timeStamp <= this.#swallowUntil) {
      this.#swallowUntil = -Infinity;
      event.preventDefault();
      event.stopImmediatePropagation();
      if (inside && event.detail === 0) {
        this.close();
      }
    }
  }

  #consume(event) {
    event.preventDefault();
    event.stopImmediatePropagation();
  }

  #onKeyDown(event) {
    if (event.defaultPrevented || !this.#host.allowed()) {
      return;
    }
    const { key } = event;
    const direction = KEY_DIRECTIONS[key];
    if (event.ctrlKey || event.metaKey) {
      return;
    }
    if (event.altKey) {
      const typing = event.composedPath()[0].matches?.("input:not([type=range]), textarea, [contenteditable]");
      if (direction !== undefined && typing !== true) {
        this.#consume(event);
        if (!event.repeat) {
          this.#enter(direction, false);
        }
      }
      return;
    }
    if (this.#open) {
      if (key === "Tab") {
        this.close();
        return;
      }
      this.#consume(event);
      if (direction !== undefined && !event.repeat) {
        this.#enter(direction, false);
      } else if (BACK_KEYS.includes(key)) {
        this.close();
      }
      return;
    }
    if (key === "Escape" && this.#host.panelOpen() && !this.#host.menuOpen()) {
      this.#consume(event);
      this.#host.showPanel(false);
      return;
    }
    const trigger = key === "Enter" || key === " " ? this.#settingsIn(event) : null;
    if (trigger !== null) {
      this.#consume(event);
      if (!event.repeat) {
        this.#trigger = trigger;
        this.#touch = false;
        this.#hold.start({ id: "key" });
      }
    }
  }

  #onKeyUp(event) {
    if (event.key !== "Enter" && event.key !== " ") {
      return;
    }
    const state = this.#hold.release("key");
    if (state === null) {
      return;
    }
    this.#consume(event);
    if (state === "early") {
      this.#trigger.click();
    }
  }
}
