const DIMENSIONS = Object.freeze({
  "replay-size": 46,
  "next-bottom": 44,
  "next-inset": 14,
  "next-title": 15,
  "statistics-top": 10,
  "statistics-side": 12,
  "statistics-term": 86,
  "statistics-actions": 28,
  "menu-categories": 90,
  "menu-inline": 4,
  "menu-block": 12,
  "menu-gap": 4,
  "sheet-top": 5,
  "quality-font": 11,
  "reconnect-gap": 20,
  "reconnect-disc": 4,
  "reconnect-row-bottom": 22,
  "reconnect-row-start": 56,
  "reconnect-row-end": 78,
  "reconnect-row-font": 12,
  "details-inset": 14,
  "details-heading": 34,
  "details-fade": 26,
  "details-fade-overlap": 22,
});

export const COMPACT_SETTINGS = Object.freeze([
  "replay", "statistics", "settings_menu", "messages",
  "reconnect_in_bar", "ad_actions", "touch_seek_captions",
]);

export function applyCompactPlayerValues(root) {
  for (const [key, value] of Object.entries(DIMENSIONS)) {
    root.style.setProperty(`--compact-${key}`, `${value}px`);
  }
  root.style.setProperty("--compact-quality-tracking", "-.01em");
  root.style.setProperty("--compact-details-surface", "rgb(8 10 20)");
}

const MINI = ".root[data-compact-player]";
const REPLAY = `${MINI}[data-compact-replay]`;
const MENU = `${MINI}[data-compact-settings-menu]`;
const MESSAGES = `${MINI}[data-compact-messages]`;
const DETAILS = `${MESSAGES} .error.error[data-details="open"]`;
const LIST = `${MENU} .menu[data-menu-style="list"]:not([data-plugin])`;
const SHEET = `${MENU} .menu[data-menu-sheet][data-small]`;

export const COMPACT_PLAYER_STYLE = `
${REPLAY} .seekbar { transition: opacity 200ms ease; }
${REPLAY}[data-ending-line-hidden] .seekbar {
  opacity: 0;
  pointer-events: none;
}
${REPLAY}[data-ending-line-hidden] :is(.progress, .seekbar) { pointer-events: none; }
${REPLAY}[data-ending-line-hidden][data-up-next]:not(:has(.menu:not([hidden]), .stats:not([hidden]))) :is(.progress, .seekbar) { visibility: visible; }
${REPLAY}[data-ending-line-hidden]:not([data-up-next]) .replay-overlay > [data-control="replay_centre"] {
  top: 50%;
  min-width: 0;
  min-height: 0;
  width: var(--compact-replay-size);
  height: var(--compact-replay-size);
}
${REPLAY}[data-ending-line-hidden]:not([data-up-next], [data-layout="tv"]) :is(.controls, .region-host) [data-control="play_pause"] { display: none; }
${REPLAY}[data-ending-line-hidden][data-control-glass] .region[data-region="bottom"] {
  background: none !important;
  border-color: transparent !important;
  box-shadow: none !important;
  -webkit-backdrop-filter: none !important;
  backdrop-filter: none !important;
  transition: none;
}
${REPLAY}[data-ending-line-hidden][data-control-glass] .region[data-region="bottom"] > :is(.glass, .region-backdrop) { display: none; }
${REPLAY}[data-ending-line-hidden][data-up-next] .up-next {
  bottom: var(--compact-next-bottom);
  padding: 0 var(--compact-next-inset);
}
${REPLAY}[data-ending-line-hidden][data-up-next] .up-next-title { font-size: var(--compact-next-title); }
${REPLAY}[data-motion="reduced"] .seekbar,
${MESSAGES}[data-motion="reduced"] :is(.spinner, .ring-shadow) { transition: none; }
@media (prefers-reduced-motion: reduce) {
  ${REPLAY}:not([data-motion]) .seekbar,
  ${MESSAGES}:not([data-motion]) :is(.spinner, .ring-shadow) { transition: none; }
}
.root[data-compact-statistics][data-width-small] .stats:not([data-portrait]) {
  z-index: calc(var(--lux-layer-controls) + 1);
  font-size: var(--statistics-panel-font);
  touch-action: pan-y;
}
${MINI}[data-compact-statistics] .stats:not([data-portrait]) {
  padding: var(--compact-statistics-top) var(--compact-statistics-side);
}
${MINI}[data-compact-statistics] .stats:not([data-portrait]) .stats-list { padding-inline: 0; }
${MINI}[data-compact-statistics] .stats:not([data-portrait]) .stats-row {
  grid-template-columns: var(--compact-statistics-term) minmax(0, 1fr);
  gap: var(--statistics-term-gap-small);
  overflow-wrap: anywhere;
}
${MINI}[data-compact-statistics] .stats-row[data-action-clearance] {
  padding-inline-end: var(--compact-statistics-actions);
}
${MINI}[data-compact-statistics] .stats[dir="rtl"] { direction: rtl; }
${MINI}[data-compact-statistics] .stats[dir="rtl"] .stats-action {
  margin-inline-start: auto;
  margin-inline-end: 0;
}
${LIST} > .menu-scroll {
  justify-content: flex-start;
  gap: var(--compact-menu-gap);
  padding: var(--compact-menu-block) var(--compact-menu-inline);
}
${LIST} .menu-scroll > ul:not(.menu-options) {
  flex: none;
  max-width: var(--compact-menu-categories);
  justify-items: start;
  margin: 0;
  padding: 0;
}
${LIST} .menu-options {
  flex: 1;
  min-width: 0;
  width: auto;
  margin: 0;
  padding-inline-end: 0;
}
${SHEET} .menu-scroll { padding-block-start: var(--compact-sheet-top); }
${SHEET} .menu-title {
  height: var(--sheet-close);
  padding-block: 0;
  padding-inline-end: var(--sheet-close);
}
${SHEET} .menu-close { top: var(--compact-sheet-top); }
${SHEET} :is(.menu-quality, .menu-quality-line) .menu-lab {
  font-size: var(--compact-quality-font);
  white-space: nowrap;
  letter-spacing: var(--compact-quality-tracking);
  overflow: hidden;
  text-overflow: ellipsis;
}
${MESSAGES} .notice > :is(.icon, svg, code, button) { display: none; }
${MESSAGES}:is([data-reconnecting], :has(.notice:not([hidden]), .spinner:not([hidden]))) .captions { visibility: hidden; }
${MESSAGES}[data-reconnecting] .reconnecting.reconnecting {
  top: calc(var(--ring-top, var(--lux-reconnect-short-spinner-centre)) * 100% + var(--compact-reconnect-gap));
  line-height: 1.25;
}
${MESSAGES} .reconnecting[data-rtl] { direction: rtl; }
${MESSAGES}[data-ring-disc] .reconnecting.reconnecting {
  top: calc(var(--ring-top) * 100% + var(--compact-reconnect-gap) + var(--compact-reconnect-disc));
}
${MESSAGES} .reconnecting .reconnecting-body {
  display: block;
  padding: 0;
  border: 0;
  background: transparent;
  box-shadow: none;
  backdrop-filter: none;
}
${MESSAGES} .reconnecting small:not([hidden]) { display: none; }
${MESSAGES}[data-compact-reconnect-in-bar] .reconnecting.reconnecting {
  top: auto;
  bottom: var(--compact-reconnect-row-bottom);
  inset-inline: var(--compact-reconnect-row-start) var(--compact-reconnect-row-end);
  text-align: start;
  z-index: calc(var(--lux-layer-controls) + 1);
  font-size: var(--compact-reconnect-row-font);
}
${MESSAGES}[data-compact-reconnect-in-bar] .reconnecting-body {
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}
${MESSAGES}[data-theme-style="drawer"] .error-title { text-align: center; }
${DETAILS} {
  align-content: start;
  padding: 0 var(--compact-details-inset);
  background: var(--compact-details-surface);
  overflow: auto;
  overscroll-behavior: contain;
  touch-action: pan-y;
}
${DETAILS} .error-body { width: 100%; }
${DETAILS} :is(.error-aside, .error-details) { display: contents; }
${DETAILS} .error-details-header {
  position: sticky;
  inset-block-start: 0;
  z-index: 1;
  height: var(--compact-details-heading);
  margin-inline: calc(-1 * var(--compact-details-inset));
  padding-inline: var(--compact-details-inset);
  background: var(--compact-details-surface);
}
${DETAILS} .error-body::after {
  content: "";
  position: sticky;
  inset-block-end: 0;
  height: var(--compact-details-fade);
  margin-block-start: calc(-1 * var(--compact-details-fade-overlap));
  background: linear-gradient(transparent, var(--compact-details-surface));
  pointer-events: none;
}
${MINI}[data-compact-touch-seek-captions]:has(.seekbar[data-finger-scrub], .seekbar[data-touch-contact]) .captions {
  visibility: hidden;
}
`;
