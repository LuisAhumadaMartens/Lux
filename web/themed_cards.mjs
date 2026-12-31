const STYLES = new Set(["panel", "sheet", "drawer", "list"]);
const EASE = "cubic-bezier(.2, .9, .25, 1)";
const LIST = `.root[data-theme-style="list"]`;
const FULL_SHEET = `.root[data-theme-full][data-theme-style="sheet"]`;
const FULL_DRAWER = `.root[data-theme-full][data-theme-style="drawer"]`;
const FULL_LIST = `.root[data-theme-full][data-theme-style="list"]`;
const UPRIGHT = `.root[data-theme-portrait][data-theme-style]`;
const UPRIGHT_DRAWER = `.root[data-theme-portrait][data-theme-style="drawer"]`;
const UPRIGHT_LIST = `.root[data-theme-portrait][data-theme-style="list"]`;
const WIDE_DRAWER = `.root[data-theme-full][data-theme-style="drawer"]:not([data-theme-portrait])`;
const SMALL_LIST = `.root[data-theme-style="list"]:not([data-theme-full])`;
const PLAIN_RETRY = `${LIST}:not([data-layout="tv"]) button.error-retry`;
const MOVING = `:not([data-motion="reduced"]) .error:not([hidden])`;
const listScrim = (side) => `linear-gradient(to ${side}, var(--lux-error-list-scrim-near) 30%, var(--lux-error-list-scrim-middle) 62%, var(--lux-error-list-scrim-far))`;

export function themeStyle(name) {
  return STYLES.has(name) ? name : null;
}

export function applyThemeStyle(root, name, { width, height, fullWidth }) {
  const style = themeStyle(name);
  if (style === null) root.removeAttribute("data-theme-style");
  else root.setAttribute("data-theme-style", style);
  const portrait = style !== null && height > width;
  root.toggleAttribute("data-theme-portrait", portrait);
  root.toggleAttribute("data-theme-full", style !== null && (portrait || width >= fullWidth));
}

export const THEMED_ERROR_STYLE = `
@container (width < 480px) {
  ${UPRIGHT} .error { padding: var(--lux-error-padding); background: var(--lux-error-scrim); }
  ${UPRIGHT} .error-body { gap: var(--lux-error-gap); }
  ${UPRIGHT} .error-summary > :is(.error-icon, .error-symbol) { width: var(--lux-error-icon-size); height: var(--lux-error-icon-size); }
  ${UPRIGHT} .error-title { font-size: var(--lux-error-title-size); }
  ${UPRIGHT} .error-message { font-size: var(--lux-error-advice-size); }
  ${UPRIGHT} button.error-retry { margin-top: var(--lux-error-retry-margin); }
  ${UPRIGHT} .error-code { margin-top: var(--lux-error-code-margin); }
}
${FULL_SHEET} .error { background: var(--lux-error-sheet-scrim); }
${FULL_SHEET} .error-body {
  box-sizing: border-box;
  padding: var(--lux-error-sheet-padding-block) var(--lux-error-sheet-padding-inline);
  border: var(--lux-error-sheet-border-width) solid var(--lux-error-sheet-border);
  border-radius: var(--lux-error-sheet-radius);
  background: var(--lux-error-sheet-surface);
  -webkit-backdrop-filter: blur(var(--lux-error-sheet-blur));
  backdrop-filter: blur(var(--lux-error-sheet-blur));
}
${FULL_DRAWER} .error {
  padding: 0;
  justify-items: end;
  align-content: stretch;
  background: var(--lux-error-drawer-scrim);
}
${FULL_DRAWER} .error-body {
  box-sizing: border-box;
  width: var(--lux-error-drawer-width);
  padding: var(--lux-error-drawer-padding);
  align-content: center;
  justify-items: start;
  text-align: start;
  background: var(--lux-error-drawer-surface);
}
${FULL_LIST} .error {
  padding: var(--lux-error-list-padding-block) var(--lux-error-list-padding-inline);
  justify-items: end;
  background: ${listScrim("left")};
}
${FULL_LIST}[dir="rtl"] .error { background: ${listScrim("right")}; }
${FULL_LIST} .error-body { justify-items: end; max-width: min(100%, var(--lux-error-list-width)); text-align: end; }
${FULL_LIST} .error-summary > :is(.error-icon, .error-symbol) { display: none; }
${FULL_LIST} .error-title { font-size: var(--lux-error-list-title-size); letter-spacing: var(--lux-error-list-title-tracking); }
${FULL_LIST} .error-message { font-size: var(--lux-error-list-advice-size); }
${UPRIGHT_DRAWER} .error { justify-items: stretch; align-content: end; }
${UPRIGHT_DRAWER} .error-body {
  width: auto;
  max-width: none;
  border-radius: var(--lux-error-drawer-radius) var(--lux-error-drawer-radius) 0 0;
}
${UPRIGHT_LIST} .error { padding-inline: var(--lux-error-list-portrait-padding-inline); }
${PLAIN_RETRY} {
  background: none;
  color: var(--lux-error-text);
  padding: var(--lux-error-list-retry-padding) 0;
  font-size: var(--lux-error-list-retry-size);
  font-weight: 600;
}
@container (width < 340px) {
  ${PLAIN_RETRY} { font-size: var(--lux-error-list-short-retry-size); }
}
@container (width < 240px) {
  ${PLAIN_RETRY} { font-size: var(--lux-error-list-tiny-retry-size); }
}
.root[data-theme-style="sheet"]${MOVING} { animation: error-scrim 160ms linear; }
.root[data-theme-style="sheet"]${MOVING} .error-body { animation: error-appear 160ms linear, error-arrive 220ms ${EASE}; }
${WIDE_DRAWER}${MOVING} .error-body { animation: error-slide 220ms ${EASE}; }
${WIDE_DRAWER}[dir="rtl"]${MOVING} .error-body { animation-name: error-slide-rtl; }
${LIST}${MOVING} .error-body { animation: error-nudge 220ms ${EASE}; }
${LIST}[dir="rtl"]${MOVING} .error-body { animation-name: error-nudge-rtl; }
@media (prefers-reduced-motion: reduce) {
  .root[data-theme-style]:not([data-motion]) .error:not([hidden]),
  .root[data-theme-style]:not([data-motion]) .error:not([hidden]) .error-body { animation: none !important; }
}
@keyframes error-scrim { from { background-color: transparent; } }
@keyframes error-slide { from { translate: 100% 0; } }
@keyframes error-slide-rtl { from { translate: -100% 0; } }
@keyframes error-nudge { from { translate: var(--lux-error-list-arrival) 0; } }
@keyframes error-nudge-rtl { from { translate: calc(-1 * var(--lux-error-list-arrival)) 0; } }
`;

export const THEMED_NOTICE_STYLE = `
.root[data-theme-style="sheet"] .notice {
  border: var(--lux-notice-sheet-border-width) solid var(--lux-notice-sheet-border);
  background: var(--lux-notice-sheet-surface);
  -webkit-backdrop-filter: blur(var(--lux-notice-sheet-blur)) saturate(var(--lux-notice-sheet-saturation));
  backdrop-filter: blur(var(--lux-notice-sheet-blur)) saturate(var(--lux-notice-sheet-saturation));
}
.root[data-theme-style="drawer"] .notice { background: var(--lux-notice-drawer-surface); }
.root[data-theme-style="list"] .notice {
  padding: var(--lux-notice-list-padding-block) 0;
  background: none;
  box-shadow: none;
  font-size: var(--lux-notice-list-font-size);
  text-shadow: 0 var(--lux-notice-list-shadow-offset) var(--lux-notice-list-shadow-blur) var(--lux-notice-list-shadow), 0 0 var(--lux-notice-list-glow-blur) var(--lux-notice-list-glow);
}
.root[data-theme-style="list"] .notice > .icon, .root[data-theme-style="list"] .notice > svg { display: none; }
.root[data-theme-style="list"] .notice::before {
  content: "";
  position: absolute;
  z-index: -1;
  inset: calc(-1 * var(--lux-notice-list-halo-top)) calc(-1 * var(--lux-notice-list-halo-end)) calc(-1 * var(--lux-notice-list-halo-bottom)) calc(-1 * var(--lux-notice-list-halo-start));
  background: radial-gradient(farthest-side at 0 0, var(--lux-notice-list-halo) 40%, transparent);
  pointer-events: none;
}
${FULL_SHEET} .notice { border-radius: var(--lux-notice-sheet-radius); }
${FULL_SHEET}:not([data-theme-portrait], :has(.stats:not([hidden]))) .notice {
  left: 50%;
  right: auto;
  width: max-content;
  transform: translateX(-50%);
}
${FULL_DRAWER} .notice { border-radius: var(--lux-notice-radius) 0 0 var(--lux-notice-radius); }
${WIDE_DRAWER} .notice { left: auto; right: 0; inset-block-start: var(--lux-notice-drawer-inset); }
${FULL_LIST}:not([data-theme-portrait], :has(.stats:not([hidden]))) .notice {
  left: var(--lux-notice-list-inset-inline);
  inset-block-start: var(--lux-notice-list-inset-block);
}
@container (width < 480px) {
  ${SMALL_LIST} .notice {
    padding: var(--lux-notice-compact-padding-block) var(--lux-notice-compact-padding-inline);
    font-size: var(--lux-notice-compact-font-size);
  }
}
@container (width < 340px) {
  ${SMALL_LIST} .notice { font-size: var(--lux-notice-short-font-size); }
}
@container (width < 240px) {
  ${SMALL_LIST} .notice {
    padding: var(--lux-notice-tiny-padding-block) var(--lux-notice-tiny-padding-inline);
    font-size: var(--lux-notice-tiny-font-size);
  }
}
${UPRIGHT} .notice {
  inset-block-start: var(--lux-notice-portrait-inset);
  left: var(--lux-notice-portrait-inset);
  right: var(--lux-notice-portrait-inset);
  width: auto;
  max-width: none;
  padding: var(--lux-notice-padding-block) var(--lux-notice-padding-inline);
  font-size: var(--lux-notice-font-size);
}
${UPRIGHT_LIST} .notice {
  inset-block-start: var(--lux-notice-list-portrait-inset);
  left: var(--lux-notice-list-portrait-inset);
  right: var(--lux-notice-list-portrait-inset);
  padding: var(--lux-notice-list-padding-block) 0;
  font-size: var(--lux-notice-list-font-size);
}
`;
