import { elementRect } from "./fullscreen_geometry.mjs";

const OPEN = `.error[data-details="open"]`;
const PAGE = `.root .error.error[data-details="open"]`;
const FULL_SHEET = `.root[data-theme-full][data-theme-style="sheet"]`;
const FULL_DRAWER = `.root[data-theme-full][data-theme-style="drawer"]`;
const FULL_LIST = `.root[data-theme-full][data-theme-style="list"]`;
const WIDE_LIST = `${FULL_LIST}:not([data-theme-portrait])`;
const UPRIGHT_LIST = `.root[data-theme-portrait][data-theme-style="list"]`;
const UPRIGHT_SHEET = `.root[data-theme-portrait][data-theme-style="sheet"]`;
const LIST_ACTION = `.root[data-theme-style="list"]:not([data-layout="tv"]) .error[data-details] .error-actions button`;
const PLACE = "display: grid; grid-template-columns: minmax(0, 1fr); justify-items: inherit;";
const HIDDEN_FROM_SIGHT = "position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%);";

export const ERROR_DETAILS_STYLE = `
.error-summary, .error-aside, .error-actions {
  display: contents;
}
.error[data-details] .error-actions {
  display: flex;
  flex-wrap: wrap;
  justify-content: center;
  gap: var(--lux-error-details-action-gap);
  margin-top: var(--lux-error-retry-margin);
}
.error[data-details] .error-actions button.error-retry {
  margin-top: 0;
}
.error .error-actions button.error-more, .error .error-actions button.error-more:hover, .error .error-actions button.error-more:active {
  z-index: 1;
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: var(--lux-error-details-chevron-gap);
  background: var(--lux-error-details-action-surface);
  color: var(--lux-error-text);
  border-radius: var(--lux-error-retry-radius);
  font-size: var(--lux-error-retry-size);
  min-width: 0;
  min-height: 0;
  margin: 0;
  padding: var(--lux-error-retry-padding-y) var(--lux-error-retry-padding-x);
}
[data-touch-input] .error .error-actions button.error-more {
  min-height: var(--lux-error-touch-target);
  padding: var(--lux-error-touch-retry-padding);
}
.root[data-layout="tv"] .error .error-actions button.error-more:focus-visible {
  background: var(--lux-error-text);
  color: var(--lux-error-retry-text);
}
.error-more .icon {
  width: var(--lux-error-details-chevron-size);
  height: var(--lux-error-details-chevron-size);
  rotate: 90deg;
}
.error-more[aria-expanded="true"] .icon {
  rotate: -90deg;
}
.error-details-header {
  display: none;
}
.error-rows {
  box-sizing: border-box;
  width: var(--lux-error-details-width);
  max-width: 100%;
  margin: 0;
  padding: var(--lux-error-details-padding-block) var(--lux-error-details-padding-inline);
  border-radius: var(--lux-error-details-radius);
  background: var(--lux-error-details-surface);
  box-shadow: 0 var(--lux-error-details-shadow-offset) var(--lux-error-details-shadow-blur) var(--lux-error-details-shadow);
  font-size: var(--lux-error-details-font-size);
  line-height: var(--lux-error-details-leading);
  text-align: start;
}
.error-rows > div {
  display: flex;
  justify-content: space-between;
  gap: var(--lux-error-details-row-gap);
  padding: var(--lux-error-details-row-padding) 0;
}
.error-rows dt {
  opacity: var(--lux-error-details-label-opacity);
  white-space: nowrap;
}
.error-rows dd {
  margin: 0;
  min-width: 0;
  overflow-wrap: anywhere;
  text-align: end;
  -webkit-user-select: text;
  user-select: text;
}
${OPEN} .error-code {
  margin-top: var(--lux-error-details-code-margin);
}
@container (width >= 480px) {
  ${OPEN} .error-body { gap: var(--lux-error-details-gap); }
  ${OPEN} .error-summary { ${PLACE} gap: var(--lux-error-gap); }
  ${OPEN} .error-aside { ${PLACE} gap: var(--lux-error-details-aside-gap); }
  ${FULL_SHEET} .error-rows {
    width: var(--lux-error-details-sheet-width);
    padding: var(--lux-error-details-sheet-rule-padding) 0 0;
    border-top: var(--lux-error-details-rule-width) solid var(--lux-error-details-sheet-rule);
    border-radius: 0;
    background: none;
    box-shadow: none;
  }
  ${FULL_DRAWER} .error-aside { justify-self: stretch; }
  ${FULL_DRAWER} .error-actions.error-actions { justify-content: flex-start; }
  ${FULL_DRAWER} .error-rows {
    width: 100%;
    padding: var(--lux-error-details-drawer-rule-padding) 0 0;
    border-top: var(--lux-error-details-rule-width) solid var(--lux-error-details-drawer-rule);
    border-radius: 0;
    background: none;
    box-shadow: none;
  }
  ${FULL_DRAWER} .error-rows > div { display: block; padding: var(--lux-error-details-drawer-row-padding) 0; }
  ${FULL_DRAWER} .error-rows dt { font-size: var(--lux-error-details-drawer-label-size); }
  ${FULL_DRAWER} .error-rows dd { text-align: start; }
  ${FULL_LIST} .error-actions.error-actions { justify-content: flex-end; gap: var(--lux-error-details-list-action-gap); }
  ${FULL_LIST} .error-rows {
    padding: 0;
    border-radius: 0;
    background: none;
    box-shadow: none;
    font-size: var(--lux-error-details-list-font-size);
  }
  ${FULL_LIST} .error-rows > div { display: block; padding: var(--lux-error-details-list-row-padding) 0; }
  ${FULL_LIST} .error-rows dt { font-size: var(--lux-error-details-list-label-size); }
  ${WIDE_LIST} ${OPEN} .error-body {
    grid-template-columns: auto minmax(0, var(--lux-error-details-list-column));
    align-items: center;
    gap: var(--lux-error-details-list-column-gap);
    max-width: min(100%, var(--lux-error-details-list-width));
  }
  ${WIDE_LIST} ${OPEN} .error-aside { justify-items: start; text-align: start; }
  ${WIDE_LIST} .error-rows { width: 100%; }
  ${WIDE_LIST} .error-rows dd { text-align: start; }
  ${UPRIGHT_LIST} .error-rows { text-align: end; }
  ${UPRIGHT_SHEET} ${OPEN} .error-body {
    width: 100%;
    padding: var(--lux-error-details-portrait-sheet-padding-block) var(--lux-error-details-portrait-sheet-padding-inline);
  }
  .root[data-theme-portrait] ${OPEN} .error-aside { justify-self: stretch; }
  .root[data-theme-portrait]:not([data-theme-style="list"]) .error-rows { width: 100%; }
}
@container (480px <= width < 620px) {
  ${OPEN} .error-summary > :is(.error-icon, .error-symbol) { display: none; }
  ${OPEN} .error-message { ${HIDDEN_FROM_SIGHT} }
  ${OPEN} .error-body { gap: var(--lux-error-details-medium-gap); }
  ${OPEN} .error-rows { width: var(--lux-error-details-medium-surface-width); font-size: var(--lux-error-details-medium-font-size); }
  ${OPEN} .error-rows > div { padding: var(--lux-error-details-medium-row-padding) 0; }
  ${FULL_SHEET} ${OPEN} .error-rows { width: var(--lux-error-details-medium-surface-width); }
  ${FULL_DRAWER} ${OPEN} .error-rows > div, ${FULL_LIST} ${OPEN} .error-rows > div { padding: var(--lux-error-details-medium-row-padding) 0; }
  ${FULL_SHEET} ${OPEN} .error-body { padding: var(--lux-error-details-medium-sheet-padding-block) var(--lux-error-details-medium-sheet-padding-inline); }
  ${FULL_DRAWER} ${OPEN} .error-body { padding: var(--lux-error-details-medium-drawer-padding-block) var(--lux-error-details-medium-drawer-padding-inline); }
  ${FULL_DRAWER} ${OPEN} .error-rows { width: 100%; }
  ${FULL_DRAWER} ${OPEN} .error-rows > div { display: flex; }
  ${FULL_DRAWER} ${OPEN} .error-rows dd { text-align: end; }
  ${WIDE_LIST} ${OPEN} { padding: var(--lux-error-details-medium-list-padding-block) var(--lux-error-details-medium-list-padding-inline); }
  ${WIDE_LIST} ${OPEN} .error-body {
    grid-template-columns: auto minmax(0, var(--lux-error-details-medium-list-column));
    gap: var(--lux-error-details-medium-list-column-gap);
  }
  ${WIDE_LIST} ${OPEN} .error-actions.error-actions { flex-direction: column; align-items: flex-end; gap: var(--lux-error-details-medium-list-action-gap); }
  ${WIDE_LIST} ${OPEN} .error-rows { width: 100%; font-size: var(--lux-error-details-medium-list-font-size); }
}
${LIST_ACTION}:is(.error-retry, .error-more) {
  background: none;
  color: var(--lux-error-text);
  padding: var(--lux-error-list-retry-padding) 0;
  font-size: var(--lux-error-list-retry-size);
}
${LIST_ACTION}.error-more {
  font-weight: 500;
  opacity: var(--lux-error-details-list-action-opacity);
}
@container (width < 480px) {
  .error[data-details] .error-actions { margin-top: var(--lux-error-compact-retry-margin); }
}
@container (width < 340px) {
  ${LIST_ACTION}:is(.error-retry, .error-more) { font-size: var(--lux-error-list-short-retry-size); }
}
@container (240px <= width < 480px) {
  ${PAGE} {
    justify-items: center;
    align-content: safe center;
    padding: var(--lux-error-compact-padding-block) var(--lux-error-compact-padding);
    background: var(--lux-error-compact-scrim);
  }
  ${PAGE} .error-body {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    justify-items: stretch;
    gap: var(--lux-error-details-page-gap);
    width: fit-content;
    max-width: 100%;
    padding: 0;
    border: 0;
    border-radius: 0;
    background: none;
    -webkit-backdrop-filter: none;
    backdrop-filter: none;
    text-align: start;
  }
  ${PAGE} .error-summary > * { display: none; }
  ${PAGE} .error-details-header {
    display: flex;
    align-items: center;
    gap: var(--lux-error-details-page-head-gap);
    height: var(--lux-error-details-page-head-height);
    font-size: var(--lux-error-details-page-head-size);
    font-weight: 600;
  }
  ${PAGE} button.error-back {
    position: relative;
    display: grid;
    place-items: center;
    width: var(--lux-error-details-page-icon-size);
    height: var(--lux-error-details-page-icon-size);
    min-width: 0;
    min-height: 0;
    padding: 0;
    background: none;
    color: var(--lux-error-text);
  }
  ${PAGE} button.error-back::before {
    content: "";
    position: absolute;
    inset: calc(-1 * var(--lux-error-details-page-back-inset));
  }
  ${PAGE} .error-back .icon { width: var(--lux-error-details-page-icon-size); height: var(--lux-error-details-page-icon-size); }
  ${PAGE} .error-rows {
    width: auto;
    padding: 0;
    border: 0;
    border-radius: 0;
    background: none;
    box-shadow: none;
    font-size: var(--lux-error-details-page-font-size);
  }
  ${PAGE} .error-rows > div { display: flex; padding: var(--lux-error-details-page-row-padding) 0; }
  ${PAGE} .error-rows dt { font-size: inherit; }
  ${PAGE} .error-rows dd { text-align: end; }
  ${PAGE} .error-code { justify-self: start; margin-top: var(--lux-error-details-page-code-margin); }
}
@container (240px <= width < 340px) {
  ${PAGE} .error-rows { font-size: var(--lux-error-details-page-short-font-size); }
  ${PAGE} .error-rows > div { padding: var(--lux-error-details-page-short-row-padding) 0; }
  ${PAGE} .error-details-header {
    height: var(--lux-error-details-page-short-head-height);
    font-size: var(--lux-error-details-page-short-head-size);
  }
}
@container (width < 240px) {
  .error .error-actions button.error-more, .error .error-details { display: none; }
}
`;

const ERROR_MOTION_EASING = "cubic-bezier(.2,.9,.25,1)";
const ERROR_MOTION_PARTS = [".error-symbol", ".error-title", ".error-message", ".error-actions", ".error-code"];

export class ErrorDetailsMotion {
  #animations = [];
  #rect;

  constructor({ rect = elementRect } = {}) {
    this.#rect = rect;
  }

  capture(error) {
    const body = error.querySelector(".error-body");
    const parts = ERROR_MOTION_PARTS.flatMap((selector) => [...error.querySelectorAll(selector)])
      .filter((node) => node.getClientRects().length > 0)
      .map((node) => [node, this.#rect(node)]);
    return { body, box: this.#rect(body), parts };
  }

  stop() {
    for (const animation of this.#animations) animation.cancel();
    this.#animations = [];
  }

  move(error, before, open) {
    this.stop();
    const root = error.closest(".root");
    const width = root.clientWidth;
    const box = this.#rect(before.body);
    if (open && width >= 240 && width < 480) {
      this.#animate(before.body, [{ opacity: 0, translate: "28px 0" }, {}], 190);
    } else if (root.hasAttribute("data-theme-full") && root.dataset.themeStyle === "sheet"
        && width >= 480 && Math.abs(box.height - before.box.height) > 1) {
      this.#animate(before.body, [
        { height: `${before.box.height}px`, overflow: "hidden", alignContent: "start" },
        { height: `${box.height}px`, overflow: "hidden", alignContent: "start" },
      ], 200);
    } else {
      for (const [node, old] of before.parts) {
        if (node.getClientRects().length === 0) continue;
        const next = this.#rect(node);
        const dx = old.left - next.left;
        const dy = old.top - next.top;
        if (Math.abs(dx) + Math.abs(dy) > 1) {
          this.#animate(node, [{ translate: `${dx}px ${dy}px` }, {}], 200);
        }
      }
    }
    if (open) {
      const rows = error.querySelector(".error-rows");
      const from = root.dataset.themeStyle === "list" && !root.hasAttribute("data-theme-portrait")
        ? "24px 0" : "0 -8px";
      this.#animate(rows, [{ opacity: 0, translate: from }, {}], 200);
    }
  }

  #animate(node, frames, duration) {
    const animation = node.animate(frames, { duration, easing: ERROR_MOTION_EASING, fill: "backwards" });
    this.#animations.push(animation);
    animation.onfinish = () => {
      this.#animations = this.#animations.filter((item) => item !== animation);
    };
  }
}

export class ErrorDetails {
  #element;
  #list;
  #heading;
  #label;
  #drawn = "";
  #motion;

  constructor({ element, moreIcon, backIcon, toggle, rect }) {
    this.#motion = new ErrorDetailsMotion({ rect });
    this.#element = element;
    this.#label = element("span");
    this.more = element("button", { class: "error-more", type: "button", part: "error-details-toggle", hidden: "" },
      [this.#label, moreIcon]);
    this.back = element("button", { class: "error-back", type: "button", part: "error-details-back" }, [backIcon]);
    this.#heading = element("span");
    this.#list = element("dl", { class: "error-rows" });
    this.panel = element("div", { class: "error-details", part: "error-details", hidden: "" },
      [element("div", { class: "error-details-header" }, [this.back, this.#heading]), this.#list]);
    this.more.addEventListener("click", toggle);
    this.back.addEventListener("click", toggle);
  }

  get open() {
    return !this.panel.hidden;
  }

  render(error, details, text, motion = true) {
    const open = details !== null && details.open === true;
    const changed = details !== null && error.dataset.details !== undefined &&
      (error.dataset.details === "open") !== open;
    const before = changed && motion ? this.#motion.capture(error) : null;
    if (details === null || !motion) this.#motion.stop();
    this.more.hidden = details === null;
    this.panel.hidden = !open;
    if (details === null) {
      delete error.dataset.details;
      this.#drawn = "";
      this.#list.replaceChildren();
      return [];
    }
    error.dataset.details = open ? "open" : "closed";
    this.more.setAttribute("aria-expanded", String(open));
    this.#label.textContent = text(open ? "error.hide_details" : "error.details");
    this.back.setAttribute("aria-label", text("error.back"));
    this.#heading.textContent = text("error.details_title");
    const rows = details.rows.map((row) => [
      text(row.label_key),
      row.limit > 0 ? text("error.detail.attempts_of", { count: row.value, limit: row.limit }) : row.value,
    ]);
    const drawn = JSON.stringify(rows);
    if (drawn !== this.#drawn) {
      this.#drawn = drawn;
      this.#list.replaceChildren(...rows.map(([label, value]) => this.#element("div", {}, [
        this.#element("dt", { text: label }),
        this.#element("dd", { text: value, dir: "auto" }),
      ])));
    }
    if (before !== null) this.#motion.move(error, before, open);
    return open ? rows.map(([label, value]) => `${label}: ${value}`) : [];
  }
}
