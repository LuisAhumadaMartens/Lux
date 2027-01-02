const STYLES = new Set(["panel", "sheet", "drawer", "list"]);
const EASE = "cubic-bezier(.2, .9, .25, 1)";
function cardSelectors(name) {
  const attribute = `data-${name}-style`;
  const sheet = `.root[${attribute}="sheet"]`;
  const drawer = `.root[${attribute}="drawer"]`;
  const list = `.root[${attribute}="list"]`;
  return {
    themed: `.root[${attribute}]`,
    sheet,
    drawer,
    list,
    fullSheet: `${sheet}[data-theme-full]`,
    fullDrawer: `${drawer}[data-theme-full]`,
    fullList: `${list}[data-theme-full]`,
    upright: `.root[${attribute}][data-theme-portrait]`,
    uprightDrawer: `${drawer}[data-theme-portrait]`,
    uprightList: `${list}[data-theme-portrait]`,
    wideDrawer: `${drawer}[data-theme-full]:not([data-theme-portrait])`,
    smallList: `${list}:not([data-theme-full])`,
  };
}

const ERROR = cardSelectors("error");
const NOTICE = cardSelectors("notice");
const PLAIN_RETRY = `${ERROR.list}:not([data-layout="tv"]) button.error-retry`;
const MOVING = `:not([data-motion="reduced"]) .error:not([hidden])`;
const listScrim = (side) => `linear-gradient(to ${side}, var(--lux-error-list-scrim-near) 30%, var(--lux-error-list-scrim-middle) 62%, var(--lux-error-list-scrim-far))`;

export function themeStyle(name) {
  return STYLES.has(name) ? name : null;
}

function setStyleAttribute(root, name, style) {
  if (root.getAttribute(name) === style) return;
  if (style === null) root.removeAttribute(name);
  else root.setAttribute(name, style);
}

export function applyThemeStyle(root, theme, { width, height, fullWidth }) {
  const menu = themeStyle(theme?.settings_menu);
  setStyleAttribute(root, "data-theme-style", menu);
  setStyleAttribute(root, "data-error-style", themeStyle(theme?.error_style) ?? menu);
  setStyleAttribute(root, "data-notice-style", themeStyle(theme?.notice_style) ?? menu);
  setStyleAttribute(root, "data-end-card-style", themeStyle(theme?.end_card_style) ?? menu);
  setStyleAttribute(root, "data-reconnecting-style", themeStyle(theme?.reconnecting_style)
    ?? (theme?.themed_reconnecting === true ? themeStyle(theme?.notice_style) ?? menu : null));
  const portrait = menu !== null && height > width;
  root.toggleAttribute("data-theme-portrait", portrait);
  root.toggleAttribute("data-theme-full", menu !== null && (portrait || width >= fullWidth));
}

export const THEMED_ERROR_STYLE = `
@container (width < 480px) {
  ${ERROR.upright} .error { padding: var(--lux-error-padding); background: var(--lux-error-scrim); }
  ${ERROR.upright} .error-body { gap: var(--lux-error-gap); }
  ${ERROR.upright} .error-summary > :is(.error-icon, .error-symbol) { width: var(--lux-error-icon-size); height: var(--lux-error-icon-size); }
  ${ERROR.upright} .error-title { font-size: var(--lux-error-title-size); }
  ${ERROR.upright} .error-message { font-size: var(--lux-error-advice-size); }
  ${ERROR.upright} button.error-retry { margin-top: var(--lux-error-retry-margin); }
  ${ERROR.upright} .error-code { margin-top: var(--lux-error-code-margin); }
}
${ERROR.fullSheet} .error { background: var(--lux-error-sheet-scrim); }
${ERROR.fullSheet} .error-body {
  box-sizing: border-box;
  padding: var(--lux-error-sheet-padding-block) var(--lux-error-sheet-padding-inline);
  border: var(--lux-error-sheet-border-width) solid var(--lux-error-sheet-border);
  border-radius: var(--lux-error-sheet-radius);
  background: var(--lux-error-sheet-surface);
  -webkit-backdrop-filter: blur(var(--lux-error-sheet-blur));
  backdrop-filter: blur(var(--lux-error-sheet-blur));
}
${ERROR.fullDrawer} .error {
  padding: 0;
  justify-items: end;
  align-content: stretch;
  background: var(--lux-error-drawer-scrim);
}
${ERROR.fullDrawer} .error-body {
  box-sizing: border-box;
  width: var(--lux-error-drawer-width);
  padding: var(--lux-error-drawer-padding);
  align-content: center;
  justify-items: start;
  text-align: start;
  background: var(--lux-error-drawer-surface);
}
${ERROR.fullList} .error {
  padding: var(--lux-error-list-padding-block) var(--lux-error-list-padding-inline);
  justify-items: end;
  background: ${listScrim("left")};
}
${ERROR.fullList}[dir="rtl"] .error { background: ${listScrim("right")}; }
${ERROR.fullList} .error-body { justify-items: end; max-width: min(100%, var(--lux-error-list-width)); text-align: end; }
${ERROR.fullList} .error-summary > :is(.error-icon, .error-symbol) { display: none; }
${ERROR.fullList} .error-title { font-size: var(--lux-error-list-title-size); letter-spacing: var(--lux-error-list-title-tracking); }
${ERROR.fullList} .error-message { font-size: var(--lux-error-list-advice-size); }
${ERROR.uprightDrawer} .error { justify-items: stretch; align-content: end; }
${ERROR.uprightDrawer} .error-body {
  width: auto;
  max-width: none;
  border-radius: var(--lux-error-drawer-radius) var(--lux-error-drawer-radius) 0 0;
}
${ERROR.uprightList} .error { padding-inline: var(--lux-error-list-portrait-padding-inline); }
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
${ERROR.sheet}${MOVING} { animation: error-scrim 160ms linear; }
${ERROR.sheet}:not([data-theme-full])${MOVING} .error-body { animation: error-appear 160ms linear, error-arrive 220ms ${EASE}; }
${ERROR.fullSheet}${MOVING} .error-body > * { animation: error-appear 160ms linear; }
${ERROR.wideDrawer}${MOVING} .error-body { animation: error-slide 220ms ${EASE}; }
${ERROR.wideDrawer}[dir="rtl"]${MOVING} .error-body { animation-name: error-slide-rtl; }
${ERROR.list}${MOVING} .error-body { animation: error-nudge 220ms ${EASE}; }
${ERROR.list}[dir="rtl"]${MOVING} .error-body { animation-name: error-nudge-rtl; }
@media (prefers-reduced-motion: reduce) {
  ${ERROR.themed}:not([data-motion]) .error:not([hidden]),
  ${ERROR.themed}:not([data-motion]) .error:not([hidden]) .error-body,
  ${ERROR.fullSheet}:not([data-motion]) .error:not([hidden]) .error-body > * { animation: none !important; }
}
@keyframes error-scrim { from { background-color: transparent; } }
@keyframes error-slide { from { translate: 100% 0; } }
@keyframes error-slide-rtl { from { translate: -100% 0; } }
@keyframes error-nudge { from { translate: var(--lux-error-list-arrival) 0; } }
@keyframes error-nudge-rtl { from { translate: calc(-1 * var(--lux-error-list-arrival)) 0; } }
`;

export const THEMED_NOTICE_STYLE = `
${NOTICE.sheet} .notice {
  border: var(--lux-notice-sheet-border-width) solid var(--lux-notice-sheet-border);
  background: var(--lux-notice-sheet-surface);
  -webkit-backdrop-filter: blur(var(--lux-notice-sheet-blur)) saturate(var(--lux-notice-sheet-saturation));
  backdrop-filter: blur(var(--lux-notice-sheet-blur)) saturate(var(--lux-notice-sheet-saturation));
}
${NOTICE.drawer} .notice { background: var(--lux-notice-drawer-surface); }
${NOTICE.list} .notice {
  padding: var(--lux-notice-list-padding-block) 0;
  background: none;
  box-shadow: none;
  font-size: var(--lux-notice-list-font-size);
  text-shadow: 0 var(--lux-notice-list-shadow-offset) var(--lux-notice-list-shadow-blur) var(--lux-notice-list-shadow), 0 0 var(--lux-notice-list-glow-blur) var(--lux-notice-list-glow);
}
${NOTICE.list} .notice > .icon, ${NOTICE.list} .notice > svg { display: none; }
${NOTICE.list} .notice::before {
  content: "";
  position: absolute;
  z-index: -1;
  inset: calc(-1 * var(--lux-notice-list-halo-top)) calc(-1 * var(--lux-notice-list-halo-end)) calc(-1 * var(--lux-notice-list-halo-bottom)) calc(-1 * var(--lux-notice-list-halo-start));
  background: radial-gradient(farthest-side at 0 0, var(--lux-notice-list-halo) 40%, transparent);
  pointer-events: none;
}
${NOTICE.fullSheet} .notice { border-radius: var(--lux-notice-sheet-radius); }
${NOTICE.fullSheet}:not([data-theme-portrait], :has(.stats:not([hidden]))) .notice {
  left: 50%;
  right: auto;
  width: max-content;
  transform: translateX(-50%);
}
${NOTICE.fullDrawer} .notice { border-radius: var(--lux-notice-radius) 0 0 var(--lux-notice-radius); }
${NOTICE.wideDrawer} .notice { left: auto; right: 0; inset-block-start: var(--lux-notice-drawer-inset); }
${NOTICE.fullList}:not([data-theme-portrait], :has(.stats:not([hidden]))) .notice {
  left: var(--lux-notice-list-inset-inline);
  inset-block-start: var(--lux-notice-list-inset-block);
}
@container (width < 480px) {
  ${NOTICE.smallList} .notice {
    padding: var(--lux-notice-compact-padding-block) var(--lux-notice-compact-padding-inline);
    font-size: var(--lux-notice-compact-font-size);
  }
}
@container (width < 340px) {
  ${NOTICE.smallList} .notice { font-size: var(--lux-notice-short-font-size); }
}
@container (width < 240px) {
  ${NOTICE.smallList} .notice {
    padding: var(--lux-notice-tiny-padding-block) var(--lux-notice-tiny-padding-inline);
    font-size: var(--lux-notice-tiny-font-size);
  }
}
${NOTICE.upright} .notice {
  inset-block-start: var(--lux-notice-portrait-inset);
  left: var(--lux-notice-portrait-inset);
  right: var(--lux-notice-portrait-inset);
  width: auto;
  max-width: none;
  padding: var(--lux-notice-padding-block) var(--lux-notice-padding-inline);
  font-size: var(--lux-notice-font-size);
}
${NOTICE.uprightList} .notice {
  inset-block-start: var(--lux-notice-list-portrait-inset);
  left: var(--lux-notice-list-portrait-inset);
  right: var(--lux-notice-list-portrait-inset);
  padding: var(--lux-notice-list-padding-block) 0;
  font-size: var(--lux-notice-list-font-size);
}
`;

export const UP_NEXT_CLEARANCE = "var(--up-next-clearance, calc(var(--lux-target-minimum) * 2 + var(--lux-spacing-large)))";
const NOT_UPRIGHT = ":where(:not([data-theme-portrait]), [data-width-minimal])";
export const STACKED_UP_NEXT = `.root[data-width-small]${NOT_UPRIGHT}`;
export const NARROW_UP_NEXT = `.root[data-width-narrow]${NOT_UPRIGHT}`;
const UNSTACKED = `:not([data-width-minimal]):where(:not([data-width-small]), [data-theme-portrait])`;
const THEMED = `.root[data-end-card-style]`;
const SHEET = `.root[data-end-card-style="sheet"]`;
const DRAWER = `.root[data-end-card-style="drawer"]`;
const SIDE_DRAWER = `.root[data-end-card-style="drawer"]:not([data-theme-portrait], [data-width-small])`;
const SIDE_LIST = `.root[data-end-card-style="list"]:not([data-theme-portrait], [data-width-small])`;
const TELEVISION = `.root[data-layout="tv"][data-end-card-style] .up-next-actions > button`;

export const THEMED_UP_NEXT_STYLE = `
${THEMED} .up-next, ${THEMED} .up-next-actions > button { line-height: var(--lux-up-next-leading); }
${SHEET}${UNSTACKED} .up-next {
  padding: var(--lux-up-next-sheet-padding);
  border: var(--lux-up-next-sheet-border-width) solid var(--lux-up-next-sheet-border-colour);
  border-radius: var(--lux-up-next-sheet-radius);
  background: var(--lux-up-next-sheet-surface-colour);
  -webkit-backdrop-filter: blur(var(--lux-up-next-sheet-blur)) saturate(var(--lux-up-next-sheet-saturation));
  backdrop-filter: blur(var(--lux-up-next-sheet-blur)) saturate(var(--lux-up-next-sheet-saturation));
}
${SHEET}:not([data-theme-portrait], [data-width-small]) .up-next {
  inset-inline: auto var(--lux-up-next-sheet-inset);
  width: var(--lux-up-next-sheet-width);
}
${THEMED}[data-theme-portrait]:not([data-width-minimal]) .up-next {
  inset: auto var(--lux-up-next-small-inset) calc(${UP_NEXT_CLEARANCE} + var(--lux-up-next-upright-lift));
  width: auto;
}
${DRAWER}[data-theme-portrait]:not([data-width-minimal]) .up-next,
.root[data-end-card-style="list"][data-theme-portrait]:not([data-width-minimal]) .up-next {
  padding: var(--lux-up-next-upright-padding);
  border-radius: var(--lux-up-next-upright-radius);
  gap: var(--lux-up-next-drawer-gap);
  box-shadow: none;
}
.root[data-end-card-style="list"][data-theme-portrait]:not([data-width-minimal]) .up-next {
  grid-template-columns: minmax(0, 1fr);
  gap: var(--lux-up-next-list-gap);
  justify-items: start;
}
${DRAWER}[data-theme-portrait]:not([data-width-minimal]) .up-next-actions { justify-self: start; }
${SIDE_DRAWER} .up-next:not([hidden]),
${SIDE_LIST} .up-next:not([hidden]) {
  inset: 0;
  inset-inline-start: auto;
  display: flex;
  flex-direction: column;
  justify-content: center;
  overflow: hidden;
  border-radius: 0;
  box-shadow: none;
}
${SIDE_DRAWER} .up-next {
  align-items: stretch;
  width: var(--lux-up-next-drawer-width);
  gap: var(--lux-up-next-drawer-gap);
  padding: var(--lux-up-next-drawer-padding-block) var(--lux-up-next-drawer-padding-inline);
  background: var(--lux-up-next-drawer-surface-colour);
}
${SIDE_DRAWER} .up-next > * { flex: none; }
${SIDE_DRAWER} .up-next > .up-next-art { flex: 0 1 auto; min-height: 0; }
${SIDE_DRAWER}[data-width-compact] .up-next {
  width: var(--lux-up-next-drawer-compact-width);
  padding: var(--lux-up-next-drawer-compact-padding-top) var(--lux-up-next-drawer-compact-padding-inline) ${UP_NEXT_CLEARANCE};
}
${SIDE_DRAWER}[data-width-compact][data-touch-input] .up-next {
  padding-bottom: calc(${UP_NEXT_CLEARANCE} + var(--lux-up-next-drawer-touch-lift));
}
${DRAWER}${UNSTACKED} .up-next-ring > svg:first-child { width: var(--lux-up-next-drawer-ring); height: var(--lux-up-next-drawer-ring); }
${DRAWER}${UNSTACKED} .up-next-ring > .icon { width: var(--lux-up-next-drawer-ring-icon); height: var(--lux-up-next-drawer-ring-icon); }
${SIDE_LIST} .up-next {
  width: calc(var(--lux-up-next-list-width) * 100%);
  align-items: flex-end;
  gap: var(--lux-up-next-list-gap);
  padding: 0 var(--lux-up-next-list-padding-inline);
  text-align: end;
  background: linear-gradient(to left, var(--lux-up-next-list-scrim-colour) calc(var(--lux-up-next-list-scrim-stop) * 100%), var(--lux-up-next-list-scrim-end-colour));
}
${SIDE_LIST}[data-width-compact] .up-next { padding-inline: var(--lux-up-next-list-compact-padding-inline); }
${SIDE_LIST} .up-next:dir(rtl) { background: linear-gradient(to right, var(--lux-up-next-list-scrim-colour) calc(var(--lux-up-next-list-scrim-stop) * 100%), var(--lux-up-next-list-scrim-end-colour)); }
${SIDE_LIST} .up-next-text { justify-items: end; max-width: 100%; }
.root[data-end-card-style="list"] .up-next-art { display: none; }
.root[data-end-card-style="list"] .up-next-title { max-width: 100%; letter-spacing: var(--lux-up-next-list-title-tracking); }
.root[data-end-card-style="list"]${UNSTACKED} .up-next-title { font-size: var(--lux-up-next-list-title-size); }
.root[data-end-card-style="list"]${UNSTACKED} .up-next-text { gap: var(--lux-up-next-list-text-gap); }
.root[data-end-card-style="list"] .up-next-actions { gap: var(--lux-up-next-list-actions-gap); max-width: 100%; }
.root[data-end-card-style="list"] .up-next-actions > button,
.root[data-end-card-style="list"] .up-next-actions > button[data-control="up_next_play"] {
  flex: none;
  padding: var(--lux-up-next-list-button-padding-block) 0;
  color: var(--lux-up-next-foreground-colour);
  background: none;
  font-size: var(--lux-up-next-list-button-size);
}
.root[data-end-card-style="list"] .up-next-actions > button[data-control="up_next_play"] { font-weight: 600; }
.root[data-end-card-style="list"] .up-next-actions > button[data-control="up_next_cancel"] { opacity: var(--lux-up-next-list-other-opacity); }
.root[data-end-card-style="list"][data-touch-input] .up-next-actions > button { min-width: var(--lux-up-next-touch-target); }
${TELEVISION}[data-control="up_next_play"] {
  color: var(--lux-up-next-foreground-colour);
  background: var(--lux-up-next-television-primary-colour);
}
.root[data-layout="tv"][data-end-card-style="list"] .up-next-actions { gap: var(--lux-up-next-list-television-actions-gap); }
.root[data-layout="tv"][data-end-card-style="list"] .up-next-actions > button[data-control] {
  padding: var(--lux-up-next-television-padding-block) var(--lux-up-next-television-padding-inline);
}
.root[data-layout="tv"][data-end-card-style="list"] .up-next-actions > button[data-control="up_next_play"]:not(:focus) { background: none; }
${TELEVISION}[data-control]:focus {
  outline: none;
  color: var(--lux-up-next-on-primary-colour);
  background: var(--lux-up-next-primary-colour);
  opacity: 1;
  transform: scale(var(--lux-up-next-focus-scale));
  box-shadow: 0 var(--lux-up-next-focus-shadow-y) var(--lux-up-next-focus-shadow-blur) var(--lux-up-next-focus-shadow-colour);
}
${THEMED}[data-theme-portrait]:not([data-width-minimal]) .replay-overlay > button[data-control="replay_centre"] {
  --replay-centre: calc(var(--lux-up-next-upright-replay-centre) * 100%);
  --replay-target: var(--lux-replay-target);
  --replay-icon: var(--lux-replay-icon);
}
${THEMED}[data-theme-portrait]:not([data-width-minimal]) .replay-overlay[data-disc] > button[data-control="replay_centre"] { --replay-icon: var(--lux-replay-disc-icon); }
${THEMED}[data-theme-portrait]:not([data-width-minimal]) .live-ended { font-size: var(--lux-up-next-notice-size); }
${THEMED}[data-theme-portrait]:not([data-width-minimal]) .live-ended[data-alone] { top: calc(50% - var(--lux-up-next-notice-alone-rise)); }
.root[data-theme-portrait]:not([data-width-minimal]) .live-ended:not([data-alone]) {
  top: calc(var(--lux-up-next-upright-replay-centre) * 100% + var(--lux-up-next-notice-offset));
}
.root[data-motion="full"] .up-next { animation: lux-up-next-enter var(--lux-up-next-enter-ms) var(--lux-replay-entrance-easing); }
.root[data-motion="full"] .live-ended { animation: lux-live-ended-enter var(--lux-up-next-enter-ms) var(--lux-replay-entrance-easing); }
@media (prefers-reduced-motion: no-preference) {
  .root:not([data-motion]) .up-next { animation: lux-up-next-enter var(--lux-up-next-enter-ms) var(--lux-replay-entrance-easing); }
  .root:not([data-motion]) .live-ended { animation: lux-live-ended-enter var(--lux-up-next-enter-ms) var(--lux-replay-entrance-easing); }
}
@keyframes lux-up-next-enter { from { opacity: 0; translate: var(--lux-up-next-enter-slide) 0; } }
@keyframes lux-live-ended-enter { from { opacity: 0; translate: 0 var(--lux-up-next-notice-enter-rise); } }
`;
