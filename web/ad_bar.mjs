import { controlSpacing } from "./control_spacing.mjs";

const AD_VOLUME = Object.freeze({ upright: false, narrow: false, smallTouch: false });
const TV_SCALE = 1.5;
const COMPACT_WIDTH = 620;
const SMALL_WIDTH = 480;
const NARROW_WIDTH = 340;
const THIN_WIDTH = 240;
const CONTROL_BOX = 24;
const TOUCH_TARGET = 44;
const TOUCH_EDGE_LIFT = 32;
const ONE_ROW_BOTTOM = 18;
const LINE_HEIGHT = 1.35;
const ROUNDING = 0.01;
const NARROW_GLASS = Object.freeze({ side: 8, gap: 7 });
const NARROW_TOUCH_GAP = 8;
const FLOATING = Object.freeze({ side: 10, bottom: 8, border: 1 });
const SMALL_GAPS = Object.freeze({ gap: 9, buttons: 10 });
const UPRIGHT_GAPS = Object.freeze({ gap: 8, buttons: 10 });
const COMPACT_TOUCH_BUTTON_GAP = 14;
const PILL = Object.freeze({
  wide: Object.freeze({ text: 12.5, block: 5, inline: 11 }),
  small: Object.freeze({ text: 12, block: 5, inline: 10 }),
  touch: Object.freeze({ text: 12.5, block: 11, inline: 14 }),
  compactTouch: Object.freeze({ text: 12.5, block: 9, inline: 11 }),
  narrowTouch: Object.freeze({ text: 12, block: 8, inline: 9 }),
  smallTouch: Object.freeze({ text: 12, block: 9, inline: 11 }),
  icon: Object.freeze({ block: 6, inline: 8 }),
  touchIcon: Object.freeze({ block: 9, inline: 11 }),
  iconSize: 16,
});
const CLEARANCE = Object.freeze({ plain: 8, glass: 4 });
const TRACK_MINIMUM = Object.freeze({ usual: 20, narrow: 10 });
const THIN = Object.freeze({
  gap: 6, buttons: 8, side: 10, bottom: 11, text: 11.5, line: 3, reach: 8, across: 4,
  mouse: Object.freeze({ height: 28, inline: 7 }), touch: Object.freeze({ height: 34, inline: 11 }),
});
const SOUND_TOUCH = Object.freeze({ height: 48, across: 11 });
const APPEARANCE = Object.freeze({
  "--ad-bar-backdrop": "rgb(8 11 22)",
  "--ad-bar-text": "rgb(255 255 255)",
  "--ad-bar-badge": "rgb(255 255 255 / 17%)",
  "--ad-bar-pill": "rgb(255 255 255 / 14%)",
  "--ad-bar-pill-tv": "rgb(255 255 255 / 26%)",
  "--ad-bar-solid": "rgb(255 255 255)",
  "--ad-bar-solid-text": "rgb(12 16 32)",
});

export const AD_BAR_FIT = Object.freeze(["track", "short", "time", "badge"]);

function measures({ width, height, touch, tv }) {
  const scale = tv ? TV_SCALE : 1;
  const across = width / scale;
  const upright = height > width;
  return {
    scale, touch, upright,
    compact: !upright && across < COMPACT_WIDTH,
    small: !upright && across < SMALL_WIDTH,
    narrow: across < NARROW_WIDTH,
    thin: width < THIN_WIDTH,
  };
}

function showsAdVolume(player) {
  const { touch, upright, small, narrow } = measures(player);
  return (AD_VOLUME.upright || !upright) && (AD_VOLUME.narrow || !narrow) && (AD_VOLUME.smallTouch || !(small && touch));
}

function pillShape({ touch, compact, small }) {
  if (!touch) {
    return small ? PILL.small : PILL.wide;
  }
  return small ? PILL.smallTouch : compact ? PILL.compactTouch : PILL.touch;
}

export function adBarSpacing(spacing, player) {
  const { glass = "full", edge, rows, track, pills, target, compactActions } = player;
  const size = measures(player);
  const { scale, touch, upright, compact, small, narrow, thin } = size;
  const floating = glass !== "full" && !thin;
  const stacked = rows > 1 && !edge && !thin;
  const usual = controlSpacing(spacing, { ...player, edge: false });
  let gap = usual.gap / scale;
  let buttonGap = usual.buttonGap / scale;
  if (small || upright) {
    ({ gap, buttons: buttonGap } = upright ? UPRIGHT_GAPS : SMALL_GAPS);
  }
  if (touch && compact) {
    buttonGap = COMPACT_TOUCH_BUTTON_GAP;
  }
  if (compactActions && floating) gap = buttonGap = NARROW_GLASS.gap;
  if (compactActions && touch) buttonGap = NARROW_TOUCH_GAP;
  if (thin) {
    ({ gap, buttons: buttonGap } = THIN);
  }
  const bottom = thin ? THIN.bottom
    : floating || stacked ? usual.bottom / scale : ONE_ROW_BOTTOM + (edge && touch ? TOUCH_EDGE_LIFT : 0);
  const thinShape = THIN[touch ? "touch" : "mouse"];
  const shape = thin ? { text: THIN.text, inline: thinShape.inline } : compactActions && touch ? PILL.narrowTouch : pillShape(size);
  const iconShape = touch ? PILL.touchIcon : PILL.icon;
  const height = ({ block }, content) => Math.max(content + block * 2, touch ? TOUCH_TARGET : 0);
  const pillHeight = thin ? thinShape.height : height(shape, shape.text * LINE_HEIGHT);
  const iconPillHeight = thin ? thinShape.height : height(iconShape, PILL.iconSize);
  const compactPills = compact || upright;
  const row = Math.max(CONTROL_BOX, pills ? Math.max(pillHeight, compactPills ? iconPillHeight : 0) : 0);
  const below = bottom + (floating ? FLOATING.bottom + FLOATING.border : 0);
  const above = (stacked ? usual.rowGap / scale + track : 0) + (floating ? usual.glassTop / scale + FLOATING.border : 0);
  const band = Math.ceil(below + row + above - ROUNDING) + (floating ? CLEARANCE.glass : CLEARANCE.plain);
  const minimum = target / scale;
  const reach = (box, least = minimum) => {
    const centre = below + row / 2;
    const over = Math.max(0, Math.min((least - box) / 2, band - centre - box / 2));
    return { over, under: Math.max(0, Math.min(centre - box / 2, least - box - over)) };
  };
  const across = Math.min(buttonGap / 2, Math.max(0, (minimum - CONTROL_BOX) / 2));
  const button = reach(CONTROL_BOX);
  const [pill, iconPill] = [pillHeight, iconPillHeight].map((box) =>
    thin ? { over: THIN.reach, under: THIN.reach } : reach(box));
  const soundAcross = compactActions ? across : SOUND_TOUCH.across;
  const sound = touch
    ? { ...reach(CONTROL_BOX, SOUND_TOUCH.height), before: soundAcross,
      after: pills ? (thin ? THIN.across : soundAcross) : buttonGap - soundAcross,
      screen: pills ? across : soundAcross }
    : { ...button, before: across, after: across, screen: across };
  const pixels = {
    band, gap, "button-gap": buttonGap, "row-gap": usual.rowGap / scale, bottom,
    side: thin ? THIN.side : compactActions && floating ? NARROW_GLASS.side : usual.side / scale, "edge-inset": usual.edgeInset / scale,
    box: CONTROL_BOX, across,
    "button-over": button.over, "button-under": button.under,
    "sound-over": sound.over, "sound-under": sound.under, "sound-before": sound.before, "sound-after": sound.after,
    "screen-before": sound.screen, "thin-line": THIN.line,
    "pill-height": pillHeight, "pill-inline": shape.inline, "pill-text": shape.text, "pill-icon": PILL.iconSize,
    "pill-over": pill.over, "pill-under": pill.under,
    "icon-pill-height": iconPillHeight, "icon-pill-inline": iconShape.inline,
    "icon-pill-over": iconPill.over, "icon-pill-under": iconPill.under,
    "pill-gap": 6, "status-gap": 9, "status-text": 13, "badge-text": 10.5, "badge-block": 3, "badge-inline": 7,
    "badge-radius": 7, "track-minimum": narrow ? TRACK_MINIMUM.narrow : TRACK_MINIMUM.usual,
    "glass-side": floating ? FLOATING.side : 0, "glass-bottom": floating ? FLOATING.bottom : 0,
    "glass-top": floating ? usual.glassTop / scale : 0, "glass-radius": (usual.glass?.radius ?? 0) / scale,
  };
  return Object.fromEntries(Object.entries(pixels).map(([name, value]) => [name, value * scale]));
}

export function applyAdBar(root, sizes, { tv }) {
  for (const [property, value] of Object.entries(APPEARANCE)) {
    root.style.setProperty(property, value);
  }
  root.style.setProperty("--ad-bar-scale", String(tv ? TV_SCALE : 1));
  for (const [name, value] of Object.entries(sizes)) {
    root.style.setProperty(`--ad-bar-${name}`, `${value}px`);
  }
}

export function adBarContent(player) {
  const { compact, narrow, upright, thin } = measures(player);
  return {
    fit: upright && !thin && !player.edge && player.rows < 2 ? ["track"] : [], thin,
    inLine: !thin && !player.edge && player.rows < 2,
    volume: showsAdVolume(player), badge: !thin && (upright || !narrow), shortBadge: compact,
    learnMoreText: !compact && !upright, skipIcon: !upright && !player.compactActions,
  };
}

export const AD_BAR_STYLE = `.ad-status {
  display: none;
}
.root[data-ad-bar] {
  --ad-status-height: var(--ad-bar-spare, 0);
}
.root[data-ad-bar] .ad-band {
  display: none;
}
.root[data-ad-bar] .controls {
  padding: 0;
  gap: 0;
  color: var(--ad-bar-text);
  background: transparent;
}
.root[data-ad-bar] .controls::before {
  content: "";
  position: absolute;
  inset: auto 0 0;
  height: var(--ad-bar-band);
  z-index: -1;
  background: var(--ad-bar-backdrop);
}
.root[data-ad-bar] .region:is([data-region="bottom"], [data-region="edge"]) {
  gap: var(--ad-bar-row-gap);
  padding: 0 var(--ad-bar-side) var(--ad-bar-bottom);
  border: 0;
  background: transparent !important;
}
.root[data-ad-bar] .region > :is(.glass, .region-backdrop, .decoration) {
  display: none;
}
.root[data-ad-bar][data-control-glass] .region[data-region="bottom"] {
  margin: 0 var(--ad-bar-glass-side) var(--ad-bar-glass-bottom);
  padding-top: var(--ad-bar-glass-top);
  border: var(--control-glass-border-width) solid var(--ad-glass-line);
  border-radius: var(--ad-bar-glass-radius);
  background: var(--ad-glass-surface) !important;
  backdrop-filter: none;
  box-shadow: none;
}
.root[data-ad-bar="edge"] .region[data-region="bottom"] {
  position: relative;
  z-index: 1;
  pointer-events: none;
}
.root[data-ad-bar="edge"] .region[data-region="bottom"] .row :is(button, input) {
  pointer-events: auto;
}
.root[data-ad-bar="edge"] .region[data-region="edge"] {
  position: absolute;
  inset: auto 0 0;
  padding: 0 var(--ad-bar-edge-inset);
  pointer-events: none;
}
:host(:fullscreen) .root[data-ad-bar="edge"] .region[data-region="edge"],
.frame[data-fullscreen] .root[data-ad-bar="edge"] .region[data-region="edge"] {
  padding: 0;
}
.root[data-ad-bar] .controls .row {
  flex-wrap: nowrap;
  gap: var(--ad-bar-gap);
  margin: 0;
  padding: 0;
}
.root[data-ad-bar] .controls .row:not(:has(> .ad-progress, [data-control="play_pause"])) {
  display: none;
}
.root[data-ad-compact-row] .controls .region[data-region="edge"]:not(:has([data-control="play_pause"])) {
  display: none;
}
.root[data-ad-bar] .controls .slot {
  display: flex;
  flex: none;
  flex-wrap: nowrap;
  align-items: center;
  gap: var(--ad-bar-button-gap);
}
.root[data-ad-bar] .controls .row > .spacer {
  display: none;
}
.root[data-ad-bar] .controls .trailing {
  margin-inline-start: auto;
}
.root[data-ad-bar] .ad-status {
  display: flex;
  flex: none;
  align-items: center;
  gap: var(--ad-bar-status-gap);
  color: var(--ad-bar-text);
  font-size: var(--ad-bar-status-text);
  font-weight: 500;
  font-variant-numeric: tabular-nums;
  line-height: 1.35;
  white-space: nowrap;
}
.root[data-ad-bar] .ad-status:not(:has(> :not([hidden], :empty))) {
  display: none;
}
.root[data-ad-bar] .ad-badge {
  padding: var(--ad-bar-badge-block) var(--ad-bar-badge-inline);
  border-radius: var(--ad-bar-badge-radius);
  background: var(--ad-bar-badge);
  font-size: var(--ad-bar-badge-text);
  font-weight: 700;
}
.root[data-ad-bar] .ad-progress {
  min-width: var(--ad-bar-track-minimum);
}
.root[data-ad-bar] .ad-rail {
  height: calc(var(--seek-rest-height, var(--lux-spacing-tight)) * var(--ad-bar-scale));
}
.root[data-ad-bar="edge"] .ad-rail {
  border-radius: var(--lux-radius-pill) var(--lux-radius-pill) 0 0;
}
.root[data-ad-bar] .controls .row button {
  z-index: 1;
  flex: none;
  box-sizing: border-box;
  min-width: calc(var(--ad-bar-box) + var(--ad-bar-across) * 2);
  min-height: 0;
  height: calc(var(--ad-bar-box) + var(--ad-bar-button-over) + var(--ad-bar-button-under));
  margin: calc(var(--ad-bar-button-over) * -1) calc(var(--ad-bar-across) * -1) calc(var(--ad-bar-button-under) * -1);
  padding: var(--ad-bar-button-over) 0 var(--ad-bar-button-under);
  gap: 0;
}
.root[data-ad-bar] .controls .row button:is([data-control="ad_learn_more"], [data-control="skip_ad"]) {
  --pill-over: var(--ad-bar-pill-over);
  --pill-under: var(--ad-bar-pill-under);
  --pill-height: var(--ad-bar-pill-height);
  --pill-inline: var(--ad-bar-pill-inline);
  --pill-surface: var(--ad-bar-pill);

  height: calc(var(--pill-height) + var(--pill-over) + var(--pill-under));
  margin: calc(var(--pill-over) * -1) calc(var(--ad-bar-across) * -1) calc(var(--pill-under) * -1);
  padding: var(--pill-over) calc(var(--ad-bar-across) + var(--pill-inline)) var(--pill-under);
  gap: var(--ad-bar-pill-gap);
  flex-direction: row-reverse;
  border-radius: var(--lux-radius-pill);
  color: var(--ad-bar-text);
  background: transparent;
  opacity: 1;
  font-size: var(--ad-bar-pill-text);
  font-weight: 500;
  line-height: 1.35;
  white-space: nowrap;
}
.root[data-ad-bar] .controls .row button:is([data-control="ad_learn_more"], [data-control="skip_ad"])::before {
  content: "";
  position: absolute;
  inset: var(--pill-over) var(--ad-bar-across) var(--pill-under);
  z-index: -1;
  border-radius: var(--lux-radius-pill);
  background: var(--pill-surface);
}
.root[data-ad-bar] .controls .row button:is([data-control="ad_learn_more"], [data-control="skip_ad"]) .icon {
  width: var(--ad-bar-pill-icon);
  height: var(--ad-bar-pill-icon);
  filter: none;
}
.root[data-ad-bar] .controls [data-control="ad_learn_more"] .label:empty {
  display: none;
}
.root[data-ad-bar] .controls .row button[data-control="ad_learn_more"]:has(.label:empty) {
  --pill-over: var(--ad-bar-icon-pill-over);
  --pill-under: var(--ad-bar-icon-pill-under);
  --pill-height: var(--ad-bar-icon-pill-height);
  --pill-inline: var(--ad-bar-icon-pill-inline);
}
.root[data-ad-bar] .controls .row button[data-control="skip_ad"]:not(:disabled) {
  --pill-surface: var(--ad-bar-solid);

  color: var(--ad-bar-solid-text);
}
.root[data-ad-bar][data-layout="tv"] .controls .row button:is([data-control="ad_learn_more"], [data-control="skip_ad"]):focus {
  --pill-surface: var(--ad-bar-solid);

  color: var(--ad-bar-solid-text);
}
.root[data-ad-bar][data-layout="tv"] .controls .row button[data-control="skip_ad"]:not(:disabled, :focus) {
  --pill-surface: var(--ad-bar-pill-tv);

  color: var(--ad-bar-text);
}
.root[data-ad-bar] .controls .row button[data-control="skip_ad"]:is(:disabled, [data-textual]) .icon {
  display: none;
}
.root[data-ad-bar] .controls .row :is([data-control="ad_learn_more"], [data-control="skip_ad"]) {
  order: -2;
}
.root[data-ad-bar] .controls .volume-frame[data-volume-mode]:not([hidden]) {
  --volume-gap-before: var(--ad-bar-button-gap);
  --volume-rest: calc(var(--seek-rest-height, var(--lux-spacing-tight)) * var(--ad-bar-scale));
}
.root[data-ad-bar] .controls .trailing > [data-control="mute"] {
  order: -4;
}
.root[data-ad-bar] .controls .trailing > .volume-frame[data-volume-mode]:not([hidden]) {
  order: -3;
}
.root[data-ad-fit~="track"] .ad-progress,
.root[data-ad-fit~="time"] .ad-remaining {
  display: none;
}
.root[data-ad-bar] .controls .row button[data-control="fullscreen"] {
  min-width: calc(var(--ad-bar-box) + var(--ad-bar-screen-before) + var(--ad-bar-across));
  margin-inline-start: calc(var(--ad-bar-screen-before) * -1);
  padding-inline-start: calc(var(--ad-bar-screen-before) - var(--ad-bar-across));
}
.root[data-ad-sound] .controls .row button[data-control="mute"] {
  position: relative;
  z-index: 2;
  order: -3;
  width: calc(var(--ad-bar-box) + var(--ad-bar-sound-before) + var(--ad-bar-sound-after));
  min-width: 0;
  height: calc(var(--ad-bar-box) + var(--ad-bar-sound-over) + var(--ad-bar-sound-under));
  margin: calc(var(--ad-bar-sound-over) * -1) calc(var(--ad-bar-sound-after) * -1) calc(var(--ad-bar-sound-under) * -1) calc(var(--ad-bar-sound-before) * -1);
  padding: var(--ad-bar-sound-over) 0 var(--ad-bar-sound-under);
}
.root[data-ad-sound] .controls .row button[data-control="mute"]:dir(rtl) {
  margin-inline: calc(var(--ad-bar-sound-before) * -1) calc(var(--ad-bar-sound-after) * -1);
}
.root[data-ad-sound] .controls .row button[data-control="mute"] .icon {
  position: absolute;
  inset-inline-start: calc(var(--ad-bar-sound-before) + (var(--ad-bar-box) - var(--lux-spacing-large)) / 2);
}
.root[data-ad-bar] .ad-sound {
  display: flex;
  flex: none;
  align-items: center;
  justify-content: center;
  order: -3;
  width: var(--ad-bar-box);
  height: var(--ad-bar-box);
  color: var(--ad-bar-text);
  pointer-events: none;
}
.root[data-ad-bar="thin"][data-ad] .controls .region[data-region] {
  position: static;
  gap: 0;
  margin: 0;
  padding: 0 var(--ad-bar-side) var(--ad-bar-bottom);
  border: 0;
  background: transparent !important;
}
.root[data-ad-bar="thin"][data-ad] .controls .region[data-region]:not(:has([data-control="play_pause"])),
.root[data-ad-bar="thin"] .ad-status {
  display: none;
}
.root[data-ad-bar="thin"] .ad-progress {
  position: absolute;
  inset: auto 0 0;
  height: var(--ad-bar-thin-line);
}
.root[data-ad-bar="thin"] .ad-rail {
  height: 100%;
  border-radius: 0;
}
.root[data-ad-bar] .ad-badge.opening:not([hidden]) {
  display: flex;
}
.root[data-ad-bar] .ad-badge .turn {
  position: relative;
  white-space: pre;
}
.root[data-ad-bar] .ad-badge .turn-short {
  position: absolute;
  inset: 0 auto auto 0;
}
`;
