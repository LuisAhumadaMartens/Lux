import { elementRect } from "./fullscreen_geometry.mjs";
import { formatClock } from "./ui_format.mjs";

export const STATISTICS_WINDOW_SECONDS = 60;

const RIGHT_EDGE = STATISTICS_WINDOW_SECONDS + 1;
const PLOT_HEIGHT = 30;
const PLOT_RISE = 27;
const SVG = "http://www.w3.org/2000/svg";
const MISSING = "–";

const PANEL_VALUES = Object.freeze({
  "--statistics-panel-inset": "18px",
  "--statistics-panel-inset-compact": "10px",
  "--statistics-panel-padding": "13px 40px 12px 15px",
  "--statistics-panel-padding-compact": "9px 32px 8px 12px",
  "--statistics-panel-padding-portrait": "10px 34px 9px 14px",
  "--statistics-panel-padding-small": "12px 14px",
  "--statistics-panel-radius": "16px",
  "--statistics-panel-fill": "rgb(10 12 22 / 90%)",
  "--statistics-panel-fill-small": "rgb(8 10 20 / 93%)",
  "--statistics-panel-ink": "rgb(255 255 255)",
  "--statistics-panel-bar": "72px",
  "--statistics-panel-clearance": "14px",
  "--statistics-panel-font": "12px",
  "--statistics-panel-font-compact": "10.5px",
  "--statistics-panel-font-portrait": "11px",
  "--statistics-panel-font-tv": "13px",
  "--statistics-graph-width": "232px",
  "--statistics-graph-width-compact": "182px",
  "--statistics-column-gap": "26px",
  "--statistics-column-gap-compact": "14px",
  "--statistics-portrait-gap": "10px",
  "--statistics-group-gap": "9px",
  "--statistics-group-gap-portrait": "6px",
  "--statistics-group-gap-compact": "4px",
  "--statistics-group-gap-touch": "2px",
  "--statistics-row-gap": "1.5px",
  "--statistics-term-width": "104px",
  "--statistics-term-width-portrait": "90px",
  "--statistics-term-width-compact": "84px",
  "--statistics-value-width": "196px",
  "--statistics-value-width-compact": "176px",
  "--statistics-term-gap": "12px",
  "--statistics-term-gap-small": "8px",
  "--statistics-graph-gap": "9px",
  "--statistics-graph-gap-portrait": "6px",
  "--statistics-graph-gap-compact": "5px",
  "--statistics-label-font": "11.5px",
  "--statistics-label-gap": "5px",
  "--statistics-label-gap-compact": "4px",
  "--statistics-label-below": "3px",
  "--statistics-label-tracking": "-0.01em",
  "--statistics-mark-width": "10px",
  "--statistics-mark-line": "2px",
  "--statistics-mark-area": "8px",
  "--statistics-mark-radius": "2px",
  "--statistics-stall-width": "3px",
  "--statistics-stall-height": "10px",
  "--statistics-stall-colour": "rgb(240 49 74)",
  "--statistics-line-colour": "rgb(255 255 255 / 92%)",
  "--statistics-area-mark": "rgb(255 255 255 / 34%)",
  "--statistics-plot-height": "38px",
  "--statistics-plot-height-compact": "28px",
  "--statistics-plot-height-portrait": "26px",
  "--statistics-plot-radius": "6px",
  "--statistics-plot-fill": "rgb(255 255 255 / 5.5%)",
  "--statistics-plot-base": "inset 0 -1px rgb(255 255 255 / 22%)",
  "--statistics-plot-line": "2px",
  "--statistics-reading-width": "1px",
  "--statistics-reading-offset": "-0.5px",
  "--statistics-reading-colour": "rgb(255 255 255 / 75%)",
  "--statistics-axis-font": "10.5px",
  "--statistics-axis-lift": "-4px",
  "--statistics-fade-height": "34px",
  "--statistics-action-reach": "10px",
  "--statistics-small-copy-stick": "36px",
  "--statistics-small-copy-drop": "14px",
  "--statistics-glass-padding": "14px 40px 13px 17px",
  "--statistics-glass-padding-compact": "9px 32px 8px 12px",
  "--statistics-glass-padding-portrait": "10px 34px 9px 14px",
  "--statistics-glass-radius": "20px",
  "--statistics-glass-plot-radius": "9px",
  "--statistics-glass-border": "1px",
  "--statistics-glass-edge": "rgb(255 255 255 / 16%)",
  "--statistics-glass-fill": "rgb(16 18 30 / 72%)",
  "--statistics-glass-filter": "blur(22px) saturate(160%)",
  "--statistics-corner-padding": "14px 40px 13px 20px",
  "--statistics-corner-padding-portrait": "10px 40px 9px 20px",
  "--statistics-corner-radius": "0 0 14px 0",
  "--statistics-corner-radius-compact": "0 0 12px 0",
  "--statistics-corner-plot-radius": "2px",
  "--statistics-corner-fill": "rgb(6 8 18 / 92%)",
  "--statistics-bare-lift": "4px",
  "--statistics-bare-reach": "8px",
  "--statistics-bare-end": "26px",
  "--statistics-bare-second": "34px",
  "--statistics-bare-portrait-left": "18px",
  "--statistics-bare-portrait-top": "16px",
  "--statistics-bare-portrait-trim": "44px",
  "--statistics-bare-text-shadow": "0 1px 3px rgb(0 0 0), 0 0 12px rgb(0 0 0 / 70%)",
  "--statistics-bare-shade": "rgb(4 6 14 / 80%)",
  "--statistics-bare-fade-right": "170px",
  "--statistics-bare-fade-bottom": "132px",
  "--statistics-bare-portrait-fade": "54px",
});

const SHADE_REACH = Object.freeze({
  wide: { left: 18, top: 18, right: 150, bottom: 120 },
  portrait: { left: 18, top: 16, right: 50, bottom: 46 },
});
const BARE_LIFT = 4;
const BARE_REACH = 8;

export const STATISTICS_PANEL_STYLE = `
.stats {
  position: absolute;
  z-index: var(--lux-layer-controls);
  top: var(--statistics-panel-inset);
  left: var(--statistics-panel-inset);
  box-sizing: border-box;
  display: grid;
  grid-template-columns: auto var(--statistics-graph-width);
  align-items: start;
  column-gap: var(--statistics-column-gap);
  max-width: calc(100% - var(--statistics-panel-inset) - var(--statistics-panel-inset));
  max-height: calc(100% - var(--statistics-panel-inset) - var(--statistics-panel-bar) - var(--statistics-panel-clearance));
  overflow: auto;
  overflow-wrap: anywhere;
  overscroll-behavior: contain;
  touch-action: pan-y;
  padding: var(--statistics-panel-padding);
  border-radius: var(--statistics-panel-radius);
  background: var(--statistics-panel-fill);
  color: var(--statistics-panel-ink);
  font-size: var(--statistics-panel-font);
  line-height: 1.35;
  font-variant-numeric: tabular-nums;
  direction: ltr;
  text-align: start;
}
.stats[hidden] {
  display: none;
}
.stats .stats-list {
  margin: 0;
  display: grid;
  gap: var(--statistics-group-gap);
  min-width: 0;
}
.stats-group {
  margin: 0;
  display: grid;
  gap: var(--statistics-row-gap);
}
.stats-row {
  display: grid;
  grid-template-columns: var(--statistics-term-width) minmax(0, var(--statistics-value-width));
  column-gap: var(--statistics-term-gap);
}
.stats dt {
  opacity: .66;
}
.stats dd {
  margin: 0;
}
.stats-graphs {
  position: relative;
  display: grid;
  grid-template-columns: minmax(0, 1fr);
  gap: var(--statistics-graph-gap);
  touch-action: pan-y;
}
.stats-label {
  display: flex;
  align-items: baseline;
  gap: var(--statistics-label-gap);
  margin-bottom: var(--statistics-label-below);
  font-size: var(--statistics-label-font);
  white-space: nowrap;
}
.stats-label span:not(.stats-unit) {
  opacity: .72;
}
.stats-label b {
  font-weight: 600;
}
.stats-label b + span {
  margin-left: auto;
}
.stats-label [hidden] {
  display: none;
}
.stats-label em {
  display: inline-flex;
  align-items: center;
  gap: var(--statistics-label-gap-compact);
  margin-left: auto;
  font-style: normal;
}
.stats-label em::before {
  content: "";
  width: var(--statistics-stall-width);
  height: var(--statistics-stall-height);
  border-radius: var(--statistics-mark-radius);
  background: var(--statistics-stall-colour);
}
.stats-label i {
  align-self: center;
  flex: none;
  width: var(--statistics-mark-width);
}
.stats-key-line {
  height: var(--statistics-mark-line);
  border-radius: var(--statistics-mark-radius);
  background: var(--statistics-line-colour);
}
.stats-key-area {
  display: inline-block;
  height: var(--statistics-mark-area);
  margin-right: var(--statistics-label-gap);
  border-radius: var(--statistics-mark-radius);
  background: var(--statistics-area-mark);
}
.stats-label span i.stats-key-area {
  width: var(--statistics-mark-width);
}
.stats-plot {
  position: relative;
  height: var(--statistics-plot-height);
  overflow: hidden;
  border-radius: var(--statistics-plot-radius);
  background: var(--statistics-plot-fill);
  box-shadow: var(--statistics-plot-base);
}
.stats-plot svg {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  overflow: hidden;
}
.stats-plot path,
.stats-plot rect {
  vector-effect: non-scaling-stroke;
}
.stats-line {
  fill: none;
  stroke: var(--statistics-line-colour);
  stroke-width: var(--statistics-plot-line);
  stroke-linejoin: round;
  stroke-linecap: round;
}
.stats-area {
  fill: var(--statistics-panel-ink);
  opacity: .14;
}
.stats-area.quality {
  opacity: .3;
}
.stats-bar {
  fill: var(--statistics-line-colour);
}
.stats-stall {
  fill: var(--statistics-stall-colour);
  opacity: .8;
}
.stats-axis {
  display: flex;
  justify-content: space-between;
  margin-top: var(--statistics-axis-lift);
  font-size: var(--statistics-axis-font);
  opacity: .6;
}
.stats-graphs[data-reading] .stats-plot::after {
  content: "";
  position: absolute;
  top: 0;
  bottom: 0;
  left: var(--statistics-reading, 0%);
  width: var(--statistics-reading-width);
  margin-left: var(--statistics-reading-offset);
  background: var(--statistics-reading-colour);
  pointer-events: none;
}
.root:has(> .stats:not([hidden])) :is(.centre-play, .replay-overlay) {
  visibility: hidden;
}
.root[data-width-compact]:has(> .stats:not([hidden])) :is(.captions, .spinner) {
  visibility: hidden;
}
.root[data-layout="tv"]:not([data-width-compact]) .stats:not([data-portrait]) {
  font-size: var(--statistics-panel-font-tv);
}
.stats .stats-action {
  min-width: 0;
  min-height: 0;
  color: var(--statistics-panel-ink);
}
.stats .stats-action::before {
  content: "";
  position: absolute;
  inset: calc(var(--statistics-action-reach) * -1);
}
.root[data-layout="tv"] .stats-action {
  border-radius: 50%;
}
.stats[data-slim] {
  z-index: var(--lux-layer-menu, var(--lux-layer-controls));
  grid-template-columns: var(--statistics-graph-width);
}
.stats[data-slim] dl,
.stats[data-slim] .stats-action.copy {
  display: none;
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) {
  top: var(--statistics-panel-inset-compact);
  left: var(--statistics-panel-inset-compact);
  grid-template-columns: auto var(--statistics-graph-width-compact);
  column-gap: var(--statistics-column-gap-compact);
  max-width: calc(100% - var(--statistics-panel-inset-compact) - var(--statistics-panel-inset-compact));
  max-height: calc(100% - var(--statistics-panel-inset-compact) - var(--statistics-panel-inset-compact));
  padding: var(--statistics-panel-padding-compact);
  font-size: var(--statistics-panel-font-compact);
  line-height: 1.24;
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) .stats-list {
  gap: var(--statistics-group-gap-compact);
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) .stats-group {
  gap: 0;
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) .stats-row {
  grid-template-columns: var(--statistics-term-width-compact) minmax(0, var(--statistics-value-width-compact));
  column-gap: var(--statistics-term-gap-small);
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) .stats-plot {
  height: var(--statistics-plot-height-compact);
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) .stats-graphs {
  gap: var(--statistics-graph-gap-compact);
}
.root[data-width-compact]:not([data-width-small]) .stats:not([data-portrait]) .stats-label {
  gap: var(--statistics-label-gap-compact);
  font-size: var(--statistics-panel-font-compact);
  letter-spacing: var(--statistics-label-tracking);
}
.root[data-width-compact] .stats-label .stats-unit {
  display: none;
}
.root[data-width-compact]:not([data-width-small])[data-touch-input] .stats:not([data-portrait]) {
  line-height: 1.16;
}
.root[data-width-compact]:not([data-width-small])[data-touch-input] .stats:not([data-portrait]) .stats-list {
  gap: var(--statistics-group-gap-touch);
}
.stats[data-portrait] {
  top: var(--statistics-panel-inset-compact);
  left: var(--statistics-panel-inset-compact);
  grid-template-columns: minmax(0, 1fr);
  row-gap: var(--statistics-portrait-gap);
  width: calc(100% - var(--statistics-panel-inset-compact) - var(--statistics-panel-inset-compact));
  max-width: calc(100% - var(--statistics-panel-inset-compact) - var(--statistics-panel-inset-compact));
  padding: var(--statistics-panel-padding-portrait);
  font-size: var(--statistics-panel-font-portrait);
  line-height: 1.3;
}
.stats[data-portrait] .stats-list {
  gap: var(--statistics-group-gap-portrait);
}
.stats[data-portrait] .stats-row {
  grid-template-columns: var(--statistics-term-width-portrait) minmax(0, 1fr);
  column-gap: var(--statistics-term-gap-small);
}
.stats[data-portrait] .stats-plot {
  height: var(--statistics-plot-height-portrait);
}
.stats[data-portrait] .stats-graphs {
  gap: var(--statistics-graph-gap-portrait);
}
.stats[data-surface="glass"] {
  --statistics-plot-radius: var(--statistics-glass-plot-radius);
  padding: var(--statistics-glass-padding);
  border: var(--statistics-glass-border) solid var(--statistics-glass-edge);
  border-radius: var(--statistics-glass-radius);
}
.stats[data-surface="glass"][data-backdrop] {
  background: var(--statistics-glass-fill);
  -webkit-backdrop-filter: var(--statistics-glass-filter);
  backdrop-filter: var(--statistics-glass-filter);
}
.root[data-width-compact] .stats[data-surface="glass"]:not([data-portrait]) {
  padding: var(--statistics-glass-padding-compact);
}
.stats[data-surface="glass"][data-portrait] {
  padding: var(--statistics-glass-padding-portrait);
}
.stats[data-surface="corner"] {
  --statistics-plot-radius: var(--statistics-corner-plot-radius);
  max-width: 100%;
  max-height: calc(100% - var(--statistics-panel-bar) - var(--statistics-panel-clearance));
  padding: var(--statistics-corner-padding);
  border-radius: var(--statistics-corner-radius);
  background: var(--statistics-corner-fill);
}
.root[data-width-compact]:not([data-width-small]) .stats[data-surface="corner"]:not([data-portrait]) {
  max-width: 100%;
  max-height: calc(100% - var(--statistics-panel-inset-compact));
  padding: var(--statistics-panel-padding-compact);
  border-radius: var(--statistics-corner-radius-compact);
}
.root .stats[data-surface="corner"][data-surface] {
  top: 0;
  left: 0;
}
.stats[data-surface="corner"][data-portrait] {
  width: 100%;
  max-width: 100%;
  padding: var(--statistics-corner-padding-portrait);
}
.root[data-layout="tv"]:not([data-width-compact]) .stats[data-surface="corner"]:not([data-portrait]) {
  font-size: var(--statistics-panel-font);
}
.stats[data-surface="bare"] {
  top: calc(var(--statistics-panel-inset) - var(--statistics-bare-lift));
  padding: var(--statistics-bare-lift) calc(var(--statistics-bare-end) + var(--statistics-bare-reach)) 0 0;
  border-radius: 0;
  background: none;
  text-shadow: var(--statistics-bare-text-shadow);
}
.root[data-width-compact]:not([data-width-small]) .stats[data-surface="bare"]:not([data-portrait]) {
  top: calc(var(--statistics-panel-inset-compact) - var(--statistics-bare-lift));
  padding: var(--statistics-bare-lift) var(--statistics-bare-end) 0 0;
}
.stats[data-surface="bare"][data-portrait] {
  top: calc(var(--statistics-bare-portrait-top) - var(--statistics-bare-lift));
  left: var(--statistics-bare-portrait-left);
  width: calc(100% - var(--statistics-bare-portrait-trim) + var(--statistics-bare-reach));
  max-width: calc(100% - var(--statistics-bare-portrait-trim) + var(--statistics-bare-reach));
  padding: var(--statistics-bare-lift) calc(var(--statistics-bare-end) + var(--statistics-bare-reach)) 0 0;
}
.stats[data-surface="bare"] .stats-plot {
  background: none;
}
.stats[data-surface="bare"] .stats-action {
  top: 0;
  right: 0;
}
.stats[data-surface="bare"] .stats-action.copy {
  top: var(--statistics-bare-second);
}
.stats-shade {
  position: absolute;
  z-index: var(--lux-layer-controls);
  background: var(--statistics-bare-shade);
  -webkit-mask-image:
    linear-gradient(to right, var(--statistics-panel-ink) calc(100% - var(--statistics-bare-fade-right)), transparent),
    linear-gradient(var(--statistics-panel-ink) calc(100% - var(--statistics-bare-fade-bottom)), transparent);
  mask-image:
    linear-gradient(to right, var(--statistics-panel-ink) calc(100% - var(--statistics-bare-fade-right)), transparent),
    linear-gradient(var(--statistics-panel-ink) calc(100% - var(--statistics-bare-fade-bottom)), transparent);
  -webkit-mask-composite: source-in;
  mask-composite: intersect;
  pointer-events: none;
}
.stats-shade[data-portrait] {
  -webkit-mask-image: linear-gradient(var(--statistics-panel-ink) calc(100% - var(--statistics-bare-portrait-fade)), transparent);
  mask-image: linear-gradient(var(--statistics-panel-ink) calc(100% - var(--statistics-bare-portrait-fade)), transparent);
}
.stats-shade[data-slim] {
  z-index: var(--lux-layer-menu, var(--lux-layer-controls));
}
.stats-shade[hidden] {
  display: none;
}
.root[data-width-small] .stats:not([data-portrait]) {
  inset: 0;
  z-index: var(--lux-layer-menu, var(--lux-layer-controls));
  display: block;
  width: auto;
  max-width: none;
  max-height: none;
  padding: var(--statistics-panel-padding-small);
  border-radius: inherit;
  background: var(--statistics-panel-fill-small);
  font-size: var(--statistics-panel-font);
}
.root[data-width-small] .stats[data-more]:not([data-portrait]) {
  mask-image: linear-gradient(var(--statistics-panel-ink) calc(100% - var(--statistics-fade-height)), transparent);
}
.root[data-width-small] .stats[data-portrait] {
  font-size: var(--statistics-panel-font);
}
.root[data-width-small] .stats:not([data-portrait]) .stats-list {
  padding-right: var(--statistics-action-space);
}
.root[data-width-small] .stats:not([data-portrait]) .stats-row {
  grid-template-columns: var(--statistics-term-width) minmax(0, 1fr);
}
.root[data-width-small] .stats:not([data-portrait]) .stats-graphs {
  display: none;
}
.root[data-width-small] .stats:not([data-portrait]) .stats-action {
  position: sticky;
  top: 0;
  right: auto;
  margin: 0 0 calc(var(--statistics-action-size) * -1) auto;
}
.root[data-width-small] .stats:not([data-portrait]) .stats-action.copy {
  top: var(--statistics-small-copy-stick);
  margin-top: var(--statistics-small-copy-drop);
  margin-bottom: calc((var(--statistics-small-copy-drop) + var(--statistics-action-size)) * -1);
}
.root[data-width-small]:not([data-touch-input]):has(> .stats:not([hidden], [data-portrait])) :is(.controls, .region-host, .minimal-chrome, .captions, .spinner),
.root[data-width-small][data-touch-input]:has(> .stats:not([hidden], [data-portrait])) :is(.captions, .spinner) {
  visibility: hidden;
}
.root[data-width-small][data-touch-input] .stats:not([data-portrait]) {
  inset-block-end: var(--statistics-touch-bar, var(--lux-target-minimum));
}
`;

export function statisticsSurface(value) {
  return value === "bare" || value === "glass" || value === "corner" ? value : "box";
}

export function placeStatisticsShade(shade, panel, { visible, portrait, compact }) {
  shade.hidden = !visible;
  if (!visible) {
    return;
  }
  const reach = portrait ? SHADE_REACH.portrait : SHADE_REACH.wide;
  const trim = compact && !portrait ? 0 : BARE_REACH;
  const left = panel.offsetLeft - reach.left;
  const top = panel.offsetTop + BARE_LIFT - reach.top;
  shade.style.left = `${left}px`;
  shade.style.top = `${top}px`;
  shade.style.width = `${panel.offsetLeft + panel.offsetWidth - trim + reach.right - left}px`;
  shade.style.height = `${panel.offsetTop + panel.offsetHeight + reach.bottom - top}px`;
  shade.toggleAttribute("data-portrait", portrait);
  shade.toggleAttribute("data-slim", panel.hasAttribute("data-slim"));
}

export function applyStatisticsPanelValues(root) {
  for (const [name, value] of Object.entries(PANEL_VALUES)) {
    root.style.setProperty(name, value);
  }
}

const finite = (value) => typeof value === "number" && Number.isFinite(value);
const oneDecimal = (value) => (finite(value) ? value.toFixed(1) : MISSING);
const megabits = (value) => (finite(value) ? value / 1e6 : null);
const trimmed = (value) => String(Math.round(value * 100) / 100);
const withUnit = (value, unit) => (value === MISSING ? MISSING : `${value} ${unit}`);

function newest(points) {
  return points.reduce((found, point) => (found === null || point.age < found.age ? point : found), null);
}

function languageName(language, locale) {
  if (!language || language === "und") {
    return "";
  }
  try {
    return new Intl.DisplayNames([locale], { type: "language" }).of(language) ?? language;
  } catch {
    return language;
  }
}

function qualityReason(report, capReason, text) {
  if (report?.chosen === true) {
    return text("statistics.quality_chosen");
  }
  const key = {
    display: "statistics.quality_auto_size",
    decode: "statistics.quality_auto_device",
    setting: "statistics.quality_auto_setting",
  }[capReason] ?? "statistics.quality_auto";
  return text(key);
}

function pictureValue(video, fallback) {
  const width = video?.width > 0 ? video.width : fallback?.width;
  const height = video?.height > 0 ? video.height : fallback?.height;
  if (!(width > 0 && height > 0)) {
    return MISSING;
  }
  const size = `${width} × ${height}`;
  return finite(video?.fps) ? `${size}, ${trimmed(video.fps)} fps` : size;
}

function codecValue(video) {
  if (!video?.codec && !video?.codecString) {
    return MISSING;
  }
  const name = [video.codec, video.range].filter(Boolean).join(", ");
  return video.codecString ? `${name} (${video.codecString})` : name;
}

function audioValue(audio, trackName, locale) {
  const name = trackName || languageName(audio?.language, locale);
  return [name, audio?.codec].filter(Boolean).join(", ") || MISSING;
}

function decoderValue(probes, text) {
  const video = probes.find((probe) => probe.type === "video" && probe.supported);
  if (video === undefined) {
    return MISSING;
  }
  return text(video.powerEfficient ? "statistics.hardware" : "statistics.software");
}

function droppedValue(dropped, presented, text, locale) {
  if (!finite(dropped)) {
    return MISSING;
  }
  if (!finite(presented) || presented <= 0) {
    return String(dropped);
  }
  const number = (value) => value.toLocaleString(locale === "en" ? "en-GB" : locale);
  return text("statistics.value_dropped", { dropped: number(dropped), frames: number(dropped + presented) });
}

export function statisticsRows(model) {
  const { report, snapshot, text, label, locale, all } = model;
  const points = report?.points ?? [];
  const last = newest(points);
  const bitrate = snapshot?.averagePlaybackBitrateKbps;
  const number = (value) => (value === null || value === undefined ? null : Number(value));
  const dropped = report === null ? number(snapshot?.droppedFrames) : report.dropped;
  const switches = report === null ? number(snapshot?.renditionSwitchCount) : report.switches;
  const startup = report === null ? snapshot?.averageInitialStartupTimeSeconds : report.startup;
  const liveLatency = last?.latency;
  const row = (id, key, value, override) => ({ id, label: label(override, key), value });
  const picture = [
    row("video", "statistics.video", pictureValue(report?.video, model.pictureSize)),
    row("quality", "statistics.quality", qualityReason(report, snapshot?.renditionCapReason, text)),
    row("codec", "statistics.codec", codecValue(report?.video)),
  ];
  if (all && finite(bitrate)) {
    picture.push(row("bitrate", "statistics.bitrate",
      text("statistics.value_average", { value: oneDecimal(bitrate / 1000) }), "bitrate"));
  }
  picture.push(row("audio", "statistics.audio", audioValue(report?.audio, model.audioName, locale)));

  const playback = [];
  if (all) {
    const buffer = oneDecimal(last?.buffer);
    playback.push(row("network", "statistics.network", withUnit(oneDecimal(megabits(last?.bandwidth)), "Mbit/s")));
    playback.push(row("buffer", "statistics.buffer",
      buffer === MISSING ? MISSING : text("statistics.value_ahead", { value: buffer })));
  }
  const stalls = report?.stalls ?? 0;
  playback.push(
    row("stalls", "statistics.stalls",
      report === null ? MISSING : stalls > 0 ? `${stalls}, ${trimmed(Math.round(report.stalledTime * 10) / 10)} s` : "0"),
    row("switches", "statistics.quality_changes", finite(switches) ? String(switches) : MISSING, "switches"),
    row("dropped", "statistics.dropped", droppedValue(dropped, report?.presented, text, locale), "droppedFrames"),
    row("decoder", "statistics.decoder", decoderValue(model.probes, text)),
  );

  const session = [row("startup", "statistics.time_to_start", withUnit(oneDecimal(startup), "s"))];
  if (all && model.live && finite(liveLatency)) {
    session.push(row("latency", "statistics.live_delay", `${oneDecimal(liveLatency)} s`));
  }
  if (model.lastCode) {
    session.push(row("code", "statistics.last_code", model.lastCode));
  }
  if (report?.session) {
    session.push({ id: "lux", label: "Lux", value: `${report.version}, ${report.session}` });
  }
  return [picture, playback, session];
}

export function statisticsText(groups, more) {
  return [...groups.flat(), ...more].map((row) => `${row.label}: ${row.value}`).join("\n");
}

const horizontal = (point) => RIGHT_EDGE - point.age;
const vertical = (value, top) => PLOT_HEIGHT - Math.min(1, value / top) * PLOT_RISE;
const place = (value) => Math.round(value * 100) / 100;

function segments(points, read) {
  const found = [];
  let run = [];
  for (const point of points) {
    const value = read(point);
    if (finite(value)) {
      run.push([horizontal(point), value]);
    } else if (run.length > 0) {
      found.push(run);
      run = [];
    }
  }
  if (run.length > 0) {
    run.push([RIGHT_EDGE + 1, run[run.length - 1][1]]);
    found.push(run);
  }
  return found;
}

function linePath(run, top) {
  return run.map(([x, value], index) => `${index === 0 ? "M" : "L"}${place(x)} ${place(vertical(value, top))}`).join("");
}

function stepPath(run, top) {
  return run.map(([x, value], index) => (index === 0
    ? `M${place(x)} ${place(vertical(value, top))}`
    : `H${place(x)}V${place(vertical(value, top))}`)).join("");
}

const close = (path, run) => `${path}V${PLOT_HEIGHT}H${place(run[0][0])}Z`;

export function statisticsPlots(points, live) {
  const ordered = [...points].sort((first, second) => second.age - first.age);
  const largest = (floor, read) => ordered.reduce((top, point) => {
    const value = read(point);
    return finite(value) ? Math.max(top, value * 1.1) : top;
  }, floor);
  const bufferTop = largest(34, (point) => point.buffer);
  const networkTop = Math.max(largest(20, (point) => megabits(point.bandwidth)),
    largest(20, (point) => megabits(point.quality)));
  const latencyTop = largest(10, (point) => point.latency);
  const droppedTop = ordered.reduce((top, point) => Math.max(top, point.dropped ?? 0), 4);

  const buffer = segments(ordered, (point) => point.buffer);
  const network = segments(ordered, (point) => megabits(point.bandwidth));
  const quality = segments(ordered, (point) => megabits(point.quality));
  const stalls = ordered.filter((point) => point.stalled)
    .map((point) => ({ x: place(horizontal(point) - 1), y: 0, width: 1, height: PLOT_HEIGHT, kind: "stats-stall" }));
  const lines = (runs, top) => runs.map((run) => ({ d: linePath(run, top), kind: "stats-line" }));
  const last = live
    ? { paths: lines(segments(ordered, (point) => point.latency), latencyTop), rects: [] }
    : {
      paths: [],
      rects: ordered.filter((point) => point.dropped > 0).map((point) => {
        const y = vertical(point.dropped, droppedTop);
        return { x: place(horizontal(point) - 0.85), y: place(y), width: 0.7, height: place(PLOT_HEIGHT - y),
          kind: "stats-bar" };
      }),
    };
  return [
    {
      paths: [
        ...buffer.map((run) => ({ d: close(linePath(run, bufferTop), run), kind: "stats-area" })),
        ...lines(buffer, bufferTop),
      ],
      rects: stalls,
    },
    {
      paths: [
        ...quality.map((run) => ({ d: close(stepPath(run, networkTop), run), kind: "stats-area quality" })),
        ...lines(network, networkTop),
      ],
      rects: [],
    },
    last,
  ];
}

export function statisticsReading(fraction) {
  return Math.max(0, Math.min(STATISTICS_WINDOW_SECONDS,
    Math.round(STATISTICS_WINDOW_SECONDS - fraction * STATISTICS_WINDOW_SECONDS)));
}

export function statisticsPointAt(points, secondsBack) {
  if (secondsBack === null) {
    return newest(points);
  }
  const wanted = secondsBack + 0.5;
  return points.reduce((found, point) => (found === null
    || Math.abs(point.age - wanted) < Math.abs(found.age - wanted) ? point : found), null);
}

function ask(player, read, fallback) {
  try {
    return read(player) ?? fallback;
  } catch {
    return fallback;
  }
}

export function readStatistics(player) {
  const audio = ask(player, (from) => [...(from?.audioTracks ?? [])].find((track) => track.enabled), undefined);
  return {
    snapshot: ask(player, (from) => from?.getStatistics?.(), null),
    report: ask(player, (from) => from?.getPlaybackReport?.(), null),
    probes: ask(player, (from) => [...(from?.decodingProbes ?? [])], []),
    live: ask(player, (from) => from?.duration === Infinity, false),
    audioName: audio?.label ?? "",
    position: ask(player, (from) => from?.currentTime, 0),
    outputPath: ask(player, (from) => from?.committedOutput, null),
    outputReason: ask(player, (from) => from?.committedOutputReason, null),
  };
}

export function statisticsDiagnostics(model, labels) {
  const { snapshot, probes } = model;
  const rows = [];
  const add = (label, value) => rows.push({ id: label, label, value });
  add(labels.position, formatClock(model.position));
  const displayWidth = snapshot?.displayWidth ?? null;
  const displayHeight = snapshot?.displayHeight ?? null;
  if (displayWidth !== null && displayHeight !== null) {
    add(labels.display, `${displayWidth}×${displayHeight}`);
  }
  const capHeight = snapshot?.renditionCapHeight ?? null;
  if (capHeight !== null) {
    const reason = { display: labels.capDisplay, decode: labels.capDecode, setting: labels.capSetting }[snapshot.renditionCapReason];
    add(labels.cappedAt, reason === undefined ? `${capHeight}p` : `${capHeight}p (${reason})`);
  }
  if (model.outputPath !== null) {
    add(labels.outputPath,
      model.outputReason === null ? model.outputPath : `${model.outputPath} (${model.outputReason})`);
  }
  for (const probe of probes) {
    const answer = probe.supported
      ? [
        labels.decodingSupported,
        probe.smooth ? labels.decodingSmooth : labels.decodingNotSmooth,
        probe.powerEfficient ? labels.decodingPowerEfficient : labels.decodingNotPowerEfficient,
      ].join(", ")
      : labels.decodingNotSupported;
    const several = probes.filter((other) => other.type === probe.type).length > 1;
    add(probe.type === "audio" ? labels.audioDecoding : labels.videoDecoding,
      several ? `${probe.contentType}: ${answer}` : answer);
  }
  return rows;
}

export class StatisticsPanel {
  #document;
  #panel;
  #list;
  #graphs;
  #labels;
  #plots;
  #reading;
  #rows = new Map();
  #shape = "";
  #points = [];
  #secondsBack = null;
  #text = (key) => key;
  #live = false;
  #animations = [];
  #timer = null;

  #rect;
  #position;

  constructor({ document, panel, list, rect = elementRect, point = (event) => event }) {
    this.#rect = rect;
    this.#position = point;
    this.#document = document;
    this.#panel = panel;
    this.#list = list;
    const create = (name, className) => {
      const node = document.createElement(name);
      if (className !== undefined) {
        node.className = className;
      }
      return node;
    };
    this.#graphs = create("div", "stats-graphs");
    this.#labels = [];
    this.#plots = [];
    for (let index = 0; index < 3; index += 1) {
      const block = create("div");
      const label = create("div", "stats-label");
      const plot = create("div", "stats-plot");
      const picture = document.createElementNS(SVG, "svg");
      picture.setAttribute("viewBox", `0 0 ${STATISTICS_WINDOW_SECONDS} ${PLOT_HEIGHT}`);
      picture.setAttribute("preserveAspectRatio", "none");
      picture.setAttribute("aria-hidden", "true");
      const layer = document.createElementNS(SVG, "g");
      picture.append(layer);
      plot.append(picture);
      block.append(label, plot);
      this.#graphs.append(block);
      this.#labels.push(label);
      this.#plots.push(layer);
    }
    const axis = create("div", "stats-axis");
    const from = create("span");
    this.#reading = create("span");
    const now = create("span");
    from.textContent = `-${STATISTICS_WINDOW_SECONDS} s`;
    axis.append(from, this.#reading, now);
    this.#graphs.append(axis);
    panel.append(this.#graphs);
    const readPoint = (event) => this.#point(event);
    this.#graphs.addEventListener("pointermove", readPoint);
    this.#graphs.addEventListener("pointerdown", readPoint);
    this.#graphs.addEventListener("pointerleave", () => this.#read(null));
    panel.addEventListener("scroll", () => this.#fade());
  }

  update({ groups, points, live, text, still }) {
    this.#text = text;
    this.#live = live;
    this.#points = points;
    this.#renderRows(groups);
    this.#renderPlots(still);
    this.#renderLabels();
    this.#fade();
  }

  follow(refresh) {
    this.#timer ??= setInterval(refresh, 1000);
  }

  stop() {
    clearInterval(this.#timer);
    this.#timer = null;
  }

  clear() {
    this.stop();
    this.#list.replaceChildren();
    this.#rows.clear();
    this.#shape = "";
    this.#points = [];
    this.#secondsBack = null;
    for (const animation of this.#animations) {
      animation.cancel();
    }
    this.#animations = [];
    for (const layer of this.#plots) {
      layer.replaceChildren();
    }
  }

  #renderRows(groups) {
    const filled = groups.filter((group) => group.length > 0);
    const shape = filled.map((group) => group.map((row) => row.id).join(",")).join(";");
    if (shape !== this.#shape) {
      this.#shape = shape;
      this.#rows.clear();
      let rowNumber = 0;
      this.#list.replaceChildren(...filled.map((group) => {
        const section = this.#document.createElement("dl");
        section.className = "stats-group";
        section.append(...group.map((row) => {
          const line = this.#document.createElement("div");
          line.className = "stats-row";
          line.toggleAttribute("data-action-clearance", rowNumber < 3);
          rowNumber += 1;
          const term = this.#document.createElement("dt");
          const value = this.#document.createElement("dd");
          line.append(term, value);
          this.#rows.set(row.id, { term, value });
          return line;
        }));
        return section;
      }));
    }
    for (const row of filled.flat()) {
      const nodes = this.#rows.get(row.id);
      if (nodes.term.textContent !== row.label) {
        nodes.term.textContent = row.label;
      }
      if (nodes.value.textContent !== row.value) {
        nodes.value.textContent = row.value;
      }
    }
  }

  #renderPlots(still) {
    for (const animation of this.#animations) {
      animation.cancel();
    }
    this.#animations = [];
    statisticsPlots(this.#points, this.#live).forEach((plot, index) => {
      const shapes = [
        ...plot.rects.map((rect) => {
          const node = this.#document.createElementNS(SVG, "rect");
          for (const name of ["x", "y", "width", "height"]) {
            node.setAttribute(name, String(rect[name]));
          }
          node.setAttribute("class", rect.kind);
          return node;
        }),
        ...plot.paths.map((path) => {
          const node = this.#document.createElementNS(SVG, "path");
          node.setAttribute("d", path.d);
          node.setAttribute("class", path.kind);
          return node;
        }),
      ];
      const layer = this.#plots[index];
      layer.replaceChildren(...shapes);
      if (!still && typeof layer.animate === "function") {
        this.#animations.push(layer.animate(
          [{ transform: "translateX(0)" }, { transform: "translateX(-1px)" }],
          { duration: 1000, easing: "linear", fill: "forwards" },
        ));
      }
    });
  }

  #renderLabels() {
    const point = statisticsPointAt(this.#points, this.#secondsBack);
    const node = (name, content, className) => {
      const made = this.#document.createElement(name);
      if (content !== "") {
        made.textContent = content;
      }
      if (className !== undefined) {
        made.className = className;
      }
      return made;
    };
    const buffer = [node("span", this.#text("statistics.buffer")), node("b", withUnit(oneDecimal(point?.buffer), "s"))];
    if (this.#points.some((entry) => entry.stalled)) {
      buffer.push(node("em", this.#text("statistics.stall")));
    }
    const quality = node("span", "");
    quality.append(node("i", "", "stats-key-area"), this.#text("statistics.quality"));
    const chosen = node("b", oneDecimal(megabits(point?.quality)));
    chosen.append(node("span", " Mbit/s", "stats-unit"));
    const network = [
      node("i", "", "stats-key-line"),
      node("span", this.#text("statistics.network")),
      node("b", oneDecimal(megabits(point?.bandwidth))),
      quality,
      chosen,
    ];
    const last = this.#live
      ? [node("span", this.#text("statistics.live_delay")), node("b", withUnit(oneDecimal(point?.latency), "s"))]
      : [node("span", this.#text("statistics.dropped_frames")),
        node("b", finite(point?.dropped) ? `${point.dropped}/s` : MISSING)];
    [buffer, network, last].forEach((content, index) => this.#labels[index].replaceChildren(...content));
    const axis = this.#reading.parentElement;
    axis.lastElementChild.textContent = this.#text("statistics.now");
    if (this.#secondsBack === null) {
      this.#graphs.removeAttribute("data-reading");
      this.#reading.textContent = "";
    } else {
      this.#graphs.setAttribute("data-reading", "");
      this.#reading.textContent = this.#secondsBack > 0 ? `-${this.#secondsBack} s` : this.#text("statistics.now");
      this.#graphs.style.setProperty("--statistics-reading",
        `${(STATISTICS_WINDOW_SECONDS - this.#secondsBack) / STATISTICS_WINDOW_SECONDS * 100}%`);
    }
  }

  #point(event) {
    const bounds = this.#rect(this.#graphs);
    if (bounds.width > 0) {
      this.#read(statisticsReading((this.#position(event).clientX - bounds.left) / bounds.width));
    }
  }

  #read(secondsBack) {
    if (secondsBack !== this.#secondsBack) {
      this.#secondsBack = secondsBack;
      this.#renderLabels();
    }
  }

  #fade() {
    const panel = this.#panel;
    panel.toggleAttribute("data-more", panel.scrollHeight - panel.scrollTop - panel.clientHeight > 6);
  }
}
