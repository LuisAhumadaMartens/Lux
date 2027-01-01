export const LINE_GLIDE_US = 170_000;
export const SEEK_JUMP_US = 750_000;

const SCALE_CHANGE = 0.1;

function residual(sinceUs) {
  if (sinceUs >= LINE_GLIDE_US) return 0;
  const left = 1 - Math.max(sinceUs, 0) / LINE_GLIDE_US;
  return left * left * left;
}

function unit(value) {
  return Math.min(1, Math.max(0, value));
}

export class LineMotion {
  #seen = false;
  #held = false;
  #pointing = false;
  #gliding = false;
  #softening = false;
  #value = 0;
  #rate = 0;
  #fractionPerUnit = 1;
  #seenAt = 0;
  #glideOffset = 0;
  #glideAt = 0;
  #softOffset = 0;
  #softEnd = 0;
  #softAt = 0;

  get active() {
    return this.#gliding || this.#softening;
  }

  reset() {
    this.#seen = false;
    this.#pointing = false;
    this.#gliding = false;
    this.#softening = false;
  }

  update({ target, value, ratePerUs = 0, tolerance = 0, fractionPerUnit = 1, pointer = null, held = false, still = false }, nowUs) {
    const otherLine = Math.abs(fractionPerUnit - this.#fractionPerUnit) > this.#fractionPerUnit * SCALE_CHANGE;
    const fresh = !this.#seen || otherLine;
    if (fresh || still) {
      this.#glideOffset = 0;
      this.#softOffset = 0;
    } else if (held && this.#held && value !== this.#value) {
      this.#glideOffset = 0;
    } else {
      const since = nowUs - this.#seenAt;
      const expected = this.#value + this.#rate * since;
      const landed = held && !this.#held;
      const jumped = !held && !this.#held && Math.abs(value - expected) > tolerance
        && Math.abs(value - (this.#value + ratePerUs * since)) > tolerance;
      if (landed || jumped) {
        this.#glideOffset = this.#glideAtTime(nowUs) + (expected - value) * fractionPerUnit;
        this.#glideAt = nowUs;
      }
    }
    this.#seen = true;
    this.#held = held;
    this.#value = value;
    this.#rate = ratePerUs;
    this.#seenAt = nowUs;
    this.#fractionPerUnit = fractionPerUnit;

    const dot = unit(target + this.#glideAtTime(nowUs));
    this.#gliding = this.#glideOffset !== 0 && nowUs - this.#glideAt < LINE_GLIDE_US;

    let soft = null;
    if (pointer !== null) {
      if (!this.#pointing) {
        const from = this.#softening ? dot + this.#softAtTime(nowUs) : dot;
        this.#pointing = true;
        this.#softOffset = fresh || still ? 0 : from - pointer;
        this.#softAt = nowUs;
      }
      soft = unit(pointer + this.#softAtTime(nowUs));
      this.#softEnd = soft;
      this.#softening = this.#softOffset !== 0 && nowUs - this.#softAt < LINE_GLIDE_US;
    } else {
      if (this.#pointing) {
        this.#pointing = false;
        this.#softOffset = fresh || still ? 0 : this.#softEnd - dot;
        this.#softAt = nowUs;
      }
      this.#softening = this.#softOffset !== 0 && nowUs - this.#softAt < LINE_GLIDE_US;
      if (this.#softening) soft = unit(dot + this.#softAtTime(nowUs));
    }
    return { dot, solid: soft === null ? dot : Math.min(dot, soft), soft };
  }

  #glideAtTime(nowUs) {
    return this.#glideOffset * residual(nowUs - this.#glideAt);
  }

  #softAtTime(nowUs) {
    return this.#softOffset * residual(nowUs - this.#softAt);
  }
}

export function watchDragEnds({ view, document, signal, drag, lose }) {
  if (view === null || view === undefined) return;
  const mouse = () => {
    const held = drag();
    return held === null || held.type === "touch" ? null : held;
  };
  const end = () => {
    if (drag() !== null) lose();
  };
  const capture = { capture: true, signal };
  view.addEventListener("pointermove", (event) => {
    if (event.pointerType === "touch" || (event.buttons & 1) !== 0) return;
    if (mouse()?.id === event.pointerId) lose();
  }, capture);
  view.addEventListener("contextmenu", (event) => {
    const held = drag();
    if (held?.type === "touch") {
      event.preventDefault();
      event.stopPropagation();
    } else if (mouse() !== null && event.button === 2 && (!event.pointerType || event.pointerType === "mouse")) {
      lose();
    }
  }, capture);
  view.addEventListener("pagehide", end, capture);
  view.addEventListener("dragstart", end, capture);
  view.addEventListener("blur", (event) => {
    if (event.target === view) end();
  }, { signal });
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) end();
  }, { signal });
  document.documentElement?.addEventListener("pointerleave", (event) => {
    const held = mouse();
    if (held !== null && held.id === event.pointerId && !held.captured()) lose();
  }, { signal });
}
