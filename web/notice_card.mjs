const TEXT_KEYS = Object.freeze({
  3001: "notice.incomplete",
  4004: "notice.hdr_lost",
  6001: "notice.subtitles",
  8004: "notice.behind_live",
});

const KIND_KEYS = Object.freeze({
  connection_lost: "notice.connection_lost",
  connection_restored: "notice.connection_restored",
});

const ENTER = { duration: 200, easing: "cubic-bezier(.2, .9, .25, 1)", fill: "backwards" };
const LEAVE = { duration: 120, easing: "cubic-bezier(.4, 0, .9, .6)", fill: "forwards" };

export const NOTICE_STYLE = `
.notice {
  position: absolute;
  z-index: var(--lux-layer-controls);
  inset-block-start: var(--lux-notice-inset);
  left: var(--lux-notice-inset);
  box-sizing: border-box;
  max-width: min(var(--lux-notice-max-width), 100% - var(--lux-notice-inset) * 2);
  display: flex;
  align-items: center;
  gap: var(--lux-notice-gap);
  padding: var(--lux-notice-padding-block) var(--lux-notice-padding-inline);
  border-radius: var(--lux-notice-radius);
  background: var(--lux-notice-surface);
  box-shadow: 0 var(--lux-notice-shadow-offset) var(--lux-notice-shadow-blur) var(--lux-notice-shadow);
  color: var(--lux-notice-text);
  font: 500 var(--lux-notice-font-size)/var(--lux-notice-leading) Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
  text-align: start;
  overflow-wrap: anywhere;
  -webkit-font-smoothing: antialiased;
}
.root[data-lux-fonts] .notice {
  font-family: var(--lux-typography-font_family-ui);
}
.notice[hidden], .notice button[hidden], .notice code[hidden] {
  display: none;
}
.notice code {
  font: inherit;
  font-size: var(--lux-notice-code-font-size);
  opacity: var(--lux-notice-code-opacity);
  white-space: nowrap;
}
.notice > .icon, .notice > svg {
  flex: none;
  width: var(--lux-notice-icon-size);
  height: var(--lux-notice-icon-size);
}
.notice button {
  position: relative;
  flex: none;
  display: grid;
  place-items: center;
  width: var(--lux-notice-close-size);
  height: var(--lux-notice-close-size);
  min-width: 0;
  min-height: 0;
  margin: 0;
  padding: 0;
  border: 0;
  border-radius: 0;
  background: none;
  color: inherit;
  opacity: var(--lux-notice-close-opacity);
  cursor: pointer;
}
.notice button > * {
  width: var(--lux-notice-close-icon-size);
  height: var(--lux-notice-close-icon-size);
}
.root[data-touch-input] .notice button::before {
  content: "";
  position: absolute;
  inset: calc(-1 * var(--lux-notice-close-hit-inset));
}
.root:has(.stats:not([hidden])) .notice {
  left: auto;
  right: var(--lux-notice-inset);
}
@container (width < 480px) {
  .notice {
    inset-block-start: var(--lux-notice-compact-inset);
    left: var(--lux-notice-compact-inset);
    right: var(--lux-notice-compact-inset);
    max-width: none;
    padding: var(--lux-notice-compact-padding-block) var(--lux-notice-compact-padding-inline);
    border-radius: var(--lux-notice-compact-radius);
    font-size: var(--lux-notice-compact-font-size);
  }
}
@container (width < 340px) {
  .notice {
    font-size: var(--lux-notice-short-font-size);
  }
  :where(.root:not([data-theme-portrait][data-theme-style="list"])) .notice :is(button, code) {
    display: none;
  }
}
@container (width < 240px) {
  .notice {
    padding: var(--lux-notice-tiny-padding-block) var(--lux-notice-tiny-padding-inline);
    font-size: var(--lux-notice-tiny-font-size);
  }
  .notice > .icon, .notice > svg {
    display: none;
  }
  .root:has(.notice:not([hidden])) .centre-play {
    opacity: 0;
  }
}
@container (aspect-ratio < 1) {
  .root[data-layout="mobile"] .notice {
    inset-block-start: var(--lux-notice-portrait-inset);
    left: var(--lux-notice-portrait-inset);
    right: var(--lux-notice-portrait-inset);
    max-width: none;
  }
}
`;

export class NoticeCard {
  #icon;
  #text;
  #code;
  #close;
  #card;
  #leaving = null;

  constructor({ element, icon, closeIcon, dismiss }) {
    this.#icon = icon;
    this.#text = element("span", { class: "notice-text" });
    this.#code = element("code", { class: "notice-code", hidden: "" });
    this.#close = element("button", { type: "button", class: "notice-close", part: "notice-close" }, [closeIcon]);
    this.#close.addEventListener("click", dismiss);
    this.#card = element("div", { class: "notice", part: "notice", hidden: "" }, [this.#icon, this.#text, this.#code, this.#close]);
    this.host = element("div", { class: "notice-host", "aria-live": "polite", "aria-atomic": "true" }, [this.#card]);
  }

  get card() {
    return this.#card;
  }

  get closeButton() {
    return this.#close;
  }

  keyFor(notice) {
    if (notice === null) return undefined;
    return notice.kind === undefined ? TEXT_KEYS[notice.code] : KIND_KEYS[notice.kind];
  }

  show(text, { code, dismissLabel, dismissible, animate, fromSide }) {
    const entering = this.#card.hidden || this.#leaving !== null;
    this.#cancelLeave();
    if (this.#text.textContent !== text) this.#text.textContent = text;
    this.#code.hidden = code === undefined;
    if (code !== undefined && this.#code.textContent !== code) this.#code.textContent = code;
    this.#close.hidden = !dismissible;
    this.#close.setAttribute("aria-label", dismissLabel);
    this.#card.hidden = false;
    if (entering && animate && typeof this.#card.animate === "function") {
      this.#card.animate([{ opacity: 0, translate: fromSide ? "40px 0" : "0 -10px" }, {}], ENTER);
    }
  }

  hide(animate) {
    if (this.#card.hidden) return;
    if (!animate || typeof this.#card.animate !== "function") {
      this.#cancelLeave();
      this.#card.hidden = true;
      return;
    }
    if (this.#leaving !== null) return;
    this.#card.inert = true;
    const leaving = this.#card.animate([{}, { opacity: 0, translate: "0 -6px" }], LEAVE);
    this.#leaving = leaving;
    leaving.finished.then(() => {
      if (this.#leaving !== leaving) return;
      this.#card.hidden = true;
      this.#cancelLeave();
    }, () => {});
  }

  #cancelLeave() {
    const leaving = this.#leaving;
    this.#leaving = null;
    leaving?.cancel();
    this.#card.inert = false;
  }
}

const LANDSCAPE = ".root:not([data-upright], [data-theme-portrait])";

export const RECONNECT_STYLE = `
.reconnecting {
  position: absolute;
  z-index: var(--lux-layer-controls);
  left: var(--lux-reconnect-inset);
  right: var(--lux-reconnect-inset);
  top: calc(50% + var(--lux-reconnect-offset) * var(--reconnect-scale, 1));
  color: var(--lux-notice-text);
  font: calc(var(--lux-reconnect-font-size) * var(--reconnect-scale, 1))/var(--lux-reconnect-leading) Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
  text-align: center;
  text-shadow: 0 var(--lux-reconnect-shadow-offset) var(--lux-reconnect-shadow-blur) var(--lux-reconnect-shadow);
  pointer-events: none;
  -webkit-font-smoothing: antialiased;
}
.root[data-lux-fonts] .reconnecting {
  font-family: var(--lux-typography-font_family-ui);
}
.reconnecting-body {
  display: contents;
}
.root[data-themed-reconnect] .reconnecting-body {
  display: inline-block;
  box-sizing: border-box;
  max-width: 100%;
  padding: var(--lux-notice-padding-block) var(--lux-notice-padding-inline);
  border-radius: var(--lux-notice-radius);
  background: var(--lux-notice-surface);
  box-shadow: 0 var(--lux-notice-shadow-offset) var(--lux-notice-shadow-blur) var(--lux-notice-shadow);
  overflow-wrap: anywhere;
}
.root[data-themed-reconnect] .reconnecting {
  font-weight: var(--lux-typography-font_weight-regular);
}
.root[data-themed-reconnect][data-theme-style="sheet"] .reconnecting-body {
  border: var(--lux-notice-sheet-border-width) solid var(--lux-notice-sheet-border);
  border-radius: var(--lux-notice-sheet-radius);
  background: var(--lux-notice-sheet-surface);
  -webkit-backdrop-filter: blur(var(--lux-notice-sheet-blur)) saturate(var(--lux-notice-sheet-saturation));
  backdrop-filter: blur(var(--lux-notice-sheet-blur)) saturate(var(--lux-notice-sheet-saturation));
}
.root[data-themed-reconnect][data-theme-style="drawer"] .reconnecting-body {
  background: var(--lux-notice-drawer-surface);
}
.root[data-themed-reconnect][data-theme-style="list"] .reconnecting-body {
  background: none;
  box-shadow: none;
  text-shadow: 0 var(--lux-notice-list-shadow-offset) var(--lux-notice-list-shadow-blur) var(--lux-notice-list-shadow), 0 0 var(--lux-notice-list-glow-blur) var(--lux-notice-list-glow);
}
.root[data-layout="tv"] .reconnecting {
  --reconnect-scale: var(--lux-reconnect-television-scale);
}
.reconnecting[hidden], .reconnecting small[hidden] {
  display: none;
}
.reconnecting small {
  display: block;
  font-size: calc(var(--lux-reconnect-detail-font-size) * var(--reconnect-scale, 1));
  opacity: var(--lux-reconnect-detail-opacity);
  font-variant-numeric: tabular-nums;
}
.root[data-reconnecting] .picture {
  filter: brightness(var(--lux-reconnect-brightness));
}
.root[data-reconnecting]:has(.stats:not([hidden])) .spinner {
  left: calc(var(--lux-reconnect-statistics-spinner-centre) * 100%);
}
.root:has(.stats:not([hidden])) .reconnecting {
  left: calc(var(--lux-reconnect-statistics-text-centre) * 100%);
}
@container (width < 620px) {
  .root:has(.stats:not([hidden])) .reconnecting, .root[data-reconnecting]:has(.stats:not([hidden])) .spinner {
    display: none;
  }
}
@container (340px <= width < 620px) {
  ${LANDSCAPE}[data-control-glass] .reconnecting-attempt:not([hidden]) {
    display: inline;
    margin-inline-start: var(--lux-reconnect-inline-gap);
  }
}
@container (width < 480px) {
  ${LANDSCAPE} .reconnecting {
    top: calc(50% + var(--lux-reconnect-compact-offset));
    font-size: var(--lux-reconnect-compact-font-size);
  }
  ${LANDSCAPE}[data-reconnecting] .spinner {
    top: calc(50% - var(--lux-reconnect-compact-offset));
  }
}
@container (width < 340px) {
  ${LANDSCAPE} .reconnecting {
    top: calc(var(--lux-reconnect-short-spinner-centre) * 100% + var(--lux-reconnect-short-offset));
  }
  ${LANDSCAPE} .reconnecting small {
    display: none;
  }
  ${LANDSCAPE}[data-reconnecting] .spinner {
    top: calc(var(--lux-reconnect-short-spinner-centre) * 100%);
  }
}
@container (width < 240px) {
  ${LANDSCAPE} .reconnecting {
    font-size: var(--lux-reconnect-tiny-font-size);
  }
  ${LANDSCAPE}[data-reconnecting] .spinner {
    width: var(--lux-reconnect-tiny-spinner-size);
    height: var(--lux-reconnect-tiny-spinner-size);
    margin: calc(var(--lux-reconnect-tiny-spinner-size) / -2) 0 0 calc(var(--lux-reconnect-tiny-spinner-size) / -2);
  }
}
`;

export class ReconnectStatus {
  #text;
  #detail;
  #node;

  constructor({ element }) {
    this.#text = element("span", { class: "reconnecting-text" });
    this.#detail = element("small", { class: "reconnecting-attempt", hidden: "" });
    const body = element("div", { class: "reconnecting-body" }, [this.#text, this.#detail]);
    this.#node = element("div", { class: "reconnecting", part: "reconnecting", role: "status", hidden: "" }, [body]);
  }

  get node() {
    return this.#node;
  }

  show(text, detail) {
    this.#node.hidden = false;
    if (this.#text.textContent !== text) this.#text.textContent = text;
    this.#detail.hidden = detail === undefined;
    if (detail !== undefined && this.#detail.textContent !== detail) this.#detail.textContent = detail;
  }

  hide() {
    this.#node.hidden = true;
  }
}
