import { AmbientFill, ambientEffectRegistration, inlineVideoGeometry } from "./ambient_fill.mjs";
import { GLASS_QUERIES, GLASS_STYLE, GlassSurfaces, glassRecipe } from "./glass_surface.mjs";
import { HDR_BADGE_STYLE, HDR_BADGE_VALUES } from "./hdr_badge.mjs";
import { CaptionLayer } from "./caption_layer.mjs";
import { CaptionMirror } from "./caption_mirror.mjs";
import { elementRect, fullscreenHostScale, fullscreenTurnFrames, playerSpace } from "./fullscreen_geometry.mjs";
import { LuxCaptions } from "./lux_captions.mjs";
import { LuxUi, LuxUiEffect, LuxUiSizeSection, LuxUiThemeSection, LuxUiViewSection, luxUiSectionNames } from "./lux_ui.mjs";
import { resolveSourceUrl } from "./media_output.mjs";
import { FullscreenMode, isPhone, PresentationController } from "./presentation.mjs";
import { STATISTICS_STYLE, StatisticsEntry } from "./statistics_entry.mjs";
import {
  STATISTICS_PANEL_STYLE, StatisticsPanel, applyStatisticsPanelValues, placeStatisticsShade, readStatistics,
  statisticsDiagnostics, statisticsSurface,
  statisticsRows, statisticsText,
} from "./statistics_panel.mjs";
import { SlideMotion, SwipeGesture } from "./swipe_gesture.mjs";
import { playerWidthMetrics, playerWidthThresholds } from "./generated/player_widths.mjs";
import { ThemeFonts } from "./theme_fonts.mjs";
import { ThemeAnimator } from "./theme_animator.mjs";
import { themeIcon } from "./theme_icons.mjs";
import { AD_BAR_FIT, AD_BAR_STYLE, adBarContent, adBarSpacing, applyAdBar } from "./ad_bar.mjs";
import { AD_DOTS_STYLE, AdDots } from "./ad_dots.mjs";
import {
  adClearSpaces, CHAPTER_GAPS_STYLE, chapterGaps, chapterGapWidth, chapterMask, chaptersDrawn, chapterTitleAt,
  labelChapter,
} from "./chapter_gaps.mjs";
import { AdSound } from "./ad_sound.mjs";
import { CENTRE_GLASS, CENTRE_PLAY_STYLE, CentrePlay, centrePlaySizes, MINIMAL_DISC } from "./centre_play.mjs";
import { applyCompactPlayerValues, COMPACT_PLAYER_STYLE, COMPACT_SETTINGS } from "./compact_player.mjs";
import { captionPlacement, CONTROL_FOCUS, controlSpacing, EDGE_TOUCH_REACH, LIVE_CLOCK_SEPARATOR_MARGIN, liveKind, SEEK_AREA, spinnerSize, TV_LIVE_BADGE, tvLiveClockLimit } from "./control_spacing.mjs";
import { applyMenuStyle, captionsBeside, menuRowText, menuStyle, menuTransitionScale, SETTINGS_MENU_STYLE } from "./settings_menu.mjs";
import { LineMotion, SEEK_JUMP_US, watchDragEnds } from "./line_pointing.mjs";
import {
  adMarkAt, captionClearance, hidesCaptionsWhileDragging, placeSeekPreview, SEEK_PREVIEW_STYLE, seekPreviewBottom,
  seekPreviewLeft, writeSeekPreview,
} from "./seek_preview.mjs";
import { groupedRows, playingText } from "./menu_groups.mjs";
import { SKIP_FEEDBACK_STYLE, SkipFeedback } from "./skip_feedback.mjs";
import { ThemeLayout } from "./theme_layout.mjs";
import {
  VOLUME_OPEN_MS, VOLUME_OPEN_RIGHT_GROUP_MS, VOLUME_STYLE, captionsAside, fittedVolumeLength, levelOn, preferredVolumeLength,
  pulledAway, sideLine, stillWhereOpened, upLine, upwardBox, volumeCanBeSet, volumeOpensUpwards, volumeRoom, volumeTrack,
  withVolumeDefaults,
} from "./volume_slider.mjs";
import { ThemeStage } from "./theme_stage.mjs";
import {
  clockTexts, CONTEXT_ATTRIBUTES, CONTEXT_QUERIES, cssColor, drawsThemeFont, preferredGamut, surfaceColor, themeContexts,
  tokenProperties,
} from "./theme_values.mjs";
import { MENU_MOTION_STYLE, MenuMotion, menuMoves } from "./menu_motion.mjs";
import {
  applyListMenu, chosenDot, LIST_MENU_STYLE, listChoiceLabel, listColumns, moveDot, openList, takeOptions, turnList,
} from "./menu_list.mjs";
import {
  applySheetMenu, clearSheetMenu, isSheetStyle, SHEET_MENU_STYLE, sheetCommandStep, sheetContent, sheetHighlight,
  sheetPageContent, sheetView,
} from "./menu_sheet.mjs";
import { PLUGIN_PANEL_STYLE, pluginPanelSummary } from "./plugin_panel.mjs";
import { ERROR_DETAILS_STYLE, ErrorDetails } from "./error_details.mjs";
import { NOTICE_STYLE, NoticeCard, RECONNECT_STYLE, ReconnectStatus } from "./notice_card.mjs";
import { LOADING_RING_STYLE, LoadingRing, loadingRingPlacement, tallRingBar } from "./loading_ring.mjs";
import {
  NARROW_UP_NEXT, STACKED_UP_NEXT, THEMED_ERROR_STYLE, THEMED_NOTICE_STYLE, THEMED_UP_NEXT_STYLE, UP_NEXT_CLEARANCE,
  applyThemeStyle,
} from "./themed_cards.mjs";
import { measureDigitCell, renderTimecode } from "./timecode.mjs";
import { errorTextKey, formatClock, resolveUiLocale, uiDirection, uiString, videoFillCss } from "./ui_format.mjs";
import { gliding, resetWheelGlide, trackWheelGlide, wheelLift } from "./wheel_glide.mjs";
import { WheelOrigin } from "./wheel_origin.mjs";
import { isWheelNotch } from "./wheel_notch.mjs";

export const FORWARDED_EVENTS = Object.freeze([
  "loadstart", "progress", "suspend", "abort", "error", "emptied", "stalled", "loadedmetadata",
  "loadeddata", "canplay", "canplaythrough", "playing", "waiting", "seeking", "seeked", "ended",
  "durationchange", "timeupdate", "play", "pause", "ratechange", "resize", "volumechange", "warning",
  "liveedgechange", "audiotrackadd", "audiotrackremove", "audiotrackschange", "videotrackadd",
  "videotrackremove", "videotrackschange", "texttrackadd", "texttrackremove", "texttrackschange",
  "keystatuschange", "drmsessionupdate", "outputcommitted", "decodingprobeschange",
]);

export const PLAYBACK_RATES = Object.freeze([0.5, 0.75, 1, 1.25, 1.5, 2]);

export const DEFAULT_LABELS = Object.freeze({
  captions: "Captions",
  captionsOff: "Off",
  speed: "Speed",
  stats: "Statistics",
  stateLabel: "State",
  position: "Position",
  droppedFrames: "Dropped frames",
  outputPath: "Output path",
  videoDecoding: "Video decoding",
  audioDecoding: "Audio decoding",
  decodingSupported: "supported",
  decodingNotSupported: "not supported",
  decodingSmooth: "smooth",
  decodingNotSmooth: "not smooth",
  decodingPowerEfficient: "power efficient",
  decodingNotPowerEfficient: "not power efficient",
  bitrate: "Bitrate (kbit/s)",
  switches: "Rendition switches",
  display: "Display",
  cappedAt: "Capped at",
  capDisplay: "display",
  capDecode: "decode",
  capSetting: "setting",
  player: "Media player",
  pictureInPicture: "Picture in picture",
  rotateHint: "Rotate your device to landscape for the full picture",
});

const AD_CLOCK_SIZE = "13px";
const STATISTICS_MENU_ITEM = "control:statistics";
const DEFAULT_TRACK_PX = 4;

const SETTING_DEFAULTS = Object.freeze({
  "ui.keyboard_shortcuts.enabled": true,
  "ui.touch.picture_tap": "controls",
  "ui.touch.play_button": "centre",
  "ui.controls.main_action": "end",
  "ui.focus.style": "fill",
  "ui.double_tap_seek.devices": Object.freeze(["touch"]),
  "ui.seek_on_horizontal_scroll": false,
  "ui.scroll_on_line": "both",
  "ui.statistics.enabled": true,
  "ui.spatial_navigation": "auto",
  "ui.fullscreen.mode": "auto",
  "ui.fullscreen.lock_orientation": "content",
  "ui.fullscreen.swipe_gesture": false,
  "ui.pip.enabled": true,
  "ui.pip.auto_enter": false,
  "ui.motion.reduce": "platform",
});

const SWIPE_CLICK_GUARD_MS = 80;

const SIZE_TRANSITION = "aspect-ratio var(--lux-motion-duration-medium) var(--lux-motion-easing-standard)";
const SECTION_INDICES = Object.freeze([
  ...luxUiSectionNames.map((name, index) => [name, index]),
  ["theme_palette", LuxUiThemeSection.THEME_PALETTE],
  ["theme_tokens", LuxUiThemeSection.THEME_TOKENS],
  ["theme_icons", LuxUiThemeSection.THEME_ICONS],
  ["theme_surfaces", LuxUiThemeSection.THEME_SURFACES],
  ["theme_fonts", LuxUiThemeSection.THEME_FONTS],
  ["theme_animations", LuxUiThemeSection.THEME_ANIMATIONS],
  ["animation", LuxUiViewSection.ANIMATION],
  ["layout", LuxUiViewSection.LAYOUT],
  ["progress", LuxUiViewSection.PROGRESS],
  ["size", LuxUiSizeSection.SIZE],
]);

const MOTION_CONTEXTS = Object.freeze({ always: "reduced", never: "full" });
const DOUBLE_TAP_INTERVAL_MS = 300;
const TOUCH_DOUBLE_TAP_INTERVAL_MS = 320;
const DOUBLE_TAP_DISTANCE_PX = 48;
const PHONE_SHORT_EDGE_PX = 600;

export function motionContext(preference) {
  return MOTION_CONTEXTS[preference] ?? null;
}

const ICON_FILES = Object.freeze({
  "icon.play": "play.svg",
  "icon.pause": "pause.svg",
  "icon.volume_on": "volume_on.svg",
  "icon.volume_off": "volume_off.svg",
  "icon.volume_low": "volume_low.svg",
  "icon.mute": "volume_off.svg",
  "icon.fullscreen_enter": "fullscreen_enter.svg",
  "icon.fullscreen": "fullscreen_enter.svg",
  "icon.fullscreen_exit": "fullscreen_exit.svg",
  "icon.settings": "settings.svg",
  "icon.skip_ad": "skip_ad.svg",
  "icon.open_external": "open_external.svg",
  "icon.error": "error.svg",
  "icon.dot": "dot.svg",
  "icon.seek": "seek.svg",
  "icon.volume": "volume_on.svg",
  "icon.seek_back": "seek_back.svg",
  "icon.replay": "replay.svg",
  "icon.seek_forward": "seek_forward.svg",
  "icon.pip": "pip.svg",
  "icon.captions": "captions.svg",
  "icon.captions_on": "captions_on.svg",
  "icon.arrow_down": "arrow_down.svg",
  "icon.arrow_left": "arrow_left.svg",
  "icon.arrow_right": "arrow_right.svg",
  "icon.arrow_up": "arrow_up.svg",
  "icon.back": "back.svg",
  "icon.check": "check.svg",
  "icon.chevron": "chevron.svg",
  "icon.close": "close.svg",
  "icon.copy": "copy.svg",
  "icon.spinner": "spinner.svg",
  "icon.stats": "stats.svg",
});

const LABEL_OVERRIDES = Object.freeze({
  "control.pip": "pictureInPicture",
  "menu.captions": "captions",
  "menu.subtitles": "captions",
  "menu.captions.off": "captionsOff",
  "menu.speed": "speed",
});

const PRESENTATION_NAMES = Object.freeze({
  inline: "INLINE",
  fullscreen: "FULLSCREEN",
  picture_in_picture: "PICTURE_IN_PICTURE",
});

export function iconUrl(name) {
  const file = ICON_FILES[name] ?? ICON_FILES[`icon.${name}`];
  if (file === undefined) {
    throw new RangeError(`Unknown icon ${name}`);
  }
  return new URL(`./generated/icons/${file}`, import.meta.url).href;
}

const PART_NAMES = Object.freeze({
  play_pause: "play-button",
  mute: "mute-button",
  volume: "volume",
  seek_bar: "seek",
  settings: "settings-button",
  fullscreen: "fullscreen-button",
  skip_ad: "skip-ad-button",
  live: "live-button",
  ad_learn_more: "ad-learn-more-button",
});

function visibleColour(colour) {
  return colour !== "transparent" && !/^(?:rgba|hsla)\(.*?,\s*0(?:\.0+)?\)$|\/\s*0(?:\.0+)?%?\)$/.test(colour);
}

function paintsSurface(style) {
  return visibleColour(style.backgroundColor) || style.backgroundImage !== "none" ||
    style.boxShadow !== "none" || ["Top", "Right", "Bottom", "Left"].some((side) =>
      Number.parseFloat(style[`border${side}Width`]) > 0 && visibleColour(style[`border${side}Color`]));
}

const PICK_SECTION = 0x10000;
const ARROW_DIRECTIONS = new Map([["ArrowUp", 0], ["ArrowDown", 1], ["ArrowLeft", 2], ["ArrowRight", 3]]);

function setPlayerWidthMetrics(root) {
  for (const [metric, value] of Object.entries(playerWidthMetrics)) {
    const name = metric.replace(/[A-Z]/g, (letter) => `-${letter.toLowerCase()}`);
    const css = metric === "menuFadeMinimum" ? `rgba(0, 0, 0, ${value})`
      : metric.endsWith("Ratio") ? `${value * 100}%` : `${value}px`;
    root.style.setProperty(`--lux-width-${name}`, css);
  }
}
const SCRUB_THRESHOLD_PX = 3;
const FINGER_WHEEL_IDLE_MS = 420;
const TRACKPAD_WHEEL_IDLE_MS = 160;
const WHEEL_MOMENTUM_MS = 400;
const WHEEL_RESUME_MS = 1500;
const WHEEL_LINE_PX = 16;
const VOLUME_SAME = 0.005;
const CURSOR_SETTLE_MS = 8;
const CURSOR_SLOP_PX = 4;
const CURSOR_HISTORY = 12;
const INPUT_KINDS = Object.freeze({ pointer: 0, touch: 1, remote: 2 });
const ACTIVITY_INTERVAL_MS = 100;
const SEEK_PAGE_STEPS = 6;
const VOLUME_HOVER_LEAVE_MS = 220;
const VOLUME_MOUSE_DRAG_LEAVE_MS = 300;
const VOLUME_TOUCH_DRAG_LEAVE_MS = 2200;
const VOLUME_TAP_MS = 2600;
const VOLUME_KEY_MS = 1200;
const SMALL_PLAYER_PX = 480;
const SEEK_LANDING_MS = 250;
const CONTROL_SHADOWS = {
  "--control-icon-shadow": "0 1px 2px rgb(0 0 0 / 40%)",
  "--control-time-shadow": "0 1px 3px rgb(0 0 0 / 45%)",
  "--control-played-shadow": "0 1px 4px rgb(0 0 0 / 25%)",
};
const CONTROL_GLASS = {
  "--control-glass-border-width": "1px",
  "--control-glass-border": "rgb(255 255 255 / 16%)",
  "--control-glass-shadow": "0 10px 30px rgb(0 0 0 / 40%)",
  "--control-glass-near-border": "rgb(255 255 255 / 10%)",
  "--control-glass-near-filter": "blur(12px)",
  "--control-glass-near-tint": "0.65625",
};
const TIME_SEPARATORS = Object.freeze({ slash: "/", bar: "|", dot: "\u00b7" });

const DIALOG_STYLE = `
dialog[open] {
  position: fixed;
  margin: 0;
  border: 0;
  max-width: none;
  max-height: none;
  color: inherit;
  font: inherit;
  inset: 0;
  width: 100vw;
  height: 100vh;
  height: 100svh;
  height: 100dvh;
  box-sizing: border-box;
  padding: env(safe-area-inset-top) env(safe-area-inset-right) env(safe-area-inset-bottom) env(safe-area-inset-left);
  background: var(--lux-color-surface-base);
  overflow: hidden;
}
dialog::backdrop {
  background: var(--lux-color-surface-base);
}
`;

const FOCUS_VISIBLE = ':focus:where(.root[data-keyboard-focus], .root[data-keyboard-focus] *)';
const STYLE = `
:host {
  display: block;
  position: relative;
  contain: content;
  color: var(--lux-color-text-primary);
  font-size: var(--lux-typography-font_size-body);
  line-height: var(--lux-typography-line_height-compact);
  background: var(--lux-color-surface-base);
}
:host([hidden]) {
  display: none;
}
.frame {
  display: block;
  position: static;
  inset: auto;
  width: 100%;
  height: 100%;
  max-width: none;
  max-height: none;
  margin: 0;
  padding: 0;
  border: 0;
  color: inherit;
  background: transparent;
  overflow: visible;
}
:host(:is(:fullscreen, :-webkit-full-screen)) {
  box-sizing: border-box;
  padding: env(safe-area-inset-top) env(safe-area-inset-right) env(safe-area-inset-bottom) env(safe-area-inset-left);
  background: var(--lux-player-video-backdrop);
}
.frame[data-fullscreen="pseudo"] .root {
  aspect-ratio: auto;
  height: 100%;
}
.root[data-turned] {
  position: absolute;
  inset: auto;
  left: 50%;
  top: 50%;
  width: 100vh;
  width: 100dvh;
  height: 100vw;
  min-height: 0;
  aspect-ratio: auto;
  translate: -50% -50%;
  rotate: 90deg;
}
.frame[data-fullscreen="pseudo"] .root[data-turned] {
  left: calc(50% + (env(safe-area-inset-left) - env(safe-area-inset-right)) / 2);
  top: calc(50% + (env(safe-area-inset-top) - env(safe-area-inset-bottom)) / 2);
  width: calc(100dvh - env(safe-area-inset-top) - env(safe-area-inset-bottom));
  height: calc(100dvw - env(safe-area-inset-left) - env(safe-area-inset-right));
}
.frame:not([data-fullscreen="pseudo"]) .root[data-turned] :is(.controls, .captions) {
  margin-bottom: env(safe-area-inset-left);
}
.frame:not([data-fullscreen="pseudo"]) .root[data-turned] :is(.controls, .stats) {
  margin-left: env(safe-area-inset-top);
}
.frame:not([data-fullscreen="pseudo"]) .root[data-turned] :is(.controls, .menu) {
  margin-right: env(safe-area-inset-bottom);
}
.rotate-hint {
  position: absolute;
  left: 50%;
  top: var(--lux-spacing-large);
  transform: translateX(-50%);
  max-width: calc(100% - var(--lux-spacing-large) * 2);
  padding: var(--lux-spacing-small) var(--lux-spacing-medium);
  border-radius: var(--lux-radius-medium);
  background: var(--lux-color-surface-scrim);
  text-align: center;
  z-index: var(--lux-layer-controls);
  pointer-events: none;
}
.root {
  position: relative;
  width: 100%;
  height: 100%;
  min-height: calc(var(--lux-target-minimum) * 4);
  aspect-ratio: 16 / 9;
  overflow: hidden;
  outline: none;
  touch-action: manipulation;
  container-type: inline-size;
}
.root:focus-visible {
  outline: var(--lux-spacing-tight) solid var(--lux-player-focus-ring);
  outline-offset: calc(var(--lux-spacing-tight) * -1);
}
.root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]:not(:where([data-turned])) {
  display: grid;
  align-items: end;
  aspect-ratio: auto;
}
.root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]:not(:where([data-turned]))::before {
  content: "";
  grid-area: 1 / 1;
  aspect-ratio: 16 / 9;
}
.frame[data-sized]:not([data-fullscreen]) {
  display: flex;
  flex-direction: column;
  height: auto;
  min-height: 100%;
  border-radius: inherit;
}
.frame[data-sized]:not([data-fullscreen]) > .root:not(:where([data-turned])) {
  flex: 1 0 auto;
  height: auto;
  border-radius: inherit;
}
.frame[data-sized]:not([data-fullscreen]) > .root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]:not(:where([data-turned])) {
  position: static;
  grid-template-rows: 1fr;
}
.root[data-sized] {
  aspect-ratio: auto;
}
.root[data-sized]:not([data-ad]):is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]::before {
  aspect-ratio: auto;
  height: calc(var(--lux-target-minimum) * 4);
}
.frame[data-sized]:not([data-fullscreen]):has(> .root[data-layout="tv"][data-width-small]:not([data-ad], [data-width-minimal])) {
  height: 100%;
}
.root[data-layout="tv"][data-width-small][data-presentation="inline"]:not([data-ad], [data-turned], [data-width-minimal]) {
  min-height: 0;
}
.root[data-layout="tv"][data-width-small][data-presentation="inline"]:not([data-ad], [data-turned], [data-width-minimal])::before {
  height: auto;
  aspect-ratio: 16 / 9;
}
.root {
  background: var(--lux-video-fill, var(--lux-player-video-backdrop));
}
.surface {
  container-type: size;
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-video_surface);
}
.replay-overlay {
  container-type: inline-size;
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-controls);
  pointer-events: none;
}
.replay-overlay:not([hidden]) {
  background: var(--lux-replay-shade);
}
.replay-overlay:not([hidden]) ~ .controls:not([data-themed]) {
  background: transparent;
}
.replay-overlay > button[data-control="replay_centre"] {
  position: absolute;
  left: 50%;
  top: var(--replay-centre, var(--lux-replay-centre));
  transform: translate(-50%, -50%);
  width: var(--replay-target, var(--lux-replay-target));
  height: var(--replay-target, var(--lux-replay-target));
  box-sizing: border-box;
  padding: 0;
  gap: 0;
  border-radius: 50%;
  color: var(--lux-replay-foreground);
  background: var(--replay-disc-colour, transparent);
  pointer-events: auto;
}
.replay-overlay[data-disc] > button[data-control="replay_centre"] {
  --replay-icon: var(--lux-replay-disc-icon);
}
.replay-overlay[data-glass] > button[data-control="replay_centre"] {
  isolation: isolate;
  border: var(--replay-disc-border);
  backdrop-filter: var(--replay-disc-filter);
  -webkit-backdrop-filter: var(--replay-disc-filter);
}
.replay-overlay .icon {
  width: var(--replay-icon, var(--lux-replay-icon));
  height: var(--replay-icon, var(--lux-replay-icon));
  color: inherit;
  filter: drop-shadow(var(--lux-replay-shadow));
}
@container (width < 620px) {
  .replay-overlay > button[data-control="replay_centre"] {
    --replay-target: var(--lux-replay-target-620);
    --replay-icon: var(--lux-replay-icon-620);
  }
  .replay-overlay[data-disc] > button[data-control="replay_centre"] {
    --replay-icon: var(--lux-replay-narrow-disc-icon);
  }
}
@container (width < 480px) {
  .replay-overlay > button[data-control="replay_centre"] {
    --replay-target: var(--lux-replay-target-480);
    --replay-icon: var(--lux-replay-icon-480);
    --replay-centre: var(--lux-replay-centre-480);
  }
  .live-ended { --replay-centre: var(--lux-replay-centre-480); }
}
@container (width < 340px) {
  .replay-overlay > button[data-control="replay_centre"] {
    --replay-target: var(--lux-replay-target-340);
    --replay-icon: var(--lux-replay-icon-340);
    --replay-centre: var(--lux-replay-centre-340);
  }
  .live-ended { --replay-centre: var(--lux-replay-centre-340); }
}
@container (width < 240px) {
  .replay-overlay > button[data-control="replay_centre"] {
    --replay-target: var(--lux-replay-target-240);
    --replay-icon: var(--lux-replay-icon-240);
    --replay-centre: var(--lux-replay-centre-240);
  }
  .live-ended { --replay-centre: var(--lux-replay-centre-240); }
}
.root[data-motion="full"] .replay-overlay > button {
  animation: lux-replay-appear var(--lux-replay-entrance-duration) var(--lux-replay-entrance-easing);
}
@media (prefers-reduced-motion: no-preference) {
  .root:not([data-motion]) .replay-overlay > button {
    animation: lux-replay-appear var(--lux-replay-entrance-duration) var(--lux-replay-entrance-easing);
  }
}
.up-next {
  position: absolute;
  z-index: var(--lux-layer-controls);
  right: var(--lux-up-next-inset);
  bottom: ${UP_NEXT_CLEARANCE};
  box-sizing: border-box;
  width: var(--lux-up-next-width);
  display: grid;
  grid-template-columns: var(--lux-up-next-thumbnail) minmax(0, 1fr);
  gap: var(--lux-up-next-gap-row) var(--lux-up-next-gap-column);
  align-items: center;
  padding: var(--lux-up-next-padding);
  border-radius: var(--lux-up-next-radius);
  color: var(--lux-up-next-foreground-colour);
  background: var(--lux-up-next-surface-colour);
  box-shadow: 0 var(--lux-up-next-shadow-y) var(--lux-up-next-shadow-blur) var(--lux-up-next-shadow-colour);
}
.up-next[hidden], .live-ended[hidden] { display: none; }
.up-next:dir(rtl) { right: auto; left: var(--lux-up-next-inset); }
.up-next-art {
  position: relative;
  overflow: hidden;
  aspect-ratio: 16 / 9;
  border-radius: var(--lux-up-next-art-radius);
  padding: 0;
  border: 0;
  background: var(--lux-up-next-art-colour);
  cursor: pointer;
}
.up-next-art img { width: 100%; height: 100%; object-fit: cover; }
.up-next-art img[hidden] { display: none; }
.up-next-ring {
  position: absolute;
  inset: 0;
  display: grid;
  place-items: center;
  background: var(--lux-up-next-ring-shade-colour);
}
.up-next-ring > * { grid-area: 1 / 1; }
.up-next-ring > .icon { width: var(--lux-up-next-ring-icon); height: var(--lux-up-next-ring-icon); color: var(--lux-up-next-primary-colour); }
.up-next-ring > svg:first-child { width: var(--lux-up-next-ring); height: var(--lux-up-next-ring); transform: rotate(-90deg); }
.up-next-ring circle { fill: none; stroke: var(--lux-up-next-ring-track-colour); stroke-width: 4; }
.up-next-ring circle + circle {
  stroke: var(--lux-up-next-primary-colour);
  stroke-linecap: round;
  stroke-dasharray: 1;
  animation: lux-up-next var(--up-next-duration, 8s) linear forwards;
}
.up-next[data-held] .up-next-ring circle + circle { animation-play-state: paused; }
.up-next[data-stopped] .up-next-ring > svg:first-child { visibility: hidden; }
@keyframes lux-up-next { from { stroke-dashoffset: 1; } to { stroke-dashoffset: 0; } }
.up-next-text { display: grid; gap: var(--lux-up-next-text-gap); min-width: 0; }
.up-next-label { margin: 0; font-size: var(--lux-up-next-label-size); opacity: .68; font-variant-numeric: tabular-nums; }
.up-next-title { overflow: hidden; text-overflow: ellipsis; font-size: var(--lux-up-next-title-size); font-weight: 600; }
.up-next-duration { font-size: var(--lux-up-next-duration-size); opacity: .72; }
.up-next-actions { grid-column: 1 / -1; display: flex; gap: var(--lux-up-next-actions-gap); }
.up-next-actions > button {
  flex: 1;
  justify-content: center;
  min-width: 0;
  width: auto;
  height: auto;
  min-height: 0;
  padding: var(--lux-up-next-button-padding-block) var(--lux-up-next-button-padding-inline);
  border: 0;
  border-radius: var(--lux-up-next-button-radius);
  color: var(--lux-up-next-foreground-colour);
  background: var(--lux-up-next-button-colour);
  font: inherit;
  font-size: var(--lux-up-next-button-size);
  white-space: nowrap;
}
.up-next-actions > button[hidden] { display: none; }
.up-next-actions > button[data-control="up_next_play"] { color: var(--lux-up-next-on-primary-colour); background: var(--lux-up-next-primary-colour); }
.up-next-actions .icon { display: none; }
.root[data-touch-input] .up-next-actions > button { min-height: var(--lux-up-next-touch-target); padding: var(--lux-up-next-touch-padding-block) var(--lux-up-next-touch-padding-inline); }
.live-ended {
  position: absolute;
  z-index: var(--lux-layer-controls);
  left: var(--lux-up-next-notice-inset);
  right: var(--lux-up-next-notice-inset);
  top: calc(var(--replay-centre, var(--lux-replay-centre)) + var(--lux-up-next-notice-offset));
  margin: 0;
  text-align: center;
  color: var(--lux-up-next-foreground-colour);
  font-size: var(--lux-up-next-notice-size);
  font-weight: 700;
  pointer-events: none;
}
.live-ended[data-alone] { top: calc(50% - var(--lux-up-next-notice-alone-rise)); }
.root[data-width-compact] .live-ended { top: calc(var(--replay-centre, var(--lux-replay-centre)) + var(--lux-up-next-notice-compact-offset)); }
.root:is([data-width-compact]:not([data-theme-portrait]), [data-touch-input])[data-up-next] .replay-overlay > button[data-control="replay_centre"] { display: none; }
${STACKED_UP_NEXT} .up-next {
  top: 0;
  right: 0;
  left: 0;
  bottom: ${UP_NEXT_CLEARANCE};
  width: auto;
  grid-template-columns: minmax(0, 1fr);
  justify-items: center;
  align-content: center;
  gap: var(--lux-up-next-small-gap);
  padding: var(--lux-up-next-small-padding-block) var(--lux-up-next-small-padding-inline);
  border-radius: 0;
  background: none;
  box-shadow: none;
  text-align: center;
}
${STACKED_UP_NEXT} .up-next-art { display: none; }
${STACKED_UP_NEXT} .up-next-title { font-size: var(--lux-up-next-small-title-size); }
${STACKED_UP_NEXT} .up-next-actions { grid-column: auto; }
${STACKED_UP_NEXT} .up-next-actions > button { flex: none; }
.root[data-width-small] .live-ended {
  top: calc(var(--replay-centre, var(--lux-replay-centre)) + var(--lux-up-next-notice-small-offset));
  font-size: var(--lux-up-next-small-notice-size);
}
.root[data-width-small] .live-ended[data-alone] { top: calc(50% - var(--lux-up-next-small-notice-alone-rise)); }
${NARROW_UP_NEXT} .up-next { gap: var(--lux-up-next-narrow-gap); bottom: var(--up-next-clearance, calc(var(--lux-target-minimum) + var(--lux-spacing-large))); }
${NARROW_UP_NEXT}[data-up-next] :is(.progress, .seekbar) { visibility: hidden; }
${NARROW_UP_NEXT} .up-next:not([data-held]) { z-index: calc(var(--lux-layer-controls) + 1); }
${NARROW_UP_NEXT} .up-next-duration { display: none; }
.root[data-width-minimal] .up-next { bottom: var(--lux-up-next-minimal-bottom); padding: var(--lux-up-next-minimal-padding); }
.root[data-width-minimal] .up-next-label,
.root[data-width-minimal] .up-next-actions > button[data-control="up_next_cancel"] { display: none; }
.root[data-width-minimal] .up-next-title { font-size: var(--lux-up-next-minimal-title-size); }
.root[data-width-minimal] .live-ended {
  left: calc(var(--lux-target-minimum) + var(--lux-up-next-small-inset));
  right: calc(var(--lux-target-minimum) + var(--lux-up-next-small-inset));
  font-size: var(--lux-up-next-minimal-notice-size);
}
.root[data-width-minimal] .live-ended[data-alone] {
  left: var(--lux-up-next-notice-inset);
  right: var(--lux-up-next-notice-inset);
  top: calc(50% - var(--lux-up-next-minimal-notice-alone-rise));
}
@media (orientation: portrait) {
  .root[data-layout="mobile"] .up-next { left: var(--lux-up-next-small-inset); right: var(--lux-up-next-small-inset); width: auto; }
}
@keyframes lux-replay-appear {
  from { opacity: 0; transform: translate(-50%, -50%) scale(var(--lux-replay-entrance-scale)); }
}
.bottom-shade {
  display: none;
  position: absolute;
  inset: auto 0 0;
  height: var(--bottom-shade-height);
  background: linear-gradient(to top, var(--bottom-shade-base), var(--bottom-shade-middle) 55%, transparent);
  opacity: var(--bottom-shade-rest);
  transition: opacity var(--bottom-shade-transition, 250ms);
  pointer-events: none;
}
.root[data-bottom-shade] .bottom-shade {
  display: block;
}
.root[data-bottom-shade]:not([data-ad], [data-shade-covered]) .controls {
  background: transparent;
}
.root[data-bottom-shade][data-progress-near] .bottom-shade,
.root[data-bottom-shade]:where(:has(.seekbar:is([data-hover], [data-contact], [data-scrub]))) .bottom-shade {
  opacity: var(--bottom-shade-near);
}
.root[data-bottom-shade][data-controls="hidden"] .bottom-shade {
  opacity: 0;
  --bottom-shade-transition: 110ms;
}
.root[data-bottom-shade][data-layout="tv"] .bottom-shade {
  --bottom-shade-transition: 360ms;
}
.root[data-bottom-shade][data-layout="tv"][data-controls="hidden"] .bottom-shade {
  --bottom-shade-transition: 240ms;
}
.root[data-tv-waiting][data-controls="hidden"] :is(.controls, .region, .bottom-shade) {
  transition: none;
}
.root[data-bottom-shade]:is([data-ad], [data-pip-suspended], [data-shade-covered]) .bottom-shade {
  display: none;
}
@container (width < 240px) and (aspect-ratio >= 1) {
  .bottom-shade {
    height: var(--bottom-shade-smallest-height, var(--bottom-shade-height));
  }
}
.root[data-bottom-shade]:has(.replay-overlay:not([hidden])) .bottom-shade {
  opacity: 0;
}
.picture {
  position: absolute;
  inset: 0;
}
.root[data-slide-motion] {
  background: var(--lux-color-neutral-1000);
}
.root[data-slide-motion] .surface {
  overflow: clip;
}
.root[data-slide-motion] .picture {
  will-change: transform;
}
.root[data-slide-motion] [part="ambient"] {
  visibility: hidden;
}
.root[data-sliding] :is(.controls, .region-host, .captions),
.root[data-sliding][data-bottom-shade] .bottom-shade {
  opacity: 0;
  transition: opacity var(--lux-motion-time-short);
}
video, canvas, .poster {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  object-fit: contain;
}
video:is([data-lux-mse-rotation="90"], [data-lux-mse-rotation="270"]) {
  inset: 50% auto auto 50%;
  width: 100cqh;
  height: 100cqw;
}
video[data-lux-mse-rotation="90"] {
  transform: translate(-50%, -50%) matrix(0, 1, -1, 0, 0, 0);
}
video[data-lux-mse-rotation="180"] {
  transform: rotate(180deg);
}
video[data-lux-mse-rotation="270"] {
  transform: translate(-50%, -50%) matrix(0, -1, 1, 0, 0, 0);
}
.root[data-fit="cover"] :is(video, canvas, .poster) {
  object-fit: cover;
}
.root[data-fit="stretch"] :is(video, canvas, .poster) {
  object-fit: fill;
}
.captions {
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-captions);
  pointer-events: none;
}
.overlay {
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-controls);
  pointer-events: none;
}
.overlay ::slotted(*) {
  pointer-events: auto;
}
.spinner {
  position: absolute;
  top: 50%;
  left: 50%;
  width: var(--spinner-size, var(--lux-spacing-extra_large));
  height: var(--spinner-size, var(--lux-spacing-extra_large));
  margin: calc(var(--spinner-size, calc(var(--lux-spacing-large) * 2)) / -2) 0 0 calc(var(--spinner-size, calc(var(--lux-spacing-large) * 2)) / -2);
  background: var(--lux-player-button-foreground);
  mask: var(--lux-icon) center / contain no-repeat;
  z-index: var(--lux-layer-controls);
}
[hidden] {
  display: none !important;
}
.error {
  position: absolute;
  inset: 0;
  display: grid;
  grid-template-columns: minmax(0, 1fr);
  align-content: safe center;
  justify-items: center;
  padding: var(--lux-error-padding);
  overflow: auto;
  overflow-wrap: anywhere;
  text-align: center;
  color: var(--lux-error-text);
  font: 500 var(--lux-error-body-size)/1.35 Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
  -webkit-font-smoothing: antialiased;
  background: var(--lux-error-scrim);
  z-index: var(--lux-layer-controls);
}
.error:not([hidden]) ~ :is(.controls, .region-host, .minimal-chrome, .menu, .stats, .stats-shade, .ad-band),
.root:has(.error:not([hidden])) :is(.captions, .bottom-shade) {
  display: none;
}
.error-body {
  display: grid;
  grid-template-columns: minmax(0, 1fr);
  justify-items: center;
  gap: var(--lux-error-gap);
  max-width: min(100%, var(--lux-error-content-width));
}
.error-summary > :is(.error-icon, .error-symbol) {
  width: var(--lux-error-icon-size);
  height: var(--lux-error-icon-size);
}
.error-body:has(.error-icon) .error-symbol {
  display: none;
}
.error-title {
  margin: var(--lux-error-title-margin) 0 0;
  font-size: var(--lux-error-title-size);
  line-height: var(--lux-error-title-leading);
  font-weight: 600;
  text-wrap: balance;
}
.error-message {
  font-size: var(--lux-error-advice-size);
  opacity: var(--lux-error-advice-opacity);
  max-width: var(--lux-error-advice-width);
  text-wrap: balance;
}
button.error-retry, button.error-retry:hover, button.error-retry:active {
  z-index: 1;
  background: var(--lux-error-text);
  color: var(--lux-error-retry-text);
  border-radius: var(--lux-error-retry-radius);
  font-size: var(--lux-error-retry-size);
  min-height: 0;
  margin-top: var(--lux-error-retry-margin);
  padding: var(--lux-error-retry-padding-y) var(--lux-error-retry-padding-x);
}
[data-touch-input] button.error-retry {
  min-height: var(--lux-error-touch-target);
  padding: var(--lux-error-touch-retry-padding);
}
.error-code {
  background: transparent;
  color: var(--lux-error-code-text);
  font-size: var(--lux-error-code-size);
  font-variant-numeric: tabular-nums;
  letter-spacing: var(--lux-error-code-tracking);
  margin-top: var(--lux-error-code-margin);
  padding: 0;
  min-height: 0;
}
button.error-code:hover, button.error-code:focus-visible, button.error-code:active {
  background: transparent;
  color: var(--lux-error-text);
}
button.error-code::before {
  content: "";
  position: absolute;
  inset: calc(-1 * var(--lux-error-copy-inset-y)) calc(-1 * var(--lux-error-copy-inset-x));
}
button.error-exit {
  position: absolute;
  bottom: var(--lux-error-exit-bottom);
  right: var(--lux-error-exit-right);
  width: var(--lux-error-exit-size);
  height: var(--lux-error-exit-size);
  min-width: 0;
  min-height: 0;
  padding: 0;
}
.root[data-layout="tv"] button.error-retry:not(:focus-visible) {
  position: relative;
  background: transparent;
  color: var(--lux-error-text);
}
.root[data-layout="tv"] button.error-retry:not(:focus-visible)::before {
  content: "";
  position: absolute;
  inset: 0;
  z-index: -1;
  border-radius: inherit;
  background: var(--lux-error-text);
  opacity: 0.26;
}
.root[data-layout="tv"] :is(button.error-retry, button.error-exit):focus-visible {
  background: var(--lux-error-text);
  color: var(--lux-error-retry-text);
}
.error-exit .icon {
  width: var(--lux-error-exit-icon-size);
  height: var(--lux-error-exit-icon-size);
}
.error-exit::before {
  content: "";
  position: absolute;
  inset: calc(-1 * var(--lux-error-exit-inset-y)) calc(-1 * var(--lux-error-exit-inset-x));
}
.root:not([data-motion="reduced"]) .error:not([hidden]) {
  animation: error-appear 160ms linear;
}
.root:not([data-motion="reduced"]) .error:not([hidden]) .error-body {
  animation: error-arrive 220ms cubic-bezier(.2, .9, .25, 1);
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .error:not([hidden]),
  .root:not([data-motion]) .error:not([hidden]) .error-body {
    animation: none;
  }
}
@keyframes error-appear {
  from { opacity: 0; }
}
@keyframes error-arrive {
  from { scale: .96; }
}
@container (width < 480px) {
  .error { padding: var(--lux-error-compact-padding-block) var(--lux-error-compact-padding); background: var(--lux-error-compact-scrim); }
  .error-body { gap: var(--lux-error-compact-gap); }
  .error-title { font-size: var(--lux-error-compact-title-size); }
  .error-message { font-size: var(--lux-error-compact-advice-size); }
  .error-summary > :is(.error-icon, .error-symbol) { width: var(--lux-error-compact-icon-size); height: var(--lux-error-compact-icon-size); }
  button.error-retry { margin-top: var(--lux-error-compact-retry-margin); }
  .error-code { margin-top: var(--lux-error-compact-code-margin); }
  button.error-exit { bottom: var(--lux-error-compact-exit-bottom); right: var(--lux-error-compact-exit-right); }
}
@container (width < 340px) {
  .error-summary > :is(.error-icon, .error-symbol) { display: none; }
  .error-message { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
  .error-title { font-size: var(--lux-error-short-title-size); }
}
@container (width < 240px) {
  .error { padding: var(--lux-error-tiny-padding-block) var(--lux-error-tiny-padding); }
  .error-body { gap: var(--lux-error-tiny-gap); }
  .error-title { font-size: var(--lux-error-tiny-title-size); }
  .error-code { font-size: var(--lux-error-tiny-code-size); }
  button.error-retry { font-size: var(--lux-error-tiny-retry-size); margin-top: var(--lux-error-tiny-retry-margin); padding: var(--lux-error-tiny-retry-padding-y) var(--lux-error-tiny-retry-padding-x); }
}
${THEMED_ERROR_STYLE}
${THEMED_UP_NEXT_STYLE}
${ERROR_DETAILS_STYLE}
.controls {
  position: absolute;
  left: 0;
  right: 0;
  bottom: 0;
  z-index: var(--lux-layer-controls);
  display: flex;
  flex-direction: column;
  gap: var(--lux-spacing-small);
  padding: var(--lux-spacing-medium);
  background: var(--lux-color-surface-scrim);
  opacity: 1;
  visibility: visible;
  transition: opacity var(--lux-motion-duration-medium) var(--lux-motion-easing-standard);
}
.root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]:not(:where([data-turned])) .controls {
  position: relative;
  grid-area: 1 / 1;
  min-width: 0;
}
.root[data-layout="mobile"][data-presentation="inline"]:not(:where([data-turned])) .controls {
  margin-block-start: var(--lux-target-minimum);
}
.root[data-pip-suspended] .captions,
.root:has(.replay-overlay:not([hidden])) .captions {
  display: none;
}
.root[data-controls="hidden"] .controls {
  opacity: 0;
  visibility: hidden;
  transition: opacity var(--lux-motion-duration-medium) var(--lux-motion-easing-standard),
    visibility 0s linear var(--lux-motion-duration-medium);
}
.root[data-cursor-hidden],
.root[data-cursor-hidden] :not(.notice, .notice *, .error, .error *, .stats, .stats *, .reconnecting, .reconnecting *) {
  cursor: none !important;
}
.root[data-cursor-hidden] :is(.notice, .error, .stats, .reconnecting) {
  cursor: auto;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) .controls, .root:not([data-motion])[data-controls="hidden"] .controls {
    transition: none;
  }
}
.root[data-motion="reduced"] {
  --lux-motion-duration-short: var(--lux-motion-duration-instant);
  --lux-motion-duration-medium: var(--lux-motion-duration-instant);
  --lux-motion-duration-long: var(--lux-motion-duration-instant);
}
.root[data-motion="reduced"] .controls, .root[data-motion="reduced"][data-controls="hidden"] .controls {
  transition: none;
}
.bar {
  display: flex;
  align-items: center;
  gap: var(--lux-spacing-small);
}
.leading, .trailing, .progress {
  display: flex;
  align-items: center;
  gap: var(--lux-spacing-small);
}
.progress {
  display: block;
}
.spacer {
  flex: 1;
}
.controls[data-themed] {
  gap: 0;
  padding: 0;
  background: transparent;
}
.region {
  display: flex;
  flex-direction: column;
  gap: var(--lux-spacing-small);
}
.region[data-region="bottom"] {
  padding: var(--lux-spacing-medium);
}
.region[data-region="top"], .region[data-region="centre"] {
  position: absolute;
  left: 0;
  right: 0;
  z-index: var(--lux-layer-controls);
  padding: var(--lux-spacing-medium);
  pointer-events: none;
  opacity: 1;
  visibility: visible;
  transition: opacity var(--lux-motion-duration-medium) var(--lux-motion-easing-standard);
}
.region[data-region="top"] {
  top: 0;
}
.region[data-region="centre"] {
  top: 50%;
  transform: translateY(-50%);
}
.region[data-region="top"] .row > *, .region[data-region="centre"] .row > * {
  pointer-events: auto;
}
.region[data-region="centre"] .row {
  justify-content: center;
}
.root[data-layout="mobile"]:has(.region[data-region="centre"]) {
  align-content: end;
}
.root[data-controls="hidden"] .region:is([data-region="top"], [data-region="centre"]) {
  opacity: 0;
  visibility: hidden;
  transition: opacity var(--lux-motion-duration-medium) var(--lux-motion-easing-standard),
    visibility 0s linear var(--lux-motion-duration-medium);
}
.root[data-motion="reduced"] .region {
  transition: none;
}
.region[data-decorated]:is([data-region="bottom"], [data-region="edge"]) {
  position: relative;
}
${GLASS_STYLE}
${CENTRE_PLAY_STYLE}
${AD_DOTS_STYLE}
${CHAPTER_GAPS_STYLE}
${SEEK_PREVIEW_STYLE}
.decoration {
  position: absolute;
  top: 0;
  left: 0;
  right: 0;
  pointer-events: none;
}
.decoration svg {
  display: block;
  width: 100%;
  fill: currentcolor;
}
.row > [part~="time-secondary"]:empty {
  display: none;
}
.row > .spacer:not(.grow) {
  flex: 0;
}
.row > .grow {
  flex: 1;
  min-width: 0;
}
.row .slot {
  display: contents;
}
.region[data-region="edge"] .seekbar {
  align-items: flex-end;
}
.region[data-region="edge"] .seek-line {
  bottom: var(--lux-spacing-tight);
}
.region[data-region="edge"] .track {
  border-radius: 0;
}
.region[data-region="edge"] .seekbar input[type="range"] {
  box-sizing: border-box;
  padding-top: calc(var(--lux-target-minimum) - var(--lux-spacing-small) - var(--lux-spacing-tight) * 2);
}
.icon[data-drawn] {
  background: transparent;
  mask: none;
}
.controls button:focus-visible:has(.icon[data-drawn]):has(> .label:empty) {
  outline: none;
}
.controls button:focus-visible:has(> .label:empty) .icon[data-drawn] {
  outline: var(--control-focus-ring, calc(var(--lux-spacing-tight) / 2)) solid var(--lux-player-focus-ring);
  outline-offset: var(--control-focus-gap, calc(var(--lux-spacing-tight) / 2));
  border-radius: var(--control-focus-corner, var(--lux-radius-medium));
}
.root[data-layout="tv"][data-control-spacing]:not([data-ad]) .controls .region[data-region="bottom"] button:focus-visible:has(> .label:empty) .icon[data-drawn] {
  outline: none;
  border-radius: 50%;
  background: var(--lux-player-focus-ring);
  box-shadow: 0 0 0 var(--control-focus-spread) var(--lux-player-focus-ring),
    0 calc(var(--control-focus-spread) / 2) calc(var(--control-focus-spread) * 2.25) var(--control-focus-spread) var(--control-focus-shade);
  color: var(--control-focus-ink);
  filter: none;
  transform: scale(1.1);
}
.spinner[data-drawn] {
  background: transparent;
  mask: none;
  color: var(--lux-player-button-foreground);
}
.icon svg, .spinner svg {
  display: block;
  width: 100%;
  height: 100%;
  fill: currentcolor;
}
.root[data-controls="visible"][data-theme-show] :is(.controls, .region),
.root[data-controls="hidden"][data-theme-hide] :is(.controls, .region) {
  transition: none;
}
.region[data-backdrop] {
  isolation: isolate;
  background-color: transparent !important;
}
.region[data-backdrop]:is([data-region="bottom"], [data-region="edge"]) {
  position: relative;
}
.region-backdrop {
  position: absolute;
  inset: 0;
  z-index: -1;
  border-radius: inherit;
  pointer-events: none;
}
.region:not([data-glass]) > .region-backdrop {
  background-color: var(--region-surface-colour);
}
${SKIP_FEEDBACK_STYLE}.seek-feedback {
  position: absolute;
  top: 50%;
  left: 75%;
  width: var(--lux-spacing-extra_large);
  height: var(--lux-spacing-extra_large);
  margin: calc(var(--lux-spacing-large) * -1) 0 0 calc(var(--lux-spacing-large) * -1);
  color: var(--lux-player-button-foreground);
  z-index: var(--lux-layer-controls);
  pointer-events: none;
}
.seek-feedback[data-side="back"] {
  left: 25%;
}
.seek-feedback svg {
  display: block;
  width: 100%;
  height: 100%;
  overflow: visible;
  fill: currentcolor;
}
.decoration-layer {
  position: absolute;
  inset: 0;
  z-index: -1;
  display: flex;
  align-items: center;
  justify-content: center;
}
.decoration-layer svg {
  flex: none;
}
.error-icon {
  justify-self: center;
}
.root[data-ad] .region:is([data-region="top"], [data-region="centre"]) {
  display: none;
}
.ad-container {
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-ad_sdk_container);
  pointer-events: none;
}
.ad-container[data-active] {
  pointer-events: auto;
}
.root[data-ad] {
  --ad-status-height: var(--lux-target-minimum);
  --lux-ad-reserved: calc(var(--lux-ad-controls-inset) + var(--ad-status-height));
}
.root[data-ad] .ad-container {
  inset: 0 0 var(--lux-ad-reserved) 0;
}
.root[data-ad] .captions,
.root[data-ad] .controls :is(.progress, .time, .title) {
  display: none;
}
.frame[data-sized]:not([data-fullscreen]):has(> .root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]:is([data-ad="ui"], [data-ad-bar])) {
  max-height: 100%;
}
.frame[data-sized]:not([data-fullscreen]) > .root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"]:is([data-ad="ui"], [data-ad-bar]) {
  flex-shrink: 1;
  grid-template-rows: minmax(0, 1fr) auto;
  min-height: 0;
}
.root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"][data-ad] .controls {
  grid-area: 2 / 1;
  margin-block-start: var(--ad-status-height);
}
.root:is([data-layout="mobile"], [data-layout="tv"])[data-presentation="inline"][data-ad] .surface {
  height: calc(100% - var(--lux-ad-reserved));
}
.ad-band {
  position: absolute;
  top: var(--lux-spacing-medium);
  right: var(--lux-spacing-medium);
  z-index: var(--lux-layer-controls);
  display: flex;
  gap: var(--lux-spacing-medium);
  padding: var(--lux-spacing-small) var(--lux-spacing-medium);
  border-radius: var(--lux-radius-medium);
  color: var(--lux-color-text-primary);
  background: var(--lux-color-surface-base);
  pointer-events: none;
}
.root[data-ad] .ad-band {
  top: auto;
  right: 0;
  left: 0;
  bottom: var(--lux-ad-controls-inset);
  box-sizing: border-box;
  height: var(--ad-status-height);
  align-items: center;
  justify-content: flex-end;
  padding-block: 0;
  border-radius: 0;
}
button {
  position: relative;
  min-width: var(--lux-target-minimum);
  min-height: var(--lux-target-minimum);
  padding: 0 var(--lux-spacing-small);
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: var(--lux-spacing-tight);
  border: 0;
  border-radius: var(--lux-player-button-radius);
  color: var(--lux-player-button-foreground);
  background: var(--lux-player-button-background);
  font: inherit;
  cursor: pointer;
}
:where(.root:not([data-touch-input])) button:hover {
  color: var(--lux-player-button-foreground-hover);
  background: var(--lux-player-button-background-hover);
}
button:active, button[aria-pressed="true"]:not([data-control="captions"], [data-control="hdr"]), button[aria-expanded="true"]:not([data-control="mute"]) {
  color: var(--lux-player-button-foreground-pressed);
  background: var(--lux-player-button-background-pressed);
}
${HDR_BADGE_STYLE}button:disabled {
  color: var(--lux-player-button-foreground-disabled);
  background: var(--lux-player-button-background-disabled);
  opacity: var(--lux-opacity-disabled);
  cursor: default;
}
:where(.root :is(button, input, [tabindex]):focus) {
  outline: none;
}
button:focus-visible, input:focus-visible, .time[role="button"]:focus-visible, :where([tabindex]):focus-visible {
  outline: var(--control-focus-ring, calc(var(--lux-spacing-tight) / 2)) solid var(--lux-player-focus-ring);
  outline-offset: var(--control-focus-gap, calc(var(--lux-spacing-tight) / 2));
}
.icon {
  display: inline-block;
  width: var(--lux-spacing-large);
  height: var(--lux-spacing-large);
  background: currentcolor;
  mask: var(--lux-icon) center / contain no-repeat;
}
button[data-control="live"]:not(:disabled) {
  padding: 0;
  background: transparent;
}
button[data-control="live"] {
  flex-shrink: 0;
}
button[data-control="live"] .icon {
  display: none;
}
button[data-control="live"] .label {
  display: inline-flex;
  align-items: center;
  gap: var(--lux-player-live-badge-gap);
  padding-block: var(--lux-player-live-badge-padding_block);
  padding-inline: var(--lux-player-live-badge-padding_start) var(--lux-player-live-badge-padding_end);
  border: var(--lux-player-live-badge-stroke) solid var(--lux-player-live-badge-outline);
  border-radius: var(--lux-player-live-badge-radius);
  color: var(--lux-player-live-badge-foreground);
  font-size: var(--lux-player-live-badge-font_size);
  font-weight: var(--lux-typography-font_weight-bold);
  letter-spacing: calc(.04 * var(--lux-player-live-badge-font_size));
  line-height: 1;
  white-space: nowrap;
  transition: background var(--lux-player-live-badge-transition);
}
.root[data-motion="reduced"] button[data-control="live"] .label {
  transition: none;
}
button[data-control="live"] .label::before {
  content: "";
  width: var(--lux-player-live-badge-dot_size);
  height: var(--lux-player-live-badge-dot_size);
  border-radius: 50%;
  background: var(--lux-player-live-badge-dot);
}
button[data-control="live"][data-live-edge="true"] .label {
  border-color: var(--lux-player-live-badge-edge_fill);
  color: var(--lux-player-live-badge-edge_foreground);
  background: var(--lux-player-live-badge-edge_fill);
}
button[data-control="live"][data-live-edge="true"] .label::before {
  background: var(--lux-player-live-badge-edge_dot);
}
.time {
  min-width: calc(var(--lux-target-minimum) * 2);
  font-variant-numeric: tabular-nums;
  color: var(--lux-color-text-secondary);
}
.root[data-live-time] .time:not(:empty) {
  font-size: var(--lux-player-live-clock-font_size);
  white-space: nowrap;
  text-shadow: 0 var(--lux-player-live-clock-shadow-offset) var(--lux-player-live-clock-shadow-blur) var(--lux-player-live-clock-shadow-color);
  color: var(--lux-player-live-clock-foreground);
}
.root[data-live-time="elapsed"] .time:not(:empty) {
  color: var(--lux-player-live-clock-elapsed);
}
.root[data-live-time][data-control-spacing] :dir(ltr):has(> button[data-control="live"]:not([hidden])) + .time[data-live-time-separator]:not(:empty) {
  margin-left: calc(-1 * var(--control-gap));
}
.root[data-live-time][data-control-spacing] :dir(rtl):has(> button[data-control="live"]:not([hidden])) + .time[data-live-time-separator]:not(:empty) {
  margin-right: calc(-1 * var(--control-gap));
}
.root[data-live-time] :dir(ltr):has(> button[data-control="live"]:not([hidden])) + .time[data-live-time-separator]:not(:empty)::before,
.root[data-live-time] :dir(rtl):has(> button[data-control="live"]:not([hidden])) + .time[data-live-time-separator]:not(:empty)::after {
  content: attr(data-live-time-separator) / "";
  color: var(--lux-player-live-clock-separator);
  margin: 0 var(--lux-player-live-clock-separator_margin, var(--control-live-clock-separator-margin));
}
.time[role="button"] {
  cursor: pointer;
}
.time .digit {
  display: inline-block;
  text-align: center;
}
.time-probe,
.inherited-probe {
  position: absolute;
  visibility: hidden;
  pointer-events: none;
  white-space: pre;
  font-variant-numeric: tabular-nums;
}
.inherited-probe {
  transition: font-family 1ms step-start allow-discrete;
}
.root[data-lux-fonts] :is(.region-host, .controls, .menu, .stats, .error, .ad-band, .rotate-hint, .spinner, .time-probe) {
  font-family: var(--lux-typography-font_family-ui);
}
.root[data-lux-fonts] :is(.region-host, .controls, .menu, .stats, .ad-band, .rotate-hint, .spinner, .time-probe) {
  font-weight: var(--lux-typography-font_weight-regular);
}
.seekbar {
  position: relative;
  height: var(--lux-target-minimum);
  display: flex;
  align-items: center;
  touch-action: none;
  cursor: pointer;
}
.root [data-control="mute"],
.root input.volume[data-volume-open] {
  touch-action: none;
}
.seekbar input[type="range"] {
  pointer-events: none;
}
.seek-line {
  position: absolute;
  left: 0;
  right: 0;
}
.track {
  position: relative;
  height: var(--lux-spacing-small);
  border-radius: var(--lux-radius-pill);
  background: var(--lux-player-seekbar-track);
  overflow: hidden;
}
.seekbar[data-finger-scrub] .track {
  height: calc(var(--lux-spacing-small) + 0.75 * var(--lux-spacing-tight));
}
.buffered, .played, .marker {
  position: absolute;
  top: 0;
  bottom: 0;
}
.buffered {
  background: var(--lux-color-text-disabled);
}
.played {
  inset-inline-start: 0;
  background: var(--lux-player-seekbar-played);
}
.seek-hover, .seek-knob {
  display: none;
}
.root[data-progress-states] {
  --seek-height: var(--seek-rest-height);
  --seek-rail-colour: var(--seek-rest-colour);
}
.root[data-progress-states][data-progress-near] {
  --seek-rail-colour: var(--seek-near-colour);
}
.root[data-progress-states][data-layout="tv"] {
  --seek-tv-scale: 1.5;
  --seek-rail-colour: var(--seek-tv-rest-colour);
}
.root[data-progress-states] .seekbar:where([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)) {
  --seek-height: var(--seek-awake-height);
  --seek-rail-colour: var(--seek-awake-colour);
}
.root[data-progress-states] .track {
  height: calc(var(--seek-height) * var(--seek-tv-scale, 1));
  background: var(--seek-rail-colour);
  transition: height 160ms, background-color 200ms;
}
.root[data-progress-states] .seek-line {
  transition: margin-top 160ms;
}
.root[data-progress-states] .region[data-region="edge"] .seek-knob {
  top: auto;
  bottom: 0;
  width: calc(var(--seek-edge-knob-width) * var(--seek-tv-scale, 1));
  height: calc(var(--seek-knob-diameter) * var(--seek-tv-scale, 1));
  border-radius: var(--lux-radius-pill) var(--lux-radius-pill) 0 0;
  transform-origin: 50% 100%;
  --seek-knob-vertical-offset: 0%;
}
.root[data-progress-states]:not([data-progress-near]):not([data-rest-markers])
  .seekbar:not([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)) .ad-marker,
.root[data-progress-states] .seekbar[data-hide-buffered] .buffers,
.root[data-progress-states] .seekbar[data-progress-rest="line"]:not([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)) .buffers,
.root[data-progress-states] .seekbar[data-progress-rest="hidden"]:not([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)) :is(.track, .seek-knob) {
  visibility: hidden;
}
.root[data-progress-states] .seek-hover {
  display: block;
  position: absolute;
  inset-block: 0;
  inset-inline: 0 auto;
  width: var(--seek-hover, 0%);
  border-radius: inherit;
  background: var(--lux-player-seekbar-played);
  opacity: 0;
}
.root[data-progress-states] .seekbar[data-soft] .seek-hover {
  opacity: .5;
}
.root[data-progress-states] .played {
  border-radius: inherit;
}
.root[data-progress-states] .buffered {
  border-radius: var(--lux-radius-pill);
  background: var(--seek-buffered-colour);
}
.root[data-progress-states] .seek-knob {
  display: block;
  position: absolute;
  inset-inline-start: var(--seek-position, 0%);
  top: 50%;
  width: calc(var(--seek-knob-diameter) * var(--seek-tv-scale, 1));
  height: calc(var(--seek-knob-diameter) * var(--seek-tv-scale, 1));
  border-radius: 50%;
  background: var(--lux-player-seekbar-played);
  box-shadow: var(--seek-knob-shadow);
  --seek-knob-offset: -50%;
  translate: var(--seek-knob-offset) var(--seek-knob-vertical-offset, -50%);
  transform: scale(0);
  transition: transform 150ms;
  pointer-events: none;
}
.root[data-progress-states] [dir="rtl"] .seek-knob {
  --seek-knob-offset: 50%;
}
.root[data-progress-states] .seekbar:not(:has(input:disabled))[data-knob="always"] .seek-knob,
.root[data-progress-states] .seekbar:not(:has(input:disabled))[data-knob="awake"]:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)) .seek-knob,
.root[data-progress-states][data-touch-input] .seekbar:not(:has(input:disabled)):is([data-knob="awake"], [data-scrub]) .seek-knob,
.root[data-progress-states][data-upright][data-controls="visible"] .seekbar:not(:has(input:disabled))[data-knob="awake"] .seek-knob,
.root[data-progress-states] .seekbar[data-touch-contact]:not(:has(input:disabled)) .seek-knob,
.root[data-progress-states]:is([data-layout="tv"], [data-focus-style="fill"]) .seekbar:not(:has(input:disabled)):has(input:focus-visible) .seek-knob {
  transform: scale(var(--seek-knob-scale, 1));
}
.root[data-progress-states] .seekbar[data-touch-contact],
.root[data-progress-states][data-touch-input] .seekbar[data-scrub] {
  --seek-height: calc(var(--seek-awake-height) + var(--seek-touch-height-increment));
  --seek-knob-scale: 1.6;
}
.root[data-progress-states]:is([data-layout="tv"], [data-focus-style="fill"]) .seekbar:has(input:focus-visible) {
  --seek-height: calc(var(--seek-awake-height) + var(--seek-touch-height-increment));
  --seek-rail-colour: var(--seek-focus-colour);
  --seek-knob-scale: 1.5;
  --seek-knob-shadow: var(--seek-focus-shadow);
}
.root[data-progress-states] .region[data-region="edge"] .seekbar[data-touch-contact],
.root[data-progress-states][data-touch-input] .region[data-region="edge"] .seekbar[data-scrub] {
  --seek-knob-scale: 1.4;
}
.root[data-progress-states]:is([data-layout="tv"], [data-focus-style="fill"]) .region[data-region="edge"] .seekbar:has(input:focus-visible) {
  --seek-knob-scale: 1.15;
}
.root[data-progress-states] .seekbar input::-webkit-slider-thumb {
  opacity: 0;
}
.root[data-progress-states] .seekbar input::-moz-range-thumb {
  opacity: 0;
}
.root[data-motion="reduced"] :is(.bottom-shade, .seek-line, .track, .seek-knob) {
  transition: none;
}
@media (prefers-reduced-motion: reduce) {
  .root:not([data-motion]) :is(.bottom-shade, .seek-line, .track, .seek-knob) {
    transition: none;
  }
  .root:not([data-motion]) .region .row.bar {
    transition: none !important;
  }
}
.ad-progress {
  display: flex;
  flex: 1 1 0;
  align-items: center;
  gap: var(--lux-spacing-medium);
  min-width: var(--lux-spacing-large);
  color: var(--lux-color-text-primary);
}
.ad-remaining {
  font-variant-numeric: tabular-nums;
  white-space: nowrap;
}
.ad-remaining:empty {
  display: none;
}
.ad-rail {
  flex: 1;
  height: var(--seek-rest-height, var(--lux-spacing-tight));
  overflow: hidden;
  border-radius: var(--lux-radius-pill);
}
.ad-fill {
  width: 0;
  height: 100%;
}
.ad-fill:dir(rtl) {
  margin-inline-start: auto;
}
:is(.row, .bar):has(> .ad-progress) > .spacer {
  display: none;
}
.root[data-control-glass][data-ad] .region[data-region="bottom"] {
  border: var(--control-glass-border-width) solid var(--ad-glass-line);
  border-radius: var(--control-glass-radius);
  background: var(--ad-glass-surface);
  backdrop-filter: none;
  box-shadow: none;
}
.root[data-control-glass][data-ad] .region[data-region="bottom"] > .glass {
  display: none;
}
.marker {
  width: var(--lux-spacing-tight);
  background: var(--lux-color-text-primary);
}
.ad-marker {
  position: absolute;
  top: 0;
  bottom: 0;
  min-width: var(--lux-spacing-tight);
  background: var(--lux-color-text-primary);
}
.ad-marker[data-played] {
  background: var(--lux-color-text-disabled);
}
input[type="range"] {
  position: relative;
  width: 100%;
  height: var(--lux-target-minimum);
  margin: 0;
  padding: 0;
  background: transparent;
  appearance: none;
  accent-color: var(--lux-player-seekbar-played);
  cursor: pointer;
}
input[type="range"]::-webkit-slider-runnable-track {
  background: transparent;
}
input[type="range"]::-moz-range-track {
  background: transparent;
}
.volume {
  width: calc(var(--lux-target-minimum) * 2);
}
input.volume {
  --lux-volume-level: calc(var(--volume-fraction, 0) * 100%);
  background: linear-gradient(to right, var(--lux-player-seekbar-played) var(--lux-volume-level, 0%), var(--lux-player-seekbar-track) var(--lux-volume-level, 0%)) center / 100% var(--lux-spacing-small) no-repeat;
}
:is(.controls, .region-host)[dir="rtl"] input.volume {
  background-image: linear-gradient(to left, var(--lux-player-seekbar-played) var(--lux-volume-level, 0%), var(--lux-player-seekbar-track) var(--lux-volume-level, 0%));
}
.root[data-layout="mobile"] :is(.bar:not(.row), .leading, .trailing),
.root[data-layout="tv"] .bar:not(.row) {
  flex-wrap: wrap;
}
.root[data-layout="tv"] :is(.leading, .trailing) {
  display: contents;
}
.root:is([data-layout="mobile"], [data-layout="tv"]) input.volume {
  width: min(calc(var(--lux-target-minimum) * 2), 100%);
  min-width: 0;
}
.root:is([data-layout="mobile"], [data-layout="tv"]) .time {
  min-width: min(calc(var(--lux-target-minimum) * 2), 100%);
  max-width: 100%;
  overflow-wrap: anywhere;
}
.region .row > .progress.grow {
  flex: 1 0 min(calc(var(--lux-target-minimum) * 3), 100%);
  min-width: min(calc(var(--lux-target-minimum) * 3), 100%);
}
.region .row .time {
  flex: 0 1 calc(var(--lux-target-minimum) * 2);
  min-width: auto;
  white-space: nowrap;
  overflow-wrap: normal;
}
.region .row input.volume {
  flex: 0 1 calc(var(--lux-target-minimum) * 2);
  min-width: var(--lux-target-minimum);
}
.region .row[data-wrapped] {
  flex-wrap: wrap;
}
.region .row[data-wrapped] > .progress.grow {
  order: -1;
  flex-basis: 100%;
}
.region .row[data-wrapped] .time {
  flex-basis: auto;
}
.region .row[data-wrapped] input.volume {
  flex: 1 1 var(--lux-target-minimum);
  max-width: calc(var(--lux-target-minimum) * 2);
}
.root[data-control-spacing] {
  -webkit-font-smoothing: antialiased;
}
.root[data-control-spacing]:not([data-ad]) .controls[data-themed] {
  --control-overhang: calc((var(--lux-target-minimum) - var(--control-box)) / 2);
}
.root[data-control-spacing]:not([data-ad]) .region:is([data-region="bottom"], [data-region="edge"]) {
  gap: var(--control-row-gap);
  padding: 0 var(--control-side) var(--control-bottom);
}
.root[data-control-spacing]:not([data-ad]) .region:is([data-glass], [data-backdrop]):is([data-region="bottom"], [data-region="edge"]) {
  padding-top: var(--control-glass-top);
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"]:has(~ .region[data-region="edge"]) {
  position: relative;
  z-index: 1;
  pointer-events: none;
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"] ~ .region[data-region="edge"] {
  position: absolute;
  inset: auto 0 0;
  padding: 0 var(--control-edge-inset);
  pointer-events: none;
}
:host(:fullscreen) .root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"] ~ .region[data-region="edge"],
.frame[data-fullscreen] .root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"] ~ .region[data-region="edge"] {
  padding: 0;
}
.root[data-control-spacing]:not([data-ad]) .controls .row {
  gap: var(--control-gap);
  margin-inline: calc(var(--control-overhang) * -1);
  padding-inline: var(--control-overhang);
  pointer-events: none;
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="edge"] .row {
  margin-inline: 0;
  padding-inline: 0;
}
.root[data-control-spacing]:not([data-ad]) .controls .row.bar:not([data-wrapped]) {
  flex-wrap: nowrap;
}
.root[data-control-spacing]:not([data-ad]) .controls .row.bar[data-wrapped] {
  flex-wrap: wrap;
  row-gap: var(--control-row-gap);
}
.root[data-control-spacing]:not([data-ad]) .controls .row:not([data-wrapped]) > .progress.grow {
  flex-basis: var(--lux-target-minimum);
  min-width: var(--lux-target-minimum);
}
.root[data-control-spacing]:not([data-ad]) .controls .slot {
  display: flex;
  flex: none;
  flex-wrap: nowrap;
  align-items: center;
  gap: var(--control-button-gap);
}
.root[data-control-spacing]:not([data-ad]) .controls .row[data-wrapped] .slot {
  flex: 0 1 auto;
  flex-wrap: wrap;
  row-gap: calc(var(--control-overhang) * 2);
}
.root[data-control-spacing]:not([data-ad]) .controls .row[data-wrapped] > .trailing {
  margin-inline-start: auto;
}
.root[data-control-spacing]:not([data-ad]) .controls .row :is(button, .time, .title) {
  pointer-events: auto;
}
.root[data-control-spacing]:not([data-ad]) .controls .row button {
  --control-button-above: var(--control-button-reach);

  z-index: 1;
  box-sizing: border-box;
  min-width: calc(var(--control-box) + var(--control-button-across) * 2);
  min-height: calc(var(--control-box) + var(--control-button-above) + var(--control-button-below));
  margin: calc(var(--control-button-above) * -1) calc(var(--control-button-across) * -1) calc(var(--control-button-below) * -1);
  padding: var(--control-button-above) 0 var(--control-button-below);
  gap: 0;
}
.root[data-control-spacing]:not([data-ad], [data-touch-edge]) .controls :is(.row:has(> .progress:only-child) + .row, .row[data-wrapped]) button {
  --control-button-above: var(--control-row-reach);
}
.root[data-control-spacing]:not([data-ad]) .controls .row button[data-control="live"] {
  margin-inline: 0;
  gap: var(--lux-spacing-tight);
}
.root[data-control-spacing]:not([data-ad]) .controls .row :is(.time, .live-clock-separator) {
  flex: none;
  min-width: 0;
  min-height: 0;
  color: var(--lux-color-text-primary);
  font-size: var(--control-text, inherit);
  line-height: 1.35;
  white-space: nowrap;
}
.live-clock-separator {
  margin-inline: calc(-1 * var(--control-gap));
  pointer-events: none;
}
.live-clock-separator::before {
  content: attr(data-mark) / "";
  color: var(--lux-player-live-clock-separator);
  margin: 0 var(--lux-player-live-clock-separator_margin, var(--control-live-clock-separator-margin));
}
.root[data-live-time][data-control-spacing] .controls .row:has(> [data-slot="live_clock"]) > .time:not([part~="time-secondary"]) {
  min-width: var(--split-live-clock-width);
}
.root[data-layout="tv"][data-control-spacing][data-live-time] .controls .row .time {
  font-size: min(calc(var(--lux-typography-font_size-body) / var(--tv-live-badge-density)), var(--live-clock-limit, 100%));
}
.root[data-layout="tv"][data-control-spacing] button[data-control="live"]:focus-visible {
  outline: none;
}
@media (forced-colors: active) {
  .root[data-layout="tv"][data-control-spacing] button[data-control="live"]:focus-visible {
    outline: var(--control-focus-ring) solid var(--lux-player-focus-ring);
  }
}
.root[data-layout="tv"][data-control-spacing] button[data-control="live"] .label {
  transition: transform .14s, background .12s, box-shadow .14s, color .1s, opacity .12s;
}
.root[data-layout="tv"][data-control-spacing][data-motion="reduced"] button[data-control="live"] .label {
  transition: none;
}
.root[data-layout="tv"][data-control-spacing] button[data-control="live"][data-live-edge="true"]:not(:focus-visible) .label {
  background: var(--tv-live-badge-edge);
  border-color: var(--tv-live-badge-face);
  color: var(--tv-live-badge-face);
}
.root[data-layout="tv"][data-control-spacing] button[data-control="live"]:focus-visible .label {
  background: var(--tv-live-badge-face);
  border-color: var(--tv-live-badge-face);
  border-radius: var(--tv-live-badge-radius);
  color: var(--control-focus-ink);
  box-shadow: var(--tv-live-badge-shadow);
  transform: scale(1.12);
}
.root[data-layout="tv"][data-control-spacing] button[data-control="live"]:focus-visible:not([data-live-edge="true"]) .label::before {
  background: var(--control-focus-ink);
}
.root[data-touch-edge]:not([data-ad]) .region[data-region="bottom"] .row button {
  position: relative;
  z-index: 2;
  min-width: calc(var(--lux-spacing-large) + var(--control-button-across) * 2);
  min-height: calc(var(--lux-spacing-large) + var(--control-button-above) + var(--control-button-below));
  margin: calc(var(--control-icon-inset) - var(--control-button-above))
    calc(var(--control-icon-inset) - var(--control-button-across))
    calc(var(--control-icon-inset) - var(--control-button-below));
}
.root[data-touch-edge]:not([data-ad]) .region[data-region="bottom"] {
  --control-icon-inset: calc((var(--control-box) - var(--lux-spacing-large)) / 2);
}
.root[data-touch-edge]:not([data-ad]) .region[data-region="bottom"] .row button[data-control="live"] {
  min-width: 0;
  min-height: 0;
  margin: calc(-1 * var(--control-badge-above)) calc(-1 * var(--control-badge-across)) calc(-1 * var(--control-badge-below));
  padding: var(--control-badge-above) var(--control-badge-across) var(--control-badge-below);
}
.root[data-touch-edge]:not([data-ad]) .region[data-region="bottom"] .time:not(:empty) {
  position: relative;
  z-index: 1;
}
.root[data-touch-edge]:not([data-ad]) .region[data-region="bottom"] .time:not(:empty)::after {
  content: "";
  position: absolute;
  inset: calc(-1 * var(--control-time-above)) calc(-1 * var(--control-time-across)) calc(-1 * var(--control-time-below));
}
.root[data-control-spacing]:not([data-ad]) .controls .separator {
  margin: 0 var(--control-separator-margin);
  opacity: .75;
}
.root[data-control-spacing]:not([data-ad]) .controls .seekbar {
  --seek-spare: calc((var(--lux-target-minimum) - var(--seek-rest-height, var(--lux-spacing-small)) * var(--seek-tv-scale, 1)) / 2);

  z-index: 0;
  margin-block: calc(var(--seek-shift) * -1 - var(--seek-spare)) calc(var(--seek-shift) - var(--seek-spare));
  pointer-events: auto;
}
.root[data-control-spacing] .seekbar {
  --seek-shift: calc(var(--lux-target-minimum) * 0);
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .seekbar {
  --seek-shift: calc(var(--control-overhang) - min(var(--control-button-below), var(--control-overhang)));
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .controls .seekbar:is(.row:has(+ .row) > .progress:only-child > *, .row[data-wrapped] > .progress > *) {
  --seek-shift: calc(var(--seek-spare) - var(--control-seek-reach));
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .controls .ad-dots {
  translate: 0 var(--seek-shift);
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .controls .seek-line {
  margin-top: calc(var(--seek-shift) * 2);
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"] ~ .region[data-region="edge"] .seekbar {
  --seek-shift: calc(var(--lux-target-minimum) * 0);

  margin-block: 0;
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"] ~ .region[data-region="edge"] .seek-line {
  bottom: 0;
}
.root[data-control-spacing]:not([data-ad]) .region[data-region="bottom"] ~ .region[data-region="edge"] .track {
  border-radius: var(--lux-radius-pill) var(--lux-radius-pill) 0 0;
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .region[data-region="bottom"] .row:not([data-wrapped]) > .progress:only-child .ad-dots {
  translate: 0 calc((var(--seek-rest-height) - var(--seek-height)) * var(--seek-tv-scale, 1) / 2 + var(--seek-shift));
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .region[data-region="bottom"] .row:not([data-wrapped]) > .progress:only-child .seek-line {
  margin-top: calc((var(--seek-rest-height) - var(--seek-height)) * var(--seek-tv-scale, 1) + var(--seek-shift) * 2);
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .region[data-region="bottom"] .row {
  transition: translate 160ms;
}
.root[data-control-spacing][data-progress-states]:not([data-ad], [data-layout="tv"]) .controls .seekbar {
  --seek-drawn: calc(var(--seek-height) * var(--seek-tv-scale, 1));
  --seek-above: var(--seek-area-pointer);
  --seek-below: var(--seek-area-pointer);
  --seek-top: calc(50% + var(--seek-shift) - var(--seek-drawn) / 2);
  pointer-events: none;
}
.root[data-control-spacing][data-progress-states]:not([data-ad], [data-layout="tv"]) .controls .seekbar::before {
  content: "";
  position: absolute;
  inset: calc(var(--seek-top) - var(--seek-above)) 0 auto;
  height: calc(var(--seek-drawn) + var(--seek-above) + var(--seek-below));
  pointer-events: auto;
}
.root[data-control-spacing][data-progress-states]:not([data-ad], [data-layout="tv"]) .region[data-region="bottom"] .row:not([data-wrapped]) > .progress:only-child .seekbar {
  --seek-top: calc(50% + var(--seek-shift) + var(--seek-rest-height) * var(--seek-tv-scale, 1) / 2 - var(--seek-drawn));
}
.root[data-control-spacing][data-progress-states]:is([data-layout="mobile"], [data-touch-input]):not([data-ad]) .controls .seekbar {
  --seek-above: var(--seek-area-touch-above);
  --seek-below: var(--seek-area-touch-below);
}
.root[data-control-spacing][data-progress-states]:is([data-layout="mobile"], [data-touch-input]):not([data-ad]) .region[data-region="bottom"] .row + .row:has(+ .row) > .progress:only-child .seekbar {
  --seek-above: var(--seek-area-split-above);
  --seek-below: var(--seek-area-split-below);
}
.root[data-control-spacing][data-progress-states]:not([data-ad], [data-layout="tv"]) .region[data-region="bottom"] ~ .region[data-region="edge"] .seekbar {
  --seek-top: calc(100% - var(--seek-drawn));
  --seek-below: calc(var(--seek-area-pointer) * 0);
}
.root[data-control-spacing][data-progress-states]:is([data-layout="mobile"], [data-touch-input]):not([data-ad], [data-layout="tv"]) .region[data-region="bottom"] ~ .region[data-region="edge"] .seekbar {
  --seek-above: var(--seek-area-edge);
  --seek-below: calc(var(--seek-area-pointer) * 0);
}
.root[data-control-spacing][data-progress-states]:not([data-ad]) .region[data-region="bottom"] .row:has(+ .row > .progress:only-child > .seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible))) {
  translate: 0 calc((var(--seek-rest-height) - var(--seek-awake-height)) * var(--seek-tv-scale, 1));
}
.root[data-motion="reduced"] .region[data-region] .row.bar {
  transition: none !important;
}
.root[data-control-glass]:not([data-ad]) .region[data-region="bottom"] {
  margin: 0 var(--control-glass-side) var(--control-glass-bottom);
  border: var(--control-glass-border-width) solid var(--control-glass-line, transparent);
  border-radius: var(--control-glass-radius);
  background-clip: padding-box;
  transition: background-color 220ms, border-color 220ms, box-shadow 220ms;
}
.root[data-control-glass]:not([data-ad]) .region[data-region="bottom"] > .glass {
  inset: calc(var(--control-glass-border-width) * -1);
  transition: opacity 220ms;
}
.root[data-control-glass]:not([data-ad]) .region[data-region="bottom"] > .glass::after {
  content: "";
  position: absolute;
  inset: 0;
  border: var(--control-glass-border-width) solid var(--control-glass-line, transparent);
  border-radius: inherit;
  transition: border-color 220ms;
}
.root[data-control-glass="inset"]:not([data-ad]) .region[data-region="bottom"],
.root[data-control-glass="awake"]:not([data-ad]) .region[data-region="bottom"]:has(.seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible))) {
  --control-glass-line: var(--control-glass-border);
  box-shadow: var(--control-glass-shadow);
}
.root[data-control-glass="awake"]:not([data-ad], [data-progress-near]) .region[data-region="bottom"]:not(:has(.seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)))) {
  background-color: transparent !important;
}
.root[data-control-glass="awake"]:not([data-ad], [data-progress-near]) .region[data-region="bottom"]:not(:has(.seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)))) > .glass {
  opacity: 0;
}
.root[data-control-glass="awake"][data-progress-near]:not([data-ad]) .region[data-region="bottom"]:not(:has(.seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)))) {
  --control-glass-line: var(--control-glass-near-border);
}
.root[data-control-glass="awake"][data-progress-near]:not([data-ad]) .region[data-region="bottom"]:not(:has(.seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)))) > .glass {
  -webkit-backdrop-filter: var(--control-glass-near-filter) !important;
  backdrop-filter: var(--control-glass-near-filter) !important;
}
.root[data-control-glass="awake"][data-progress-near]:not([data-ad]) .region[data-region="bottom"]:not(:has(.seekbar:is([data-always-awake], [data-hover], [data-contact], [data-scrub], :has(input:focus-visible)))) .glass-tint {
  opacity: var(--control-glass-near-tint);
}
.root[data-control-shadows]:is(:not([data-ad]), [data-ad-bar]) .controls .icon[data-drawn] {
  filter: drop-shadow(var(--control-icon-shadow));
}
.root[data-control-shadows]:not([data-ad]) .controls .time {
  text-shadow: var(--control-time-shadow);
}
.root[data-control-shadows][data-progress-states]:not([data-ad]) .track {
  overflow: visible;
}
.root[data-control-shadows][data-progress-states]:not([data-ad]) .region:not([data-region="edge"]) .played {
  box-shadow: var(--control-played-shadow);
}
.root[data-layout="tv"] input.volume {
  display: none;
}
${VOLUME_STYLE}.root[data-tight] .region {
  gap: var(--lux-spacing-tight);
}
.root[data-tight] .region:is([data-region="top"], [data-region="bottom"]) {
  padding-block: var(--lux-spacing-tight);
}
.root[data-tight] .region .row {
  row-gap: var(--lux-spacing-tight);
}
.menu {
  --menu-bottom: calc(var(--lux-target-minimum) * 2 + var(--lux-spacing-large));
  --menu-pad-block: var(--lux-spacing-small);
  --menu-pad-inline: var(--lux-spacing-small);
  --menu-corner-radius: var(--lux-radius-medium);
  display: flex;
  flex-direction: column;
  position: absolute;
  right: var(--lux-spacing-medium);
  bottom: var(--menu-bottom);
  z-index: var(--lux-layer-controls);
  min-width: calc(var(--lux-target-minimum) * 3);
  max-height: calc(100% - var(--menu-bottom) - var(--lux-spacing-small) * 3);
  margin: 0;
  padding-block: var(--menu-pad-block) var(--menu-pad-bottom, var(--menu-pad-block));
  padding-inline: var(--menu-pad-inline) var(--menu-pad-end, var(--menu-pad-inline));
  list-style: none;
  border-radius: var(--menu-corner-radius);
  background: var(--lux-color-surface-overlay);
  box-shadow: var(--lux-elevation-panel);
}
.menu-scroll {
  --menu-scroll-inset: var(--lux-spacing-none);
  --menu-scroll-block: calc(var(--menu-pad-block) - var(--menu-scroll-inset));
  --menu-scroll-bottom: calc(var(--menu-pad-bottom, var(--menu-pad-block)) - var(--menu-scroll-inset));
  --menu-scroll-start: calc(var(--menu-pad-inline) - var(--menu-scroll-side, var(--lux-spacing-none)));
  --menu-scroll-end: calc(var(--menu-pad-end, var(--menu-pad-inline)) - var(--menu-scroll-side, var(--lux-spacing-none)));
  position: relative;
  flex: auto;
  min-height: 0;
  margin-block: calc(-1 * var(--menu-scroll-block)) calc(-1 * var(--menu-scroll-bottom));
  margin-inline: calc(-1 * var(--menu-scroll-start)) calc(-1 * var(--menu-scroll-end));
  padding-block: var(--menu-scroll-block) var(--menu-scroll-bottom);
  padding-inline: var(--menu-scroll-start) var(--menu-scroll-end);
  overflow: auto;
  overscroll-behavior: contain;
}
.menu-scroll[data-scrollable], .menu[data-turning] > .menu-scroll {
  --menu-scroll-inset: min(var(--menu-pad-block), calc(var(--menu-corner-radius) * .3));
}
.menu[data-plugin] {
  z-index: calc(var(--lux-layer-controls) + 1);
}
.controls[dir="rtl"] + .menu {
  left: var(--lux-spacing-medium);
  right: auto;
}
.root[data-layout="mobile"] .menu {
  --menu-bottom: var(--lux-spacing-small);
}
.root:is([data-layout="mobile"], [data-layout="tv"]) .menu {
  --menu-width: calc(100% - var(--lux-spacing-medium) * 2);
  max-height: calc(100% - var(--menu-bottom) - var(--lux-spacing-small));
  min-width: min(calc(var(--lux-target-minimum) * 3), var(--menu-width));
  max-width: var(--menu-width);
  box-sizing: border-box;
}
.menu ul {
  margin: 0;
  padding: 0;
  list-style: none;
}
.menu-back {
  width: 100%;
  justify-content: flex-start;
  margin-bottom: var(--lux-spacing-tight);
  background: transparent;
}
.menu [role^="menuitem"] {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: var(--lux-spacing-medium);
  min-height: var(--lux-target-minimum);
  padding: 0 var(--lux-spacing-medium);
  border-radius: var(--lux-radius-small);
  cursor: pointer;
}
:where(.root:not([data-touch-input])) .menu [role^="menuitem"]:hover, .root[data-keyboard-focus] .menu [data-highlighted] {
  background: var(--lux-color-control-hover);
}
.menu [role^="menuitem"]:focus-visible {
  outline: var(--lux-spacing-tight) solid var(--lux-player-focus-ring);
  outline-offset: calc(var(--lux-spacing-tight) * -1);
}
.menu [aria-checked="true"] {
  font-weight: var(--lux-typography-font_weight-bold);
}
.menu [aria-haspopup="menu"]::after {
  content: "\\203A";
}
.root:is([data-width-compact], [data-upright]):not([data-ad]) [data-control="pip"],
.root[data-width-compact]:not([data-upright]) [data-control="hdr"] {
  display: none;
}
.root[data-upright]:is([data-inline-bar], :has([data-control="live"]:not([hidden]))) [data-control="hdr"] {
  display: none;
}
.root:is([data-width-small], [data-upright]):not([data-ad]) :is([data-control="captions"], [data-control="subtitles"]) {
  display: none;
}
button[data-control="captions"][aria-pressed="false"]:not(:focus-visible) > .icon {
  opacity: .78;
}
.root[data-width-compact]:not([data-ad]) .menu {
  --menu-bottom: var(--lux-width-compact-menu-inset);
  --menu-close-top: var(--lux-width-compact-menu-close-top);
  --menu-close-end: var(--lux-width-compact-menu-close-end);
  z-index: calc(var(--lux-layer-controls) + 1);
  max-height: calc(100% - var(--lux-width-compact-menu-inset) * 2);
  box-sizing: border-box;
}
.root[data-width-compact]:not([data-width-small], [data-ad]) .menu {
  right: var(--lux-width-compact-menu-end-inset);
  width: var(--lux-width-compact-menu-width);
}
.root[data-width-compact]:not([data-width-small], [data-ad]) .controls[dir="rtl"] + .menu {
  left: var(--lux-width-compact-menu-end-inset);
  right: auto;
}
.root[data-width-small]:not([data-ad]) .menu {
  --menu-corner-radius: var(--lux-spacing-none);
  --menu-close-top: var(--lux-width-small-menu-close-top);
  --menu-close-end: var(--lux-width-small-menu-close-end);
  inset: 0;
  min-width: 0;
  max-width: none;
  max-height: none;
  border-radius: inherit;
  background: var(--lux-color-surface-overlay);
}
.root[data-width-small]:not([data-ad]) .menu-scroll {
  scrollbar-width: thin;
}
.root:not([data-ad]) .menu-scroll[data-more],
.menu[data-menu-style="panel"] > .menu-scroll[data-more] {
  mask-image: linear-gradient(currentcolor calc(100% - var(--lux-width-menu-fade-height)),
    var(--lux-width-menu-fade-minimum));
  mask-size: 100% calc(100% + 2 * var(--menu-scroll-inset));
  mask-position: center;
}
.menu-close {
  display: none;
}
.root[data-width-compact]:not([data-ad]) .menu-close {
  display: flex;
  position: sticky;
  top: calc(var(--menu-close-top) - var(--lux-spacing-small) - var(--menu-scroll-inset));
  margin-inline: auto calc(var(--menu-close-end) - var(--lux-spacing-small));
  margin-block-end: var(--lux-spacing-small);
  width: var(--lux-width-small-menu-close-size);
  height: var(--lux-width-small-menu-close-size);
  font-size: var(--lux-width-small-menu-close-icon-size);
  z-index: 1;
}
.root:is([data-width-compact], [data-upright]):not([data-ad]):has(.menu:not([hidden], [inert])) :is(.controls, .region-host, .captions, .minimal-chrome) {
  visibility: hidden;
}
.root[data-width-compact]:not([data-ad]) .bar,
.root[data-width-compact]:not([data-ad]):has([data-control="live"]:not([hidden])) .region .row:has(.progress) {
  flex-wrap: wrap;
}
.root[data-width-compact][data-ad]:not([data-ad-bar]) .ad-pod-position {
  margin-inline-end: auto;
  padding: var(--lux-width-compact-ad-badge-block-padding) var(--lux-width-compact-ad-badge-inline-padding);
  border-radius: var(--lux-width-compact-ad-badge-radius);
  background: var(--lux-player-ad_chrome-badge-background);
  font-size: var(--lux-width-compact-ad-badge-font-size);
  font-weight: var(--lux-typography-font_weight-bold);
}
.root[data-width-compact][data-ad]:not([data-ad-bar]) [data-control="ad_learn_more"] {
  padding: var(--lux-width-compact-ad-action-block-padding) var(--lux-width-compact-ad-action-inline-padding);
}
.root[data-width-compact][data-ad]:not([data-ad-bar]) [data-control="ad_learn_more"] .label:empty {
  display: none;
}
.root[data-width-small][data-ad]:not([data-ad-bar]) {
  --ad-status-height: var(--lux-width-small-ad-status-height);
}
.root[data-width-small][data-ad]:not([data-ad-bar]) .controls {
  background: var(--lux-color-surface-base);
}
.root[data-width-small][data-ad]:not([data-ad-bar]) .bar {
  gap: var(--lux-width-small-ad-gap);
  flex-wrap: wrap;
}
.root[data-width-small][data-ad]:not([data-ad-bar]) :is(.ad-band, .leading, .trailing) {
  gap: var(--lux-width-small-ad-trailing-gap);
}
.root[data-width-small][data-ad]:not([data-ad-bar]) :is(.ad-band, [data-control="ad_learn_more"], [data-control="skip_ad"]) {
  font-size: var(--lux-width-small-ad-font-size);
}
.root[data-width-small][data-ad]:not([data-ad-bar]) :is([data-control="ad_learn_more"], [data-control="skip_ad"]) {
  padding: var(--lux-width-small-ad-padding) var(--lux-width-small-ad-inset);
}
.root[data-width-small][data-ad]:not([data-ad-bar]) :is(.controls:not([data-themed]), .region[data-region="bottom"]) {
  padding: var(--lux-width-small-ad-padding) var(--lux-width-small-ad-inset);
}
.root[data-width-small][data-ad]:not([data-ad-bar]) input.volume {
  width: var(--lux-target-minimum);
  min-width: var(--lux-target-minimum);
}
.root[data-width-small][data-ad]:not([data-ad-bar]):is([data-touch-input], [data-layout="mobile"]) .volume-frame {
  display: none;
}
.root[data-width-narrow][data-ad]:not([data-ad-bar]) :is(.bar, .leading, .trailing) {
  gap: 0;
}
.root[data-width-narrow]:not([data-width-minimal])[data-ad]:not([data-ad-bar]) [data-control="skip_ad"] .label {
  display: none;
}
.root[data-width-narrow][data-ad]:not([data-ad-bar]) :is(.controls:not([data-themed]), .region[data-region="bottom"]) {
  padding-inline: var(--lux-spacing-tight);
}
.root[data-width-minimal][data-ad]:not([data-ad-bar]):has(.ad-band:empty) {
  --ad-status-height: var(--lux-width-minimal-ad-empty-status-height);
}
.root[data-width-minimal][data-ad]:not([data-ad-bar]) .ad-band {
  padding-inline: var(--lux-spacing-tight);
}
.root[data-width-minimal][data-ad]:not([data-ad-bar]) :is(.time, [data-control="skip_ad"] .icon) {
  display: none;
}
.root[data-width-minimal][data-ad]:not([data-ad-bar]) [data-control="skip_ad"] {
  padding-inline: var(--lux-spacing-tight);
}
.root[data-width-compact]:not([data-ad]):has([data-control="live"]:not([hidden])) .region .row > .progress {
  flex: 1 0 100%;
  order: -1;
}
.root[data-width-small]:not([data-ad]) .time {
  min-width: 0;
  flex-basis: auto;
}
.root:is([data-width-narrow], [data-upright]):not([data-ad]) :is([data-control="mute"], [data-control="volume"]),
.root[data-width-narrow]:not([data-ad], [data-upright]) .time {
  display: none;
}
.root[data-width-narrow][data-tight]:not([data-ad], [data-control-spacing]) button[data-control="live"] .label {
  gap: 0;
  font-size: 0;
  letter-spacing: 0;
}
.root[data-width-narrow] {
  min-height: min(calc(var(--lux-target-minimum) * 4), var(--narrow-player-height));
}
.root[data-width-minimal]:not([data-ad]) {
  min-height: 0;
}
.minimal-chrome {
  display: none;
}
.root[data-width-minimal]:not([data-ad], :has(.error:not([hidden])))[data-controls="visible"] .minimal-chrome {
  position: absolute;
  inset: 0;
  z-index: var(--lux-layer-controls);
  pointer-events: none;
  display: block;
}
.minimal-chrome button {
  pointer-events: auto;
}
.minimal-play {
  position: absolute;
  top: var(--lux-width-minimal-play-centre-ratio);
  left: 50%;
  transform: translate(-50%, -50%);
}
.replay-overlay:not([hidden]) ~ .minimal-chrome .minimal-play {
  display: none;
}
.minimal-play button {
  width: var(--lux-width-minimal-play-size);
  height: var(--lux-width-minimal-play-size);
}
.minimal-play .icon {
  width: var(--lux-width-minimal-play-icon-size);
  height: var(--lux-width-minimal-play-icon-size);
}
.root[data-width-minimal]:not([data-ad]) :is(.controls, .region-host, .captions) {
  display: none;
}
.minimal-fullscreen {
  position: absolute;
  inset-inline-end: var(--lux-width-minimal-bar-inset);
  bottom: var(--lux-width-minimal-bar-bottom);
}
.minimal-progress {
  position: absolute;
  inset: auto 0 0;
}
.minimal-progress .seekbar {
  height: var(--lux-width-minimal-track-height);
  pointer-events: none;
}
.minimal-progress .seek-line {
  inset: 0;
}
.minimal-progress .track {
  height: 100%;
  border-radius: 0;
}
.minimal-progress :is(.seekbar input, .markers) {
  display: none;
}
.root[data-width-compact] .seek-feedback {
  left: var(--lux-width-seek-feedback-side-centre-ratio);
  width: var(--lux-width-compact-seek-feedback-size);
  height: var(--lux-width-compact-seek-feedback-size);
  margin: 0;
  transform: translate(-50%, -50%);
}
.root[data-width-compact] .seek-feedback[data-side="forward"] {
  left: calc(100% - var(--lux-width-seek-feedback-side-centre-ratio));
}
.root[data-width-small] .seek-feedback {
  top: var(--lux-width-small-seek-feedback-centre-ratio);
  width: var(--lux-width-small-seek-feedback-size);
  height: var(--lux-width-small-seek-feedback-size);
}
.root[data-width-narrow] .seek-feedback {
  width: var(--lux-width-narrow-seek-feedback-size);
  height: var(--lux-width-narrow-seek-feedback-size);
}
.root[data-width-minimal] .seek-feedback {
  left: var(--lux-width-minimal-seek-feedback-side-centre-ratio);
  top: var(--lux-width-minimal-play-centre-ratio);
}
.root[data-width-minimal] .seek-feedback[data-side="forward"] {
  left: calc(100% - var(--lux-width-minimal-seek-feedback-side-centre-ratio));
}
.root[data-width-small]:has(.stats:not([hidden], [data-portrait])) .seek-feedback {
  display: none;
}
${STATISTICS_STYLE}${NOTICE_STYLE}${THEMED_NOTICE_STYLE}${RECONNECT_STYLE}${LOADING_RING_STYLE}${STATISTICS_PANEL_STYLE}.sr-only {
  position: absolute;
  width: 1px;
  height: 1px;
  margin: -1px;
  overflow: hidden;
  clip-path: inset(50%);
  white-space: nowrap;
}
${SETTINGS_MENU_STYLE}
${LIST_MENU_STYLE}
${SHEET_MENU_STYLE}
${PLUGIN_PANEL_STYLE}
${MENU_MOTION_STYLE}
${AD_BAR_STYLE}
${COMPACT_PLAYER_STYLE}
.root[data-touch-centre-only] :is(.controls, .region-host) button[data-control="play_pause"],
.root[data-touch-centre-only] .controls .slot:has(> [data-control="play_pause"]):not(:has(> :not([hidden], [data-control="play_pause"]))) {
  display: none;
}
.root[data-touch-centre-only][data-phase="ended"][data-width-narrow]:not([data-upright], [data-up-next]) .replay-overlay {
  --replay-centre: 50%;
}
.root .centre-play {
  position: absolute;
  display: grid;
  min-width: 0;
  min-height: 0;
  padding: 0;
  border-radius: 50%;
}
.root .centre-play[hidden] { display: none; }
.root .centre-play[data-kind="bare"] { background: transparent; }
.root .spinner { pointer-events: none; }
.root[data-layout="tv"] {
  --control-focus-spread: calc(var(--control-box) / 3);
}
.root[data-focus-style="fill"]:not([data-layout="tv"]) {
  --control-focus-spread: var(--control-focus-icon-room);
  --control-focus-shadow-blur: var(--control-focus-shadow-wide);
}
.root[data-focus-style="fill"][data-width-small]:not([data-layout="tv"]) {
  --control-focus-spread: var(--control-focus-small-icon-room);
  --control-focus-shadow-blur: var(--control-focus-shadow-small);
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) :is(.controls, .region-host) button:focus:has(> .label:empty):not([data-control="live"]) {
  outline: none;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) :is(.controls, .region-host) button:focus:has(> .label:empty):not([data-control="live"]) > .icon {
  outline: none;
  mask: none;
  border-radius: 50%;
  background-color: var(--control-focus-fill);
  color: var(--control-focus-ink);
  transform: scale(1.1);
  filter: none;
  box-shadow: 0 0 0 var(--control-focus-spread) var(--control-focus-fill),
    0 var(--control-focus-shadow-y) var(--control-focus-shadow-blur) var(--control-focus-spread) var(--control-focus-shadow-keyboard);
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) :is(.controls, .region-host) button:focus:has(> .label:empty):not([data-control="live"]) > .icon:not([data-drawn])::before {
  content: "";
  display: block;
  width: 100%;
  height: 100%;
  background: currentColor;
  mask: var(--lux-icon) center / contain no-repeat;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) :is(.menu button, .menu [role^="menuitem"], .stats button, .error button, .up-next-actions button, .time[role="button"], .minimal-play button, .replay-overlay button):focus {
  outline: none;
  background: var(--control-focus-fill);
  color: var(--control-focus-ink);
  opacity: 1;
  text-shadow: none;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) button[data-control="live"]:focus {
  outline: none;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) button[data-control="live"]:focus > .label {
  background: var(--control-focus-fill);
  border-color: var(--control-focus-fill);
  color: var(--control-focus-ink);
  transition: none;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) button[data-control="live"]:focus > .label::before {
  background: currentColor;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) :is(.menu[data-menu-style="list"] [role^="menuitem"], [data-theme-style="list"] .up-next-actions button, [data-error-style="list"] .error-actions button):focus {
  border-radius: var(--control-focus-row-room);
  box-shadow: 0 0 0 var(--control-focus-row-room) var(--control-focus-fill);
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) .menu[data-menu-style="list"] [role^="menuitem"]:focus {
  border-radius: var(--control-focus-list-corner);
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) .menu[data-menu-style="list"] [aria-checked="true"]:focus .menu-dot {
  background: var(--control-focus-ink);
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]):has(:focus) [data-action-pair] [data-main-action]:not(:focus) {
  background: var(--control-focus-main-idle);
  color: var(--control-focus-fill);
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) :is(.volume-frame, .root[data-progress-states] .seekbar) input:focus {
  outline: none;
}
.root[data-focus-style="fill"][data-keyboard-focus]:not([data-layout="tv"]) .volume-frame:has(input:focus) > .volume-track {
  outline: none;
  box-shadow: 0 0 0 var(--control-focus-volume-spread) var(--control-focus-volume-halo);
}
@media (forced-colors: active) {
  .root[data-keyboard-focus] :focus {
    outline: var(--control-focus-ring) solid Highlight !important;
  }
}
`;
function luxCode(code) {
  return `LUX-${String(Number(code)).padStart(4, "0")}`;
}

function element(tag, properties = {}, children = []) {
  const node = document.createElement(tag);
  for (const [name, value] of Object.entries(properties)) {
    if (name === "class") {
      node.className = value;
    } else if (name === "part") {
      node.setAttribute("part", value);
    } else if (name === "text") {
      node.textContent = value;
    } else {
      node.setAttribute(name, value);
    }
  }
  node.append(...children);
  return node;
}

function iconNode() {
  return element("span", { class: "icon", "aria-hidden": "true" });
}

function adoptedSheet(document, text) {
  const sheet = new document.defaultView.CSSStyleSheet();
  sheet.replaceSync(text);
  return sheet;
}

const THEME_DECLARATION_VALUE = /^(?:[-+\w .,%]|\([-+\w .,%/]+\))+$/;
const THEME_SHEET_SLOT = 1;
const THEME_SHEET_CACHE_LIMIT = 2;

function themeDeclarations(properties) {
  let declarations = "";
  for (const [name, value] of properties) {
    if (!THEME_DECLARATION_VALUE.test(value)) {
      return null;
    }
    declarations += `${name}:${value};`;
  }
  return declarations;
}

const CAPTIONS_POP = Object.freeze({ scale: .78, durationMs: 160, easing: "cubic-bezier(.2,.9,.25,1)" });
const CAPTION_KINDS = new Set([0, 1, "subtitles", "captions"]);
const MODE_SHOWING = 2;

function isShowing(track) {
  return track.mode === MODE_SHOWING || track.mode === "showing";
}

function clamp(value, low, high) {
  return Math.min(Math.max(value, low), high);
}

function upNextRing() {
  const namespace = "http://www.w3.org/2000/svg";
  const shape = (name, attributes) => {
    const node = document.createElementNS(namespace, name);
    for (const [key, value] of Object.entries(attributes)) {
      node.setAttribute(key, value);
    }
    return node;
  };
  const track = shape("svg", { viewBox: "0 0 48 48" });
  track.append(shape("circle", { cx: "24", cy: "24", r: "21" }),
    shape("circle", { cx: "24", cy: "24", r: "21", pathLength: "1" }));
  const ring = element("span", { class: "up-next-ring" });
  ring.append(track, iconNode());
  return ring;
}

function percent(value, total) {
  return total > 0 ? clamp((value / total) * 100, 0, 100) : 0;
}

function showLevel(input) {
  const low = Number(input.min);
  const level = percent(Number(input.value) - low, Number(input.max) - low);
  input.style.setProperty("--volume-fraction", String(level / 100));
  if (input.classList.contains("volume")) {
    input.parentElement.style.setProperty("--volume-fraction", String(level / 100));
  }
}

function defaultUiFactory(player, options) {
  return LuxUi.create(player, options);
}

function defaultCaptionsFactory(player) {
  return LuxCaptions.create(player);
}

export { STYLE as PLAYER_STYLE };

const ElementBase = globalThis.HTMLElement ?? class {};

export class LuxPlayerElement extends ElementBase {
  static observedAttributes = ["src", "autoplay", "muted", "controls", "poster", "lang", "page-tokens"];

  #player = null;
  #fault = null;
  #listeners = [];
  #ui = null;
  #inputKind = null;
  #uiFactory = defaultUiFactory;
  #captionsFactory = defaultCaptionsFactory;
  #captionLayer = null;
  #captionMirror = null;
  #nativeCaptionMirroring = false;
  #mirrorWanted = false;
  #uiRtl = false;
  #layout = "desktop";
  #sections = {};
  #sizeSheet = null;
  #sizeRule = "";
  #sizeRatio = null;
  #sizeSuspended = false;
  #ambient = null;
  #videoEffects = new Map();
  #glass = null;
  #root = null;
  #parts = {};
  #controlNodes = new Map();
  #customControls = new Map();
  #connected = false;
  #cueMarkers = [];
  #statsExtras = {};
  #labels = { ...DEFAULT_LABELS };
  #configuredLabels = new Set();
  #reportedPresentationAvailability = new Map();
  #statsOn = false;
  #statisticsEntry = null;
  #statisticsPanel = null;
  #collecting = false;
  #lastErrorCode = "";
  #announced = 0;
  #lastAnnouncement = null;
  #playheadFrame = null;
  #pointer = null;
  #wheel = null;
  #volumeWheel = null;
  #volumeWheelLiftAt = Number.NEGATIVE_INFINITY;
  #volumeWheelFrame = null;
  #wheelOrigin = new WheelOrigin();
  #hiddenSeekInsets = null;
  #hiddenFocus = null;
  #restoreHiddenFocus = false;
  #wheelFrame = null;
  #nextVideo = null;
  #volumeHovered = false;
  #volumeTapped = false;
  #adBar = null;
  #adSound = new AdSound();
  #adVolumeFits = null;
  #adText = { badge: "", long: "", short: "", clock: 0 };
  #fittingAd = false;
  #mousePressFromTouch = false;
  #volumeDragPointer = null;
  #volumeCloseFrame = null;
  #volumeOpenFrame = null;
  #volumePress = null;
  #volumeDrag = null;
  #volumeDropped = null;
  #volumeLineMotion = new LineMotion();
  #volumePoint = null;
  #volumeLineFrame = null;
  #volumeOpenedAt = null;
  #volumeSwallowClick = false;
  #touchPointers = new Set();
  #volumeSettable = volumeCanBeSet(globalThis.document);
  #cursorMoves = [];
  #cursorEvent = null;
  #cursorWatch = null;
  #rejectedPointerRelease = null;
  #surfaceTap = null;
  #releasedPointerType = "";
  #pointerOverChrome = false;
  #pointerOutsidePlayer = false;
  #swipe = new SwipeGesture();
  #slide = null;
  #slideMotion = null;
  #slideFrame = null;
  #slideDirection = -1;
  #slideTime = 0;
  #slideHeight = 0;
  #slideContact = null;
  #slideWheel = null;
  #slideWheelFrame = null;
  #slideScrollEnabled = false;
  #fullscreenFromSlide = false;
  #slideTransition = null;
  #turnTransition = null;
  #changingFullscreenLayout = false;
  #swipedAt = Number.NEGATIVE_INFINITY;
  #lastActivity = Number.NEGATIVE_INFINITY;
  #frame = null;
  #presentationController = null;
  #presentation = "inline";
  #layoutObserver = null;
  #fitFrame = null;
  #captionsResized = false;
  #adBreak = null;
  #adFocusReturn = null;
  #menuKey = "";
  #menuHighlight = -1;
  #swallowSpaceKeyUp = false;
  #menuWasOpen = false;
  #menuShown = null;
  #menuToggled = false;
  #menuMotion = new MenuMotion({ view: globalThis, rect: (node) => this.#playerRect(node) });
  #menuOpener = null;
  #adDots = null;
  #dotted = false;
  #centrePlay = null;
  #loadingRing = null;
  #ringPlacement = null;
  #skipFeedback = null;
  #timeText = null;
  #timeCells = null;
  #timeProbe = null;
  #timeObserver = null;
  #timeFrame = null;
  #themeLayout = null;
  #emptyThemeSheet = null;
  #themeSheetCache = new Map();
  #themeFonts = new ThemeFonts();
  #inheritedFontProbe = null;
  #inheritedFont = "";
  #stopInheritedFontWatch = null;
  #themeStage = null;
  #themeAnimator = null;
  #drawnIcons = new WeakMap();
  #secondaryTimeText = null;
  #environmentWatch = null;
  #environmentListener = () => {
    this.#reportEnvironment();
    this.#syncVolumePopup();
    this.#reportFullscreenAvailability();
    const hadShade = this.#root.hasAttribute("data-bottom-shade");
    this.#applyProgressAppearance();
    if (hadShade !== this.#root.hasAttribute("data-bottom-shade")) {
      this.#applySurfaces();
    }
    this.#glass?.refresh();
  };
  #frameListener = (event) => this.#applyFrame(event.detail);
  #effectListener = (event) => this.#onEffect(event.detail);
  #errorCopyFeedback;
  #errorCopyText = "";
  #notice = null;
  #reconnecting = null;
  #fullscreenModeListener = () => this.#reportFullscreenAvailability();
  #fullscreenSettingListener = ({ detail }) => {
    if (detail === "ui.fullscreen.swipe_gesture") {
      this.#syncSlideScroll();
    } else {
      if (detail === "ui.fullscreen.lock_orientation") this.#presentationController.orientationSettingChanged();
      this.#reportFullscreenAvailability();
    }
  };
  #seekLine = new LineMotion();
  #seekPoint = null;
  #previewPoint = null;
  #seekLanding = null;
  #lineFrame = null;
  #dragWatch = null;
  #lineTick = () => {
    this.#lineFrame = null;
    this.#paintSeek();
  };
  #volumeLineTick = () => {
    this.#volumeLineFrame = null;
    this.#paintVolumeLine();
  };
  #tick = () => {
    this.#playheadFrame = null;
    this.#paintSeek();
    this.#syncPlayheadLoop();
  };

  constructor() {
    super();
    this.#build();
  }

  adoptedCallback() {
    this.#adoptStyles();
    this.#loadThemeFonts();
  }

  connectedCallback() {
    this.#connected = true;
    this.#syncSlideScroll();
    this.#watchCursor();
    this.#watchDrags();
    if (this.#ui !== null) {
      this.#watchEnvironment();
      this.#reportEnvironment();
    }
    this.#presentationController.refresh();
    if (this.#ui !== null && this.#sections.animation !== undefined) {
      if (this.#themeAnimator === null) {
        this.#createAnimator();
      }
      this.#themeAnimator.skip(this.#sections.animation);
    }
    this.#applyAnimations();
    this.#glass?.resume();
    this.#applyLanguage();
    this.#themeFonts.resume();
    this.#applyThemeTokens();
    this.#syncPlayheadLoop();
    this.#render();
    this.#remeasureTimeCells();
    this.#timeObserver = new ResizeObserver(() => {
      if (this.#timeFrame === null) {
        this.#timeFrame = globalThis.requestAnimationFrame(() => {
          this.#timeFrame = null;
          this.#remeasureTimeCells();
        });
      }
    });
    this.#timeFrame = globalThis.requestAnimationFrame(() => {
      this.#timeFrame = null;
      this.#timeObserver.observe(this.#timeProbe);
    });
  }

  disconnectedCallback() {
    this.#connected = false;
    this.#statisticsPanel?.stop();
    this.#timeObserver?.disconnect();
    this.#timeObserver = null;
    if (this.#timeFrame !== null) {
      globalThis.cancelAnimationFrame(this.#timeFrame);
      this.#timeFrame = null;
    }
    this.#syncInheritedFontWatch();
    this.#themeFonts.suspend();
    this.#unwatchEnvironment();
    this.#themeAnimator?.stop();
    this.#cancelSeek();
    this.#cancelWheel();
    this.#dragWatch?.abort();
    this.#dragWatch = null;
    this.#resetSeekLine();
    if (this.#volumeLineFrame !== null) {
      globalThis.cancelAnimationFrame?.(this.#volumeLineFrame);
      this.#volumeLineFrame = null;
    }
    this.#volumeLineMotion.reset();
    this.#volumePoint = null;
    this.#syncSlideScroll();
    this.#resetSlide();
    this.#turnTransition?.cancel();
    this.#turnTransition = null;
    this.#resetVolumePopup();
    this.#adSound.cancel();
    this.#unwatchCursor();
    this.#rejectedPointerRelease = null;
    this.#pinPointer(false);
    this.#presentationController.release();
    this.#syncPlayheadLoop();
    this.#syncCaptions();
    this.#setCaptionMirroring(false);
    this.#ambient?.setRequested(false);
    this.#glass?.suspend();
  }

  attributeChangedCallback(name, previous, value) {
    if (previous === value) {
      return;
    }
    if (name === "src") {
      this.#applySource();
    } else if (name === "autoplay") {
      this.#applyFlag("autoplay", this.hasAttribute("autoplay"));
    } else if (name === "muted") {
      this.#applyFlag("muted", this.hasAttribute("muted"));
    } else if (name === "lang") {
      this.#applyLanguage();
      if (this.#ui !== null && this.#uiRtl !== (uiDirection(this.#locale()) === "rtl")) {
        this.#recreateUi();
      } else {
        this.#renderControls();
        this.#renderMenu();
      }
    } else if (name === "poster") {
      this.#updatePoster();
    } else if (name === "page-tokens") {
      this.#applyThemeTokens();
      this.#applySurfaces();
    }
    this.#render();
  }

  get player() {
    return this.#player;
  }

  set player(value) {
    this.attachPlayer(value);
  }

  get uiFactory() {
    return this.#uiFactory;
  }

  set uiFactory(value) {
    this.#uiFactory = typeof value === "function" ? value : defaultUiFactory;
    if (this.#player !== null) {
      this.#recreateUi();
    }
  }

  get captionsFactory() {
    return this.#captionsFactory;
  }

  set captionsFactory(value) {
    this.#captionsFactory = typeof value === "function" ? value : defaultCaptionsFactory;
    if (this.#player !== null && this.#ui !== null) {
      this.#disposeCaptionLayer();
      this.#createCaptionLayer();
      this.#render();
    }
  }

  get captionLayer() {
    return this.#captionLayer;
  }

  get fullscreenMode() {
    return this.#presentationController.fullscreenMode;
  }

  get presentation() {
    return this.#presentationController.presentation;
  }

  requestFullscreen(options) {
    return this.#presentationController.enterFullscreen(options, (change) => this.#animatePageFullscreen(change));
  }

  exitFullscreen() {
    return this.#presentationController.exitFullscreen((change) => this.#animatePageFullscreen(change));
  }

  get ui() {
    return this.#ui;
  }

  showPanel(panel) {
    return this.#ui?.showPanel(panel) ?? false;
  }

  registerControl(control) {
    const name = control?.name;
    if (typeof name !== "string" || name === "" || this.#customControls.has(name)) {
      throw new TypeError(`Cannot register control ${String(name)}`);
    }
    const id = this.#ui?.registerControl(control) ?? null;
    this.#customControls.set(name, { control: { ...control }, changes: {} });
    return id;
  }

  registerVideoEffect(effect) {
    const { status, entry } = ambientEffectRegistration(effect);
    if (entry !== null) {
      this.#videoEffects.set(entry.name, entry);
      this.#ambient?.refresh();
    }
    return status;
  }

  updateControl(name, changes = {}) {
    const entry = this.#customControls.get(name);
    if (entry === undefined) {
      throw new TypeError(`Unknown control ${String(name)}`);
    }
    this.#ui?.updateControl(name, changes);
    for (const key of ["visible", "enabled", "pressed"]) {
      if (changes[key] !== undefined) {
        entry.changes[key] = changes[key];
      }
    }
  }

  get videoElement() {
    return this.#parts.video;
  }

  get adContainer() {
    return this.#parts.adContainer;
  }

  get canvasElement() {
    return this.#parts.canvas;
  }

  get src() {
    return this.getAttribute("src") ?? "";
  }

  set src(value) {
    this.setAttribute("src", String(value));
  }

  get poster() {
    return this.getAttribute("poster") ?? "";
  }

  set poster(value) {
    this.setAttribute("poster", String(value));
  }

  get controls() {
    return this.hasAttribute("controls");
  }

  set controls(value) {
    this.toggleAttribute("controls", Boolean(value));
  }

  get autoplay() {
    return this.hasAttribute("autoplay");
  }

  set autoplay(value) {
    this.toggleAttribute("autoplay", Boolean(value));
  }

  get muted() {
    return this.#player === null ? this.hasAttribute("muted") : this.#player.muted;
  }

  set muted(value) {
    this.toggleAttribute("muted", Boolean(value));
    this.#applyFlag("muted", Boolean(value));
  }

  get paused() {
    return this.#player === null ? true : this.#player.paused;
  }

  get currentTime() {
    return this.#player === null ? 0 : this.#player.currentTime;
  }

  set currentTime(value) {
    if (this.#player !== null) {
      this.#player.currentTime = value;
    }
  }

  get duration() {
    return this.#player === null ? Number.NaN : this.#player.duration;
  }

  get isAtLiveEdge() {
    return this.#player === null ? false : this.#player.isAtLiveEdge === true;
  }

  get liveLatency() {
    return this.#player === null ? Number.NaN : (this.#player.liveLatency ?? Number.NaN);
  }

  get targetLatency() {
    return this.#player === null ? Number.NaN : (this.#player.targetLatency ?? Number.NaN);
  }

  seekToLive() {
    return this.#player === null ? false : this.#player.seekToLive?.() === true;
  }

  get contentTime() {
    return this.#player?.contentTime ?? this.currentTime;
  }

  seekToContentTime(seconds) {
    return this.#player === null ? false : this.#player.seekToContentTime?.(seconds) === true;
  }

  get adBreaks() {
    return this.#player === null ? [] : (this.#player.adBreaks ?? []);
  }

  get currentAdBreak() {
    return this.#player === null ? null : (this.#player.currentAdBreak ?? null);
  }

  get currentAdBreakTime() {
    return this.#player === null ? Number.NaN : (this.#player.currentAdBreakTime ?? Number.NaN);
  }

  setStitchedAdBreaks(breaks) {
    return this.#player === null ? false : this.#player.setStitchedAdBreaks?.(breaks) === true;
  }

  setServerGuidedAdBreaks(breaks) {
    return this.#player === null ? false : this.#player.setServerGuidedAdBreaks?.(breaks) === true;
  }

  setClientSideAdBreaks(breaks) {
    return this.#player === null ? false : this.#player.setClientSideAdBreaks?.(breaks) === true;
  }

  reportClientSideAdBreak(id, time) {
    return this.#player === null ? false : this.#player.reportClientSideAdBreak?.(id, time) === true;
  }

  endClientSideAdBreak() {
    this.#player?.endClientSideAdBreak?.();
  }

  setAdTimeMapping(mapping) {
    return this.#player?.setAdTimeMapping?.(mapping) === true;
  }

  setTimedMetadataListener(listener) {
    this.#player?.setTimedMetadataListener?.(listener);
  }

  canSkipAdBreak() {
    return this.#player === null ? false : this.#player.canSkipAdBreak?.() === true;
  }

  skipAdBreak() {
    return this.#player === null ? false : this.#player.skipAdBreak?.() === true;
  }

  handFocusToAd(moveFocus, { requested = false } = {}) {
    const inside = this.#root.getRootNode().activeElement;
    if (inside !== null && this.adContainer.contains(inside)) {
      return moveFocus() === true;
    }
    const tv = this.#layout === "tv";
    const allowed = requested
      || (inside === null ? tv && this.#pageHasNoFocus() : tv || inside.matches(":focus-visible"));
    if (!allowed) {
      return false;
    }
    const previous = inside ?? (this.#pageHasNoFocus() ? this.#root : this.ownerDocument.activeElement);
    if (moveFocus() !== true) {
      return false;
    }
    this.#adFocusReturn = previous;
    return true;
  }

  returnFocusFromAd() {
    const target = this.#adFocusReturn;
    if (target === null) {
      return false;
    }
    this.#adFocusReturn = null;
    const inside = this.#root.getRootNode().activeElement;
    if (inside === null ? !this.#pageHasNoFocus() : !this.adContainer.contains(inside)) {
      return false;
    }
    target.focus({ preventScroll: true });
    if (target.getRootNode().activeElement !== target) {
      this.#root.focus({ preventScroll: true });
    }
    return true;
  }

  #pageHasNoFocus() {
    const active = this.ownerDocument.activeElement;
    return active === null || active === this.ownerDocument.body;
  }

  reportAdEvent(event) {
    this.#rememberAdEvent(event);
    const forwarded = this.#forwardAdEvent(this.#ui, event);
    this.#presentationController.updateAdBreak();
    this.#reportFullscreenAvailability();
    return forwarded;
  }

  setAdRestrictionListener(listener) {
    this.#player?.setAdRestrictionListener?.(listener);
  }

  get volume() {
    return this.#player === null ? 1 : this.#player.volume;
  }

  set volume(value) {
    if (this.#player !== null) {
      this.#player.volume = value;
    }
  }

  get cueMarkers() {
    return this.#cueMarkers;
  }

  set cueMarkers(value) {
    this.#cueMarkers = Array.isArray(value) ? value.filter((time) => Number.isFinite(time) && time >= 0) : [];
    this.#renderMarkers();
  }

  get statsExtras() {
    return this.#statsExtras;
  }

  set statsExtras(value) {
    this.#statsExtras = value !== null && typeof value === "object" ? { ...value } : {};
    this.#renderStats();
  }

  get labels() {
    return this.#labels;
  }

  set labels(value) {
    this.#configuredLabels = new Set(Object.keys(value ?? {}));
    this.#labels = { ...DEFAULT_LABELS, ...(value ?? {}) };
    this.#render();
    if (this.#root !== null) {
      this.#renderControls();
      this.#renderMenu();
    }
  }

  get statsVisible() {
    return this.#statsOn;
  }

  set statsVisible(value) {
    this.#statsOn = Boolean(value);
    this.#renderStats();
    this.#renderCentrePlay();
    this.#renderChrome();
  }

  play() {
    return this.#player === null ? Promise.reject(new DOMException("No player is attached", "InvalidStateError")) : this.#player.play();
  }

  pause() {
    this.#player?.pause();
  }

  attachPlayer(player) {
    if (player === this.#player) {
      return;
    }
    this.detachPlayer();
    if (player === null || player === undefined) {
      return;
    }
    this.#player = player;
    this.#collecting = false;
    this.#lastErrorCode = "";
    for (const type of FORWARDED_EVENTS) {
      const listener = (event) => {
        this.dispatchEvent(new CustomEvent(type, { detail: event.detail }));
        this.#onPlayerEvent(type, event);
      };
      player.addEventListener(type, listener);
      this.#listeners.push([type, listener]);
    }
    if (this.hasAttribute("autoplay")) {
      this.#applyFlag("autoplay", true);
    }
    if (this.hasAttribute("muted")) {
      this.#applyFlag("muted", true);
    }
    this.#createUi();
    this.#collectStatistics();
    this.#applySource();
    this.#render();
  }

  detachPlayer() {
    if (this.#player !== null) {
      for (const [type, listener] of this.#listeners) {
        this.#player.removeEventListener(type, listener);
      }
    }
    if (this.#collecting) {
      this.#setCollecting(false);
    }
    this.#statisticsPanel?.stop();
    this.#disposeUi();
    this.#adBreak = null;
    this.#adFocusReturn = null;
    this.#listeners = [];
    this.#player = null;
    this.#fault = null;
    this.#render();
  }

  #setIcon(node, token) {
    node.setAttribute("data-icon", token);
    const file = ICON_FILES[token];
    const drawing = file === undefined
      ? undefined
      : this.#sections.theme_icons?.icons?.[file.slice(0, -".svg".length)];
    if (drawing !== undefined) {
      if (this.#drawnIcons.get(node) !== drawing) {
        const picture = themeIcon(this.ownerDocument, drawing);
        if (picture !== null) {
          this.#drawnIcons.set(node, drawing);
          node.replaceChildren(picture);
        }
      }
      if (this.#drawnIcons.get(node) === drawing) {
        node.hidden = false;
        node.setAttribute("data-drawn", "");
        node.style.removeProperty("--lux-icon");
        return true;
      }
    }
    this.#drawnIcons.delete(node);
    node.removeAttribute("data-drawn");
    node.replaceChildren();
    if (file === undefined) {
      node.hidden = true;
      node.style.removeProperty("--lux-icon");
      return false;
    }
    node.hidden = false;
    node.style.setProperty("--lux-icon", `url("${iconUrl(token)}")`);
    return true;
  }

  #redrawIcons() {
    for (const node of this.#root.querySelectorAll("[data-icon]")) {
      const spinnerHidden = node === this.#parts.spinner && node.hidden;
      this.#setIcon(node, node.getAttribute("data-icon"));
      if (spinnerHidden) {
        node.hidden = true;
      }
    }
  }

  #adoptStyles() {
    this.#themeSheetCache.clear();
    this.#emptyThemeSheet = adoptedSheet(this.ownerDocument, ":host {}");
    this.#sizeSheet = adoptedSheet(this.ownerDocument, this.#sizeRule);
    this.#frame.shadowRoot.adoptedStyleSheets = [adoptedSheet(this.ownerDocument, DIALOG_STYLE)];
    this.shadowRoot.adoptedStyleSheets = [
      adoptedSheet(this.ownerDocument, withVolumeDefaults(STYLE.replaceAll(":focus-visible", FOCUS_VISIBLE))),
      this.#emptyThemeSheet, this.#sizeSheet,
    ];
  }

  #loadThemeFonts() {
    this.#themeFonts.load(this.ownerDocument, this.#sections.theme_fonts?.fonts);
    if (!this.#connected) {
      this.#themeFonts.suspend();
    }
    this.#applyThemeTokens();
  }

  #useThemeSheet(sheet) {
    const sheets = this.shadowRoot.adoptedStyleSheets;
    if (sheets[THEME_SHEET_SLOT] !== sheet) {
      sheets[THEME_SHEET_SLOT] = sheet;
    }
  }

  #cachedThemeSheet(declarations) {
    const cached = this.#themeSheetCache.get(declarations);
    if (cached !== undefined) {
      this.#themeSheetCache.delete(declarations);
      this.#themeSheetCache.set(declarations, cached);
      return cached;
    }
    const sheet = adoptedSheet(this.ownerDocument, `:host {${declarations}}`);
    if (this.#themeSheetCache.size === THEME_SHEET_CACHE_LIMIT) {
      this.#themeSheetCache.delete(this.#themeSheetCache.keys().next().value);
    }
    this.#themeSheetCache.set(declarations, sheet);
    return sheet;
  }

  #filledThemeSheet(properties) {
    const sheet = new this.ownerDocument.defaultView.CSSStyleSheet();
    sheet.insertRule(":host {}");
    const style = sheet.cssRules[0].style;
    for (const [name, value] of properties) {
      style.setProperty(name, value);
    }
    return sheet;
  }

  #applyThemeTokens() {
    const families = this.#themeFonts.families;
    const themed = !this.hasAttribute("page-tokens");
    const readInheritedFont = families.size > 0 && this.isConnected;
    if (!themed || readInheritedFont) {
      this.#useThemeSheet(this.#emptyThemeSheet);
    }
    this.#root.toggleAttribute("data-lux-fonts", themed && drawsThemeFont(this.#sections.theme_tokens?.tokens, families));
    this.#syncInheritedFontWatch();
    if (!themed) {
      return;
    }
    this.#inheritedFont = readInheritedFont
      ? this.ownerDocument.defaultView?.getComputedStyle(this).fontFamily ?? "" : "";
    const fontOptions = { families, inherited: this.#inheritedFont };
    const properties = tokenProperties(this.#sections.theme_tokens?.tokens, fontOptions);
    const declarations = themeDeclarations(properties);
    this.#useThemeSheet(declarations === null
      ? this.#filledThemeSheet(properties) : this.#cachedThemeSheet(declarations));
  }

  #syncInheritedFontWatch() {
    const view = this.ownerDocument.defaultView;
    const needed = this.#connected && this.#root.hasAttribute("data-lux-fonts")
      && view !== null && !view.CSS.supports("transition-behavior", "allow-discrete");
    if (!needed) {
      this.#stopInheritedFontWatch?.();
      this.#stopInheritedFontWatch = null;
    } else if (this.#stopInheritedFontWatch === null) {
      const update = () => {
        if (view.getComputedStyle(this).fontFamily !== this.#inheritedFont) {
          this.#applyThemeTokens();
        }
      };
      const mutations = new view.MutationObserver(update);
      for (let node = this; node !== null; node = node.assignedSlot ?? node.parentElement ?? node.getRootNode().host ?? null) {
        mutations.observe(node, { attributes: true });
      }
      const resize = new view.ResizeObserver(update);
      resize.observe(this.#inheritedFontProbe);
      this.#stopInheritedFontWatch = () => {
        mutations.disconnect();
        resize.disconnect();
      };
    }
  }

  #applySurfaces() {
    const surfaces = this.#sections.theme_surfaces?.surfaces ?? {};
    const disc = surfaces["replay-disc"];
    const kind = this.#themeLayout.active ? this.#sections.layout?.centre_play : undefined;
    const ownColour = disc?.kind === "solid" ? surfaceColor(disc) : null;
    const themed = kind === "disc" || kind === "glass" ? MINIMAL_DISC["--minimal-play-disc"] : null;
    const discColour = ownColour ?? themed;
    const { replayOverlay } = this.#parts;
    replayOverlay.toggleAttribute("data-disc", discColour !== null);
    const glassDisc = ownColour === null && kind === "glass";
    replayOverlay.toggleAttribute("data-glass", glassDisc);
    for (const [property, value] of Object.entries(CENTRE_GLASS)) {
      if (glassDisc) {
        replayOverlay.style.setProperty(property, value);
      } else {
        replayOverlay.style.removeProperty(property);
      }
    }
    if (discColour === null) {
      replayOverlay.style.removeProperty("--replay-disc-colour");
    } else {
      replayOverlay.style.setProperty("--replay-disc-colour", discColour);
    }

    const layout = this.#sections.layout;
    this.#root.removeAttribute("data-shade-covered");
    if (!this.#themeLayout.active || layout === undefined) {
      this.#glass.show([]);
      return;
    }
    const pageTokens = this.hasAttribute("page-tokens");
    const shadeCovered = layout.glass !== "awake" && layout.regions.some(({ region, surface }) => surface !== null
      && (region === "bottom" || region === "edge") && surfaces[surface]?.kind === "glass");
    this.#root.toggleAttribute("data-shade-covered", shadeCovered);
    const glass = [];
    for (const { region, surface } of layout.regions) {
      const node = this.#themeLayout.region(region);
      if (node === null) {
        continue;
      }
      const appearance = surface === null ? undefined : surfaces[surface];
      this.#decorateRegion(node, appearance?.decoration);
      const shaded = this.#root.hasAttribute("data-bottom-shade") && !shadeCovered
        && !this.#sections.modes?.ad.active
        && (region === "bottom" || region === "edge") && appearance?.kind === "scrim";
      let colour = shaded ? null : surfaceColor(appearance);
      if (colour !== null && pageTokens) {
        colour = "var(--lux-color-surface-scrim)";
      }
      if (colour === null) {
        node.style.removeProperty("background-color");
        node.style.removeProperty("--region-surface-colour");
      } else {
        node.style.setProperty("background-color", colour);
        node.style.setProperty("--region-surface-colour", colour);
      }
      const recipe = pageTokens ? null : glassRecipe(appearance, this.#sections.theme_surfaces?.filters);
      const tint = recipe === null ? undefined : appearance.tint ?? appearance.fallback;
      if (tint === undefined) {
        node.style.removeProperty("--volume-glass-colour");
      } else {
        node.style.setProperty("--volume-glass-colour", cssColor({ ...tint, alpha: 0.68 }));
      }
      if (recipe !== null) {
        glass.push({ node, recipe, fallback: colour });
      }
    }
    if (layout.centre_play === "glass") glass.push(this.#centrePlay.glass);
    this.#glass.show(glass);
  }

  #decorateRegion(region, name) {
    region.querySelector(":scope > .decoration")?.remove();
    region.removeAttribute("data-decorated");
    const drawing = name === undefined ? undefined : this.#sections.theme_icons?.decorations?.[name];
    const picture = themeIcon(this.ownerDocument, drawing);
    if (picture === null) {
      return;
    }
    picture.setAttribute("preserveAspectRatio", "none");
    picture.style.setProperty("height", `${drawing.view_box[3]}px`);
    region.setAttribute("data-decorated", "");
    region.prepend(element("div", { class: "decoration", "aria-hidden": "true" }, [picture]));
  }

  #createAnimator() {
    this.#themeStage = new ThemeStage({
      document: this.ownerDocument,
      root: this.#root,
      parts: this.#parts,
      controlIcon: (name) => this.#controlNodes.get(name)?.icon ?? null,
      region: (name) => this.#themeLayout.region(name),
      holds: () => [this.#parts.controls, ...this.#root.querySelectorAll(".region")],
      icon: (name) => this.#sections.theme_icons?.icons?.[name],
      decoration: (name) => this.#sections.theme_icons?.decorations?.[name],
      iconName: (token) => ICON_FILES[token]?.slice(0, -".svg".length),
    });
    this.#themeAnimator = new ThemeAnimator({
      view: this.ownerDocument.defaultView, stage: this.#themeStage, rect: this.#playerRect,
    });
  }

  #markThemeMotion() {
    const animations = this.#sections.theme_animations?.animations ?? {};
    const supported = typeof this.#root.animate === "function";
    this.#root.toggleAttribute("data-theme-show", supported && Object.hasOwn(animations, "controls.show"));
    this.#root.toggleAttribute("data-theme-hide", supported && Object.hasOwn(animations, "controls.hide"));
  }

  #syncErrorIcon() {
    const shown = !this.#parts.error.hidden && this.#sections.theme_icons?.icons?.error !== undefined;
    if (shown && this.#themeStage === null) {
      this.#createAnimator();
    }
    this.#themeStage?.showError(shown);
  }

  #applyAnimations() {
    if (this.#ui === null || !this.#connected || this.#sections.animation === undefined
      || typeof this.#root.animate !== "function") {
      return;
    }
    if (this.#themeAnimator === null) {
      this.#createAnimator();
    }
    try {
      this.#themeAnimator.update(this.#sections.animation, this.#sections.theme_animations?.animations,
        this.#sections.modes?.chrome_visible);
    } catch (error) {
      this.#reportUiError(error);
    }
  }

  #applyThemeLayout() {
    const layout = this.#sections.layout;
    const parts = this.#parts;
    const active = layout?.active === true;
    if (active) {
      if (!this.#themeLayout.active) {
        parts.progress.remove();
        parts.bar.remove();
      }
      this.#themeLayout.build(layout);
      parts.controls.setAttribute("data-themed", "");
    } else if (this.#themeLayout.active) {
      this.#themeLayout.reset();
      parts.controls.removeAttribute("data-themed");
      parts.bar.replaceChildren(parts.leading, parts.time, parts.spacer, parts.trailing);
      parts.controls.replaceChildren(parts.progress, parts.bar);
    }
    this.#timeText = null;
    this.#secondaryTimeText = null;
  }

  #watchEnvironment() {
    if (this.#environmentWatch !== null || !this.#connected) {
      return;
    }
    const queries = typeof globalThis.matchMedia === "function"
      ? [...CONTEXT_QUERIES, "(pointer: coarse)", "(any-pointer: fine)"].map((query) => globalThis.matchMedia(query))
      : [];
    for (const query of queries) {
      query.addEventListener("change", this.#environmentListener);
    }
    const observer = typeof globalThis.MutationObserver === "function"
      ? new globalThis.MutationObserver(this.#environmentListener)
      : null;
    for (const target of [this, this.ownerDocument.documentElement]) {
      observer?.observe(target, { attributes: true, attributeFilter: [...CONTEXT_ATTRIBUTES] });
    }
    this.#environmentWatch = { queries, observer };
  }

  #unwatchEnvironment() {
    const watch = this.#environmentWatch;
    if (watch === null) {
      return;
    }
    this.#environmentWatch = null;
    for (const query of watch.queries) {
      query.removeEventListener("change", this.#environmentListener);
    }
    watch.observer?.disconnect();
  }

  #contexts() {
    const root = this.ownerDocument.documentElement;
    const density = this.#layout === "mobile" || this.#root?.hasAttribute("data-touch-density")
      ? (this.#surfaceDeviceClass() === "phone" ? "phone" : "tablet")
      : null;
    return themeContexts({
      attribute: (name) => this.getAttribute(name) ?? root.getAttribute(name) ?? (name === "data-lux-density" ? density : null),
      matches: (query) => globalThis.matchMedia?.(query).matches === true,
      motion: motionContext(this.#setting("ui.motion.reduce")),
    });
  }

  #reportEnvironment() {
    const ui = this.#ui;
    if (ui === null) {
      return;
    }
    const matches = (query) => globalThis.matchMedia?.(query).matches === true;
    try {
      const contexts = this.#contexts();
      if (contexts.motion === "reduced") this.#menuMotion.stop();
      ui.reportContexts?.(contexts);
      ui.reportGamut?.(preferredGamut(matches, (property, value) => globalThis.CSS?.supports(property, value) === true));
    } catch (error) {
      this.#reportUiError(error);
    }
  }

  showControls() {
    this.#send("SHOW_CONTROLS");
  }

  #setting(key) {
    if (this.#player !== null && typeof this.#player.getSetting === "function") {
      try {
        const value = this.#player.getSetting(key);
        if (value !== undefined && value !== null) {
          return value;
        }
      } catch {
        return SETTING_DEFAULTS[key];
      }
    }
    return SETTING_DEFAULTS[key];
  }

  #locale() {
    return this.getAttribute("lang") ?? globalThis.navigator?.language ?? "en";
  }

  #text(key, args = {}) {
    try {
      return uiString(key, args, this.#locale());
    } catch {
      return key;
    }
  }

  #label(key, args = {}) {
    const override = LABEL_OVERRIDES[key];
    if (override !== undefined &&
        (this.#configuredLabels.has(override) || this.#labels[override] !== DEFAULT_LABELS[override])) {
      return this.#labels[override];
    }
    return this.#text(key, args);
  }

  #nodeLabel(node) {
    return this.#label(node.label_key, node.label_args ?? {});
  }

  #applyLanguage() {
    if (this.#root !== null) {
      this.#root.setAttribute("dir", uiDirection(this.#locale()));
    }
    if (this.#lastAnnouncement !== null) {
      const { region, key, args } = this.#lastAnnouncement;
      region.textContent = this.#text(key, args);
    }
  }

  #applySource() {
    if (this.#player === null) {
      return;
    }
    const attribute = this.getAttribute("src");
    if (attribute === null || attribute === "") {
      return;
    }
    const source = resolveSourceUrl(attribute, this.baseURI);
    if (this.#player.src !== source) {
      this.#player.src = source;
    }
  }

  #applyFlag(name, value) {
    if (this.#player !== null && this.#player[name] !== value) {
      this.#player[name] = value;
    }
  }

  #updatePoster() {
    const poster = this.getAttribute("poster");
    const image = this.#parts.poster;
    if (poster === null || poster === "") {
      image.removeAttribute("src");
      image.hidden = true;
    } else {
      image.src = poster;
      image.hidden = this.#posterHidden();
    }
  }

  #posterHidden() {
    const phase = this.#sections.modes?.phase;
    return this.poster === "" || (phase !== undefined && phase !== "idle" && phase !== "loading");
  }

  #resolveLayout() {
    const mode = this.#setting("ui.spatial_navigation");
    const matches = (query) => globalThis.matchMedia?.(query).matches === true;
    if (mode === "on") {
      return "tv";
    }
    if (matches("(pointer: coarse)") && !matches("(any-pointer: fine)")) {
      return "mobile";
    }
    if (mode !== "off" && matches("(any-pointer: none)")) {
      return "tv";
    }
    return "desktop";
  }

  #createUi() {
    if (this.#player === null || this.#ui !== null) {
      return;
    }
    const layout = this.#resolveLayout();
    const rtl = uiDirection(this.#locale()) === "rtl";
    let ui;
    try {
      ui = this.#uiFactory(this.#player, { layout, rtl, drawsThemeLayout: true });
    } catch (error) {
      this.#reportUiError(error);
      return;
    }
    this.#ui = ui;
    this.#inputKind = null;
    this.#reportedPresentationAvailability.clear();
    this.#layout = layout;
    this.#uiRtl = rtl;
    this.#sections = {};
    this.#hiddenSeekInsets = null;
    this.#announced = 0;
    this.#adVolumeFits = null;
    ui.addEventListener("frame", this.#frameListener);
    ui.addEventListener("effect", this.#effectListener);
    ui.addEventListener("fullscreenmodechange", this.#fullscreenModeListener);
    ui.addEventListener("fullscreensettingchange", this.#fullscreenSettingListener);
    this.#presentationController.attach();
    this.#observeLayout();
    this.#renderLayout();
    this.#createCaptionLayer();
    this.#restoreControls(ui);
    this.#restoreAdBreak(ui);
    this.#reportFullscreenAvailability();
    if (this.#nextVideo !== null) {
      this.#reportUpNext();
    }
    this.#watchEnvironment();
    this.#reportEnvironment();
    this.#applyFrame(ui.takeFrame());
  }

  #restoreControls(ui) {
    for (const [name, entry] of this.#customControls) {
      try {
        ui.registerControl(entry.control);
        if (Object.keys(entry.changes).length > 0) {
          ui.updateControl(name, entry.changes);
        }
      } catch (error) {
        this.#reportUiError(error);
      }
    }
  }

  #rememberAdEvent(event) {
    const type = event?.type;
    if (type === "adbreakstart" || type === "adstart") {
      this.#adBreak = { start: event, progress: null, skippable: null, pause: null };
    } else if (type === "adbreakend" || type === "alladscompleted") {
      this.#adBreak = null;
    } else if (this.#adBreak !== null) {
      if (type === "adprogress") {
        this.#adBreak.progress = event;
      } else if (type === "adskippablestatechange") {
        this.#adBreak.skippable = event;
      } else if (type === "adpause") {
        this.#adBreak.pause = event;
      } else if (type === "adresume") {
        this.#adBreak.pause = null;
      }
    }
  }

  #forwardAdEvent(ui, event) {
    if (ui === null || typeof ui.reportAdEvent !== "function") {
      return false;
    }
    try {
      ui.reportAdEvent(event);
      return true;
    } catch (error) {
      this.#reportUiError(error);
      return false;
    }
  }

  #restoreAdBreak(ui) {
    if (this.#adBreak === null) {
      return;
    }
    const { start, progress, skippable, pause } = this.#adBreak;
    for (const event of [start, progress, skippable, pause]) {
      if (event !== null) {
        this.#forwardAdEvent(ui, event);
      }
    }
  }

  #createCaptionLayer() {
    if (this.#player === null || this.#captionLayer !== null) {
      return;
    }
    let source;
    try {
      source = this.#captionsFactory(this.#player);
    } catch {
      return;
    }
    if (source === null || source === undefined) {
      return;
    }
    this.#captionLayer = new CaptionLayer(this.#parts.captions, {
      source, observeResize: false, occupiedRects: () => this.#captionObstacles(),
      rect: this.#playerRect,
      reduceMotion: () => this.#reducesMotion() || this.#pointer?.finger === true || this.#wheel?.finger === true
        || this.#themeAnimator?.captionDrop() != null,
      pictureRect: () => this.#captionPicture(),
    });
    this.#syncCaptions();
    this.#syncCaptionMirror();
  }

  #disposeCaptionLayer() {
    const layer = this.#captionLayer;
    if (layer === null) {
      return;
    }
    this.#captionLayer = null;
    this.#captionMirror?.dispose();
    this.#captionMirror = null;
    layer.dispose();
  }

  #setCaptionMirroring(enabled) {
    this.#mirrorWanted = enabled;
    this.#syncCaptionMirror();
  }

  #setNativeCaptionMirroring(enabled) {
    if (enabled === this.#nativeCaptionMirroring) {
      return;
    }
    try {
      this.#setCaptionMirroring(enabled);
      this.#nativeCaptionMirroring = enabled;
    } catch (error) {
      this.#mirrorWanted = false;
      this.#nativeCaptionMirroring = false;
      this.#captionMirror?.stop();
      this.#reportUiError(error);
    }
  }

  #syncCaptionMirror() {
    const layer = this.#captionLayer;
    if (!this.#mirrorWanted || layer === null) {
      this.#captionMirror?.stop();
      return;
    }
    if (this.#captionMirror === null) {
      this.#captionMirror = new CaptionMirror(this.#parts.video, {
        source: layer.source,
        label: this.#labels.captions,
      });
    }
    this.#captionMirror.start();
  }

  #syncCaptions() {
    const layer = this.#captionLayer;
    if (layer === null) {
      return;
    }
    const modes = this.#sections.modes;
    const suspended = modes !== undefined && modes.pip.suspended;
    const showing = this.#connected && !suspended && this.#textTracks().some(isShowing);
    layer.setShowing(showing);
  }

  #captionPicture() {
    const { captions, video, canvas } = this.#parts;
    const box = { x: 0, y: 0, width: captions.clientWidth, height: captions.clientHeight };
    const picture = video.videoWidth > 0 && video.videoHeight > 0 ? inlineVideoGeometry(video) : canvas.luxPicture;
    const fit = this.#root.getAttribute("data-fit") ?? "contain";
    if (!(picture?.width > 0 && picture?.height > 0) || fit === "stretch") return box;
    const ratios = [box.width / picture.width, box.height / picture.height];
    const scale = fit === "cover" ? Math.max(...ratios) : Math.min(...ratios);
    const width = picture.width * scale;
    const height = picture.height * scale;
    return { x: (box.width - width) / 2, y: (box.height - height) / 2, width, height };
  }

  #captionObstacles() {
    const parts = this.#parts;
    const space = this.#rotationSpace();
    const rect = this.#rectReader(space);
    const frame = rect(parts.captions);
    if (frame.width <= 0 || frame.height <= 0) return [];
    const sx = parts.captions.clientWidth / frame.width;
    const sy = parts.captions.clientHeight / frame.height;
    const rectangles = [];
    const view = this.ownerDocument.defaultView;
    const addBox = (box) => {
      if (box.width > 0 && box.height > 0) {
        rectangles.push({ x: (box.left - frame.left) * sx, y: (box.top - frame.top) * sy,
          width: box.width * sx, height: box.height * sy });
      }
    };
    const visible = (node) => {
      if (node.hidden) return false;
      if (node.checkVisibility) return node.checkVisibility({ checkOpacity: true, checkVisibilityCSS: true });
      if (view.getComputedStyle(node).visibility !== "visible") return false;
      for (let parent = node; parent; parent = parent.assignedSlot ?? parent.parentElement) {
        if (view.getComputedStyle(parent).opacity === "0") return false;
      }
      return true;
    };
    const publish = (node) => {
      if (visible(node)) addBox(rect(node));
    };
    for (const node of [parts.adBand, parts.spinner, parts.stats, parts.error, this.#notice.card, parts.rotateHint,
      ...(this.#menuMotion.leaving ? [] : [parts.menu])]) {
      publish(node);
    }
    if (this.#skipFeedback?.node) publish(this.#skipFeedback.node);
    if (!parts.scrubTime.hidden) {
      const clearance = captionClearance(rect(parts.scrubTime));
      if (clearance !== null) addBox(clearance);
    }
    const drop = this.#themeAnimator?.captionDrop();
    const placement = this.#captionPlacement(drop == null ? undefined : true);
    if (placement !== null) {
      const rest = drop == null ? placement.bottom : this.#captionPlacement(false).bottom;
      const bottom = placement.bottom + (rest - placement.bottom) * (drop ?? 0);
      rectangles.push({ x: 0, y: parts.captions.clientHeight - bottom,
        width: parts.captions.clientWidth, height: bottom });
    }
    const publishGroup = (group, selector) => {
      const bounds = { left: Infinity, top: Infinity, right: -Infinity, bottom: -Infinity };
      const include = (node) => {
        if (!visible(node)) return;
        const box = rect(node);
        if (box.width <= 0 || box.height <= 0) return;
        bounds.left = Math.min(bounds.left, box.left);
        bounds.top = Math.min(bounds.top, box.top);
        bounds.right = Math.max(bounds.right, box.right);
        bounds.bottom = Math.max(bounds.bottom, box.bottom);
      };
      const low = ["bottom", "edge"].includes(group.dataset.region);
      const shaded = this.#root.hasAttribute("data-bottom-shade") && low;
      if (drop != null && low) return;
      if (placement !== null && low) {
        selector = ".glass, .decoration svg, button .icon, .track, .volume:not([data-volume-popup]) .icon, .time";
      } else if (shaded || paintsSurface(view.getComputedStyle(group))) include(group);
      for (const node of group.querySelectorAll(selector)) include(node);
      const backdrop = group.querySelector(".region-backdrop");
      if (backdrop && paintsSurface(view.getComputedStyle(backdrop))) include(backdrop);
      addBox({ left: bounds.left, top: bounds.top, width: bounds.right - bounds.left,
        height: bounds.bottom - bounds.top });
    };
    if (!this.#themeLayout.active) {
      publishGroup(parts.controls, "button, .seekbar, .volume:not([data-volume-popup]), .time");
    } else {
      for (const region of this.#root.querySelectorAll(".region")) {
        publishGroup(region, ".glass, .decoration svg, button, .seekbar, .volume:not([data-volume-popup]), .time, .title");
      }
      publish(this.#centrePlay.icon);
    }
    const volume = this.#controlNodes.get("volume");
    if (volume?.input.hasAttribute("data-volume-open")) publish(volume.node);
    for (const node of this.#root.querySelectorAll(".seek-feedback > svg, .decoration-layer > svg")) publish(node);
    const publishOverlay = (node) => {
      const css = view.getComputedStyle(node);
      if (css.display === "none" || css.opacity === "0") return;
      const replaced = node.matches("img,svg,video,canvas,iframe,object,embed,input,select,textarea,meter,progress");
      const control = node.matches("button,a[href],summary,[role=button],[role=link]");
      if (replaced || control || paintsSurface(css)) {
        publish(node);
      } else if (css.visibility === "visible") {
        for (const child of node.childNodes) {
          if (child.nodeType !== 3 || !child.textContent.trim()) continue;
          const range = this.ownerDocument.createRange();
          range.selectNodeContents(child);
          for (const box of range.getClientRects()) addBox(space?.rect(box, node) ?? box);
        }
      }
      if (!replaced) {
        for (const child of node.children) publishOverlay(child);
      }
    };
    for (const node of parts.overlaySlot.assignedElements({ flatten: true })) publishOverlay(node);
    return rectangles;
  }

  #disposeUi() {
    this.#statisticsEntry?.dispose();
    this.#resetSlide();
    this.#rejectedPointerRelease = null;
    this.#surfaceTap = null;
    this.#releasedPointerType = "";
    const ui = this.#ui;
    if (ui === null) {
      return;
    }
    this.#ui = null;
    this.#syncSlideScroll();
    this.#mirrorWanted = false;
    this.#nativeCaptionMirroring = false;
    this.#unwatchEnvironment();
    this.#themeAnimator?.reset();
    this.#themeStage?.showError(false);
    delete this.#sections.animation;
    delete this.#sections.theme_animations;
    this.#markThemeMotion();
    this.#disposeCaptionLayer();
    ui.removeEventListener("frame", this.#frameListener);
    ui.removeEventListener("effect", this.#effectListener);
    ui.removeEventListener("fullscreenmodechange", this.#fullscreenModeListener);
    ui.removeEventListener("fullscreensettingchange", this.#fullscreenSettingListener);
    this.#presentationController.detach();
    this.#turnTransition?.cancel();
    this.#turnTransition = null;
    this.#layoutObserver?.disconnect();
    this.#layoutObserver = null;
    this.#captionsResized = false;
    if (this.#fitFrame !== null) {
      globalThis.cancelAnimationFrame?.(this.#fitFrame);
      this.#fitFrame = null;
    }
    if (this.#playheadFrame !== null) {
      globalThis.cancelAnimationFrame?.(this.#playheadFrame);
      this.#playheadFrame = null;
    }
    this.#pointer = null;
    this.#wheel = null;
    this.#hiddenFocus = null;
    this.#restoreHiddenFocus = false;
    try {
      ui.dispose();
    } catch {
      this.#sections = {};
    }
    this.#sections = {};
    this.#clearSize();
    for (const entry of this.#controlNodes.values()) {
      entry.node.remove();
    }
    this.#controlNodes.clear();
    this.#parts.replayOverlay.hidden = true;
    this.#resetVolumePopup();
    this.#applyThemeLayout();
    this.#applyProgressAppearance();
    this.#clearProgressPointer();
    this.#setSeekContact(null);
    this.#loadThemeFonts();
    this.#applySurfaces();
    this.#redrawIcons();
    this.#menuKey = "";
    this.#menuHighlight = -1;
    this.#menuMotion.stop();
    this.#menuWasOpen = false;
    this.#menuShown = null;
    this.#menuOpener = null;
    this.#pointerOverChrome = false;
    this.#root.removeAttribute("data-touch-input");
    this.#root.removeAttribute("data-touch-density");
    this.#root.removeAttribute("data-layout");
    this.#root.removeAttribute("data-phase");
    this.#root.removeAttribute("data-pip-suspended");
    this.#root.setAttribute("data-controls", "visible");
    this.#renderModes();
    this.#renderMenu();
  }

  #recreateUi() {
    this.#disposeUi();
    this.#createUi();
    this.#render();
  }

  #reportUiError(error) {
    this.dispatchEvent(new CustomEvent("uierror", { detail: { error } }));
  }

  #send(kind, options) {
    const ui = this.#ui;
    if (ui === null) {
      return;
    }
    try {
      ui.dispatch(kind, options);
    } catch (error) {
      this.#reportUiError(error);
    }
  }

  #sendKey(event) {
    const ui = this.#ui;
    if (ui === null) {
      return false;
    }
    this.#seekLanding = null;
    try {
      return ui.dispatchKey(event) === true;
    } catch (error) {
      this.#reportUiError(error);
      return false;
    }
  }

  #build() {
    const shadow = this.attachShadow({ mode: "open" });
    const video = element("video", { part: "video", playsinline: "", "webkit-playsinline": "", disablepictureinpicture: "" });
    video.playsInline = true;
    video.controls = false;
    const canvas = element("canvas", { part: "canvas", hidden: "" });
    const poster = element("img", { part: "poster", class: "poster", alt: "", hidden: "" });
    const shade = element("div", { part: "bottom-shade", class: "bottom-shade", "aria-hidden": "true" });
    const picture = element("div", { class: "picture" }, [video, canvas, poster]);
    this.#centrePlay = new CentrePlay({
      document: this.ownerDocument,
      setIcon: (node, token) => this.#setIcon(node, token),
      toggle: (event) => this.#toggleFromCentre(event),
    });
    const surface = element("div", { part: "surface", class: "surface" }, [picture, shade, this.#centrePlay.node]);
    const captions = element("div", { part: "captions", class: "captions" }, [element("slot", { name: "captions" })]);
    const overlaySlot = element("slot", { name: "overlay" });
    const overlay = element("div", { part: "overlay", class: "overlay" }, [overlaySlot]);
    const replayOverlay = element("div", { class: "replay-overlay", hidden: "" });
    const upNextImage = element("img", { alt: "", hidden: "" });
    const upNextArt = element("button", { class: "up-next-art", type: "button", tabindex: "-1", "aria-hidden": "true" },
      [upNextImage, upNextRing()]);
    const upNextLabel = element("p", { class: "up-next-label" });
    const upNextTitle = element("b", { class: "up-next-title", dir: "auto" });
    const upNextDuration = element("small", { class: "up-next-duration", dir: "ltr" });
    const upNextActions = element("div", { class: "up-next-actions" });
    const upNext = element("div", { part: "up-next", class: "up-next", role: "group", hidden: "" },
      [upNextArt, element("div", { class: "up-next-text" }, [upNextLabel, upNextTitle, upNextDuration]), upNextActions]);
    const liveEnded = element("p", { part: "live-ended", class: "live-ended", role: "status", hidden: "" });
    this.#setIcon(upNextArt.querySelector(".icon"), "icon.play");
    upNextArt.addEventListener("click", () => this.#send("PLAY_NEXT"));
    const spinnerIcon = element("div", { part: "spinner", class: "spinner", role: "status", hidden: "" });
    this.#loadingRing = new LoadingRing({ document: this.ownerDocument });
    const errorTitle = element("h3", { class: "error-title" });
    const errorMessage = element("div", { class: "error-message" });
    const errorSymbol = iconNode();
    errorSymbol.classList.add("error-symbol");
    const errorRetry = element("button", { class: "error-retry", type: "button", part: "error-retry", hidden: "" });
    const errorCode = element("button", { class: "error-code", type: "button", part: "error-code", dir: "ltr" });
    const errorCodeText = element("span", { class: "error-code", dir: "ltr", hidden: "" });
    const errorExit = element("button", { class: "error-exit", type: "button", part: "error-exit", hidden: "" }, [iconNode()]);
    const errorDetails = new ErrorDetails({
      element, moreIcon: iconNode(), backIcon: iconNode(), rect: this.#playerRect,
      toggle: () => this.#send("TOGGLE_ERROR_DETAILS"),
    });
    const errorActions = element("div", { class: "error-actions" }, [errorRetry, errorDetails.more]);
    const errorSummary = element("div", { class: "error-summary" }, [errorSymbol, errorTitle, errorMessage, errorActions]);
    const errorAside = element("div", { class: "error-aside" }, [errorDetails.panel, errorCode, errorCodeText]);
    const errorBody = element("div", { class: "error-body" }, [errorSummary, errorAside]);
    const error = element("div", { part: "error", class: "error", role: "alert", hidden: "" }, [errorBody, errorExit]);
    errorRetry.addEventListener("click", () => this.#retryPlayback());
    errorCode.addEventListener("click", () => this.#copyErrorCode());
    errorExit.addEventListener("click", () => {
      this.exitFullscreen().catch(() => this.#presentationController.sync(true));
    });
    this.#reconnecting = new ReconnectStatus({ element });
    this.#notice = new NoticeCard({
      element, icon: iconNode(), closeIcon: iconNode(), dismiss: () => this.#send("DISMISS_NOTICE"),
    });
    const adBand = element("div", { part: "ad-band", class: "ad-band", hidden: "" });
    const adContainer = element("div", { part: "ad-container", class: "ad-container" });
    const statsRows = element("div", { class: "stats-list" });
    const statsClose = element("button", { part: "button stats-close-button", type: "button", class: "stats-action close" });
    const statsCopy = element("button", { part: "button stats-copy-button", type: "button", class: "stats-action copy" });
    statsClose.append(iconNode());
    statsCopy.append(iconNode());
    const statsShade = element("div", { class: "stats-shade", hidden: "", "aria-hidden": "true" });
    const stats = element("div", { part: "stats", class: "stats", hidden: "", tabindex: "0", role: "group" }, [
      statsClose, statsCopy, statsRows,
    ]);

    const time = element("span", { part: "time", class: "time", dir: "ltr" });
    const timeSecondary = element("span", { part: "time time-secondary", class: "time", dir: "ltr" });

    const buffered = element("div", { class: "buffers" });
    const played = element("div", { part: "seekbar-played", class: "played" });
    const markers = element("div", { class: "markers" });
    const hover = element("div", { class: "seek-hover", "aria-hidden": "true" });
    const knob = element("div", { part: "seekbar-knob", class: "seek-knob", "aria-hidden": "true" });
    const track = element("div", { part: "seekbar-track", class: "track" }, [buffered, hover, played, markers]);
    const seek = element("input", {
      part: "seek", type: "range", min: "0", max: "1", step: "any", value: "0", "data-control": "seek_bar", tabindex: "0", disabled: "",
    });
    const scrubTime = element("span", { class: "scrub-time", dir: "ltr", "aria-hidden": "true", hidden: "" });
    const seekLine = element("div", { class: "seek-line" }, [track, knob]);
    const seekbar = element("div", { part: "seekbar", class: "seekbar" }, [seekLine, seek, scrubTime]);
    this.#adDots = new AdDots({ document: this.ownerDocument, seekbar });
    seekLine.after(this.#adDots.node);

    const adRemaining = element("span", { class: "ad-remaining", dir: "ltr", "aria-hidden": "true" });
    const adFill = element("div", { part: "ad-progress-fill", class: "ad-fill" });
    adFill.style.background = "var(--lux-color-seekbar-ad, #fff)";
    const adRail = element("div", { class: "ad-rail" }, [adFill]);
    adRail.style.background = "rgb(255 255 255 / .22)";
    const adBadge = element("span", { part: "ad-badge", class: "ad-badge", hidden: "" });
    const adStatus = element("span", { part: "ad-status", class: "ad-status" }, [adBadge]);
    const adProgress = element("div", { part: "ad-progress", class: "ad-progress", role: "progressbar", "aria-valuemin": "0" }, [
      adRemaining, adRail,
    ]);

    const progress = element("div", { class: "progress" });
    const leading = element("div", { class: "leading" });
    const trailing = element("div", { class: "trailing" });
    const spacer = element("span", { class: "spacer" });
    const bar = element("div", { part: "bar", class: "bar" }, [leading, time, spacer, trailing]);
    const controls = element("div", { part: "controls", class: "controls", role: "group", dir: "ltr" }, [progress, bar]);
    const menuList = element("ul", { role: "menu" });
    const menuClose = element("button", { class: "menu-close", type: "button", text: "×" });
    const menuOptions = element("ul", { role: "menu", class: "menu-options" });
    const menuScroll = element("div", { class: "menu-scroll" }, [menuClose, menuList]);
    const menu = element("div", { part: "menu", class: "menu", hidden: "" }, [menuScroll]);
    const politeLive = element("div", { class: "sr-only", role: "status", "aria-live": "polite" });
    const assertiveLive = element("div", { class: "sr-only", "aria-live": "assertive", "aria-atomic": "true" });

    const rotateHint = element("div", { part: "rotate-hint", class: "rotate-hint", role: "status", hidden: "" });
    const topRegions = element("div", { class: "region-host", dir: "ltr" });
    const centreRegions = element("div", { class: "region-host", dir: "ltr" });
    const minimalPlay = element("div", { class: "minimal-play" });
    const minimalFullscreen = element("div", { class: "minimal-fullscreen" });
    const minimalProgress = element("div", { class: "minimal-progress" });
    const minimalChrome = element("div", { class: "minimal-chrome" }, [minimalPlay, minimalFullscreen, minimalProgress]);
    const root = element("div", { id: "root", part: "root", class: "root", tabindex: "0", role: "group", "data-controls": "visible" }, [
      surface, captions, overlay, replayOverlay, liveEnded, upNext, this.#loadingRing.shadow, spinnerIcon, error, this.#notice.host, this.#reconnecting.node, adBand, statsShade, stats, rotateHint, topRegions, centreRegions, minimalChrome, controls, menu,
      adContainer, politeLive, assertiveLive,
    ]);
    const frame = element("div", { part: "frame", class: "frame" }, [root]);
    const dialog = element("dialog", { part: "frame" }, [element("slot", { name: "fullscreen" })]);
    frame.attachShadow({ mode: "open" }).append(element("slot"), dialog);
    shadow.append(frame);
    this.#root = root;
    for (const [name, value] of Object.entries(CONTROL_FOCUS)) {
      root.style.setProperty(`--control-focus-${name}`, value);
    }
    root.style.setProperty("--control-live-clock-separator-margin", `${LIVE_CLOCK_SEPARATOR_MARGIN}px`);
    this.#frame = frame;
    setPlayerWidthMetrics(root);
    this.#adoptStyles();
    this.#timeProbe = element("span", { class: "time-probe", "aria-hidden": "true" },
      [..."0123456789"].map((digit) => element("span", {}, [digit])));
    this.#inheritedFontProbe = element("span", { class: "inherited-probe", "aria-hidden": "true" }, ["mmmmmmmmlli0123456789"]);
    this.#inheritedFontProbe.addEventListener("transitionrun", (event) => {
      if (event.propertyName === "font-family" && this.#root.hasAttribute("data-lux-fonts")) {
        this.#applyThemeTokens();
      }
    });
    root.append(this.#timeProbe, this.#inheritedFontProbe);
    this.#parts = {
      dialog, surface, picture, video, canvas, poster, shade, captions, overlaySlot, replayOverlay, upNext, upNextImage, upNextLabel, upNextTitle, upNextDuration, upNextActions, liveEnded,
      spinner: spinnerIcon,
      error, errorBody: errorSummary, errorDetails, errorTitle, errorMessage, errorRetry, errorCode, errorCodeText, errorExit,
      adBadge, adBand, adContainer, adProgress, adRail, adRemaining, adFill, adStatus, statsShade, stats, statsRows, statsClose, statsCopy,
      rotateHint, buffered, played, markers, seek, seekbar, track, scrubTime, controls, menu, menuScroll, menuClose, menuList, menuOptions, politeLive,
      assertiveLive, bar, progress, leading, trailing, time, timeSecondary, spacer, topRegions, centreRegions,
      minimalChrome, minimalPlay, minimalFullscreen, minimalProgress,
    };
    this.#themeLayout = new ThemeLayout({
      element,
      hosts: { top: topRegions, centre: centreRegions, bottom: controls, edge: controls },
      fixed: { time, timeSecondary },
    });
    this.#setIcon(spinnerIcon, "icon.spinner");
    this.#setIcon(errorSymbol, "icon.error");
    this.#setIcon(this.#notice.card.firstChild, "icon.error");
    this.#setIcon(this.#notice.closeButton.firstChild, "icon.close");
    this.#setIcon(errorExit.firstChild, "icon.fullscreen_exit");
    this.#setIcon(errorDetails.more.lastChild, "icon.chevron");
    this.#setIcon(errorDetails.back.firstChild, "icon.back");

    root.addEventListener("pointerenter", (event) => {
      if (event.pointerType === "mouse" || event.pointerType === "pen") {
        root.removeAttribute("data-cursor-hidden");
        if (!root.hasAttribute("data-touch-input")) {
          this.#pointerOutsidePlayer = false;
          this.#send("POINTER_ENTERED_PLAYER");
        }
      }
      this.#updateProgressPointer(event);
    });
    root.addEventListener("pointerleave", (event) => {
      if (event.pointerType === "mouse" || event.pointerType === "pen") {
        root.removeAttribute("data-cursor-hidden");
        if (!root.hasAttribute("data-touch-input")) {
          this.#pointerOutsidePlayer = true;
          this.#send("POINTER_LEFT_PLAYER");
        }
      }
      this.#clearProgressPointer();
    });
    root.addEventListener("pointermove", (event) => {
      if (!root.hasPointerCapture(event.pointerId)) {
        this.#onPointerMove(event);
        this.#updateProgressPointer(event);
      }
    });
    for (const chrome of [controls, topRegions, centreRegions, minimalChrome]) {
      chrome.addEventListener("pointerenter", (event) => this.#onChromePointerBoundary(event, true), chrome !== controls);
      chrome.addEventListener("pointerleave", (event) => this.#onChromePointerBoundary(event, false), chrome !== controls);
    }
    root.addEventListener("keydown", (event) => this.#onKeyDown(event));
    root.addEventListener("keyup", (event) => this.#onKeyUp(event));
    root.addEventListener("focusin", (event) => this.#onFocusIn(event));
    root.addEventListener("focusout", (event) => {
      if (!root.contains(event.relatedTarget)) {
        this.#hiddenFocus = null;
        this.#restoreHiddenFocus = false;
      }
      if (this.#isVolumeControl(event.target) && !this.#isVolumeControl(event.relatedTarget)) {
        this.#syncVolumePopup(event.relatedTarget);
      }
    });
    root.addEventListener("pointerdown", (event) => {
      this.#finishWheel();
      if (this.#rejectedPointerRelease?.pointerId === event.pointerId) {
        this.#rejectedPointerRelease = null;
      }
      const volumeTouchPointerId = this.#volumeDrag?.type === "touch" ? this.#volumeDragPointer
        : this.#volumePress?.type === "touch" ? this.#volumePress.id : null;
      if ((event.pointerType === "touch" && volumeTouchPointerId !== null && volumeTouchPointerId !== event.pointerId)
        || (this.#pointer !== null && this.#pointer.id !== event.pointerId)) {
        event.preventDefault();
        event.stopPropagation();
        if (event.isTrusted) {
          root.setPointerCapture(event.pointerId);
        }
        return;
      }
      this.#releasedPointerType = "";
      this.#volumeSwallowClick = false;
      this.#volumeDropped = null;
      this.#mousePressFromTouch = event.pointerType === "mouse" && event.isPrimary && event.button === 0
        && this.#isFingerPress(event);
      const menuPress = this.#parts.menu.contains(event.target);
      if (!menuPress && ((event.pointerType === "touch" && event.isPrimary) || this.#mousePressFromTouch)) {
        this.#reportInput("touch");
        this.#cancelVolumeOpen();
        if (!event.target.closest?.('[data-control="play_pause"]')) {
          const wasTouch = root.hasAttribute("data-touch-input");
          root.setAttribute("data-touch-input", "");
          if (!wasTouch) this.#renderCentrePlay();
        }
        this.#pinPointer(false);
      }
      const volumeInput = this.#controlNodes.get("volume")?.input;
      if ((event.pointerType === "touch" || this.#mousePressFromTouch) && volumeInput?.hasAttribute("data-volume-open")
        && !this.#isVolumeControl(event.target)) {
        this.#cancelVolumeClose();
        this.#volumeHovered = false;
        this.#volumeTapped = false;
        const focused = this.shadowRoot.activeElement;
        if (this.#isVolumeControl(focused)) focused.blur();
        this.#syncVolumePopup(null);
        this.#surfaceTap = null;
        this.#volumeSwallowClick = true;
        event.preventDefault();
        event.stopPropagation();
        if (event.isTrusted) root.setPointerCapture(event.pointerId);
        return;
      }
      if (!this.#isVolumeControl(event.target)) {
        this.#volumeTapped = false;
        this.#syncVolumePopup();
      }
      if (!surface.contains(event.target)) {
        this.#surfaceTap = null;
      }
      if (this.#startsBesideSeekBar(event)) {
        event.preventDefault();
        event.stopPropagation();
        this.#surfaceTap = null;
        this.#onSeekPointerDown(event);
        this.#pointer.beside = true;
      }
    }, { capture: true });
    root.addEventListener("touchstart", (event) => {
      if (this.#pointer?.finger && event.cancelable) {
        event.preventDefault();
      }
    }, { passive: false });
    root.addEventListener("pointerup", (event) => {
      if (root.hasPointerCapture(event.pointerId)) {
        const { clientX: x, clientY: y } = this.#playerPoint(event);
        this.#rejectedPointerRelease = { pointerId: event.pointerId, x, y };
        return;
      }
      if (this.#pointer === null || this.#pointer.id === event.pointerId) {
        this.#releasedPointerType = this.#pointer?.finger || this.#mousePressFromTouch ? "touch" : event.pointerType;
        this.#mousePressFromTouch = false;
      }
      if (this.#strayedFromSeekBar(event)) {
        this.#onSeekPointerUp(event);
      }
    }, { capture: true });
    root.addEventListener("pointermove", (event) => {
      if (this.#strayedFromSeekBar(event)) {
        this.#onSeekPointerMove(event);
      }
    }, { capture: true });
    root.addEventListener("pointercancel", (event) => {
      if (this.#strayedFromSeekBar(event)) {
        this.#onSeekPointerCancel(event);
      }
    }, { capture: true });
    root.addEventListener("click", (event) => {
      if (event.detail === 0) {
        return;
      }
      const release = this.#rejectedPointerRelease;
      const { clientX, clientY } = this.#playerPoint(event);
      const rejected = release !== null && (event.pointerId === release.pointerId
        || ((!event.pointerId || event.pointerId < 0)
          && Math.abs(clientX - release.x) <= 1 && Math.abs(clientY - release.y) <= 1));
      this.#rejectedPointerRelease = null;
      if (this.#pointer !== null || rejected || this.#volumeSwallowClick) {
        if (!rejected || !this.#hasTouchDrag()) this.#volumeSwallowClick = false;
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, { capture: true });
    root.addEventListener("click", (event) => {
      if (event.detail > 0) {
        const type = this.#clickPointerType(event);
        const wasTouch = root.hasAttribute("data-touch-input");
        this.#usePointer(type);
        if (wasTouch && !root.hasAttribute("data-touch-input")) {
          this.#pinPointer(this.#isOverChrome(event.target));
        }
      }
      this.#releasedPointerType = "";
    });
    root.addEventListener("pointercancel", () => {
      if (this.#hasTouchDrag()) return;
      this.#surfaceTap = null;
      this.#releasedPointerType = "";
      this.#mousePressFromTouch = false;
      this.#volumeSwallowClick = false;
    });
    for (const label of [time, timeSecondary]) {
      label.addEventListener("click", () => {
        if (label.hasAttribute("role")) this.#send("CYCLE_TIME_MODE");
      });
      label.addEventListener("keydown", (event) => {
        if (!label.hasAttribute("role") || (event.key !== "Enter" && event.key !== " ")) return;
        event.preventDefault();
        event.stopPropagation();
        if (!event.repeat) this.#send("CYCLE_TIME_MODE");
      });
    }
    surface.addEventListener("click", (event) => this.#onSurfaceClick(event));
    surface.addEventListener("pointerdown", (event) => this.#onSurfacePointerDown(event));
    surface.addEventListener("pointermove", (event) => this.#onSlideMove(event));
    surface.addEventListener("pointerup", (event) => this.#onSurfacePointerUp(event));
    for (const type of ["pointercancel", "lostpointercapture"]) {
      surface.addEventListener(type, (event) => {
        if (this.#slideContact?.id === event.pointerId && (type === "pointercancel" || event.target === surface)) {
          this.#cancelSlide(event.timeStamp);
        }
      });
    }
    seekbar.addEventListener("pointerdown", (event) => this.#onSeekPointerDown(event));
    seekbar.addEventListener("pointermove", (event) => this.#onSeekPointerMove(event));
    seekbar.addEventListener("pointerup", (event) => this.#onSeekPointerUp(event));
    seekbar.addEventListener("pointercancel", (event) => this.#onSeekPointerCancel(event));
    seekbar.addEventListener("lostpointercapture", (event) => {
      if (event.target === seekbar) this.#onSeekPointerCancel(event);
    });
    root.addEventListener("wheel", (event) => {
      if (event.defaultPrevented) {
        event.stopPropagation();
        return;
      }
      if (this.#wheelOrigin.continues("picture") && !event.ctrlKey) {
        this.#wheelOrigin.use("picture");
        return;
      }
      if (this.#slideWheel !== null) {
        this.#onSlideWheel(event);
        if (event.defaultPrevented) {
          this.#wheelOrigin.use("slide");
          return;
        }
        if (this.#slideWheel?.rejected) return;
      }
      this.#onVolumeWheel(event);
      if (event.defaultPrevented) {
        event.stopPropagation();
        return;
      }
      if (this.#slideWheel === null) {
        this.#onSlideWheel(event);
        if (event.defaultPrevented) {
          this.#wheelOrigin.use("slide");
          return;
        }
        if (this.#slideWheel?.rejected) return;
      }
      this.#onSeekWheel(event);
      if (event.defaultPrevented) {
        event.stopPropagation();
        if (this.#wheel?.state !== "page" && this.#wheel !== null) {
          this.#wheelOrigin.use("seek");
        }
      } else if (!event.ctrlKey && this.#parts.surface.contains(event.composedPath()[0]) && this.#wheelIsFinger(event)) {
        this.#wheelOrigin.use("picture");
      }
    }, { passive: false });
    root.addEventListener("contextmenu", (event) => {
      if (root.hasAttribute("data-touch-input") || this.#cursorIsElsewhere(event)) {
        event.preventDefault();
      }
    });
    let ownsTouchSequence = false;
    const stopTouchEvents = (event) => {
      const touch = event.type.startsWith("touch") || event.pointerType === "touch";
      const held = this.#hasTouchDrag() || this.#slide !== null;
      if (!touch) {
        if (held && event.type === "pointermove") event.stopPropagation();
        return;
      }
      if (event.type === "pointerdown" && event.isPrimary) ownsTouchSequence = held;
      else ownsTouchSequence ||= held;
      const move = event.type === "touchmove" || event.type === "pointermove";
      if (ownsTouchSequence || (!move && this.#volumeSwallowClick)
        || (event.type === "touchmove" && event.defaultPrevented)) {
        if (event.type === "touchmove" && held && event.cancelable) event.preventDefault();
        event.stopPropagation();
      }
      if ((event.type === "touchend" || event.type === "touchcancel") && (event.touches?.length ?? 0) === 0) {
        ownsTouchSequence = false;
      }
    };
    for (const type of ["pointerdown", "pointermove", "pointerup", "pointercancel",
      "touchstart", "touchmove", "touchend", "touchcancel"]) {
      root.addEventListener(type, stopTouchEvents, type === "touchmove" ? { passive: false } : undefined);
    }
    seek.addEventListener("input", () => this.#send("SEEK_TO_FRACTION", { value: clamp(Number(seek.value), 0, 1) }));
    for (const event of ["loadedmetadata", "resize"]) {
      video.addEventListener(event, () => this.#reportFullscreenAvailability());
    }
    let inlineFocus = null;
    this.#presentationController = new PresentationController({
      host: this,
      dialog,
      setPseudoLayout: (active) => {
        if (active) {
          const pageFocus = this.getRootNode().activeElement;
          inlineFocus = shadow.activeElement ?? (this.contains(pageFocus) ? pageFocus : null);
          frame.removeAttribute("part");
          frame.setAttribute("exportparts", "frame");
          frame.setAttribute("data-fullscreen", "pseudo");
          root.slot = "fullscreen";
        } else {
          root.removeAttribute("slot");
          frame.removeAttribute("data-fullscreen");
          frame.removeAttribute("exportparts");
          frame.setAttribute("part", "frame");
          if (inlineFocus?.isConnected && (this.matches(":focus-within") || this.#pageHasNoFocus())) {
            inlineFocus.focus({ preventScroll: true });
          }
          inlineFocus = null;
        }
      },
      video,
      canvas,
      setTurned: (turned, animate) => this.#setFullscreenTurn(turned, animate),
      setting: (key) => this.#setting(key),
      adActive: () => this.#adBreak !== null || this.#sections.modes?.ad.active === true,
      videoVisible: () => !video.hidden,
      requestElement: (options) => this.#requestNativeFullscreen(options),
      report: (presentation) => this.#reportPresentation(presentation),
      reportError: (error) => this.#reportUiError(error),
      prepareNativeVideo: () => this.#setNativeCaptionMirroring(true),
      emit: (type, detail) => this.dispatchEvent(new CustomEvent(type, { detail })),
      intent: (kind) => this.#send(kind),
      phone: () => isPhone(),
      hint: (visible) => {
        const show = visible && error.hidden;
        rotateHint.hidden = !show;
        rotateHint.textContent = show ? this.#labels.rotateHint : "";
      },
    });
    this.#ambient = new AmbientFill({
      surface,
      video,
      picture: canvas,
      rect: this.#playerRect,
      setting: (key) => this.#setting(key),
      filters: () => this.#themeFilters(),
      effects: () => this.#videoEffects,
      playing: () => this.#sections.modes?.phase === "playing",
      droppedFrames: () => this.#droppedFrames(),
      fit: () => this.#root.getAttribute("data-fit") ?? "contain",
    });
    this.#glass = new GlassSurfaces({
      video,
      setting: (key) => this.#setting(key),
      highContrast: () => this.#contexts().contrast === "high",
    });
    applyCompactPlayerValues(root);
    applyStatisticsPanelValues(root);
    this.#statisticsPanel = new StatisticsPanel({
      document: this.ownerDocument, panel: stats, list: statsRows, rect: this.#playerRect, point: this.#playerPoint,
    });
    statsClose.addEventListener("click", () => this.#showStatistics(false));
    statsCopy.addEventListener("click", () => this.#copyStatistics());
    this.#statisticsEntry = new StatisticsEntry({
      root,
      point: this.#playerPoint,
      wheel: (event) => this.#playerWheel(event),
      host: {
        allowed: () => this.#ui !== null && this.#statisticsAllowed(),
        panelOpen: () => !this.#parts.stats.hidden,
        showPanel: (visible) => this.#showStatistics(visible),
        menuOpen: () => this.#sections.menu?.open === true,
        closeMenu: () => {
          if (this.#sections.menu?.open === true) {
            this.#send("OPEN_MENU");
          }
        },
        keepAwake: () => this.#send("POINTER_ACTIVITY"),
        rectReader: () => this.#rectReader(),
        controlsTop: (rect, origin) => this.#statisticsControlsTop(rect, origin),
        landed: (event) => this.#cursorIsElsewhere(event),
        icon: (node, token) => this.#setIcon(node, token),
        restoreFocus: (target) => this.#focusAfterStatistics(target),
        labels: (entered, total) => ({
          code: this.#text("statistics.code"),
          swipe: this.#text("statistics.swipe"),
          progress: this.#text("statistics.progress", { entered, total }),
        }),
      },
    });
    root.append(this.#statisticsEntry.element);
    menu.addEventListener("click", (event) => this.#onMenuClick(event));
    menu.addEventListener("scroll", () => this.#syncMenuFade(), true);
    this.#applyLanguage();
    this.#updatePoster();
    this.#renderChrome();
  }

  #onPlayerEvent(type, event) {
    this.#glass.refresh();
    if (type === "error" && this.#player?.faulted === true) {
      this.#fault = event.detail.error;
      this.#render();
      return;
    }
    if (type === "timeupdate" || type === "progress") {
      return;
    }
    if (type === "loadstart" || type === "emptied") {
      this.#surfaceTap = null;
      this.#releasedPointerType = "";
      this.#ambient.newLoad();
    }
    this.#renderChrome();
    this.#renderStats();
  }

  #droppedFrames() {
    try {
      return this.#player?.getStatistics?.().droppedFrames;
    } catch {
      return undefined;
    }
  }

  #themeFilters() {
    try {
      return this.#ui?.section("theme_surfaces").filters;
    } catch {
      return undefined;
    }
  }

  #applyFrame(frame) {
    const ui = this.#ui;
    if (ui === null || frame === null || frame === undefined) {
      return;
    }
    const dirty = new Set();
    for (const [name, index] of SECTION_INDICES) {
      if (((frame.changed >> index) & 1) === 1) {
        this.#sections[name] = ui.section(name);
        dirty.add(name);
      }
    }
    this.#applySections(dirty);
  }

  #applySections(dirty) {
    if (dirty.size === 0) {
      return;
    }
    if (dirty.has("theme_animations")) {
      this.#themeAnimator?.stop();
      this.#menuMotion.stop();
    }
    const tabbingFromMenu = this.#parts.menu.inert && !this.#menuMotion.leaving;
    if (dirty.has("size")) {
      this.#applySize();
    }
    if (dirty.has("theme_fonts")) {
      this.#loadThemeFonts();
    } else if (dirty.has("theme_tokens")) {
      this.#applyThemeTokens();
    }
    if (dirty.has("theme_icons")) {
      this.#redrawIcons();
    }
    const focused = this.#root.getRootNode().activeElement;
    if (dirty.has("theme_animations")) {
      this.#markThemeMotion();
      if (!dirty.has("modes")) {
        this.#syncThemeStyle();
        this.#renderReconnecting(this.#sections.modes);
      }
    }
    if (dirty.has("theme_animations") || dirty.has("theme_icons")) {
      this.#syncErrorIcon();
    }
    if (dirty.has("layout")) {
      this.#applyThemeLayout();
    }
    const progressChanged = dirty.has("progress") || dirty.has("theme_tokens");
    const previousShade = this.#root.hasAttribute("data-bottom-shade");
    if (progressChanged) {
      this.#applyProgressAppearance();
    }
    const adChanged = dirty.has("modes")
      && this.#root.hasAttribute("data-ad") !== (this.#sections.modes?.ad.active === true);
    if (dirty.has("layout") || dirty.has("theme_surfaces") || dirty.has("theme_icons")
        || (this.#root.hasAttribute("data-bottom-shade") && adChanged)
        || previousShade !== this.#root.hasAttribute("data-bottom-shade")) {
      this.#applySurfaces();
    }
    if (dirty.has("modes")) {
      this.#applyMotion();
      this.#renderModes();
    } else if (dirty.has("theme_animations")) {
      this.#syncThemeStyle();
    }
    if (dirty.has("progress")) {
      this.#controlNodes.get("volume")?.node.setAttribute("data-volume-knob", this.#sections.progress?.knob ?? "awake");
    }
    if (dirty.has("controls") || dirty.has("layout") || adChanged) {
      this.#renderControls();
    }
    if (dirty.has("layout") && this.#chromeVisible() && focused !== null && focused !== undefined && focused.isConnected
      && focused !== this.#root.getRootNode().activeElement) {
      focused.focus({ preventScroll: true });
    }
    if (dirty.has("seek_bar") || dirty.has("controls") || dirty.has("modes") || dirty.has("layout")
      || dirty.has("progress")) {
      this.#renderSeek();
    }
    if (["menu", "controls", "modes", "theme_animations"].some((name) => dirty.has(name))) {
      this.#renderMenu();
    }
    if (dirty.has("layout") || dirty.has("controls") || dirty.has("modes") || dirty.has("theme_tokens")) {
      this.#fitThemeLayout();
    }
    if (dirty.has("menu") || dirty.has("controls") || dirty.has("modes")) {
      this.#syncCaptions();
    }
    if (!tabbingFromMenu && (dirty.has("focus") || dirty.has("menu") || dirty.has("controls"))) {
      this.#applyFocus();
    }
    this.#restoreFocusOnWake();
    if (dirty.has("announcements")) {
      this.#renderAnnouncements();
    }
    if (dirty.has("menu") || dirty.has("seek_bar")) {
      this.#renderEnding();
    }
    if (dirty.has("theme_surfaces")) {
      this.#ambient.refresh();
    }
    this.#renderStats();
    this.#renderCentrePlay();
    this.#syncPlayheadLoop();
    this.#glass.refresh();
    if (["animation", "theme_animations", "theme_icons", "layout", "controls", "modes"].some((name) => dirty.has(name))) {
      this.#applyAnimations();
    }
  }

  #applySize() {
    const size = this.#sections.size;
    if (!size.active) {
      this.#sizeSuspended = true;
      return;
    }
    const ratio = `${size.aspect_ratio.width} / ${size.aspect_ratio.height}`;
    const animate = this.#sizeRatio !== null && !this.#sizeSuspended && !this.#reducesMotion();
    this.#sizeSuspended = false;
    if (ratio === this.#sizeRatio) {
      return;
    }
    this.#sizeRatio = ratio;
    this.#sizeRule = `:host { aspect-ratio: ${ratio}; transition: ${animate ? SIZE_TRANSITION : "none"}; contain: layout style; clip-path: inset(0); }`;
    this.#sizeSheet.replaceSync(this.#sizeRule);
    this.#frame.setAttribute("data-sized", "");
    this.#root.setAttribute("data-sized", "");
  }

  #clearSize() {
    this.#sizeRatio = null;
    this.#sizeSuspended = false;
    this.#sizeRule = "";
    this.#sizeSheet.replaceSync("");
    this.#frame.removeAttribute("data-sized");
    this.#root.removeAttribute("data-sized");
  }

  #reducesMotion() {
    const context = motionContext(this.#setting("ui.motion.reduce"));
    if (context !== null) {
      return context === "reduced";
    }
    return globalThis.matchMedia?.("(prefers-reduced-motion: reduce)").matches === true;
  }

  #renderModes() {
    this.#presentationController.updateAdBreak();
    this.#reportFullscreenAvailability();
    const parts = this.#parts;
    const modes = this.#sections.modes;
    for (const key of COMPACT_SETTINGS) {
      this.#root.toggleAttribute(`data-compact-${key.replaceAll("_", "-")}`, this.#setting(`ui.compact.${key}`) === true);
    }
    this.#root.style.setProperty("--compact-reconnect-row-bottom",
      `${this.#setting("ui.compact.reconnect_bar_bottom_px")}px`);
    this.#root.dataset.focusStyle = this.#setting("ui.focus.style");
    this.#root.toggleAttribute("data-tv-waiting", modes?.chrome_waiting_for_tv_input === true);
    if (modes === undefined || this.#fault !== null) {
      this.#syncThemeStyle();
      parts.spinner.hidden = true;
      parts.adBand.hidden = true;
      this.#renderFailure(this.#fault === null ? null : { code: this.#fault.luxCode });
      this.#renderNotice(null);
      this.#updatePoster();
      this.#ambient.setRequested(false);
      return;
    }
    for (const chrome of [parts.controls, parts.topRegions, parts.centreRegions, parts.minimalChrome]) {
      chrome.dir = modes.control_bar_rtl ? "rtl" : "ltr";
    }
    const suspended = modes.pip.suspended;
    const visible = modes.chrome_visible && !suspended;
    if (!visible && this.#chromeVisible()) {
      this.#root.setAttribute("data-cursor-hidden", "");
      const active = this.#root.getRootNode().activeElement;
      if ([parts.controls, parts.topRegions, parts.centreRegions, parts.minimalChrome]
        .some((chrome) => chrome.contains(active))) {
        const bounds = this.#playerRect(active);
        const saved = { node: active, name: active.getAttribute("data-control"),
          x: bounds.left + bounds.width / 2, y: bounds.top + bounds.height / 2 };
        this.#root.focus({ preventScroll: true });
        if (this.#root.getRootNode().activeElement === this.#root) {
          this.#hiddenFocus = saved;
        }
      }
      const track = this.#playerRect(parts.track);
      const root = this.#playerRect(this.#root);
      this.#hiddenSeekInsets = track.width > 0 ? {
        left: track.left - root.left,
        right: root.right - track.right,
        top: root.bottom - track.top,
        bottom: root.bottom - track.bottom,
      } : null;
    }
    this.#root.setAttribute("data-controls", visible ? "visible" : "hidden");
    if (!visible) this.#showSeekPreview(false);
    this.#root.setAttribute("data-phase", modes.phase);
    this.#renderEnding();
    this.#renderLayout();
    this.#root.setAttribute("data-presentation", modes.presentation);
    this.#root.setAttribute("data-fit", modes.video_fit ?? "contain");
    const fill = videoFillCss(modes.video_fill_color);
    if (fill === null) this.#root.style.removeProperty("--lux-video-fill");
    else this.#root.style.setProperty("--lux-video-fill", fill);
    this.#root.toggleAttribute("data-pip-suspended", suspended);
    this.#syncSlideScroll();
    if (modes.ad.active) {
      this.#root.setAttribute("data-ad", modes.ad.owner);
    } else {
      this.#root.removeAttribute("data-ad");
    }
    this.#presentationController.refreshOrientation();
    this.#syncVolumePopup();
    this.#syncAdInset();
    parts.spinner.hidden = !modes.spinner;
    parts.spinner.setAttribute("aria-busy", String(modes.spinner));
    this.#renderLoadingRing(modes);
    this.#syncThemeStyle();
    this.#renderFailure(modes.ad.active ? null : modes.error);
    this.#renderNotice(modes);
    this.#renderReconnecting(modes);
    this.#renderAdBand(modes.ad);
    this.#updatePoster();
    this.#ambient.setRequested(this.#connected && modes.video_fill_mode === "ambient");
  }

  #renderLayout() {
    const layout = this.#sections.modes?.layout ?? this.#layout;
    const touch = this.#root.hasAttribute("data-touch-density");
    const previous = this.#root.dataset.layout;
    this.#root.setAttribute("data-layout", touch && layout === "desktop" ? "mobile" : layout);
    if (layout === "tv" && previous !== "tv") this.#root.setAttribute("data-keyboard-focus", "");
  }

  #renderLoadingRing(modes) {
    const placement = this.#ringPlacement;
    this.#loadingRing.render({ placement, spinning: modes?.spinner === true, disc: placement?.disc > 0 });
  }

  #placeLoadingRing() {
    const layout = this.#sections.layout;
    const kind = this.#themeLayout.active ? layout?.centre_play : undefined;
    const root = this.#root;
    let placement = null;
    if (kind !== undefined && kind !== "none") {
      const range = this.#seekWindow();
      placement = loadingRingPlacement(kind, {
        width: root.clientWidth,
        tv: root.dataset.layout === "tv",
        upright: root.hasAttribute("data-upright"),
        edge: layout.regions.some(({ region }) => region === "edge"),
        compactMessages: root.hasAttribute("data-compact-player") && root.hasAttribute("data-compact-messages"),
        tallBar: tallRingBar({
          glass: layout.glass,
          rows: layout.regions.find(({ region }) => region === "bottom")?.rows.length ?? 0,
          live: range === null ? "none" : liveKind({ live: range.bar.live, start: range.start, end: range.end }),
        }),
      });
    }
    this.#ringPlacement = placement;
    this.#loadingRing.place(root, placement);
    this.#renderLoadingRing(this.#sections.modes);
    return placement !== null;
  }

  #applySpinnerSize() {
    if (this.#placeLoadingRing()) {
      this.#parts.spinner.style.removeProperty("--spinner-size");
      return;
    }
    const size = this.#themeLayout.active ? this.#sections.layout?.spinner_size_px ?? 0 : 0;
    const { spinner } = this.#parts;
    if (size === 0) {
      spinner.style.removeProperty("--spinner-size");
      return;
    }
    const tv = this.#root.dataset.layout === "tv";
    const { clientWidth: width, clientHeight: height } = this.#root;
    spinner.style.setProperty("--spinner-size", `${spinnerSize(size, { width, height, tv })}px`);
  }

  #captionPlacement(shown = this.controls && this.#chromeVisible()) {
    const layout = this.#themeLayout;
    const { spacing, glass, regions } = this.#sections.layout ?? {};
    if (!layout.active || !(spacing?.captions_px > 0) || this.#sections.modes?.ad.active) return null;
    const root = this.#root;
    const range = this.#seekWindow();
    return captionPlacement(spacing.captions_px, {
      width: root.clientWidth, height: this.#visibleHeight(),
      touch: root.dataset.layout === "mobile", tv: root.dataset.layout === "tv",
      edge: layout.region("bottom") !== null && layout.region("edge") !== null,
      rows: regions.find(({ region }) => region === "bottom")?.rows.length ?? 0,
      glass, live: range === null ? "none" : liveKind({ live: range.bar.live, start: range.start, end: range.end }),
      shown,
    });
  }

  #syncUpNextClearance() {
    const card = this.#captionPlacement()?.card;
    if (card === undefined) {
      this.#root.style.removeProperty("--up-next-clearance");
    } else {
      this.#root.style.setProperty("--up-next-clearance", `${card}px`);
    }
  }

  #applyCaptionSize() {
    const { captions } = this.#parts;
    const token = "--lux-player-captions-font_size";
    const limit = this.#captionPlacement()?.text ?? null;
    const size = limit === null ? "" : getComputedStyle(this.#root).getPropertyValue(token).trim();
    const wanted = size === "" ? "" : `min(${size}, ${limit}px)`;
    if (captions.style.getPropertyValue(token) === wanted) return;
    if (wanted === "") {
      captions.style.removeProperty(token);
    } else {
      captions.style.setProperty(token, wanted);
    }
    this.#captionsResized = true;
  }

  #applyControlSpacing() {
    const root = this.#root;
    const { spacing, shadows, glass } = this.#sections.layout ?? {};
    const spaced = this.#themeLayout.active && spacing !== undefined;
    root.toggleAttribute("data-control-spacing", spaced);
    root.toggleAttribute("data-inline-bar", this.#sections.layout?.name === "inline");
    const layout = root.dataset.layout;
    const edge = this.#themeLayout.region("bottom") !== null && this.#themeLayout.region("edge") !== null;
    const touchEdge = spaced && edge && layout === "mobile";
    root.toggleAttribute("data-touch-edge", touchEdge);
    if (this.#syncUpright()) {
      this.#renderMenu();
      this.#paintSeek();
    }
    const shadowed = this.#themeLayout.active && shadows === true && this.#contexts().contrast !== "high";
    root.toggleAttribute("data-control-shadows", shadowed);
    if (shadowed) {
      for (const [property, value] of Object.entries(CONTROL_SHADOWS)) {
        root.style.setProperty(property, value);
      }
    }
    const inset = spaced && glass !== undefined;
    if (inset) {
      root.dataset.controlGlass = glass;
      for (const [property, value] of Object.entries(CONTROL_GLASS)) {
        root.style.setProperty(property, value);
      }
    } else {
      root.removeAttribute("data-control-glass");
    }
    if (!spaced) {
      return;
    }
    const width = root.clientWidth;
    const height = this.#visibleHeight();
    const sizes = controlSpacing(spacing, {
      width, height, touch: layout === "mobile", tv: layout === "tv",
      target: Number.parseFloat(getComputedStyle(root).getPropertyValue("--lux-target-minimum")) || 0,
      edge,
      glass,
    });
    for (const [name, value] of Object.entries(sizes.glass ?? {})) {
      root.style.setProperty(`--control-glass-${name}`, `${value}px`);
    }
    for (const [name, value] of [["box", sizes.box], ["gap", sizes.gap], ["button-gap", sizes.buttonGap], ["mute-gap", sizes.muteGap],
      ["row-gap", sizes.rowGap], ["side", sizes.side], ["bottom", sizes.bottom], ["glass-top", sizes.glassTop],
      ["button-reach", sizes.buttonAbove], ["button-across", sizes.buttonAcross],
      ["button-below", sizes.buttonBelow], ["row-reach", sizes.rowReach], ["seek-reach", sizes.seekReach],
      ["edge-inset", sizes.edgeInset], ["separator-margin", sizes.separatorMargin]]) {
      root.style.setProperty(`--control-${name}`, `${value}px`);
    }
    if (layout === "tv") {
      for (const [name, value] of Object.entries(TV_LIVE_BADGE)) {
        root.style.setProperty(`--tv-live-badge-${name}`, value);
      }
      root.style.setProperty("--live-clock-limit", tvLiveClockLimit(width));
    }
    for (const [name, value] of Object.entries(SEEK_AREA)) {
      root.style.setProperty(`--seek-area-${name}`, `${value}px`);
    }
    if (touchEdge) {
      for (const [control, reach] of Object.entries(EDGE_TOUCH_REACH)) {
        for (const [side, value] of Object.entries(reach)) {
          root.style.setProperty(`--control-${control}-${side}`, `${value}px`);
        }
      }
    }
    if (sizes.text === null) {
      root.style.removeProperty("--control-text");
    } else {
      root.style.setProperty("--control-text", `min(var(--lux-typography-font_size-body), ${sizes.text}px)`);
    }
  }

  #fitThemeLayout() {
    this.#applySpinnerSize();
    this.#applyControlSpacing();
    this.#syncAdBar();
    this.#applyCaptionSize();
    this.#syncUpNextClearance();
    if (this.#themeLayout.active) {
      const focused = this.#root.getRootNode().activeElement;
      this.#themeLayout.fit(this.#root, this.#parts.controls, () => this.#visibleHeight());
      if (focused !== null && focused !== undefined && focused.isConnected && focused !== this.#root.getRootNode().activeElement) {
        focused.focus({ preventScroll: true });
      }
    }
    this.#renderCentrePlay();
    this.#syncStatisticsBar();
    this.#syncVolumePopup();
    this.#statisticsEntry?.place();
  }

  #visibleHeight() {
    const clipped = this.#frame.hasAttribute("data-sized") && !this.#frame.hasAttribute("data-fullscreen");
    return clipped ? Math.min(this.#root.clientHeight, this.clientHeight) : this.#root.clientHeight;
  }

  #syncUpright() {
    const root = this.#root;
    const width = root.clientWidth;
    const upright = root.hasAttribute("data-control-spacing") && root.dataset.layout !== "tv"
      && width >= playerWidthThresholds.minimal && this.#visibleHeight() > width;
    if (root.hasAttribute("data-upright") === upright) {
      return false;
    }
    root.toggleAttribute("data-upright", upright);
    this.#markProgressNear(false);
    return true;
  }

  #hidesTotalTime() {
    if (!this.#root.hasAttribute("data-upright")) {
      return this.#root.hasAttribute("data-width-small");
    }
    const layout = this.#themeLayout;
    const split = !layout.combinedTime && this.#sections.progress?.time_mode?.startsWith("split");
    const bottom = this.#sections.layout?.regions.find(({ region }) => region === "bottom");
    return !split && layout.region("edge") === null && bottom?.rows.length === 1;
  }

  #applyPlayerWidth(width) {
    const root = this.#root;
    const active = root.getRootNode().activeElement;
    const wasMinimal = root.hasAttribute("data-width-minimal");
    let resized = false;
    if (width > 0 && width < playerWidthThresholds.narrow) {
      const height = `${width * 9 / 16}px`;
      resized = root.style.getPropertyValue("--narrow-player-height") !== height;
      root.style.setProperty("--narrow-player-height", height);
    }
    let changed = false;
    for (const [name, threshold] of Object.entries(playerWidthThresholds)) {
      const attribute = `data-width-${name}`;
      const applies = width > 0 && width < threshold;
      changed ||= root.hasAttribute(attribute) !== applies;
      root.toggleAttribute(attribute, applies);
    }
    changed = this.#syncUpright() || changed;
    const compact = width >= playerWidthThresholds.minimal && width < playerWidthThresholds.narrow
      && this.#visibleHeight() <= width;
    changed = root.hasAttribute("data-compact-player") !== compact || changed;
    root.toggleAttribute("data-compact-player", compact);
    this.#syncEndingLine();
    this.#syncThemeStyle();
    if (!changed) {
      if (this.#menuWasOpen) {
        this.#applyMenuStyle();
      }
      return resized;
    }
    if (!wasMinimal && root.hasAttribute("data-width-minimal")) {
      this.#cancelSeek();
      this.#cancelWheel();
    }
    this.#renderControls();
    if (this.#sections.modes?.ad.active) {
      this.#renderAdBand(this.#sections.modes.ad);
      this.#syncAdInset();
    }
    this.#renderMenu();
    this.#renderStats();
    this.#paintSeek();
    if (active !== null && this.#root.contains(active) && !this.#menuContainsFocus() && this.#hiddenFocus === null) {
      const destination = this.#visibleControl(active) ? active : this.#compactFocusTarget();
      destination.focus({ preventScroll: true });
    }
    return true;
  }

  #observePlayerAgain() {
    const observer = this.#layoutObserver;
    observer.unobserve(this);
    observer.unobserve(this.#root);
    globalThis.requestAnimationFrame(() => {
      if (this.#layoutObserver === observer) {
        observer.observe(this);
        observer.observe(this.#root);
      }
    });
  }

  #visibleControl(node) {
    return node?.isConnected && !node.disabled
      && node.checkVisibility?.({ visibilityProperty: true }) !== false
      && node.getClientRects().length > 0;
  }

  #compactFocusTarget() {
    for (const name of ["settings", "replay_centre", "play_pause", "fullscreen"]) {
      const node = this.#controlNodes.get(name)?.node;
      if (this.#visibleControl(node)) {
        return node;
      }
    }
    return this.#root;
  }

  #observeLayout() {
    if (typeof globalThis.ResizeObserver !== "function") {
      return;
    }
    this.#layoutObserver?.disconnect();
    this.#layoutObserver = new globalThis.ResizeObserver((entries) => {
      const player = entries.find(({ target }) => target === this.#root);
      if (player !== undefined && this.#applyPlayerWidth(player.contentRect.width)) {
        this.#observePlayerAgain();
      }
      this.#syncMenuScroll();
      this.#syncMenuFade();
      this.#captionsResized ||= entries.some(({ target }) => target === this.#parts.captions);
      if (this.#adBar !== null) {
        this.#fitThemeLayout();
        this.#syncAdInset();
      }
      this.#scheduleFit();
    });
    this.#fitFrame = globalThis.requestAnimationFrame(() => {
      this.#fitFrame = null;
      for (const node of [this, this.#root, this.#parts.controls, this.#parts.captions, this.#parts.time,
        this.#parts.timeSecondary]) {
        this.#layoutObserver.observe(node);
      }
    });
  }

  #scheduleFit() {
    if (this.#fitFrame !== null || typeof globalThis.requestAnimationFrame !== "function") {
      return;
    }
    this.#fitFrame = globalThis.requestAnimationFrame(() => {
      this.#fitFrame = null;
      this.#fitThemeLayout();
      this.#syncAdInset();
      this.#syncCaptions();
      if (this.#captionsResized) {
        this.#captionsResized = false;
        this.#captionLayer?.relayout();
      }
    });
  }

  #syncAdInset() {
    const root = this.#root;
    if (!root.hasAttribute("data-ad")) {
      root.style.removeProperty("--lux-ad-controls-inset");
      return;
    }
    const bounds = elementRect(root);
    const space = this.#rotationSpace(bounds);
    const player = space?.rect(bounds, root) ?? bounds;
    const controls = this.#rectReader(space)(this.#parts.controls);
    const distance = player.bottom - controls.top - (space === null ? 0 : .0001);
    const inset = controls.height > 0 ? Math.max(0, Math.ceil(distance)) : 0;
    root.style.setProperty("--lux-ad-controls-inset", `${inset}px`);
    if (this.#adBar !== null) {
      root.style.setProperty("--ad-bar-spare", `${Math.max(0, this.#adBar.band - inset)}px`);
    }
  }

  orderActionPair(main, quiet) {
    const parent = main.parentElement;
    if (parent === null || parent !== quiet.parentElement) return;
    const mainFirst = this.#setting("ui.controls.main_action") === "start";
    parent.setAttribute("data-action-pair", "");
    main.setAttribute("data-main-action", "");
    quiet.removeAttribute("data-main-action");
    main.style.order = mainFirst ? "0" : "1";
    quiet.style.order = mainFirst ? "1" : "0";
    if (main.nextElementSibling !== quiet) {
      const focused = main.getRootNode().activeElement === main;
      quiet.before(main);
      if (focused) main.focus({ preventScroll: true });
    }
  }

  #errorActions() {
    const { errorRetry, errorDetails, errorCode, errorExit } = this.#parts;
    const pair = [errorRetry, errorDetails.more].sort((a, b) => Number(a.style.order) - Number(b.style.order));
    return [...pair, errorDetails.back, errorCode, errorExit].filter((button) => !button.hidden && button.getClientRects().length > 0);
  }

  #focusErrorAction() {
    const actions = this.#errorActions();
    const action = actions.includes(this.#parts.errorRetry) ? this.#parts.errorRetry : actions[0];
    (action ?? this.#root).focus({ preventScroll: true });
  }

  #renderFailure(failure) {
    const { error, errorTitle, errorMessage, errorRetry, errorCode, errorCodeText, errorExit, errorDetails } = this.#parts;
    this.orderActionPair(errorRetry, errorDetails.more);
    const focused = this.shadowRoot.activeElement;
    const opened = error.hidden && failure !== null;
    const focus = opened && (focused !== null || this.contains(this.getRootNode().activeElement) ||
      (this.#layout === "tv" && this.#pageHasNoFocus()));
    const restoreFocus = failure === null && error.contains(focused);
    const details = failure?.details ?? null;
    error.hidden = failure === null;
    if (this.#root.hasAttribute("data-compact-player") && this.#root.hasAttribute("data-compact-messages")
      && (opened || errorDetails.open !== (details?.open === true))) {
      error.scrollTop = 0;
    }
    if (failure === null) {
      this.#errorCopyFeedback?.cancel();
      this.#errorCopyFeedback = undefined;
      delete errorCode.dataset.code;
      errorDetails.render(error, null);
      if (restoreFocus) this.#root.focus({ preventScroll: true });
    } else {
      this.#presentationController.dismissHint();
      const code = luxCode(failure.code);
      const title = this.#text(errorTextKey(failure.code, "title"));
      const advice = this.#text(errorTextKey(failure.code, "advice"));
      if (errorTitle.textContent !== title) errorTitle.textContent = title;
      if (errorMessage.textContent !== advice) errorMessage.textContent = advice;
      this.#lastErrorCode = code;
      if (errorCode.dataset.code !== code) {
        errorCode.dataset.code = code;
        errorCode.textContent = code;
        errorCodeText.textContent = code;
      }
      errorCode.hidden = this.#layout === "tv";
      errorCodeText.hidden = !errorCode.hidden;
      const rows = errorDetails.render(error, details, (key, args) => this.#text(key, args),
        !opened && !this.#reducesMotion());
      this.#errorCopyText = [code, ...rows].join("\n");
      errorCode.setAttribute("aria-label", this.#text(rows.length > 0 ? "error.copy_details" : "error.copy_code", { code }));
      errorRetry.hidden = failure.retryable !== true;
      const retry = this.#text("error.retry");
      if (errorRetry.textContent !== retry) errorRetry.textContent = retry;
      errorExit.setAttribute("aria-label", this.#text("error.leave_fullscreen"));
      this.#syncErrorExit();
      if (focus || (focused === errorRetry && errorRetry.hidden) || (focused === errorCode && errorCode.hidden)) {
        this.#focusErrorAction();
      } else if (focused === errorDetails.more || focused === errorDetails.back) {
        const [shown] = [errorDetails.back, errorDetails.more].filter((button) => button.getClientRects().length > 0);
        if (shown === undefined) this.#focusErrorAction();
        else if (shown !== focused) shown.focus({ preventScroll: true });
      }
    }
    this.#syncErrorIcon();
  }

  #syncErrorExit() {
    const { error, errorExit } = this.#parts;
    const hidden = !this.#presentationController.fullscreen;
    const redirectFocus = hidden && !error.hidden && this.shadowRoot.activeElement === errorExit;
    errorExit.hidden = hidden;
    if (redirectFocus) this.#focusErrorAction();
  }

  #retryPlayback() {
    const player = this.#player;
    if (player === null) return;
    try {
      const source = player.src;
      const range = this.#seekWindow();
      const canResume = range !== null && range.length > 0 &&
        (range.bar.live ? player.getSetting("live.dvr.enabled") === true : range.bar.duration_known);
      const position = canResume ? clamp(range.bar.playhead.position_us, range.start, range.end) / 1e6 : 0;
      player.load();
      if (this.#player === player && player.src === source && Number.isFinite(position) && position > 0) {
        player.setCurrentTime(position);
      }
      if (this.#player === player && player.src === source) player.play().catch(() => {});
    } catch (error) {
      this.#reportUiError(error);
    }
  }

  async #copyErrorCode() {
    const button = this.#parts.errorCode;
    const code = button.dataset.code;
    const clipboard = this.ownerDocument.defaultView?.navigator.clipboard;
    if (code === undefined || clipboard === undefined) return;
    try {
      await clipboard.writeText(this.#errorCopyText);
    } catch {
      return;
    }
    if (button.dataset.code !== code) return;
    button.textContent = this.#text("error.copied");
    this.#errorCopyFeedback?.cancel();
    const feedback = button.animate([], 1400);
    this.#errorCopyFeedback = feedback;
    await feedback.finished.catch(() => {});
    if (this.#errorCopyFeedback === feedback) {
      this.#errorCopyFeedback = undefined;
      if (button.dataset.code === code) button.textContent = code;
    }
  }

  #syncThemeStyle() {
    const theme = this.#sections.theme_animations;
    const width = this.#root.clientWidth;
    this.#root.toggleAttribute("data-touch-menu-width",
      width > 0 && width < this.#setting("ui.controls.touch_menu_cover_below_px"));
    const touchMenuDimensions = { inset: this.#setting("ui.controls.touch_menu_inset_px") };
    for (const [name, value] of Object.entries(touchMenuDimensions)) {
      this.#root.style.setProperty(`--touch-menu-${name}`, `${value}px`);
    }
    this.#root.toggleAttribute("data-themed-reconnect", theme?.themed_reconnecting === true);
    applyThemeStyle(this.#root, theme, {
      width, height: this.#visibleHeight(), fullWidth: playerWidthThresholds.small,
    });
  }

  #renderNotice(modes) {
    const card = this.#notice;
    const notice = modes?.notice ?? null;
    const key = card.keyFor(notice);
    const animate = !this.#reducesMotion();
    const focused = this.shadowRoot.activeElement === card.closeButton;
    const compact = this.#root.hasAttribute("data-compact-player") && this.#root.hasAttribute("data-compact-messages");
    if (key === undefined) {
      card.hide(animate && modes !== null && !modes.ad.active && modes.error === null);
    } else {
      const duration = (this.#sections.seek_bar?.duration_us ?? 0) / 1e6;
      card.show(this.#text(key, key === "notice.incomplete" ? { time: formatClock(duration) } : {}), {
        code: this.#showsDetail() && notice.code !== 0 ? luxCode(notice.code) : undefined,
        dismissLabel: this.#text("notice.dismiss"), dismissible: !compact && this.#root.dataset.layout !== "tv", animate,
        fromSide: this.#root.dataset.noticeStyle === "drawer",
      });
    }
    if (focused && (key === undefined || card.closeButton.hidden)) this.#root.focus({ preventScroll: true });
  }

  #showsDetail() {
    return this.#sections.theme_animations?.detailed === true;
  }

  #renderReconnecting(modes) {
    const state = modes?.reconnecting;
    this.#root.toggleAttribute("data-reconnecting", state !== undefined);
    if (state === undefined) {
      this.#reconnecting.hide();
      return;
    }
    this.#reconnecting.node.toggleAttribute("data-rtl", modes.rtl === true);
    this.#reconnecting.show(this.#text("notice.reconnecting"), this.#showsDetail()
      ? this.#text("notice.attempt", { attempt: state.attempt, attempts: state.attempts })
      : undefined);
  }

  #renderAdBand(ad) {
    const band = this.#parts.adBand;
    band.hidden = !ad.active;
    if (!ad.active) {
      band.replaceChildren();
      return;
    }
    this.#renderAdBadge(ad);
    if (this.#adBar !== null) {
      band.replaceChildren();
      return;
    }
    const entries = [];
    if (ad.show_pod_position && ad.pod_size > 0 && !this.#root.hasAttribute("data-width-narrow")) {
      const position = { index: ad.pod_index, count: ad.pod_size };
      entries.push(element("span", {
        class: "ad-pod-position",
        text: this.#root.hasAttribute("data-width-compact")
          ? this.#text("ad.pod_position_compact", position) : this.#text("ad.pod_position", position),
      }));
    }
    if (ad.show_countdown && ad.skip === "waiting") {
      const countdown = { seconds: ad.countdown_seconds };
      entries.push(element("span", {
        text: this.#root.hasAttribute("data-width-minimal")
          ? this.#text("ad.countdown_compact", countdown) : this.#text("ad.countdown", countdown),
      }));
    }
    band.replaceChildren(...entries);
  }

  #adPlayer() {
    const layout = this.#root.dataset.layout;
    return {
      width: this.#root.clientWidth, height: this.#visibleHeight(), touch: layout === "mobile", tv: layout === "tv",
    };
  }

  #renderAdBadge(ad) {
    const { adBadge } = this.#parts;
    const bar = this.#adBar;
    const shown = bar !== null && bar.badge && !bar.fit.includes("badge") && ad.show_pod_position && ad.pod_size > 0;
    adBadge.hidden = !shown;
    if (shown) {
      const short = bar.shortBadge || bar.fit.includes("short");
      const position = { index: ad.pod_index, count: ad.pod_size };
      const texts = { long: this.#text("ad.pod_position", position), short: this.#text("ad.pod_position_compact", position) };
      const text = short ? texts.short : texts.long;
      Object.assign(this.#adText, texts);
      if (this.#adText.badge !== text) {
        this.#adText.badge = text;
        this.#adSound.closeLabel();
        adBadge.textContent = text;
      }
    }
  }

  #reportAdVolume(fits) {
    if (this.#ui !== null && this.#adVolumeFits !== fits) {
      this.#adVolumeFits = fits;
      this.#send("REPORT_AD_VOLUME", { value: fits ? 1 : 0 });
    }
  }

  #adShows() {
    const { adProgress, adRemaining, adBadge } = this.#parts;
    const [line, time, label] = [adProgress, adRemaining, adBadge].map((node) => node.getClientRects().length > 0);
    return { line, time, label, short: label && this.#adText.badge === this.#adText.short };
  }

  #turnAdSoundOn(mute) {
    const bar = this.#adBar;
    const icons = this.#sections.theme_icons?.icons ?? {};
    const drawing = (token) => icons[ICON_FILES[token].slice(0, -".svg".length)];
    const given = bar.fit.length > adBarContent(bar.shape).fit.length;
    const before = this.#adShows();
    mute.node.after(this.#adSound.start(this.ownerDocument, {
      icons: { on: drawing(mute.icon.getAttribute("data-icon")), off: drawing("icon.volume_off") },
      step: bar.step, still: this.#reducesMotion(), shrunk: given,
      done: () => this.#syncAdBar(given ? before : null),
    }));
  }

  #moveAdContent(before, early) {
    const { adProgress, adRemaining, adBadge } = this.#parts;
    const now = this.#adShows();
    if (this.#reducesMotion()) {
      return;
    }
    if (early && now.line && !before.line && this.#adBar.inLine) {
      this.#adSound.growLine(adProgress);
    }
    if (early && now.time && !before.time) {
      this.#adSound.fadeIn(adRemaining);
    }
    if (early && now.label && !before.label) {
      this.#adSound.fadeIn(adBadge);
    }
    if (before.short && now.label && !now.short) {
      this.#adSound.openLabel(adBadge, before.time ? adRemaining : null, {
        long: this.#adText.long, short: this.#adText.short, early,
        radius: Number.parseFloat(getComputedStyle(adBadge).borderTopLeftRadius) || 0,
        rect: this.#playerRect,
      });
    }
  }

  #syncAdBar(shown = null) {
    if (this.#fittingAd) {
      return;
    }
    this.#fittingAd = true;
    try {
      this.#fitAdBar(shown);
    } finally {
      this.#fittingAd = false;
    }
  }

  #fitAdBar(shown) {
    const root = this.#root;
    const layout = this.#sections.layout;
    const controls = this.#sections.controls?.items ?? [];
    const player = this.#adPlayer();
    const spaced = this.#themeLayout.active && layout?.spacing !== undefined && player.width > 0;
    if (spaced) {
      this.#reportAdVolume(adBarContent(player).volume);
    }
    const suits = spaced && this.#sections.modes?.ad.active === true && this.#themeLayout.holdsAdControls(layout);
    if (!suits) {
      if (this.#adBar !== null) {
        this.#adBar = null;
        this.#adSound.cancel();
        root.removeAttribute("data-ad-bar");
        root.removeAttribute("data-ad-compact-row");
        root.removeAttribute("data-ad-sound");
        root.removeAttribute("data-ad-fit");
        root.style.removeProperty("--ad-bar-spare");
        this.#parts.adRemaining.setAttribute("aria-hidden", "true");
        this.#renderAdContent();
      }
      return;
    }
    const edge = this.#themeLayout.region("bottom") !== null && this.#themeLayout.region("edge") !== null;
    const rows = layout.regions.find(({ region }) => region === "bottom")?.rows.length ?? 0;
    const restHeight = this.#contexts().contrast === "high" ? 0 : this.#sections.progress?.rest_height_px;
    const compactActions = root.hasAttribute("data-compact-player") && root.hasAttribute("data-compact-ad-actions")
      && this.#sections.modes.ad.owner === "ui";
    const shape = {
      ...player, edge: edge && !compactActions, rows: compactActions ? 1 : rows, compactActions,
      touch: player.touch || (compactActions && !player.tv && root.hasAttribute("data-touch-input")),
    };
    const ad = this.#sections.modes.ad;
    const context = [player.width, player.height, root.dataset.layout, layout.glass, edge, rows, compactActions, shape.touch, ad.owner, ad.pod_index, ad.pod_size,
      this.#text("ad.pod_position", { index: 1, count: 1 })].join();
    const previous = this.#adBar?.context === context ? this.#adBar : null;
    if (previous === null) {
      this.#adSound.cancel();
    }
    const before = shown ?? (previous === null ? null : this.#adShows());
    const sizes = adBarSpacing(layout.spacing, {
      ...shape, glass: layout.glass,
      target: Number.parseFloat(getComputedStyle(root).getPropertyValue("--lux-target-minimum")) || 0,
      track: restHeight > 0 ? restHeight : DEFAULT_TRACK_PX,
      pills: controls.some(({ name, visible }) => visible && (name === "ad_learn_more" || name === "skip_ad")),
    });
    applyAdBar(root, sizes, player);
    const content = adBarContent(shape);
    root.setAttribute("data-ad-bar", content.thin ? "thin" : shape.edge ? "edge" : shape.rows > 1 ? "rows" : "line");
    root.toggleAttribute("data-ad-compact-row", compactActions);
    root.toggleAttribute("data-ad-sound", !content.volume);
    const held = previous !== null && this.#adSound.active;
    this.#adBar = {
      ...content, shape, context, band: sizes.band, step: sizes.box + sizes["button-gap"], fit: held ? previous.fit : content.fit,
    };
    this.#applyAdFit();
    this.#renderAdContent();
    for (const step of AD_BAR_FIT) {
      if (held || content.thin || !this.#adBarOverflows()) {
        break;
      }
      if ((step !== "track" || content.inLine) && !this.#adBar.fit.includes(step)) {
        this.#adBar.fit.push(step);
        this.#applyAdFit();
        this.#renderAdBadge(this.#sections.modes.ad);
      }
    }
    if (before !== null && !held) {
      this.#moveAdContent(before, shown !== null);
    }
    this.#syncAdInset();
  }

  #applyAdFit() {
    const { fit } = this.#adBar;
    this.#root.setAttribute("data-ad-fit", fit.join(" "));
    this.#parts.adRemaining.setAttribute("aria-hidden", String(!fit.includes("track")));
  }

  #adBarOverflows() {
    const row = this.#parts.adStatus.parentElement;
    if (row === null) {
      return false;
    }
    const { left, right } = this.#playerRect(row);
    return [...row.children].map((child) => this.#playerRect(child))
      .some((box) => box.width > 0 && (box.left < left - 0.5 || box.right > right + 0.5));
  }

  #renderAdContent() {
    for (const item of this.#sections.controls?.items ?? []) {
      const entry = this.#controlNodes.get(item.name);
      if (entry !== undefined && ["mute", "volume", "ad_learn_more", "skip_ad"].includes(item.name)) {
        this.#updateControl(entry, item);
      }
    }
    const ad = this.#sections.modes?.ad;
    if (ad !== undefined) {
      this.#renderAdBand(ad);
    }
    this.#renderAdProgress();
    this.#syncVolumePopup();
  }

  #adSkipText(label) {
    const ad = this.#sections.modes?.ad;
    if (this.#adBar === null || ad === undefined) {
      return { name: label, text: label };
    }
    if (ad.skip === "waiting" && ad.show_countdown && ad.countdown_seconds > 0) {
      const countdown = { seconds: ad.countdown_seconds };
      return { name: this.#text("ad.countdown", countdown), text: this.#text("ad.countdown_compact", countdown) };
    }
    return { name: label, text: this.#text("ad.skip") };
  }

  #isVolumeControl(node) {
    return node instanceof Element
      && node.closest('[data-control="mute"], [data-control="volume"], .volume-frame') !== null;
  }

  #hasTouchDrag() {
    return this.#pointer?.finger === true || this.#volumeDrag?.type === "touch" || this.#volumePress?.type === "touch";
  }

  #listenVolumeHover(node) {
    node.addEventListener("pointerenter", (event) => {
      if (event.pointerType === "mouse" && this.#volumeTapped
        && this.#cursorIsElsewhere(event, this.#cursorMoves.at(-1))) {
        return;
      }
      if (event.pointerType === "mouse" || event.pointerType === "pen") {
        this.#cancelVolumeClose();
        this.#volumeTapped = false;
        this.#openVolumeAfterRest(event);
      }
    });
    node.addEventListener("pointerleave", (event) => {
      if (event.pointerType !== "touch" && !this.#isVolumeControl(event.relatedTarget)) {
        this.#cancelVolumeOpen();
        if (this.#volumeHovered) {
          this.#closeVolumeAfter(VOLUME_HOVER_LEAVE_MS);
        }
      }
    });
  }

  #pointAtVolume(event) {
    const { node: frame, input } = this.#controlNodes.get("volume") ?? {};
    const mute = this.#controlNodes.get("mute")?.node;
    if (frame === undefined || mute === undefined || !input.hasAttribute("data-volume-open")
      || event.pointerType === "touch" || this.#root.hasAttribute("data-touch-input")
      || this.#root.hasAttribute("data-ad") || this.#root.dataset.layout === "tv") {
      return;
    }
    const line = this.#volumeLine(mute, frame);
    const { clientX, clientY } = this.#playerPoint(event);
    this.#volumePoint = clamp(levelOn(line, line.vertical ? clientY : clientX), 0, 1);
    this.#paintVolumeLine();
  }

  #paintVolumeLine() {
    const { node: frame, input } = this.#controlNodes.get("volume") ?? {};
    if (frame === undefined) return;
    const value = clamp(Number(input.value), 0, 1);
    const drag = this.#volumeDrag;
    const pointing = !this.#root.hasAttribute("data-touch-input")
      && !this.#root.hasAttribute("data-ad") && this.#root.dataset.layout !== "tv";
    const line = this.#volumeLineMotion.update({
      target: value, value, tolerance: 0.001,
      pointer: pointing ? (drag !== null ? (drag.type === "touch" ? null : value) : this.#volumePoint) : null,
      held: drag?.moved === true || this.#volumeWheel !== null,
      still: this.#reducesMotion() || this.#root.hasAttribute("data-ad")
        || drag?.moved === true || this.#volumeWheel !== null,
    }, globalThis.performance.now() * 1000);
    frame.style.setProperty("--volume-fraction", String(line.dot));
    frame.style.setProperty("--volume-solid", String(line.solid));
    frame.style.setProperty("--volume-soft", String(line.soft === null ? 0 : Math.max(line.dot, line.soft)));
    if (this.#volumeLineMotion.active && this.#volumeLineFrame === null && this.#connected
      && typeof globalThis.requestAnimationFrame === "function") {
      this.#volumeLineFrame = globalThis.requestAnimationFrame(this.#volumeLineTick);
    }
  }

  #cancelVolumeOpen() {
    if (this.#volumeOpenFrame !== null) {
      globalThis.cancelAnimationFrame(this.#volumeOpenFrame);
      this.#volumeOpenFrame = null;
    }
  }

  #openVolumeAfterRest(event) {
    if (this.#volumeHovered || this.#volumeOpenFrame !== null) {
      return;
    }
    const frame = this.#controlNodes.get("volume")?.node;
    const rightGroup = frame?.closest(".trailing") != null && frame.getAttribute("data-volume-mode") !== "up";
    const deadline = performance.now() + (rightGroup ? VOLUME_OPEN_RIGHT_GROUP_MS : VOLUME_OPEN_MS);
    const open = (now) => {
      this.#volumeOpenFrame = null;
      if (now < deadline) {
        this.#volumeOpenFrame = globalThis.requestAnimationFrame(open);
        return;
      }
      this.#volumeHovered = true;
      const latest = this.#cursorMoves.at(-1);
      const { clientX: x, clientY: y } = this.#playerPoint(latest === undefined
        ? event : { clientX: latest.x, clientY: latest.y });
      this.#volumeOpenedAt = { x, y };
      this.#syncVolumePopup();
    };
    this.#volumeOpenFrame = globalThis.requestAnimationFrame(open);
  }

  #cancelVolumeClose() {
    if (this.#volumeCloseFrame !== null) {
      globalThis.cancelAnimationFrame(this.#volumeCloseFrame);
      this.#volumeCloseFrame = null;
    }
  }

  #revealVolume() {
    this.#volumeHovered = true;
    this.#syncVolumePopup();
    this.#closeVolumeAfter(VOLUME_KEY_MS);
  }

  #closeVolumeAfter(delay) {
    this.#cancelVolumeClose();
    const deadline = performance.now() + delay;
    const close = (now) => {
      this.#volumeCloseFrame = null;
      if (this.#volumeDragPointer !== null) {
        return;
      }
      if (now < deadline) {
        this.#volumeCloseFrame = globalThis.requestAnimationFrame(close);
        return;
      }
      this.#volumeTapped = false;
      this.#volumeHovered = false;
      this.#syncVolumePopup();
    };
    this.#volumeCloseFrame = globalThis.requestAnimationFrame(close);
  }

  #onVolumeWheel(event) {
    const { node: frame, input } = this.#controlNodes.get("volume") ?? {};
    if (event.ctrlKey || !event.cancelable || this.#wheel?.state === "drag" || input === undefined || input.disabled
      || this.#layout === "tv" || this.#sections.menu?.open) return;

    let wheel = this.#volumeWheel;
    if (event.momentum === true) {
      if (wheel !== null || event.timeStamp - this.#volumeWheelLiftAt < WHEEL_MOMENTUM_MS) {
        event.preventDefault();
        this.#wheelOrigin.use("volume");
        this.#volumeWheelLiftAt = event.timeStamp;
        if (wheel !== null) this.#finishVolumeWheel(wheel, input);
      }
      return;
    }

    if (wheel !== null && event.timeStamp - wheel.time >= (wheel.finger ? FINGER_WHEEL_IDLE_MS : TRACKPAD_WHEEL_IDLE_MS)) {
      this.#finishVolumeWheel(wheel, input);
      wheel = null;
    }
    const target = event.composedPath()[0];
    const onVolume = this.#isVolumeControl(target);
    const landed = this.#wheelIsFinger(event);
    if (wheel?.finger === false && ((!landed && !this.#wheelOrigin.allows("volume")) || (landed && onVolume))) {
      this.#finishVolumeWheel(wheel, input);
      wheel = null;
    }
    const finger = wheel?.finger ?? landed;
    const scrollMode = this.#setting("ui.scroll_on_line");
    if (!finger && ((scrollMode !== "both" && scrollMode !== "volume") || !this.#wheelOrigin.allows("volume"))) return;
    if (wheel === null && !onVolume) return;
    const popup = input.hasAttribute("data-volume-popup");
    const open = input.hasAttribute("data-volume-open");
    if ((!popup && frame.getAttribute("data-volume-mode") === "off")
      || (finger && popup && !open && this.#root.clientWidth < SMALL_PLAYER_PX)) return;

    if (finger) this.#usePointer("touch");
    event.preventDefault();
    this.#wheelOrigin.use("volume");
    this.#cancelVolumeClose();
    this.#volumeHovered = true;
    this.#syncVolumePopup();
    if (finger) this.#send("POINTER_ACTIVITY");
    const natural = finger || (event.webkitDirectionInvertedFromDevice ?? /^Mac/.test(navigator.platform));
    if (!finger && isWheelNotch(event)) {
      if (wheel !== null) this.#finishVolumeWheel(wheel, input);
      this.#send("VOLUME_STEPS", { argument: Math.sign(event.deltaY) * (natural ? 1 : -1) });
      this.#closeVolumeAfter(900);
      return;
    }

    const deltas = this.#playerWheel(event);
    const unit = event.deltaMode === 1 ? WHEEL_LINE_PX : 1;
    const deltaX = deltas.deltaX * unit;
    const deltaY = deltas.deltaY * unit;
    const vertical = input.getAttribute("aria-orientation") === "vertical";
    const sideways = Math.abs(deltaX) > Math.abs(deltaY);
    const rtl = this.#parts.controls.dir === "rtl";
    const mute = this.#controlNodes.get("mute")?.node;
    const line = this.#themeLayout.active && popup && mute !== undefined ? this.#volumeLine(mute, frame) : null;
    const style = getComputedStyle(input);
    const renderedRange = input.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
    const range = vertical ? 96 : Math.max(1, line ? Math.abs(line.end - line.start) : renderedRange);
    const axis = finger ? vertical : !sideways;
    const delta = axis ? deltaY : deltaX;
    const motion = (finger ? (vertical ? deltaY : -deltaX * (rtl ? -1 : 1)) / range
      : sideways ? -deltaX / range : deltaY / 96) * (natural ? 1 : -1);
    if (wheel === null) {
      let value = Number(input.value);
      if (finger && open && line !== null && frame.contains(target)) {
        const { clientX, clientY } = this.#playerPoint(event);
        value = clamp(levelOn(line, vertical ? clientY : clientX), 0, 1);
      }
      wheel = this.#volumeWheel = {
        time: event.timeStamp, x: value, decay: [], lastDelta: 0, gliding: false, history: [], finger, axis,
      };
      frame.setAttribute("data-volume-drag", "");
    }
    if (wheel.axis !== axis && delta !== 0) {
      wheel.axis = axis;
      resetWheelGlide(wheel);
    }
    if (typeof event.momentum === "boolean") {
      wheel.time = event.timeStamp;
      wheel.x = clamp(wheel.x + motion, 0, 1);
    } else if (!trackWheelGlide(wheel, delta, event.timeStamp)) {
      wheel.x = clamp(wheel.x + motion, 0, 1);
    }
    this.#setWheelVolume(input, wheel.x);
    wheel.deadline = globalThis.performance.now() + (finger ? FINGER_WHEEL_IDLE_MS : TRACKPAD_WHEEL_IDLE_MS);
    this.#watchVolumeWheel(wheel, input);
  }

  #setWheelVolume(input, value) {
    input.value = String(value);
    showLevel(input);
    this.#paintVolumeLine();
    this.#send("SET_VOLUME", { value });
  }

  #watchVolumeWheel(wheel, input) {
    if (this.#volumeWheelFrame !== null) {
      globalThis.cancelAnimationFrame(this.#volumeWheelFrame);
    }
    this.#volumeWheelFrame = globalThis.requestAnimationFrame(() => {
      this.#volumeWheelFrame = null;
      if (this.#volumeWheel !== wheel) {
        return;
      }
      if (globalThis.performance.now() < wheel.deadline) {
        this.#watchVolumeWheel(wheel, input);
      } else {
        this.#finishVolumeWheel(wheel, input);
      }
    });
  }

  #finishVolumeWheel(wheel, input) {
    this.#volumeWheel = null;
    this.#volumeWheelLiftAt = wheel.time;
    const lift = wheel.finger ? wheelLift(wheel) : null;
    if (lift !== null && Math.abs(Number(input.value) - wheel.x) < VOLUME_SAME) {
      this.#setWheelVolume(input, lift);
    }
    input.parentElement.removeAttribute("data-volume-drag");
    this.#closeVolumeAfter(wheel.finger ? VOLUME_TOUCH_DRAG_LEAVE_MS : 900);
  }

  #resetVolumePopup() {
    this.#cancelVolumeClose();
    this.#cancelVolumeOpen();
    this.#volumeTapped = false;
    this.#mousePressFromTouch = false;
    this.#volumeHovered = false;
    this.#volumeDragPointer = null;
    this.#volumeWheel = null;
    this.#volumeWheelLiftAt = Number.NEGATIVE_INFINITY;
    this.#controlNodes.get("volume")?.node.removeAttribute("data-volume-drag");
    this.#volumeDrag = null;
    this.#volumePress = null;
    this.#syncVolumePopup(null);
  }

  #syncVolumePopup(focused = this.shadowRoot.activeElement) {
    const mute = this.#controlNodes.get("mute")?.node;
    const { node: frame, input } = this.#controlNodes.get("volume") ?? {};
    const tv = this.#root.getAttribute("data-layout") === "tv";
    const ad = this.#sections.modes?.ad.active === true;
    const paired = !tv && (!ad || this.#adBar?.volume === true)
      && input !== undefined && mute !== undefined && !frame.hidden && !mute.hidden
      && mute.isConnected && input.isConnected && !mute.closest(".parked") && !input.closest(".parked");
    const active = paired && this.#connected && this.controls && this.#chromeVisible() && !this.#sections.menu?.open;
    if (!active) {
      this.#cancelVolumeClose();
      this.#cancelVolumeOpen();
      this.#volumeTapped = false;
      this.#volumeHovered = false;
      this.#volumeDragPointer = null;
      this.#volumeDrag = null;
      this.#volumePress = null;
    }
    const popupFocused = (focused === mute || focused === input)
      && (this.#root.hasAttribute("data-keyboard-focus") || focused?.matches(":focus-visible"));
    let open = active && (this.#volumeHovered || this.#volumeTapped || this.#volumeDragPointer !== null || popupFocused);
    if (input === undefined) {
      return;
    }
    const before = frame.getAttribute("data-volume-mode");
    const mode = paired ? this.#fitVolume(mute, frame, ad) : null;
    const popup = mode === "side" || mode === "up";
    open = open && popup;
    if (mode === null) {
      frame.removeAttribute("data-volume-mode");
    }
    if (!open) {
      mute?.removeAttribute("data-volume-bridge");
    }
    if (popup) {
      mute.setAttribute("aria-controls", input.id);
      mute.setAttribute("aria-expanded", String(open));
    } else {
      mute?.removeAttribute("aria-controls");
      mute?.removeAttribute("aria-expanded");
    }
    const visibilityChanged = input.hasAttribute("data-volume-open") !== open;
    input.toggleAttribute("data-volume-popup", popup);
    input.toggleAttribute("data-volume-open", open);
    frame.setAttribute("data-volume-knob", this.#sections.progress?.knob ?? "awake");
    if (before !== mode) {
      frame.removeAttribute("data-volume-motion");
    } else if (visibilityChanged) {
      frame.setAttribute("data-volume-motion", "");
    }
    frame.toggleAttribute("data-volume-drag", this.#volumeDrag !== null);
    if (popup) {
      input.setAttribute("aria-orientation", mode === "up" ? "vertical" : "horizontal");
      showLevel(input);
      if (!open) this.#volumePoint = null;
      this.#paintVolumeLine();
    } else {
      input.removeAttribute("aria-orientation");
    }
    if (mode === "up") {
      this.#placeUpwardVolume(mute, frame, open);
    } else if (before === "up") {
      for (const property of ["left", "top"]) {
        frame.style.removeProperty(property);
      }
    }
    if (open && mode === "side") {
      mute.setAttribute("data-volume-bridge", "sideways");
      mute.style.setProperty("--volume-gap", "13px");
    }
    if (visibilityChanged || before !== mode) {
      this.#captionLayer?.relayout();
    }
    this.#stepCaptionsAside(open && mode === "up" ? frame : null);
  }

  #fitVolume(mute, frame, ad) {
    if ((this.#sections.modes?.layout ?? this.#layout) === "mobile"
      || !this.#volumeSettable || globalThis.matchMedia?.("(any-pointer: fine)").matches !== true) {
      frame.setAttribute("data-volume-mode", "off");
      return "off";
    }
    const current = frame.getAttribute("data-volume-mode");
    if (current === null || current === "off") {
      frame.setAttribute("data-volume-mode", "side");
    }
    const row = mute.closest(".row") ?? this.#parts.bar;
    if (mute.getClientRects().length === 0 || row === null) {
      return frame.getAttribute("data-volume-mode");
    }
    const width = this.#root.clientWidth;
    const { room, shared } = volumeRoom({ row, frame, mute, ad, rect: this.#playerRect });
    const line = row.querySelector(":scope > .progress");
    const speaker = this.#volumeSpeakerBox(mute);
    const viewport = this.#playerRect(this.#root);
    const region = mute.closest(".region");
    const capsule = region?.hasAttribute("data-glass") === true;
    const above = capsule ? this.#playerRect(region).top - viewport.top - 8 : speaker.top - viewport.top;
    const upwards = this.#sections.layout?.volume_direction === "upwards" && volumeOpensUpwards({
      upwards: true, ad, width, lineWrapped: line !== null && this.#playerRect(line).width > 0 && !shared, room: above,
    });
    if (upwards) {
      frame.setAttribute("data-volume-mode", "up");
      frame.toggleAttribute("data-volume-capsule", capsule);
      return "up";
    }
    frame.setAttribute("data-volume-mode", "side");
    frame.removeAttribute("data-volume-capsule");
    const length = fittedVolumeLength(preferredVolumeLength({ width, inLine: shared }), room);
    if (length === 0) {
      frame.setAttribute("data-volume-mode", "off");
      return "off";
    }
    frame.style.setProperty("--volume-length", `${length}px`);
    return "side";
  }

  #volumeSpeakerBox(mute) {
    const face = this.#root.hasAttribute("data-touch-edge") ? ".icon" : ".icon svg";
    return this.#playerRect(mute.querySelector(face) ?? mute);
  }

  #placeUpwardVolume(mute, frame, open) {
    const parent = frame.offsetParent;
    if (parent === null) {
      return;
    }
    const speaker = this.#volumeSpeakerBox(mute);
    const region = mute.closest(".region") ?? this.#parts.controls;
    const box = upwardBox({
      speaker, bar: this.#playerRect(region), capsule: frame.hasAttribute("data-volume-capsule"),
      touch: this.#root.hasAttribute("data-touch-input"), viewport: this.#playerRect(this.#root),
    });
    const parentRect = this.#playerRect(parent);
    frame.style.left = `${box.left - parentRect.left - parent.clientLeft + parent.scrollLeft}px`;
    frame.style.top = `${box.top - parentRect.top - parent.clientTop + parent.scrollTop}px`;
    const gap = speaker.top + speaker.height / 2 - 12 - (box.top + box.height);
    if (open && gap > 0) {
      mute.setAttribute("data-volume-bridge", "up");
      mute.style.setProperty("--volume-gap", `${gap}px`);
    } else {
      mute.removeAttribute("data-volume-bridge");
    }
  }

  #stepCaptionsAside(frame) {
    const captions = this.#parts.captions;
    const aside = frame === null ? 0 : captionsAside(captions, this.#playerRect(frame), this.#playerRect);
    const wanted = aside === 0 ? "" : `${aside}px`;
    if (captions.style.translate !== wanted) {
      captions.style.transition = this.#reducesMotion() ? "none" : "translate .2s cubic-bezier(.4, 0, .2, 1)";
      captions.style.translate = wanted;
    }
  }

  #volumeLine(mute, frame) {
    if (frame.getAttribute("data-volume-mode") === "up") {
      return { ...upLine(frame, this.#playerRect), vertical: true };
    }
    const length = Number.parseFloat(frame.style.getPropertyValue("--volume-length")) || 0;
    return {
      ...sideLine({
        frame, mute, length, trailing: frame.closest(".trailing") !== null, rtl: this.#parts.controls.dir === "rtl",
        rect: this.#playerRect,
      }),
      vertical: false,
    };
  }

  #startVolumeDrag(node, event, waits) {
    const mute = this.#controlNodes.get("mute")?.node;
    const { node: frame, input } = this.#controlNodes.get("volume") ?? {};
    if (mute === undefined || frame === undefined) {
      return;
    }
    this.#cancelVolumeClose();
    this.#volumePress = null;
    this.#volumeDragPointer = event.pointerId;
    this.#volumeDrag = {
      node, input, waits, line: this.#volumeLine(mute, frame),
      type: this.#mousePressFromTouch ? "touch" : event.pointerType, moved: false,
    };
    node.setPointerCapture(event.pointerId);
    frame.setAttribute("data-volume-drag", "");
    if (event.pointerType === "touch") {
      this.#send("POINTER_ACTIVITY");
    }
    this.#dragVolume(event);
  }

  #dragVolume(event) {
    const drag = this.#volumeDrag;
    const { clientX, clientY } = this.#playerPoint(event);
    const level = levelOn(drag.line, drag.line.vertical ? clientY : clientX);
    if (drag.waits && (level < 0 || level > 1)) {
      return;
    }
    drag.waits = false;
    drag.value = clamp(level, 0, 1);
    drag.input.value = String(drag.value);
    showLevel(drag.input);
    this.#paintVolumeLine();
    this.#send("SET_VOLUME", { value: drag.value });
  }

  #endVolumeDrag(event = null) {
    const drag = this.#volumeDrag;
    const press = this.#volumePress;
    const id = this.#volumeDragPointer ?? press?.id;
    const node = drag?.node ?? press?.node;
    if (drag?.type === "touch" && event?.type !== "pointerup" && event?.type !== "pointercancel") {
      this.#volumeDropped = drag.input.value;
    }
    this.#volumeDragPointer = null;
    this.#volumeDrag = null;
    this.#volumePress = null;
    if (node !== undefined && id !== undefined && node.hasPointerCapture(id)) node.releasePointerCapture(id);
    if (drag !== null) {
      const target = event === null ? null : this.shadowRoot.elementFromPoint(event.clientX, event.clientY);
      if (drag.type !== "touch" && this.#isVolumeControl(target)) {
        this.#cancelVolumeClose();
        this.#volumeHovered = true;
      } else {
        this.#closeVolumeAfter(drag.type === "touch" ? VOLUME_TOUCH_DRAG_LEAVE_MS : VOLUME_MOUSE_DRAG_LEAVE_MS);
      }
    }
    this.#syncVolumePopup();
  }

  #listenVolumePress(node, input) {
    if (node === input) {
      node.addEventListener("pointermove", (event) => {
        if (this.#volumeDrag === null) this.#pointAtVolume(event);
      });
      node.addEventListener("pointerleave", () => {
        this.#volumePoint = null;
        this.#paintVolumeLine();
      });
    }
    node.addEventListener("pointerdown", (event) => {
      this.#volumeSwallowClick = false;
      if (!event.isTrusted || !event.isPrimary || event.button !== 0) {
        return;
      }
      const touch = event.pointerType === "touch" || this.#mousePressFromTouch;
      if (touch && this.#touchPointers.size > 1) return;
      const volume = this.#controlNodes.get("volume");
      const mode = volume?.node.getAttribute("data-volume-mode");
      const point = this.#playerPoint(event);
      const { clientX: x, clientY: y } = point;
      if (node === input) {
        if (!input.hasAttribute("data-volume-open") || (mode !== "side" && mode !== "up")) {
          return;
        }
        event.preventDefault();
        this.#cancelVolumeClose();
        if (mode === "side" && volume.node.closest(".trailing") !== null
          && stillWhereOpened(this.#volumeOpenedAt, point, touch)) {
          this.#volumePress = { id: event.pointerId, x, y, node, finger: touch, type: touch ? "touch" : event.pointerType };
          this.#volumeDragPointer = event.pointerId;
          node.setPointerCapture(event.pointerId);
          return;
        }
        this.#startVolumeDrag(node, event, false);
      } else if ((mode === "side" || mode === "up") && !(touch && this.#root.clientWidth < SMALL_PLAYER_PX)) {
        this.#volumePress = { id: event.pointerId, x, y, node, pulls: true, type: touch ? "touch" : event.pointerType };
        node.setPointerCapture(event.pointerId);
      }
    });
    node.addEventListener("pointermove", (event) => {
      const press = this.#volumePress;
      if (press?.id === event.pointerId && press.node === node) {
        if (press.multiple) return;
        const vertical = this.#controlNodes.get("volume")?.node.getAttribute("data-volume-mode") === "up";
        const point = this.#playerPoint(event);
        if (!press.pulls && !stillWhereOpened(press, point, press.finger)) {
          this.#startVolumeDrag(node, event, false);
        } else if (press.pulls && pulledAway(press, point, vertical)) {
          this.#volumeHovered = true;
          this.#syncVolumePopup();
          this.#volumeSwallowClick = true;
          this.#startVolumeDrag(node, event, true);
        }
        return;
      }
      if (event.pointerId === this.#volumeDragPointer && this.#volumeDrag?.node === node) {
        this.#volumeDrag.moved = true;
        this.#dragVolume(event);
        if (event.pointerType === "touch" && event.timeStamp - this.#lastActivity >= ACTIVITY_INTERVAL_MS) {
          this.#lastActivity = event.timeStamp;
          this.#send("POINTER_ACTIVITY");
        }
      }
    });
    node.addEventListener("pointerup", (event) => {
      const press = this.#volumePress;
      if (press?.id === event.pointerId && press.node === node && press.multiple) {
        this.#volumeSwallowClick = true;
      } else if (press?.id === event.pointerId && press.node === node && !press.pulls) {
        const mute = this.#sections.controls?.items.find((item) => item.name === "mute");
        if (mute !== undefined) {
          this.#send("ACTIVATE", { argument: mute.control_id });
        }
      }
      if ((press?.id === event.pointerId && press.node === node)
        || (event.pointerId === this.#volumeDragPointer && this.#volumeDrag?.node === node)) {
        this.#endVolumeDrag(event);
      }
    });
    for (const type of ["pointercancel", "lostpointercapture"]) {
      node.addEventListener(type, (event) => {
        if ((type === "pointercancel" || event.target === node)
          && ((this.#volumePress?.id === event.pointerId && this.#volumePress.node === node)
          || (event.pointerId === this.#volumeDragPointer && this.#volumeDrag?.node === node))) {
          this.#endVolumeDrag(event);
        }
      });
    }
  }

  #createControl(item) {
    const partName = PART_NAMES[item.name] ?? (item.kind === "custom" ? "custom-button" : `${item.name.replaceAll("_", "-")}-button`);
    if (item.name === "seek_bar") {
      return { node: this.#parts.seekbar, input: this.#parts.seek, kind: "seek" };
    }
    if (item.kind === "slider") {
      const input = element("input", {
        part: partName, class: "volume", type: "range", min: "0", max: "1", step: "any", "data-control": item.name, tabindex: "0",
        id: "volume-slider",
      });
      const frame = element("div", { class: "volume-frame", "data-volume-knob": "awake" }, [input, volumeTrack(element)]);
      input.addEventListener("input", () => {
        if (this.#volumeDrag !== null) {
          input.value = String(this.#volumeDrag.value ?? input.value);
          return;
        }
        if (this.#volumeDropped !== null) {
          input.value = this.#volumeDropped;
          return;
        }
        showLevel(input);
        this.#paintVolumeLine();
        this.#send("SET_VOLUME", { value: clamp(Number(input.value), 0, 1) });
      });
      this.#listenVolumeHover(input);
      this.#listenVolumePress(input, input);
      return { node: frame, input, kind: "slider" };
    }
    const icon = iconNode();
    const label = element("span", { class: "label" });
    const face = item.kind === "custom" ? element("slot", { name: `control-${item.name}` }, [icon]) : icon;
    const button = element("button", {
      part: item.kind === "custom" ? "button custom-button" : `button ${partName}`,
      type: "button",
      "data-control": item.name,
    }, [face, label]);
    if (item.name === "hdr") {
      for (const [property, value] of Object.entries(HDR_BADGE_VALUES)) {
        button.style.setProperty(property, value);
      }
    }
    if (face !== icon) {
      face.addEventListener("slotchange", () => {
        label.hidden = face.assignedNodes().length > 0;
      });
    }
    if (item.name === "mute") {
      this.#listenVolumeHover(button);
      this.#listenVolumePress(button, null);
    }
    button.addEventListener("click", (event) => {
      const touch = this.#clickPointerType(event) === "touch";
      const input = this.#controlNodes.get("volume")?.input;
      if (item.name === "mute" && touch) {
        this.#cancelVolumeOpen();
      }
      if (item.name === "mute" && touch && !this.#sections.menu?.open && input?.matches("[data-volume-popup]")
        && this.#root.clientWidth >= SMALL_PLAYER_PX) {
        this.#closeVolumeAfter(VOLUME_TAP_MS);
        if (!this.#volumeTapped) {
          this.#volumeTapped = true;
          const { clientX: x, clientY: y } = this.#playerPoint(event);
          this.#volumeOpenedAt = { x, y };
          this.#send("POINTER_ACTIVITY");
          this.#syncVolumePopup();
          if (input.hasAttribute("data-volume-open")) {
            return;
          }
        }
      }
      this.#send(item.kind === "custom" ? "ACTIVATE_CUSTOM" : "ACTIVATE", { argument: item.control_id });
    });
    return { node: button, icon, label, kind: "button" };
  }

  #popCaptions(node, icon, pressed) {
    const before = node.getAttribute("aria-pressed");
    if (before === null || before === String(pressed)) {
      return;
    }
    const motion = this.#root.getAttribute("data-motion");
    const reduced = motion === "reduced"
      || (motion !== "full" && window.matchMedia("(prefers-reduced-motion: reduce)").matches);
    if (!reduced) {
      icon.animate?.([{ scale: CAPTIONS_POP.scale }, { scale: 1 }], { duration: CAPTIONS_POP.durationMs, easing: CAPTIONS_POP.easing });
    }
  }

  #chromeLeaves() {
    const modes = this.#sections.modes;
    return modes !== undefined && !modes.chrome_visible && !modes.pip.suspended && !modes.ad.active;
  }

  #updateControl(entry, item) {
    const node = entry.node;
    const label = this.#label(item.label_key);
    const ad = this.#root.hasAttribute("data-ad");
    const pipDuringAd = ad && item.name === "pip";
    const narrowAdVolume = this.#adBar === null
      ? ad && item.name === "volume" && this.#root.hasAttribute("data-width-narrow")
      : !this.#adBar.volume && (item.name === "volume" || (item.name === "mute" && item.label_key !== "control.unmute"));
    const minimalAdAction = item.name === "ad_learn_more" && this.#root.hasAttribute("data-width-minimal");
    const available = item.enabled && !pipDuringAd && !narrowAdVolume && !minimalAdAction;
    entry.shown = item.visible;
    node.hidden = (this.#chromeLeaves() ? node.hidden : !item.visible) || pipDuringAd || narrowAdVolume || minimalAdAction;
    node.setAttribute("data-control-id", String(item.control_id));
    const labelled = entry.input ?? node;
    labelled.setAttribute("data-control-id", String(item.control_id));
    labelled.setAttribute("aria-label", label);
    if (entry.kind === "button") {
      node.disabled = !available;
      const known = this.#setIcon(entry.icon, item.icon_token);
      const showsText = item.kind === "custom" || item.name === "skip_ad" || item.name === "live" || item.name === "hdr"
        || (item.name === "ad_learn_more" && (this.#adBar === null
          ? !this.#root.hasAttribute("data-width-compact") : this.#adBar.learnMoreText));
      const skip = item.name === "skip_ad" ? this.#adSkipText(label) : null;
      if (skip !== null) {
        labelled.setAttribute("aria-label", skip.name);
        node.toggleAttribute("data-textual", this.#adBar !== null && !this.#adBar.skipIcon);
      }
      const text = item.name === "live" ? this.#text("control.live") : skip?.text ?? label;
      entry.label.textContent = known && !showsText ? "" : text;
      if (item.name === "live") {
        node.setAttribute("data-live-edge", String(item.label_key === "control.live"));
      }
      if (item.name === "captions") {
        this.#popCaptions(node, entry.icon, item.pressed);
      }
      if (item.pressed === null) {
        node.removeAttribute("aria-pressed");
      } else {
        node.setAttribute("aria-pressed", String(item.pressed));
      }
      if (item.expanded === null) {
        node.removeAttribute("aria-expanded");
        node.removeAttribute("aria-haspopup");
      } else {
        node.setAttribute("aria-expanded", String(item.expanded));
        node.setAttribute("aria-haspopup", "menu");
      }
      return;
    }
    entry.input.disabled = !available;
    if (entry.kind === "slider") {
      entry.input.min = String(item.value_min ?? 0);
      entry.input.max = String(item.value_max ?? 1);
      entry.input.value = String(item.value_now ?? 0);
      if (this.#volumeDrag?.input === entry.input && this.#volumeDrag.value !== undefined) {
        entry.input.value = String(this.#volumeDrag.value);
      }
      showLevel(entry.input);
      if (item.name === "volume") this.#paintVolumeLine();
    }
    if (item.value_text === undefined) {
      entry.input.removeAttribute("aria-valuetext");
    } else {
      entry.input.setAttribute("aria-valuetext", this.#text(item.value_text.key, item.value_text.args));
    }
  }

  #renderControls() {
    const parts = this.#parts;
    const items = this.#sections.controls?.items ?? [];
    const containers = { progress: parts.progress, leading: parts.leading, trailing: parts.trailing };
    const placed = { progress: [], leading: [], trailing: [] };
    const seen = new Set();
    const minimal = this.#root.hasAttribute("data-width-minimal") && !this.#sections.modes?.ad.active;
    const minimalHosts = { play_pause: parts.minimalPlay, fullscreen: parts.minimalFullscreen, seek_bar: parts.minimalProgress };
    const controlNodes = new Map();
    const speaker = this.#controlNodes.get("mute");
    const spoke = this.#adBar?.volume === false && speaker?.node.hidden === false;
    for (const item of items) {
      seen.add(item.name);
      let entry = this.#controlNodes.get(item.name);
      if (entry === undefined) {
        entry = this.#createControl(item);
        this.#controlNodes.set(item.name, entry);
      }
      this.#updateControl(entry, item);
      if (item.name === "up_next_play" || item.name === "up_next_cancel") {
        entry.label.textContent = this.#label(item.label_key);
        if (entry.node.parentNode !== parts.upNextActions) {
          parts.upNextActions.append(entry.node);
        }
        continue;
      }
      if (item.name === "replay_centre") {
        if (entry.node.parentNode !== parts.replayOverlay) {
          parts.replayOverlay.append(entry.node);
        }
        continue;
      }
      const host = minimal && Object.hasOwn(minimalHosts, item.name) ? minimalHosts[item.name] : undefined;
      if (host !== undefined) {
        if (entry.node.parentNode !== host) {
          host.append(entry.node);
        }
      } else {
        placed[item.slot]?.push(entry.node);
        controlNodes.set(item.name, entry.node);
      }
    }
    for (const [name, entry] of this.#controlNodes) {
      if (!seen.has(name)) {
        entry.node.remove();
        this.#controlNodes.delete(name);
      }
    }
    this.#renderReplay();
    this.#renderEnding();
    if (this.#themeLayout.active) {
      this.#themeLayout.place(this.#sections.layout, controlNodes);
    } else {
      for (const [slot, nodes] of Object.entries(placed)) {
        nodes.forEach((node, index) => {
          if (containers[slot].children[index] !== node) {
            containers[slot].insertBefore(node, containers[slot].children[index] ?? null);
          }
        });
      }
    }
    this.#followAdSound(speaker, spoke);
  }

  #followAdSound(speaker, spoke) {
    if (speaker === undefined || this.#adBar === null || this.#adBar.volume || !this.#sections.modes?.ad.active) {
      return;
    }
    if (!speaker.node.hidden) {
      if (this.#adSound.active) {
        this.#adSound.cancel();
      }
    } else if (spoke && speaker.icon.getAttribute("data-icon") !== "icon.volume_off") {
      this.#turnAdSoundOn(speaker);
    } else if (this.#adSound.active && speaker.node.nextElementSibling !== this.#adSound.node) {
      speaker.node.after(this.#adSound.node);
    }
  }

  #seekWindow() {
    const bar = this.#sections.seek_bar;
    if (bar === undefined) {
      return null;
    }
    const [start, end] = bar.window_us;
    return { bar, start, end: Math.max(end, start), length: Math.max(end - start, 0) };
  }

  #renderTime(text, secondary = "") {
    if (this.#timeCells === null) {
      this.#timeCells = this.#measureTimeCells();
    }
    const { time, timeSecondary } = this.#parts;
    const [primaryNode, secondaryNode] = this.#themeLayout.timeInSecondary
      ? [timeSecondary, time]
      : [time, timeSecondary];
    const seek = this.#sections.seek_bar;
    const canCycle = this.#themeLayout.active && this.#sections.progress?.time_toggle === true
      && seek?.duration_known && !seek.live && !this.#hidesTotalTime();
    for (const [label, value] of [[primaryNode, text], [secondaryNode, secondary]]) {
      const enabled = Boolean(canCycle && value);
      if (label.hasAttribute("role") === enabled) continue;
      if (enabled) {
        label.setAttribute("role", "button");
        label.tabIndex = 0;
      } else {
        label.removeAttribute("role");
        label.removeAttribute("tabindex");
      }
    }
    if (text !== this.#timeText) {
      this.#timeText = text;
      this.#writeTimecode(primaryNode, text);
    }
    if (secondary !== this.#secondaryTimeText) {
      this.#secondaryTimeText = secondary;
      this.#writeTimecode(secondaryNode, secondary);
    }
    for (const clock of [time, timeSecondary]) {
      let separator = clock.previousElementSibling;
      if (!separator?.classList.contains("live-clock-separator")) separator = null;
      const preceding = separator?.previousElementSibling ?? clock.previousElementSibling;
      const mark = clock.getAttribute("data-live-time-separator");
      const separate = this.#root.hasAttribute("data-touch-edge") && mark !== null && clock.textContent
        && Boolean(preceding?.querySelector('button[data-control="live"]:not([hidden])'));
      if (separate) {
        if (separator === null) {
          separator = element("span", { class: "live-clock-separator", "aria-hidden": "true" });
          clock.before(separator);
        }
        separator.dataset.mark = mark;
      } else {
        separator?.remove();
      }
    }
  }

  #timeSeparator(padded = this.#sections.layout?.spacing === undefined) {
    const mark = TIME_SEPARATORS[this.#sections.progress?.time_separator] ?? TIME_SEPARATORS.slash;
    return padded ? ` ${mark} ` : mark;
  }

  #writeTimecode(target, text) {
    const mark = this.#themeLayout.active ? this.#timeSeparator() : " / ";
    const split = mark.length === 1 ? text.indexOf(mark) : -1;
    if (split < 0) {
      this.#writeClock(target, text);
      return;
    }
    const clocks = [text.slice(0, split), text.slice(split + 1)].map((clock) => {
      const node = element("span");
      this.#writeClock(node, clock);
      return node;
    });
    target.replaceChildren(clocks[0], element("span", { class: "separator" }, [mark]), clocks[1]);
  }

  #writeClock(target, text) {
    renderTimecode(target, text, this.#timeCells, (character, cell) => {
      if (cell === null) {
        return document.createTextNode(character);
      }
      const node = element("span", { class: "digit" }, [character]);
      node.style.width = `${cell}em`;
      return node;
    });
  }

  #measureTimeCells() {
    const probe = this.#timeProbe;
    if (probe === null || !this.#connected) {
      return null;
    }
    const size = Number.parseFloat(getComputedStyle(probe).fontSize);
    if (!Number.isFinite(size) || size <= 0) {
      return null;
    }
    const cells = measureDigitCell((digit) => this.#playerRect(probe.children[Number(digit)]).width);
    return cells.cell > 0 ? { cell: cells.cell / size, uniform: cells.uniform } : null;
  }

  #remeasureTimeCells() {
    const text = this.#timeText;
    const secondary = this.#secondaryTimeText;
    this.#timeCells = null;
    this.#timeText = null;
    this.#secondaryTimeText = null;
    this.#renderTime(text ?? "", secondary ?? "");
  }

  #applyProgressAppearance() {
    const progress = this.#sections.progress;
    const seekbar = this.#parts.seekbar;
    const highContrast = this.#contexts().contrast === "high";
    const states = !highContrast && progress?.rest_height_px > 0;
    const shade = highContrast ? undefined : progress?.bottom_shade;
    const root = this.#root;
    root.toggleAttribute("data-progress-states", states);
    root.toggleAttribute("data-bottom-shade", shade?.height > 0);
    if (!states) {
      seekbar.removeAttribute("data-hover");
    }
    if (states) {
      const restOpacity = progress.rest_opacity ?? 0;
      const nearOpacity = progress.near_opacity ?? .2;
      root.style.setProperty("--seek-rest-height", `${progress.rest_height_px}px`);
      root.style.setProperty("--seek-awake-height", `${progress.awake_height_px || progress.rest_height_px}px`);
      root.style.setProperty("--seek-rest-colour", `rgb(255 255 255 / ${restOpacity})`);
      root.style.setProperty("--seek-near-colour", `rgb(255 255 255 / ${nearOpacity})`);
      root.style.setProperty("--seek-tv-rest-colour", `rgb(255 255 255 / ${Math.max(.2, nearOpacity)})`);
      root.style.setProperty("--seek-awake-colour", "rgb(255 255 255 / .3)");
      root.style.setProperty("--seek-buffered-colour", "rgb(255 255 255 / .26)");
      root.style.setProperty("--seek-focus-colour", "rgb(255 255 255 / .36)");
      root.style.setProperty("--seek-knob-diameter", "14px");
      root.style.setProperty("--seek-edge-knob-width", "26px");
      root.style.setProperty("--seek-knob-shadow", "0 2px 6px rgb(0 0 0 / .5)");
      root.style.setProperty("--seek-focus-shadow", "0 0 0 5px rgb(255 255 255 / .3), 0 2px 8px rgb(0 0 0 / .5)");
      root.style.setProperty("--seek-touch-height-increment", "3px");
      root.toggleAttribute("data-rest-markers", restOpacity > 0);
      seekbar.dataset.knob = progress.knob;
      seekbar.dataset.progressRest = progress.rest;
      seekbar.toggleAttribute("data-hide-buffered", progress.show_buffered === false);
      seekbar.toggleAttribute("data-always-awake", progress.wake === "always");
    }
    if (shade?.height > 0) {
      root.style.setProperty("--bottom-shade-base", "rgb(0 0 0 / .68)");
      root.style.setProperty("--bottom-shade-middle", "rgb(0 0 0 / .26)");
      root.style.setProperty("--bottom-shade-height", `${shade.height * 100}%`);
      root.style.setProperty("--bottom-shade-rest", shade.rest_strength);
      root.style.setProperty("--bottom-shade-near", shade.near_strength);
      if (shade.smallest_height > 0) {
        root.style.setProperty("--bottom-shade-smallest-height", `${shade.smallest_height * 100}%`);
      } else {
        root.style.removeProperty("--bottom-shade-smallest-height");
      }
    }
    const dotted = states && progress.ad_marks === "dot";
    if (dotted !== this.#dotted) {
      this.#dotted = dotted;
      this.#renderMarkers();
      this.#paintSeek();
    }
  }

  #renderAdProgress() {
    this.#root.style.setProperty("--ad-glass-surface", "#1a1f35");
    this.#root.style.setProperty("--ad-glass-line", "rgb(255 255 255 / .12)");
    const { adProgress, adRail, adRemaining, adFill, adStatus } = this.#parts;
    const ad = this.#sections.seek_bar?.ad;
    const slot = this.#controlNodes.get("play_pause")?.node.parentElement;
    const placed = slot?.closest(".row, .bar") ?? null;
    if (this.#adBar === null || placed === null) {
      adStatus.remove();
    } else if (adStatus.previousElementSibling !== slot) {
      slot.after(adStatus);
    }
    if (!ad || placed === null) {
      adRemaining.remove();
      adProgress.remove();
      return;
    }
    if (this.#adBar === null) {
      if (adProgress.previousElementSibling !== slot) {
        slot.after(adProgress);
      }
      if (adRail.previousElementSibling !== adRemaining) {
        adRail.before(adRemaining);
      }
      adRemaining.style.fontSize = AD_CLOCK_SIZE;
    } else {
      const track = this.#adBar.thin || this.#adBar.shape.compactActions
        ? adStatus : this.#themeLayout.progress ?? adStatus;
      if (adProgress.previousElementSibling !== track) {
        track.after(adProgress);
      }
      if (adRemaining.parentElement !== adStatus) {
        adStatus.append(adRemaining);
      }
      adRemaining.style.removeProperty("font-size");
    }
    adProgress.setAttribute("aria-label", this.#text("announce.ad_started"));
    const known = ad.duration_us != null;
    const position = Math.max(ad.position_us
      + (ad.rate === 0 ? 0 : ((this.#ui?.now() ?? ad.anchor_us) - ad.anchor_us) * ad.rate), 0);
    const shown = known ? Math.min(position, ad.duration_us) : 0;
    const remaining = known ? formatClock(Math.ceil((ad.duration_us - shown) / 1e6)) : "";
    adFill.style.width = `${known ? percent(shown, ad.duration_us) : 0}%`;
    if (adRemaining.textContent !== remaining) {
      adRemaining.textContent = remaining;
    }
    if (this.#adBar !== null && this.#adText.clock !== remaining.length) {
      this.#adText.clock = remaining.length;
      this.#syncAdBar();
    }
    if (known) {
      adProgress.setAttribute("aria-valuemax", String(Math.round(ad.duration_us / 1e6)));
      adProgress.setAttribute("aria-valuenow", String(Math.round(shown / 1e6)));
      adProgress.setAttribute("aria-valuetext", remaining);
    } else {
      adProgress.removeAttribute("aria-valuemax");
      adProgress.removeAttribute("aria-valuenow");
      adProgress.removeAttribute("aria-valuetext");
    }
  }

  #showsChapters(bar) {
    return chaptersDrawn({
      segments: this.#sections.progress?.segments, live: bar.live, ad: this.#sections.modes?.ad.active === true,
      width: this.#root.clientWidth,
    });
  }

  #renderChapterGaps(range) {
    const { seekbar, track } = this.#parts;
    const progress = this.#sections.progress;
    const width = track.clientWidth;
    const shown = range !== null && this.#showsChapters(range.bar);
    const tv = this.#root.dataset.layout === "tv";
    const gap = chapterGapWidth(progress?.rest_height_px || DEFAULT_TRACK_PX, { tv });
    const gaps = !shown ? [] : chapterGaps(range.bar.chapters ?? [], {
      start: range.start, end: range.end, width, gap,
      clear: adClearSpaces(range.bar.ad_markers ?? [], {
        start: range.start, end: range.end, width, position: range.bar.playhead.position_us,
        dots: this.#dotted, edge: seekbar.closest('[data-region="edge"]') !== null, tv,
        awakeHeight: progress?.awake_height_px || progress?.rest_height_px || DEFAULT_TRACK_PX,
      }),
    });
    const mask = chapterMask(gaps, { width, gap, rtl: this.#parts.controls.dir === "rtl" });
    seekbar.toggleAttribute("data-chapter-gaps", mask !== null);
    if (mask === null) seekbar.style.removeProperty("--chapter-gaps");
    else seekbar.style.setProperty("--chapter-gaps", mask);
  }

  #renderSeek() {
    this.#renderAdProgress();
    const range = this.#seekWindow();
    const parts = this.#parts;
    if (range?.bar.live) {
      this.#root.setAttribute("data-live-time", range.bar.at_live_edge ? "elapsed" : "behind");
    } else {
      this.#root.removeAttribute("data-live-time");
    }
    const splitClock = !this.#themeLayout.combinedTime && this.#sections.progress?.time_mode?.startsWith("split");
    const mark = this.#themeLayout.active && range?.bar.live && !splitClock
      ? this.#timeSeparator(false)
      : null;
    if (range?.bar.live && splitClock) {
      this.#root.style.setProperty("--split-live-clock-width", range.length >= 3600e6 ? "7.4ch" : range.length >= 600e6 ? "5.4ch" : "4.6ch");
    }
    for (const clock of [parts.time, parts.timeSecondary]) {
      if (mark === null) clock.removeAttribute("data-live-time-separator");
      else clock.setAttribute("data-live-time-separator", mark);
    }
    if (range === null) {
      parts.buffered.replaceChildren();
      parts.markers.replaceChildren();
      parts.played.style.width = "0%";
      parts.seekbar.style.removeProperty("--seek-position");
      parts.seekbar.removeAttribute("data-scrub");
      this.#renderTime("");
      return;
    }
    parts.seekbar.toggleAttribute("data-scrub", range.bar.scrub !== null);
    parts.buffered.replaceChildren(...range.bar.buffered_us.map(([from, to]) => {
      const node = element("div", { part: "seekbar-buffered", class: "buffered" });
      node.style.insetInlineStart = `${percent(from - range.start, range.length)}%`;
      node.style.width = `${percent(Math.min(to, range.end) - Math.max(from, range.start), range.length)}%`;
      return node;
    }));
    this.#renderMarkers();
    this.#paintSeek();
  }

  #renderMarkers() {
    const range = this.#seekWindow();
    this.#renderChapterGaps(range);
    if (range === null || range.bar.live) {
      this.#adDots.render([], { document: this.ownerDocument, start: 0, end: 0 });
      this.#parts.markers.replaceChildren();
      return;
    }
    const startSeconds = range.start / 1e6;
    const lengthSeconds = range.length / 1e6;
    this.#adDots.render(this.#dotted ? range.bar.ad_markers ?? [] : [], {
      document: this.ownerDocument, start: range.start, end: range.end,
    });
    const adMarkers = (this.#dotted ? [] : range.bar.ad_markers ?? [])
      .filter((marker) => marker.style === "highlight" && marker.start_us <= range.end
        && marker.start_us + marker.duration_us >= range.start)
      .map((marker) => {
        const node = element("div", { part: "seekbar-ad-marker", class: "ad-marker" });
        node.dataset.occupies = marker.occupies;
        if (marker.played) {
          node.dataset.played = "";
        }
        const from = Math.max(marker.start_us, range.start);
        node.style.insetInlineStart = `${percent(from - range.start, range.length)}%`;
        if (marker.occupies === "range") {
          const to = Math.min(marker.start_us + marker.duration_us, range.end);
          node.style.width = `${percent(to - from, range.length)}%`;
        }
        return node;
      });
    this.#parts.markers.replaceChildren(...adMarkers, ...this.#cueMarkers
      .filter((time) => time >= startSeconds && time <= range.end / 1e6)
      .map((time) => {
        const node = element("div", { part: "seekbar-marker", class: "marker" });
        node.style.insetInlineStart = `${percent(time - startSeconds, lengthSeconds)}%`;
        return node;
      }));
  }

  #paintSeek(previewGeometry) {
    this.#renderAdProgress();
    const range = this.#seekWindow();
    const ui = this.#ui;
    if (range === null || ui === null) {
      this.#resetSeekLine();
      this.#showSeekPreview(false);
      return;
    }
    const { bar } = range;
    let position;
    const finger = this.#pointer?.finger ? this.#pointer
      : this.#wheel?.finger && this.#wheel.state === "drag" ? this.#wheel : null;
    const fingerFraction = finger?.fraction != null ? this.#fractionAt(finger.x, this.#fingerSeekRect()) : null;
    if (fingerFraction !== null) {
      this.#requestLineFrame();
    }
    const landing = this.#seekLanding;
    if (landing !== null && (landing.bar !== this.#sections.seek_bar || globalThis.performance.now() > landing.until)) {
      this.#seekLanding = null;
    }
    const pressFraction = this.#pointer?.fraction === null ? this.#pointer.press : this.#seekLanding?.fraction ?? null;
    if (fingerFraction != null || pressFraction != null) {
      position = range.start + (fingerFraction ?? pressFraction) * range.length;
    } else if (bar.scrub !== null) {
      position = bar.scrub.position_us;
    } else {
      const rate = bar.playhead.rate;
      position = bar.playhead.position_us + (rate === 0 ? 0 : (ui.now() - bar.playhead.anchor_us) * rate);
    }
    const seekPosition = clamp(position, range.start, range.end);
    const atLiveEnd = bar.live && bar.at_live_edge && bar.scrub === null && fingerFraction == null && pressFraction == null;
    const fraction = range.length > 0 ? ((atLiveEnd ? range.end : seekPosition) - range.start) / range.length : 0;
    const parts = this.#parts;
    this.#adDots.paint(seekPosition, {
      rtl: parts.controls.dir === "rtl", edge: parts.seekbar.closest('[data-region="edge"]') !== null,
    });
    this.#drawSeekLine(fraction, seekPosition, range,
      fingerFraction != null || pressFraction != null || bar.scrub !== null, fingerFraction != null);
    parts.seek.value = String(Math.round(fraction * 10_000) / 10_000);
    const seconds = (seekPosition - range.start) / 1e6;
    parts.seekbar.toggleAttribute("data-finger-scrub", fingerFraction != null);
    this.#paintSeekPreview(range, fingerFraction, previewGeometry);
    let text;
    let secondary = "";
    if (bar.live) {
      text = "";
      if (!parts.seekbar.hidden) {
        if (bar.at_live_edge && bar.live_offset_us !== undefined) {
          text = formatClock(Math.round(bar.live_offset_us / 1e6));
        } else if (!bar.at_live_edge) {
          const offset = bar.live_offset_us ?? bar.playhead.position_us - range.end;
          const behind = Math.max(bar.playhead.position_us - position - offset, 0);
          const clock = formatClock(Math.round(behind / 1e6));
          text = this.#text("time.behind_live", { clock });
        }
      }
    } else if (bar.duration_known && !this.#hidesTotalTime()) {
      const themed = this.#themeLayout.active;
      ({ primary: text, secondary } = clockTexts({
        mode: themed ? this.#sections.progress?.time_mode : "elapsed_total",
        position: seconds,
        duration: range.length / 1e6,
        combined: !themed || this.#themeLayout.combinedTime,
        separator: themed ? this.#timeSeparator() : undefined,
        format: formatClock,
      }));
    } else {
      text = formatClock(seconds);
    }
    this.#renderTime(text, secondary);
  }

  #seekPreviewFraction(range, fingerFraction) {
    if (fingerFraction != null) return { fraction: fingerFraction, finger: true };
    if (this.#pointer !== null && this.#pointer.fraction !== null) return { fraction: this.#pointer.fraction, finger: false };
    const tv = this.#layout === "tv";
    const showing = this.#chromeVisible();
    if (showing && this.#pointer === null && this.#seekPoint !== null && this.#previewPoint !== null) {
      return { fraction: this.#previewPoint, finger: false };
    }
    const scrub = range.bar.scrub;
    if (showing && tv && scrub !== null && range.length > 0) {
      return { fraction: clamp((scrub.position_us - range.start) / range.length, 0, 1), finger: false };
    }
    return null;
  }

  #showSeekPreview(shown, finger = false) {
    const node = this.#parts.scrubTime;
    this.#root.toggleAttribute("data-preview-hides-captions",
      shown && hidesCaptionsWhileDragging({ finger, width: this.#root.clientWidth }));
    if (node.hidden === shown) {
      node.hidden = !shown;
      this.#captionLayer?.relayout();
    }
  }

  #paintSeekPreview(range, fingerFraction, geometry) {
    const parts = this.#parts;
    const node = parts.scrubTime;
    const found = this.#seekPreviewFraction(range, fingerFraction);
    const shown = found !== null && !this.#root.hasAttribute("data-ad");
    this.#showSeekPreview(shown, shown && found.finger);
    if (!shown) return;
    const { bar } = range;
    const position = range.start + found.fraction * range.length;
    const tv = this.#layout === "tv";
    const document = this.ownerDocument;
    const time = bar.live
      ? this.#text("time.behind_live", { clock: formatClock(Math.round((range.end - position) / 1e6)) })
      : formatClock(Math.round((position - range.start) / 1e6));
    if (geometry === undefined) {
      const rect = this.#rectReader();
      geometry = { line: rect(parts.seekbar), trackTop: rect(parts.track).top };
    }
    const { line, trackTop } = geometry;
    const ad = !bar.live && adMarkAt(bar.ad_markers ?? [], {
      position, playhead: bar.playhead.position_us, start: range.start, end: range.end, width: line.width,
    });
    writeSeekPreview(node, { time, ad: ad ? this.#text("seek.ad_mark") : "" }, document);
    labelChapter(node, this.#showsChapters(bar) ? chapterTitleAt(bar.chapters ?? [], position) : "", document);
    placeSeekPreview(node, {
      left: seekPreviewLeft(found.fraction, { width: line.width, rtl: parts.controls.dir === "rtl", tv, finger: found.finger }),
      bottom: seekPreviewBottom({
        seekbarBottom: line.bottom, lineTop: trackTop, tv, finger: found.finger,
        edge: parts.seekbar.closest('[data-region="edge"]') !== null,
      }),
      tv,
      reducedMotion: this.#reducesMotion(),
    });
    this.#captionLayer?.updateAvoidance();
  }

  #drawSeekLine(fraction, position, range, held, finger) {
    const parts = this.#parts;
    const point = this.#seekPoint;
    const line = this.#seekLine.update({
      target: fraction,
      value: position,
      ratePerUs: held ? 0 : range.bar.playhead.rate,
      tolerance: SEEK_JUMP_US,
      fractionPerUnit: range.length > 0 ? 1 / range.length : 0,
      pointer: point === null ? null : held ? fraction : point,
      held,
      still: finger || this.#root.hasAttribute("data-ad") || this.#reducesMotion(),
    }, globalThis.performance.now() * 1000);
    parts.played.style.width = `${line.solid * 100}%`;
    if (this.#root.hasAttribute("data-progress-states")) {
      parts.seekbar.style.setProperty("--seek-position", `${line.dot * 100}%`);
      parts.seekbar.toggleAttribute("data-soft", line.soft !== null);
      if (line.soft !== null) {
        parts.seekbar.style.setProperty("--seek-hover", `${Math.max(line.dot, line.soft) * 100}%`);
      }
    }
    if (this.#seekLine.active) {
      this.#requestLineFrame();
    }
  }

  #requestLineFrame() {
    if (this.#lineFrame === null && this.#connected && typeof globalThis.requestAnimationFrame === "function") {
      this.#lineFrame = globalThis.requestAnimationFrame(this.#lineTick);
    }
  }

  #resetSeekLine() {
    this.#seekLine.reset();
    this.#seekLanding = null;
    if (this.#lineFrame !== null) {
      globalThis.cancelAnimationFrame?.(this.#lineFrame);
      this.#lineFrame = null;
    }
  }

  #pointAtSeek(fraction, previewGeometry) {
    if (this.#seekPoint !== fraction) {
      this.#seekPoint = fraction;
      this.#paintSeek(previewGeometry);
    }
  }

  #landSeek(fraction) {
    this.#seekLanding = {
      fraction, bar: this.#sections.seek_bar, until: globalThis.performance.now() + SEEK_LANDING_MS,
    };
  }

  #watchDrags() {
    this.#dragWatch?.abort();
    this.#dragWatch = new AbortController();
    this.#touchPointers.clear();
    const view = this.ownerDocument.defaultView;
    const capture = { capture: true, signal: this.#dragWatch.signal };
    const contains = (event) => event.composedPath().includes(this.#root);
    const consume = (event) => {
      if (event.cancelable) event.preventDefault();
      event.stopPropagation();
    };
    view?.addEventListener("pointerdown", (event) => {
      if (event.pointerType !== "touch") return;
      this.#touchPointers.add(event.pointerId);
      if (this.#volumePress?.type === "touch" && this.#volumePress.id !== event.pointerId) {
        this.#volumePress.multiple = true;
      }
      if (this.#hasTouchDrag() && !contains(event)) consume(event);
    }, capture);
    for (const type of ["pointerup", "pointercancel"]) {
      view?.addEventListener(type, (event) => {
        this.#touchPointers.delete(event.pointerId);
        if (this.#volumeDropped !== null) {
          view.requestAnimationFrame(() => {
            this.#volumeDropped = null;
          });
        }
        if (event.pointerType === "touch" && this.#hasTouchDrag() && !contains(event)) consume(event);
      }, capture);
    }
    view?.addEventListener("pointermove", (event) => {
      if (!this.#hasTouchDrag()) return;
      const owner = this.#pointer?.id ?? this.#volumeDragPointer ?? this.#volumePress?.id;
      if (event.pointerId !== owner || !contains(event)) consume(event);
    }, capture);
    for (const type of ["touchstart", "touchmove", "touchend", "touchcancel"]) {
      view?.addEventListener(type, (event) => {
        if (this.#hasTouchDrag() && !contains(event)) consume(event);
      }, { ...capture, passive: false });
    }
    view?.addEventListener("wheel", (event) => {
      if (!event.ctrlKey && this.#hasTouchDrag()) consume(event);
    }, { ...capture, passive: false });
    view?.addEventListener("keydown", () => {
      this.#volumeDropped = null;
    }, capture);
    view?.addEventListener("pagehide", () => this.#touchPointers.clear(), capture);
    view?.addEventListener("blur", (event) => {
      if (event.target === view) this.#touchPointers.clear();
    }, capture);
    this.ownerDocument.addEventListener("visibilitychange", () => {
      if (this.ownerDocument.hidden) this.#touchPointers.clear();
    }, capture);
    watchDragEnds({
      view: this.ownerDocument.defaultView,
      document: this.ownerDocument,
      signal: this.#dragWatch.signal,
      drag: () => {
        const pointer = this.#pointer;
        return pointer === null ? null : {
          id: pointer.id, type: pointer.type,
          captured: () => this.#parts.seekbar.hasPointerCapture(pointer.id),
        };
      },
      lose: () => this.#endSeek(),
    });
    watchDragEnds({
      view: this.ownerDocument.defaultView,
      document: this.ownerDocument,
      signal: this.#dragWatch.signal,
      drag: () => {
        const held = this.#volumeDrag ?? this.#volumePress;
        const id = this.#volumeDragPointer ?? this.#volumePress?.id;
        return held == null || id == null ? null : {
          id, type: held.type, captured: () => held.node.hasPointerCapture(id),
        };
      },
      lose: () => this.#endVolumeDrag(),
    });
  }

  #syncPlayheadLoop() {
    const bar = this.#sections.seek_bar;
    const visible = this.#root.getAttribute("data-controls") !== "hidden";
    const wanted = this.#ui !== null && this.#connected && visible && bar !== undefined
      && bar.scrub === null && (bar.playhead.rate !== 0 || (bar.ad?.rate ?? 0) !== 0)
      && typeof globalThis.requestAnimationFrame === "function";
    if (wanted && this.#playheadFrame === null) {
      this.#playheadFrame = globalThis.requestAnimationFrame(this.#tick);
    } else if (!wanted && this.#playheadFrame !== null) {
      globalThis.cancelAnimationFrame?.(this.#playheadFrame);
      this.#playheadFrame = null;
    }
  }

  #menuLevel() {
    const menu = this.#sections.menu;
    if (this.#sections.modes?.ad.active || menu === undefined || !menu.open || menu.root === null) {
      return null;
    }
    let node = menu.root;
    const trail = [];
    for (const index of menu.path) {
      node = node.children[index];
      if (node === undefined) {
        return null;
      }
      trail.push(node);
    }
    return { node, trail, highlighted: menu.highlighted };
  }

  #renderMenu() {
    const { menu: container, menuScroll, menuList: list } = this.#parts;
    const level = this.#menuLevel();
    this.#syncVolumePopup();
    if (this.#reducesMotion()) this.#menuMotion.stop();
    if (level === null) {
      if (!this.#menuMotion.leaving) {
        this.#closeMenu();
      }
      return;
    }
    if (this.#menuMotion.leaving) {
      this.#menuMotion.stop();
    }
    container.inert = false;
    const style = this.#applyMenuStyle();
    if (isSheetStyle(style)) {
      this.#renderSheetMenu(style);
      return;
    }
    const menu = this.#sections.menu;
    const plugin = menu.plugin === true;
    container.toggleAttribute("data-plugin", plugin);
    const columns = this.#showsColumns() ? listColumns(menu, level) : null;
    const texts = {
      label: (node) => this.#nodeLabel(node), automatic: (value) => this.#text("menu.quality.auto_now", { value }),
      usualSpeed: () => this.#text("menu.speed.normal"), detailed: this.#showsDetail(),
    };
    const children = (columns === null ? level.node : menu.root).children;
    const statisticsIndex = plugin ? -1 : children.findIndex((child) => child.id === STATISTICS_MENU_ITEM);
    const entries = children.map((child, menuIndex) => {
      if (!plugin && child.id === STATISTICS_MENU_ITEM) {
        return { menuIndex, kind: "command", label: this.#nodeLabel(child), selected: false, value: undefined, icon: "icon.stats" };
      }
      return {
        menuIndex, kind: child.kind, selected: child.selected,
        ...(plugin ? {
          id: child.id, action: child.action === true, disabled: child.disabled === true, answer: child.answer,
        } : {}),
        ...(!plugin && style === "panel" && child.group !== undefined ? { group: child.group, video: child.video } : {}),
        ...(style === "panel" ? menuRowText(child, level.node, texts, plugin)
          : { label: style === "list" && !plugin ? listChoiceLabel(child, texts.label) : texts.label(child) }),
      };
    });
    const choices = (columns?.category?.children ?? []).map((child) => ({
      kind: child.kind, selected: child.selected, label: listChoiceLabel(child, texts.label),
    }));
    if (!plugin && (columns !== null || level.trail.length === 0)) {
      const commands = this.#menuCommands();
      if (style === "panel" && columns === null && statisticsIndex >= 0) {
        entries.splice(statisticsIndex, 0, ...commands);
      } else {
        entries.push(...commands);
      }
    }
    const showBack = columns === null && (level.trail.length > 0 || plugin);
    const title = showBack ? this.#nodeLabel(level.node) : this.#text("control.settings");
    const key = JSON.stringify(columns === null
      ? [style, plugin ? menu.root.id : null, menu.path, showBack, title, level.node.body, level.node.percentage, entries]
      : [style, columns.shown, title, entries, choices]);
    const active = this.#root.getRootNode().activeElement;
    const activeControl = active?.getAttribute("data-menu-control");
    this.#rememberMenuOpener(active);
    container.hidden = false;
    this.#parts.menuClose.setAttribute("aria-label", this.#text("menu.close"));
    list.setAttribute("aria-label", title);
    const rebuilt = key !== this.#menuKey;
    const shown = {
      path: menu.path, category: columns?.shown ?? -1,
      chosen: (columns === null ? entries : choices).findIndex((entry) => entry.kind === "choice" && entry.selected),
    };
    const opening = !this.#menuWasOpen;
    const turns = !opening && (columns === null
      ? this.#menuShown?.path.length !== shown.path.length : this.#menuShown?.category !== shown.category);
    if (opening || turns) {
      this.#menuMotion.stop();
    }
    const options = this.#parts.menuOptions;
    const listChoices = columns === null ? list : options;
    const turn = !turns || !this.#menuMoves(style, "page") ? null
      : columns === null ? this.#takeMenuPage(shown.path) : { past: takeOptions(options) };
    const chooses = !opening && !turns && this.#menuMoves(style, "choice");
    const dot = chooses && style === "list" ? chosenDot(listChoices, this.#playerRect)?.top ?? null : null;
    if (rebuilt) {
      this.#menuKey = key;
      menuScroll.scrollTop = 0;
      this.#removeMenuHeader();
      if (showBack) {
        const back = element("button", { part: "button menu-back", class: "menu-back", type: "button", "aria-label": title, text: `‹ ${title}` });
        if (style !== null) {
          back.replaceChildren(this.#menuIcon("icon.back"), element("span", { class: "menu-label", text: title }));
        }
        menuScroll.insertBefore(back, list);
      } else if (style !== null && columns === null) {
        menuScroll.insertBefore(element("div", { class: "menu-title", "aria-hidden": "true", text: title }), list);
      }
      if (plugin && columns === null) {
        this.#placePluginSummary(level.node);
      }
      this.#renderMenuClose(style);
      const made = entries.map((entry, index) => {
        const role = entry.kind === "submenu" || entry.kind === "command" || entry.action ? "menuitem"
          : entry.kind === "toggle" ? "menuitemcheckbox" : "menuitemradio";
        const properties = { role, tabindex: "-1" };
        if (entry.control !== undefined) {
          properties["data-menu-control"] = String(entry.control);
        } else {
          properties[columns === null ? "data-index" : "data-category"] = String(entry.menuIndex);
        }
        if (entry.kind === "submenu") {
          properties["aria-haspopup"] = "menu";
        } else if (entry.kind !== "command") {
          if (!entry.action) properties["aria-checked"] = String(entry.selected);
        }
        if (entry.disabled) {
          properties["aria-disabled"] = "true";
        }
        if (entry.answer !== undefined) {
          properties["aria-label"] = `${entry.label}, ${this.#text(`menu.plugin.${entry.answer}`)}`;
        }
        if (columns !== null && entry.control === undefined && entry.kind === "submenu") {
          properties["aria-expanded"] = String(index === columns.shown);
          if (index === columns.shown) properties["data-shown"] = "";
        }
        const item = element("li", properties);
        this.#fillMenuItem(item, entry, style, !plugin && entries[index - 1]?.kind === "submenu");
        return item;
      });
      list.replaceChildren(...(style === "panel" && entries.some((entry) => entry.group !== undefined)
        ? this.#groupMenuRows(made, entries, level.node) : made));
      if (columns === null) {
        options.remove();
      } else {
        options.setAttribute("aria-label", this.#nodeLabel(columns.category));
        options.replaceChildren(...choices.map((entry, index) => {
          const item = element("li", {
            role: "menuitemradio", tabindex: "-1", "data-index": String(index), "aria-checked": String(entry.selected),
          });
          this.#fillMenuItem(item, entry, style);
          return item;
        }));
        list.after(options);
      }
    }
    const items = this.#menuItems();
    const rows = columns === null ? items : [...items, ...options.children];
    const kept = this.#menuHighlight === level.highlighted
      ? items.find((item) => activeControl != null && item.getAttribute("data-menu-control") === activeControl)
      : undefined;
    const engineHighlighted = style === "panel"
      ? items.find((item) => item.dataset.index === String(level.highlighted)) : undefined;
    const highlighted = kept ?? engineHighlighted ?? (columns?.inside ? options.children : items)[level.highlighted];
    rows.forEach((item) => {
      item.toggleAttribute("data-highlighted", item === highlighted);
      item.setAttribute("tabindex", item === highlighted ? "0" : "-1");
    });
    const crossed = columns !== null && this.#menuShown?.path.length !== menu.path.length;
    const moved = !this.#menuWasOpen || this.#menuHighlight !== level.highlighted || rebuilt || crossed;
    this.#menuWasOpen = true;
    if (moved || !this.#menuContainsFocus()) this.#focusFromUi(highlighted);
    const current = this.#root.getRootNode().activeElement;
    this.#syncMenuScroll();
    const scroller = columns === null ? menuScroll : current?.parentElement;
    if (list.contains(current) || options.contains(current)) {
      const panel = this.#playerRect(scroller);
      const item = this.#playerRect(current);
      scroller.scrollTop += Math.floor(Math.min(0, item.top - panel.top))
        + Math.ceil(Math.max(0, item.bottom - panel.bottom));
    }
    this.#menuHighlight = level.highlighted;
    this.#syncMenuFade();
    const opens = opening && this.#menuMoves(style, "open");
    if (columns !== null || (style === "list" && opening)) {
      this.#moveColumns(opens, turn, shown, columns === null ? this.#menuHeader()[0] : list, listChoices);
    } else if (opens || turn !== null || (chooses && rebuilt)) {
      this.#moveMenu(opens, turn, shown);
    }
    if (dot !== null && rebuilt) moveDot(this.#menuMotion, listChoices, dot, this.#playerRect);
    this.#menuShown = shown;
    this.#captionLayer?.setAside(captionsBeside(style, {
      tv: this.#layout === "tv", rtl: this.#sections.modes?.rtl === true,
    }));
  }

  #menuItems() {
    return [...this.#parts.menuList.querySelectorAll('[role^="menuitem"]')];
  }

  #groupMenuRows(items, entries, page) {
    const nodes = entries.map((entry) => entry.menuIndex === undefined
      ? undefined : { ...page.children[entry.menuIndex], label: entry.label });
    return groupedRows(items, nodes, {
      title: (key) => this.#text(key),
      nowLine: (node) => this.#text("menu.quality.playing_now", { value: playingText(node?.video) }),
    });
  }

  #menuCommands() {
    const controls = this.#sections.controls?.items ?? [];
    return this.#menuControls().flatMap((name) => {
      const item = controls.find((control) => control.name === name && control.visible && control.enabled);
      if (item === undefined) return [];
      const command = name === "mute" && this.#sections.theme_animations?.settings_menu !== undefined;
      return [{
        control: item.control_id, kind: command ? "command" : "toggle", icon: item.icon_token,
        label: command && item.pressed === true ? this.#text("control.unmute") : this.#label(item.label_key),
        selected: !command && item.pressed === true,
      }];
    });
  }

  #rememberMenuOpener(active) {
    if (this.#menuWasOpen) return;
    const inside = active !== null && active !== undefined && active !== this.#root && this.#root.contains(active);
    this.#menuOpener = inside && !this.#parts.menu.contains(active) ? active : null;
  }

  #renderSheetMenu(style) {
    const { menu: container, menuScroll, menuList: list, menuOptions, menuClose } = this.#parts;
    const menu = this.#sections.menu;
    const view = sheetView(menu);
    if (view === null) return;
    const commands = view.paged ? [] : this.#menuCommands();
    const title = view.paged ? this.#nodeLabel(view.node) : this.#text("control.settings");
    const key = JSON.stringify([style, menu.plugin ? menu.root.id : null, view.paged, title, view.node, commands]);
    container.toggleAttribute("data-plugin", menu.plugin === true);
    const active = this.#root.getRootNode().activeElement;
    const activeControl = active?.getAttribute("data-menu-control");
    this.#rememberMenuOpener(active);
    container.hidden = false;
    menuClose.setAttribute("aria-label", this.#text("menu.close"));
    list.setAttribute("aria-label", title);
    const rebuilt = key !== this.#menuKey;
    const chosen = view.paged ? view.node.children.findIndex((node) => node.kind === "choice" && node.selected) : -1;
    const shown = { path: menu.path, paged: view.paged, chosen };
    const opening = !this.#menuWasOpen;
    const changedPageType = this.#menuShown?.paged !== view.paged;
    const turns = !opening && (changedPageType || (view.paged && this.#menuShown.path.length !== shown.path.length));
    if (opening || turns) {
      this.#menuMotion.stop();
    }
    const turn = turns && this.#menuMoves(style, "page") ? this.#takeMenuPage(shown.path) : null;
    if (turn !== null && changedPageType) turn.forwards = view.paged;
    if (rebuilt) {
      this.#menuKey = key;
      const scrolled = turns || opening ? 0 : menuScroll.scrollTop;
      this.#removeMenuHeader();
      menuOptions.remove();
      const icon = (token) => this.#menuIcon(token);
      const tools = {
        style, element, icon, label: (node) => this.#nodeLabel(node), text: (name, args) => this.#text(name, args),
      };
      if (view.paged) {
        const back = element("button", { part: "button menu-back", class: "menu-back", type: "button", "aria-label": title }, [
          this.#menuIcon("icon.back"), element("span", { class: "menu-label", text: title }),
        ]);
        back.firstChild.classList.add("icon-mirrors");
        menuScroll.insertBefore(back, list);
        if (menu.plugin) {
          this.#placePluginSummary(view.node);
        }
      } else {
        menuScroll.insertBefore(element("div", { class: "menu-title", "aria-hidden": "true", text: title }), list);
      }
      this.#renderMenuClose(style);
      list.classList.toggle("menu-blocks", !view.paged);
      list.replaceChildren(...(view.paged ? sheetPageContent(view.node, tools) : sheetContent(view.node, commands, tools)));
      menuScroll.scrollTop = scrolled;
    }
    const items = [...list.querySelectorAll('[role^="menuitem"]')];
    const spot = `${menu.path.join()}:${menu.highlighted}`;
    const kept = this.#menuHighlight === spot
      ? items.find((item) => activeControl != null && item.getAttribute("data-menu-control") === activeControl)
      : undefined;
    const highlighted = kept ?? sheetHighlight(list, menu, view) ?? items[0];
    items.forEach((item) => {
      item.toggleAttribute("data-highlighted", item === highlighted);
      item.setAttribute("tabindex", item === highlighted ? "0" : "-1");
    });
    const moved = opening || this.#menuHighlight !== spot || rebuilt;
    this.#menuWasOpen = true;
    if (moved || !this.#menuContainsFocus()) this.#focusFromUi(highlighted);
    this.#syncMenuScroll();
    if (highlighted !== undefined && moved) {
      const panel = this.#playerRect(menuScroll);
      const item = this.#playerRect(highlighted);
      menuScroll.scrollTop += Math.floor(Math.min(0, item.top - panel.top))
        + Math.ceil(Math.max(0, item.bottom - panel.bottom));
    }
    this.#menuHighlight = spot;
    this.#syncMenuFade();
    if (opening && this.#menuMoves(style, "open")) {
      this.#menuToggled = true;
      this.#menuMotion.open({
        menu: container, style, gear: this.#menuGear(), vanished: this.#menuCovers(),
        mirrored: this.#sections.modes?.rtl === true,
      });
    } else if (turn !== null) {
      this.#moveMenu(false, turn, shown);
    } else if (!opening && !turns && rebuilt && chosen >= 0 && chosen !== this.#menuShown?.chosen
        && this.#menuMoves(style, "choice")) {
      this.#menuMotion.choose(list.querySelector(`[data-index="${chosen}"] .icon`));
    }
    this.#menuShown = shown;
    this.#captionLayer?.setAside(captionsBeside(style, {
      tv: this.#layout === "tv", rtl: this.#sections.modes?.rtl === true,
    }));
  }

  #fillMenuItem(item, entry, style, divided) {
    item.toggleAttribute("data-action", entry.action === true);
    if (style === "panel") {
      this.#fillMenuRow(item, entry, divided);
      return;
    }
    if (style !== "list") {
      item.textContent = entry.label;
      return;
    }
    const label = element("span", { class: "menu-label", text: entry.label });
    if (entry.action || !item.hasAttribute("data-index")) {
      item.replaceChildren(label);
      return;
    }
    item.replaceChildren(element("span", { class: "menu-dot", "aria-hidden": "true" }),
      label, ...this.#menuAnswer(entry));
  }

  #moveColumns(opening, turn, shown, categories, options) {
    const { menu, menuScroll } = this.#parts;
    const motion = this.#menuMotion;
    if (opening) {
      this.#menuToggled = true;
      motion.open({ menu, style: "list", gear: null, vanished: this.#menuCovers() });
      openList(motion, { categories, options, mirrored: this.#sections.modes?.rtl === true });
    } else if (turn !== null) {
      turnList(motion, {
        scroller: menuScroll, categories, options, past: turn.past,
        down: shown.category > this.#menuShown.category, from: this.#menuShown.category,
      });
    }
  }

  #menuMoves(style, slot) {
    return menuMoves(style, this.#sections.theme_animations?.animations, slot)
      && this.#contexts().motion !== "reduced" && !this.#root.hasAttribute("data-ad")
      && typeof this.#parts.menu.animate === "function";
  }

  #menuGear() {
    const gear = this.#controlNodes.get("settings")?.node;
    return this.#visibleControl(gear) ? gear.querySelector(".icon") : null;
  }

  #menuCovers() {
    const { controls, captions, topRegions, centreRegions } = this.#parts;
    return this.#hidesControls() || this.#parts.menu.getAttribute("data-menu-style") === "list"
      ? [controls, topRegions, centreRegions, captions] : [];
  }

  #showsColumns() {
    const menu = this.#parts.menu;
    return menu.getAttribute("data-menu-style") === "list" && !menu.hasAttribute("data-plugin");
  }

  #closeMenu() {
    const container = this.#parts.menu;
    const moves = this.#menuWasOpen && this.#menuMoves(container.getAttribute("data-menu-style"), "close");
    container.hidden = true;
    this.#menuKey = "";
    this.#menuHighlight = -1;
    this.#menuShown = null;
    this.#captionLayer?.setAside(null);
    if (this.#menuWasOpen) {
      this.#menuMotion.stop();
      this.#menuWasOpen = false;
      const opener = this.#menuOpener;
      this.#menuOpener = null;
      if (!container.inert) {
        this.#restoreFocusAfterMenu(opener);
      }
    }
    if (!moves) {
      this.#emptyMenu();
      return;
    }
    const gear = container.getAttribute("data-menu-style") === "list" ? null : this.#menuGear();
    container.hidden = false;
    this.#menuToggled = true;
    this.#menuMotion.close({
      menu: container, style: container.getAttribute("data-menu-style"), gear, appeared: this.#menuCovers(),
      mirrored: this.#sections.modes?.rtl === true, done: () => this.#emptyMenu(),
    });
  }

  #emptyMenu() {
    const container = this.#parts.menu;
    container.hidden = true;
    container.inert = false;
    this.#parts.menuList.replaceChildren();
    this.#parts.menuOptions.replaceChildren();
    this.#parts.menuOptions.remove();
    this.#removeMenuHeader();
  }

  #menuHeader() {
    return [...this.#parts.menuScroll.querySelectorAll(
      ":scope > :is(.menu-back, .menu-title, .menu-panel-summary)",
    )];
  }

  #placePluginSummary(node) {
    const { menuList, menuScroll } = this.#parts;
    const summary = pluginPanelSummary(node, element, (name, args) => this.#text(name, args));
    if (summary !== null) {
      menuList.setAttribute("aria-describedby", summary.id);
      menuScroll.insertBefore(summary, menuList);
    }
  }

  #removeMenuHeader() {
    this.#parts.menuList.removeAttribute("aria-describedby");
    for (const node of this.#menuHeader()) {
      node.remove();
    }
  }

  #menuGone() {
    return this.#parts.menu.hidden || this.#menuMotion.leaving;
  }

  #takeMenuPage(path) {
    const { menu, menuScroll, menuList } = this.#parts;
    const height = this.#menuMotion.height(menu);
    const top = `${-menuScroll.scrollTop}px`;
    const rows = menuList.cloneNode(false);
    rows.removeAttribute("aria-describedby");
    rows.append(...menuList.children);
    const header = this.#menuHeader();
    header.find((node) => node.classList.contains("menu-panel-summary"))?.removeAttribute("id");
    const past = element("div", { class: "menu-past", "aria-hidden": "true", inert: "" }, [...header, rows]);
    past.style.top = top;
    return { past, height, forwards: path.length > this.#menuShown.path.length };
  }

  #moveMenu(opening, turn, shown) {
    const { menu, menuScroll, menuList } = this.#parts;
    if (opening) {
      this.#menuToggled = true;
      this.#menuMotion.open({
        menu, style: menu.getAttribute("data-menu-style"), gear: this.#menuGear(), vanished: this.#menuCovers(),
      });
    } else if (turn !== null) {
      this.#menuMotion.turn({
        menu, scroller: menuScroll, ...turn, content: [...this.#menuHeader(), menuList],
        mirrored: this.#sections.modes?.rtl === true,
        scale: menuTransitionScale({
          tv: this.#layout === "tv", style: menu.getAttribute("data-menu-style"),
        }),
      });
    } else if (shown.chosen >= 0 && shown.chosen !== this.#menuShown?.chosen) {
      this.#menuMotion.choose(this.#menuItems()[shown.chosen]?.querySelector(".icon"));
    }
  }

  #applyMenuStyle() {
    const root = this.#root;
    const style = menuStyle(this.#sections.theme_animations?.settings_menu);
    const menu = this.#parts.menu;
    if (style === "list") menu.dir = this.#sections.modes?.rtl === true ? "rtl" : "ltr";
    else menu.removeAttribute("dir");
    this.#parts.menuList.classList.toggle("menu-options", style === "list" && this.#sections.menu.plugin === true);
    if (isSheetStyle(style)) {
      applySheetMenu(menu, style, {
        tv: this.#layout === "tv", touch: this.#layout === "mobile",
        portrait: this.#visibleHeight() > root.clientWidth,
        small: root.hasAttribute("data-width-small"), compact: root.hasAttribute("data-width-compact"),
        narrow: root.hasAttribute("data-width-narrow"), mirrored: this.#sections.modes?.rtl === true,
        rows: this.#bottomRows(), fixedLive: this.#fixedLive(),
      });
      return style;
    }
    clearSheetMenu(menu);
    this.#parts.menuList.classList.remove("menu-blocks");
    if (style === "list") {
      const portrait = this.#visibleHeight() > root.clientWidth;
      menu.setAttribute("data-menu-style", style);
      menu.toggleAttribute("data-portrait", portrait);
      applyListMenu(menu, {
        tv: this.#layout === "tv", touch: this.#layout === "mobile", portrait,
        small: root.hasAttribute("data-width-small"), mirrored: this.#sections.modes?.rtl === true,
        narrow: this.#sections.menu?.plugin !== true && root.hasAttribute("data-width-narrow"),
      });
      return style;
    }
    applyMenuStyle(menu, style, {
      tv: this.#layout === "tv", touch: this.#layout === "mobile",
      portrait: this.#visibleHeight() > root.clientWidth,
      rows: this.#bottomRows(), fixedLive: this.#fixedLive(),
    });
    return style;
  }

  #bottomRows() {
    return this.#sections.layout?.regions.find(({ region }) => region === "bottom")?.rows.length ?? 0;
  }

  #fixedLive() {
    const range = this.#seekWindow();
    return range !== null && liveKind({ live: range.bar.live, start: range.start, end: range.end }) === "fixed";
  }

  #menuIcon(token) {
    const icon = iconNode();
    this.#setIcon(icon, token);
    return icon;
  }

  #renderMenuClose(style) {
    const close = this.#parts.menuClose;
    if (style === null) {
      close.textContent = "×";
    } else {
      close.replaceChildren(this.#menuIcon("icon.close"));
    }
  }

  #menuAnswer(entry) {
    return entry.answer === undefined ? [] : [element("span", {
      class: "menu-answer", "data-answer": entry.answer,
      text: this.#text(`menu.plugin.${entry.answer}`),
    })];
  }

  #fillMenuRow(item, entry, divided) {
    const label = element("span", { class: "menu-label", text: entry.label });
    const text = entry.value === undefined ? [] : [element("span", { class: "menu-label", text: entry.value })];
    const tag = entry.tag === undefined ? [] : [element("span", { class: "menu-tag", text: entry.tag })];
    const answer = this.#menuAnswer(entry);
    item.toggleAttribute("data-action", entry.action === true);
    if (entry.action) {
      item.replaceChildren(label, ...answer);
      return;
    }
    if (entry.kind === "submenu") {
      item.replaceChildren(label, element("span", { class: "menu-value" }, [...text, ...tag, this.#menuIcon("icon.chevron")]));
      return;
    }
    const icon = entry.icon === undefined && !entry.selected ? iconNode() : this.#menuIcon(entry.icon ?? "icon.check");
    if (entry.icon === undefined && !entry.selected) {
      icon.setAttribute("data-drawn", "");
    }
    item.replaceChildren(icon, label, ...tag, ...answer,
      ...(text.length === 0 ? [] : [element("span", { class: "menu-value" }, text)]));
    item.toggleAttribute("data-break", divided === true);
  }

  #syncMenuScroll() {
    const { menu, menuScroll } = this.#parts;
    menuScroll.toggleAttribute("data-scrollable", !menu.hidden && !this.#showsColumns()
      && menuScroll.scrollHeight > menuScroll.clientHeight);
  }

  #syncMenuFade() {
    const { menu, menuScroll, menuList, menuOptions } = this.#parts;
    const columns = this.#showsColumns();
    for (const node of [menuScroll, menuList, menuOptions]) {
      const threshold = node === menuScroll && menu.getAttribute("data-menu-style") === "panel"
        ? playerWidthMetrics.panelFadeOverflow : 1;
      node.toggleAttribute("data-more", (node === menuScroll) !== columns
        && node.scrollHeight - node.scrollTop - node.clientHeight > threshold);
    }
  }

  #menuContainsFocus() {
    const active = this.#root.getRootNode().activeElement;
    return this.#parts.menu.contains(active) && this.#visibleControl(active);
  }

  #restoreFocusAfterMenu(opener) {
    const active = this.#root.getRootNode().activeElement;
    if (active !== this.#root && this.#root.contains(active) && this.#visibleControl(active)) {
      return;
    }
    if (this.#visibleControl(opener)) {
      this.#focusFromUi(opener);
      return;
    }
    const target = this.#sections.focus?.target;
    const entry = target === null || target === undefined ? undefined : this.#controlNodes.get(target);
    const focusable = entry?.input ?? entry?.node;
    this.#focusFromUi(this.#visibleControl(focusable) ? focusable : this.#compactFocusTarget());
  }

  #focusFromUi(target) {
    if (target && this.dispatchEvent(new Event("beforeuifocus", { cancelable: true }))) {
      target.focus({ preventScroll: true });
    }
  }

  #applyFocus() {
    const active = this.#root.getRootNode().activeElement;
    if (this.#hiddenFocus !== null || (active === null && !this.#pageHasNoFocus())) {
      return;
    }
    const target = this.#sections.focus?.target;
    if (target === null || target === undefined || this.#menuLevel() !== null || !this.#parts.error.hidden) {
      return;
    }
    const entry = this.#controlNodes.get(target);
    if (entry === undefined || !this.#visibleControl(entry.input ?? entry.node)) {
      return;
    }
    const focusable = entry.input ?? entry.node;
    if (active !== null && this.adContainer.contains(active)) {
      return;
    }
    if (active !== focusable) {
      this.#focusFromUi(focusable);
    }
  }

  #moveMenuWidthFocus(target, direction) {
    const style = this.#parts.menu.getAttribute("data-menu-style");
    if (isSheetStyle(style)) {
      return this.#moveSheetCommandFocus(target, direction, style);
    }
    const items = this.#menuItems();
    const index = items.indexOf(target);
    if (direction > 1 && this.#showsColumns()) {
      return false;
    }
    if (index < 0 || direction > 1) {
      return target.hasAttribute?.("data-menu-control") === true
        && direction === (this.#sections.modes?.rtl ? 2 : 3);
    }
    const offset = direction === 0 ? -1 : 1;
    const next = items[(index + offset + items.length) % items.length];
    const engineHighlighted = style === "panel"
      ? items.find((item) => item.dataset.index === String(this.#menuHighlight)) : items[this.#menuHighlight];
    const local = next.hasAttribute("data-menu-control")
      || (target.hasAttribute("data-menu-control") && next === engineHighlighted);
    if (!local) {
      return false;
    }
    this.#moveHighlight(target, next);
    return true;
  }

  #moveSheetCommandFocus(target, direction, style) {
    const { menuList } = this.#parts;
    const menu = this.#sections.menu;
    const step = sheetCommandStep(menuList, menu, target, {
      direction, style, mirrored: this.#sections.modes?.rtl === true,
    });
    if (step === null) return false;
    const view = step === "engine" ? sheetView(menu) : null;
    const next = step === "engine" ? sheetHighlight(menuList, menu, view) : step;
    if (next !== null) this.#moveHighlight(target, next);
    return true;
  }

  #moveHighlight(from, to) {
    from.tabIndex = -1;
    from.removeAttribute("data-highlighted");
    to.tabIndex = 0;
    to.setAttribute("data-highlighted", "");
    to.focus();
  }

  #renderAnnouncements() {
    const queue = this.#sections.announcements?.queue ?? [];
    for (const entry of queue) {
      if (entry.sequence <= this.#announced) {
        continue;
      }
      this.#announced = entry.sequence;
      const region = entry.politeness === "assertive" ? this.#parts.assertiveLive : this.#parts.politeLive;
      this.#lastAnnouncement = { region, key: entry.key, args: entry.args };
      region.textContent = this.#text(entry.key, entry.args);
    }
  }

  #onEffect(effect) {
    if (effect.kind === LuxUiEffect.REQUEST_PRESENTATION) {
      this.#requestPresentation(effect.presentation);
    } else if (effect.kind === LuxUiEffect.SET_CAPTION_MIRRORING) {
      this.#setCaptionMirroring(effect.enabled);
    } else if (effect.kind === LuxUiEffect.PLAY_NEXT) {
      this.#playNext();
    } else if (effect.kind === LuxUiEffect.MENU_CHOICE && effect.text === STATISTICS_MENU_ITEM) {
      this.#send("STATISTICS_CLOSE");
      this.#showStatistics(true);
    }
    this.dispatchEvent(new CustomEvent("uieffect", { detail: effect }));
  }

  #requestPresentation(mode) {
    const controller = this.#presentationController;
    let request;
    const transition = this.#fullscreenFromSlide && !this.#reducesMotion()
      ? (change) => this.#animatePageFullscreen(change, true) : undefined;
    if (mode === 2) {
      request = controller.enterPictureInPicture();
    } else if (mode === 1) {
      request = this.#fullscreenFromSlide
        ? controller.enterFullscreen(undefined, transition, true) : this.requestFullscreen();
    } else {
      request = controller.exitPictureInPicture().then(() => transition === undefined
        ? this.exitFullscreen() : controller.exitFullscreen(transition));
    }
    request.then(
      () => controller.sync(false),
      () => controller.sync(true),
    );
  }

  #requestNativeFullscreen(options) {
    const request = this.ownerDocument.fullscreenEnabled && super.requestFullscreen
      ? super.requestFullscreen : super.webkitRequestFullscreen;
    if (request === undefined) {
      return Promise.reject(new DOMException("Fullscreen is not available", "NotSupportedError"));
    }
    return Promise.resolve(request.call(this, options));
  }

  #reportFullscreenAvailability() {
    this.#reportPresentationAvailability("FULLSCREEN", this.fullscreenMode !== null);
  }

  #reportPresentationAvailability(mode, available) {
    const ui = this.#ui;
    if (ui === null || this.#reportedPresentationAvailability.get(mode) === available) {
      return;
    }
    this.#reportedPresentationAvailability.set(mode, available);
    try {
      ui.reportPresentationAvailable?.(mode, available);
    } catch (error) {
      this.#reportUiError(error);
    }
  }

  #reportPresentation(presentation) {
    const nativeFullscreen = presentation === "fullscreen"
      && this.#presentationController.fullscreenMode === FullscreenMode.NATIVE_VIDEO;
    this.#setNativeCaptionMirroring(nativeFullscreen);
    this.#syncErrorExit();
    try {
      this.#ui?.notifyPresentation(PRESENTATION_NAMES[presentation]);
    } catch (error) {
      this.#reportUiError(error);
    }
    this.#renderChrome();
    if (this.#presentation !== presentation) {
      this.#presentation = presentation;
      this.dispatchEvent(new Event("presentationchange"));
    }
  }

  #reportInput(kind) {
    if (this.#ui !== null && this.#inputKind !== kind) {
      this.#inputKind = kind;
      this.#send("USE_INPUT", { argument: INPUT_KINDS[kind] });
    }
  }

  #usePointer(pointerType) {
    if (this.#ui === null || this.#pointer !== null
      || (pointerType !== "touch" && pointerType !== "mouse" && pointerType !== "pen")) {
      return;
    }
    const touch = pointerType === "touch";
    this.#reportInput(touch ? "touch" : "pointer");
    const changed = this.#root.hasAttribute("data-touch-input") !== touch;
    this.#root.toggleAttribute("data-touch-input", touch);
    if (changed) {
      this.#renderCentrePlay();
      this.#scheduleFit();
    }
    if (touch) {
      this.#pinPointer(false);
    }
    const density = touch && this.#layout === "desktop";
    if (this.#root.hasAttribute("data-touch-density") !== density) {
      this.#root.toggleAttribute("data-touch-density", density);
      this.#renderLayout();
      this.#reportEnvironment();
      this.#scheduleFit();
    }
  }

  #pinPointer(pinned) {
    if (this.#pointerOverChrome !== pinned) {
      this.#pointerOverChrome = pinned;
      this.#send(pinned ? "POINTER_ENTERED" : "POINTER_LEFT");
    }
  }

  #isOverChrome(target) {
    const { controls, topRegions, centreRegions, minimalChrome } = this.#parts;
    return target instanceof Node && [controls, topRegions, centreRegions, minimalChrome].some((chrome) => chrome.contains(target));
  }

  #onPointerMove(event) {
    if ((event.pointerType !== "mouse" && event.pointerType !== "pen")
        || (this.#pointer !== null && this.#pointer.id !== event.pointerId)) {
      return;
    }
    if (event.pointerType === "mouse") this.#root.removeAttribute("data-cursor-hidden");
    if (this.#wheel?.finger && this.#wheel.state === "drag") {
      return;
    }
    if (this.#pointer === null && event.buttons === 0
      && (event.pointerType !== "mouse" || this.#cursorEvent === event)) {
      this.#usePointer(event.pointerType);
    }
    if (this.#root.hasAttribute("data-touch-input")) {
      return;
    }
    if (this.#pointerOutsidePlayer) {
      this.#pointerOutsidePlayer = false;
      this.#send("POINTER_ENTERED_PLAYER");
    }
    this.#pinPointer(this.#isOverChrome(event.target));
    if (event.timeStamp - this.#lastActivity < ACTIVITY_INTERVAL_MS) {
      return;
    }
    this.#lastActivity = event.timeStamp;
    this.#send("POINTER_ACTIVITY");
  }

  #onChromePointerBoundary(event, entering) {
    if ((event.pointerType === "mouse" || event.pointerType === "pen")
        && (this.#pointer === null || this.#pointer.id === event.pointerId)
        && !this.#root.hasAttribute("data-touch-input")) {
      this.#pinPointer(entering || this.#isOverChrome(event.relatedTarget));
    }
  }

  #clickPointerType(event) {
    if (event.detail === 0) {
      return "mouse";
    }
    if (event.sourceCapabilities?.firesTouchEvents === true) {
      return "touch";
    }
    return this.#releasedPointerType || event.pointerType || "mouse";
  }

  #surfaceDeviceClass() {
    if (this.#layout === "tv") {
      return "tv";
    }
    if (!globalThis.matchMedia?.("(pointer: coarse)").matches) {
      return "desktop";
    }
    const shortEdge = Math.min(globalThis.screen.width, globalThis.screen.height);
    return shortEdge < PHONE_SHORT_EDGE_PX ? "phone" : "tablet";
  }

  #toggleFromCentre(event) {
    if (this.#ui === null || this.#pointer !== null || this.#sections.menu?.open === true
        || event.timeStamp - this.#swipedAt < SWIPE_CLICK_GUARD_MS) {
      return false;
    }
    this.#surfaceTap = null;
    this.#send("TOGGLE_PLAY");
    return true;
  }

  #renderCentrePlay() {
    const root = this.#root;
    const layout = this.#sections.layout;
    const kind = this.#themeLayout.active ? layout?.centre_play : undefined;
    const modes = this.#fault === null ? this.#sections.modes : undefined;
    const touch = root.hasAttribute("data-touch-input");
    const canCentre = kind !== undefined && !root.hasAttribute("data-width-narrow")
      && !root.hasAttribute("data-width-minimal") && this.#layout !== "tv"
      && modes !== undefined && !modes.ad.active && !modes.pip.suspended
      && this.#parts.stats.hidden && this.#parts.upNext.hidden;
    const preference = this.#setting("ui.touch.play_button");
    const centre = touch && canCentre && preference !== "bar";
    const only = centre && preference === "centre" && modes.phase !== "ended";
    const keepBarReplay = this.#layout === "tv" && root.hasAttribute("data-compact-player")
      && root.hasAttribute("data-compact-replay");
    const replayOnly = touch && !keepBarReplay && modes?.phase === "ended" && !this.#parts.replayOverlay.hidden
      && this.#parts.upNext.hidden && this.#parts.stats.hidden && !modes.ad.active;
    root.toggleAttribute("data-touch-centre-only", only || replayOnly);
    const disc = kind === "disc" || kind === "glass";
    root.toggleAttribute("data-minimal-disc", disc);
    if (disc) {
      for (const [property, value] of Object.entries(MINIMAL_DISC)) {
        root.style.setProperty(property, value);
      }
    }
    const { node } = this.#centrePlay;
    const wasShown = !node.hidden;
    const control = this.#sections.controls?.items.find(({ name }) => name === "play_pause");
    this.#centrePlay.render({
      kind: !touch || centre ? kind : undefined,
      control,
      label: control === undefined ? "" : this.#label(control.label_key),
      modes,
      touch: centre,
      only,
      covered: !this.controls || !this.#parts.stats.hidden || this.#sections.menu?.open === true,
      player: {
        width: root.clientWidth,
        tv: root.dataset.layout === "tv",
        upright: root.hasAttribute("data-upright"),
        edge: layout?.regions.some(({ region }) => region === "edge") === true,
      },
    });
    if (this.#menuToggled && wasShown === node.hidden) {
      this.#menuMotion.centre(node, wasShown === false);
    }
    this.#menuToggled = false;
    this.#renderSkipFeedback();
  }

  #renderSkipFeedback() {
    const layout = this.#sections.layout;
    const themed = this.#themeLayout.active;
    const modes = this.#fault === null ? this.#sections.modes : undefined;
    if (layout?.skip_feedback === undefined || modes === undefined || modes.ad.active) {
      this.#skipFeedback?.clear();
      return;
    }
    this.#skipFeedback ??= new SkipFeedback({ document: this.ownerDocument, root: this.#root });
    if (modes.skip === undefined && this.#skipFeedback.node === null) return;
    const root = this.#root;
    const height = this.#visibleHeight();
    const { top } = this.#playerRect(root);
    const regions = themed ? layout.regions : [];
    const themedBar = regions.length === 0 ? null : root.querySelector('.region[data-region="bottom"]');
    const bar = themed ? themedBar : this.#parts.progress;
    const barTop = bar === null ? 0 : this.#playerRect(bar).top;
    const controlHeight = barTop > top ? Math.max(0, top + height - barTop) : 0;
    const shown = this.controls && this.#chromeVisible();
    const play = !themed || layout.centre_play === undefined ? null : centrePlaySizes(layout.centre_play, {
      width: root.clientWidth, tv: false, edge: false, upright: root.hasAttribute("data-upright"),
    });
    const progress = this.#sections.progress;
    this.#skipFeedback.render({
      skip: modes.skip,
      look: layout.skip_feedback,
      material: layout.centre_play === "disc" || layout.centre_play === "glass" ? layout.centre_play : "bare",
      menu: this.#sections.theme_animations?.settings_menu ?? "panel",
      barHeight: progress?.rest_height_px || 4,
      player: {
        width: root.clientWidth,
        height,
        upright: root.hasAttribute("data-upright"),
        edge: regions.some(({ region }) => region === "edge"),
        playSize: play?.box ?? 0,
        playTop: play === null ? .5 : parseFloat(play.top) / 100,
        captionRest: this.#captionPlacement(true)?.bottom ?? controlHeight,
        clearBottom: height - (shown ? controlHeight : 0),
        statistics: !this.#parts.stats.hidden,
      },
    });
  }

  #onSurfaceClick(event) {
    if (this.#pointer !== null) {
      return;
    }
    const previous = this.#surfaceTap;
    const pointerType = this.#clickPointerType(event);
    this.#surfaceTap = null;
    if (this.#ui === null || event.timeStamp - this.#swipedAt < SWIPE_CLICK_GUARD_MS) {
      return;
    }
    if (this.#sections.menu?.open === true) {
      this.#send("BACK");
      return;
    }
    const isTouch = pointerType === "touch";
    const togglePlay = !isTouch || this.#setting("ui.touch.picture_tap") === "play_pause";
    const deviceClass = this.#layout === "desktop" && !isTouch ? "desktop" : this.#surfaceDeviceClass();
    const devices = this.#setting("ui.double_tap_seek.devices");
    if (event.detail > 0 && !this.#sections.modes?.ad.active
        && (devices.includes(deviceClass) || (isTouch && devices.includes("touch")))) {
      const space = this.#rotationSpace();
      const rect = this.#rectReader(space)(event.currentTarget);
      const { clientX: x, clientY: y } = this.#playerPoint(event, space);
      const fraction = (x - rect.left) / rect.width;
      const step = isTouch ? (fraction < .35 ? -1 : fraction > .65 ? 1 : 0) : (fraction < .5 ? -1 : 1);
      if (rect.width > 0 && step !== 0) {
        const elapsed = event.timeStamp - previous?.time;
        const withinInterval = isTouch ? elapsed < TOUCH_DOUBLE_TAP_INTERVAL_MS : elapsed <= DOUBLE_TAP_INTERVAL_MS;
        if (previous?.step === step && previous.pointerType === pointerType && withinInterval
            && Math.hypot(x - previous.x, y - previous.y) <= DOUBLE_TAP_DISTANCE_PX) {
          if (previous.toggledPlay) this.#send("TOGGLE_PLAY");
          this.#send("SEEK_STEPS", isTouch
            ? { argument: step, value: previous.chromeVisible ? 1 : -1 } : { argument: step });
          return;
        }
        this.#surfaceTap = { step, pointerType, x, y, time: event.timeStamp,
          chromeVisible: this.#chromeVisible(), toggledPlay: togglePlay };
      }
    }
    this.#send(togglePlay ? "TOGGLE_PLAY" : "TOGGLE_CONTROLS");
  }

  #syncSlideScroll() {
    const enabled = this.#connected && this.#ui !== null && this.#setting("ui.fullscreen.swipe_gesture") === true;
    if (enabled === this.#slideScrollEnabled) return;
    this.#slideScrollEnabled = enabled;
    if (enabled) {
      this.#parts.surface.addEventListener("touchmove", this.#onSlideTouchMove, { passive: false });
    } else {
      this.#parts.surface.removeEventListener("touchmove", this.#onSlideTouchMove);
      if (this.#slide !== null) this.#swipedAt = globalThis.performance.now();
      this.#resetSlide();
    }
  }

  #canSlide() {
    const modes = this.#sections.modes;
    const playbackVisible = modes?.phase === "playing" || modes?.phase === "paused"
      || (modes?.phase === "buffering" && !modes.spinner);
    return this.#slideScrollEnabled && this.#pointer === null && this.#adBreak === null
      && playbackVisible && !modes.ad.active && this.#parts.error.hidden
      && !this.#sections.menu?.open && this.#menuGone()
      && this.#parts.stats.hidden && !this.#statisticsEntry.open
      && this.#presentationController.presentation !== "picture_in_picture";
  }

  #onSurfacePointerDown(event) {
    if (event.pointerType === "touch" && this.#slideWheel !== null) this.#cancelSlide(event.timeStamp);
    if (!this.#canSlide()) return;
    const fullscreen = this.#presentationController.presentation === "fullscreen";
    const bounds = fullscreen ? this.#playerRect(this.#root) : null;
    if (!this.#swipe.begin(event, fullscreen, bounds, this.#playerPoint(event))) return;
    const abort = new AbortController();
    this.#slideContact = { id: event.pointerId, controller: abort };
    this.ownerDocument.addEventListener("pointerdown", (next) => {
      if (next.pointerType === "touch" && next.pointerId !== event.pointerId) {
        this.#cancelSlide(next.timeStamp);
      }
    }, { capture: true, signal: abort.signal });
  }

  #clearSlideContact() {
    this.#slideContact?.controller.abort();
    this.#slideContact = null;
  }

  #onSlideTouchMove = (event) => {
    if (this.#slideContact === null) return;
    if (event.touches.length > 1) {
      this.#cancelSlide(event.timeStamp);
    } else if (event.cancelable && event.touches.length === 1 && this.#swipe.blocksScroll(this.#playerPoint(event.touches[0]))) {
      event.preventDefault();
    }
  };

  #onSlideMove(event) {
    if (this.#slideContact?.id !== event.pointerId) return;
    if (!this.#canSlide()) {
      this.#cancelSlide(event.timeStamp);
      return;
    }
    const slide = this.#swipe.move(event, this.#playerPoint(event));
    if (slide === null) {
      if (!this.#swipe.tracking) this.#clearSlideContact();
      return;
    }
    if (this.#slide === null && event.isTrusted) {
      this.#parts.surface.setPointerCapture(event.pointerId);
    }
    this.#showSlide(slide);
  }

  #showSlide(slide) {
    this.#slide = slide;
    if (slide.snapped) globalThis.navigator.vibrate?.(8);
    if (this.#reducesMotion()) return;
    this.#root.setAttribute("data-sliding", "");
    this.#root.setAttribute("data-slide-motion", "");
    this.#slideDirection = slide.direction;
    if (this.#slideFrame === null) {
      this.#slideMotion = new SlideMotion();
      this.#slideHeight = this.#root.clientHeight;
      this.#slideTime = globalThis.performance.now();
      this.#slideFrame = globalThis.requestAnimationFrame(this.#stepSlide);
    }
  }

  #stepSlide = (now) => {
    if (this.#slide !== null && !this.#canSlide()) this.#cancelSlide(now);
    const offset = this.#slideMotion.step(now - this.#slideTime, this.#slideHeight, this.#slide);
    this.#slideTime = now;
    this.#parts.picture.style.transform = offset ? `translate3d(0, ${(this.#slideDirection * offset).toFixed(2)}px, 0)` : "";
    if (offset || this.#slide !== null) {
      this.#slideFrame = globalThis.requestAnimationFrame(this.#stepSlide);
    } else {
      this.#slideFrame = null;
      this.#root.removeAttribute("data-slide-motion");
    }
  };

  #finishSlide() {
    this.#slide = null;
    this.#clearSlideContact();
    this.#root.removeAttribute("data-sliding");
  }

  #cancelSlide(timeStamp) {
    this.#stopWatchingSlideWheel();
    this.#slideWheel = null;
    const wasSliding = this.#slide !== null;
    if (wasSliding) {
      this.#swipedAt = timeStamp;
      this.#surfaceTap = null;
    }
    this.#swipe.cancel();
    this.#finishSlide();
    if (wasSliding) this.#send("SHOW_CONTROLS");
  }

  #resetSlide() {
    this.#stopWatchingSlideWheel();
    this.#slideWheel = null;
    this.#swipe.cancel();
    this.#finishSlide();
    if (this.#slideFrame !== null) {
      globalThis.cancelAnimationFrame(this.#slideFrame);
      this.#slideFrame = null;
    }
    this.#root.removeAttribute("data-slide-motion");
    this.#parts.picture.style.transform = "";
    this.#slideTransition?.cancel();
    this.#slideTransition = null;
  }

  #onSurfacePointerUp(event) {
    if (this.#slideContact?.id !== event.pointerId) return;
    const armed = this.#swipe.end(event, this.#playerPoint(event));
    const fullscreen = this.#slide?.direction === 1;
    if (armed === null) {
      this.#clearSlideContact();
      return;
    }
    this.#completeSlide(armed, fullscreen, event.timeStamp, event.pointerType);
  }

  #completeSlide(armed, fullscreen, timeStamp, pointerType) {
    this.#finishSlide();
    this.#surfaceTap = null;
    this.#swipedAt = timeStamp;
    this.#usePointer(pointerType);
    if (!armed || !this.#canSlide() || fullscreen !== (this.#presentationController.presentation === "fullscreen")) {
      this.#send("SHOW_CONTROLS");
      return;
    }
    this.#fullscreenFromSlide = true;
    try {
      this.#send("TOGGLE_FULLSCREEN");
    } finally {
      this.#fullscreenFromSlide = false;
    }
    this.#send("SHOW_CONTROLS");
  }

  #onSlideWheel(event) {
    if (event.ctrlKey || !event.cancelable) return;
    const consume = () => {
      event.preventDefault();
      event.stopPropagation();
    };
    let wheel = this.#slideWheel;
    const age = event.timeStamp - (wheel?.time ?? Number.NEGATIVE_INFINITY);
    if (wheel && age > (wheel.done || wheel.rejected ? 180 : 460)) {
      if (!wheel.done && !wheel.rejected) this.#endSlideWheel();
      wheel = this.#slideWheel = null;
    }
    if (wheel?.rejected) {
      wheel.time = event.timeStamp;
      return;
    }
    if (wheel?.done) {
      wheel.time = event.timeStamp;
      consume();
      return;
    }
    if (event.momentum === true) {
      if (wheel) {
        consume();
        wheel.time = event.timeStamp;
        this.#endSlideWheel();
      }
      return;
    }
    if (!wheel) {
      const bounds = this.#playerRect(this.#root);
      const fullscreen = this.#presentationController.presentation === "fullscreen";
      const point = this.#playerPoint(event);
      const target = event.composedPath()[0];
      const onSeek = this.#inWheelGrabArea(target, point, this.#fingerSeekRect());
      if (!this.#canSlide() || this.#slideContact !== null || this.#wheel?.state === "drag"
        || this.#volumeWheel !== null || !this.#parts.surface.contains(target) || onSeek
        || !this.#wheelIsFinger(event)
        || (fullscreen && (point.clientY < bounds.top + 24 || point.clientY > bounds.bottom - 24))) return;
      const start = { pointerType: "touch", pointerId: -1, clientX: 0, clientY: 0 };
      if (!this.#swipe.begin(start, fullscreen, { top: -Infinity, bottom: Infinity })) return;
      this.#usePointer("touch");
      wheel = this.#slideWheel = {
        time: event.timeStamp, fullscreen, x: 0, horizontal: 0, lastDelta: 0, decay: [], gliding: false,
        rejected: false, done: false,
      };
    }
    if (!this.#canSlide()) {
      this.#cancelSlide(event.timeStamp);
      this.#slideWheel = null;
      return;
    }
    wheel.time = event.timeStamp;
    const unit = event.deltaMode === 1 ? WHEEL_LINE_PX : 1;
    const deltas = this.#playerWheel(event);
    const dx = deltas.deltaX * unit;
    const dy = deltas.deltaY * unit;
    wheel.deadline = globalThis.performance.now() + FINGER_WHEEL_IDLE_MS;
    this.#watchSlideWheel();
    if (this.#swipe.sliding && typeof event.momentum !== "boolean" && dy && gliding(wheel, dy)) {
      this.#swipe.cancel();
      this.#swipe.begin({ pointerType: "touch", pointerId: -1, clientX: 0, clientY: 0 }, wheel.fullscreen,
        { top: -Infinity, bottom: Infinity });
      const point = { pointerId: -1, clientX: wheel.horizontal, clientY: wheel.fullscreen ? wheel.x : -wheel.x };
      const slide = this.#swipe.move(point);
      if (slide !== null) this.#showSlide(slide);
      consume();
      this.#endSlideWheel();
      return;
    }
    wheel.horizontal += Math.abs(dx);
    wheel.x += wheel.fullscreen ? -dy : dy;
    if (!this.#swipe.sliding && (wheel.x < 0 || wheel.horizontal > Math.max(4, wheel.x))) {
      wheel.rejected = true;
      this.#swipe.cancel();
      return;
    }
    consume();
    const point = { pointerId: -1, clientX: wheel.horizontal, clientY: wheel.fullscreen ? wheel.x : -wheel.x };
    const slide = this.#swipe.move(point);
    if (slide !== null) this.#showSlide(slide);
    else if (!this.#swipe.tracking) wheel.rejected = true;
  }

  #watchSlideWheel() {
    this.#slideWheelFrame ??= globalThis.requestAnimationFrame((now) => {
      this.#slideWheelFrame = null;
      if (now >= this.#slideWheel?.deadline) {
        this.#endSlideWheel();
      } else if (this.#slideWheel !== null) {
        this.#watchSlideWheel();
      }
    });
  }

  #stopWatchingSlideWheel() {
    if (this.#slideWheelFrame !== null) {
      globalThis.cancelAnimationFrame(this.#slideWheelFrame);
      this.#slideWheelFrame = null;
    }
  }

  #endSlideWheel() {
    this.#stopWatchingSlideWheel();
    const wheel = this.#slideWheel;
    if (!wheel || wheel.done || wheel.rejected) return;
    wheel.done = true;
    const point = { pointerId: -1, clientX: wheel.horizontal, clientY: wheel.fullscreen ? wheel.x : -wheel.x };
    const armed = this.#swipe.end(point);
    if (armed !== null) this.#completeSlide(armed, wheel.fullscreen, wheel.time, "touch");
    else if (this.#slide !== null) this.#cancelSlide(wheel.time);
    this.#slideWheel = wheel;
  }

  #setFullscreenTurn(turned, animate) {
    if (this.#root.hasAttribute("data-turned") === turned) return;
    if (animate && !this.#changingFullscreenLayout && !this.#reducesMotion()) {
      this.#animatePageFullscreen(() => this.#setFullscreenTurn(turned, false));
      return;
    }
    this.#root.toggleAttribute("data-turned", turned);
    this.#surfaceTap = null;
    this.#hiddenSeekInsets = null;
    this.#endSeek();
    this.#cancelWheel();
    if (this.#volumeDrag !== null || this.#volumePress !== null) this.#endVolumeDrag();
    this.#volumeWheel = null;
    this.#volumeOpenedAt = null;
    if (this.#slide !== null || this.#slideContact !== null) {
      this.#resetSlide();
    }
    if (!this.#changingFullscreenLayout) this.#turnTransition?.cancel();
    this.#scheduleFit();
  }

  #animatePageFullscreen(change, slide = false) {
    this.#slideTransition?.cancel();
    this.#turnTransition?.cancel();
    const wasTurned = this.#root.hasAttribute("data-turned");
    const before = this.#root.getBoundingClientRect();
    this.#changingFullscreenLayout = true;
    try {
      change();
    } finally {
      this.#changingFullscreenLayout = false;
    }
    const turned = this.#root.hasAttribute("data-turned");
    const after = this.#root.getBoundingClientRect();
    if (!before.width || !before.height || !after.width || !after.height || this.#reducesMotion()) return;
    const timing = { duration: 280, easing: "cubic-bezier(.25,.9,.3,1)" };
    const { x, y } = fullscreenHostScale(after, this.#root.offsetWidth, this.#root.offsetHeight, turned);
    if (wasTurned !== turned) {
      this.#turnTransition = this.#root.animate(fullscreenTurnFrames(before, after, wasTurned, turned, { x, y }), timing);
    } else if (slide) {
      this.#slideTransition = this.#root.animate([
        {
          width: `${before.width / x}px`,
          height: `${before.height / y}px`,
          transform: `translate(${(before.left - after.left) / x}px, ${(before.top - after.top) / y}px)`,
        },
        { width: `${after.width / x}px`, height: `${after.height / y}px`, transform: "none" },
      ], timing);
    }
  }

  #rotationSpace(bounds) {
    const root = this.#root;
    const playState = this.#turnTransition?.playState;
    const style = playState === "running" || playState === "paused" ? getComputedStyle(root) : null;
    const angle = style === null ? (root.hasAttribute("data-turned") ? 90 : 0)
      : Number.parseFloat(style.rotate.split(" ").at(-1)) || 0;
    const scale = style === null ? 1 : Number.parseFloat(style.scale) || 1;
    return playerSpace(bounds ?? root.getBoundingClientRect(), root.offsetWidth, root.offsetHeight, angle, scale);
  }

  #playerRect = (node) => {
    const box = node.getBoundingClientRect();
    return this.#rotationSpace(node === this.#root ? box : undefined)?.rect(box, node) ?? box;
  };

  #rectReader(space = this.#rotationSpace()) {
    return space === null ? elementRect : (node) => space.rect(elementRect(node), node);
  }

  #playerPoint = (point, space = this.#rotationSpace()) => {
    const mapped = space?.point(point.clientX, point.clientY);
    return mapped === undefined ? point : { clientX: mapped.x, clientY: mapped.y };
  };

  #playerWheel(event) {
    const mapped = this.#rotationSpace()?.vector(event.deltaX, event.deltaY, event.deltaMode === 0);
    return mapped === undefined ? event : {
      deltaX: mapped.x, deltaY: mapped.y, deltaMode: event.deltaMode, momentum: event.momentum, timeStamp: event.timeStamp,
    };
  }

  #fractionAt(clientX, rect = this.#playerRect(this.#parts.seekbar)) {
    const offset = this.#parts.controls.dir === "rtl" ? rect.right - clientX : clientX - rect.left;
    return rect.width > 0 ? clamp(offset / rect.width, 0, 1) : 0;
  }

  #markProgressNear(pointerNear) {
    const above = this.#volumeHovered
      && this.#controlNodes.get("volume")?.node.getAttribute("data-volume-mode") === "up";
    this.#root.toggleAttribute("data-progress-near", pointerNear || above || this.#root.hasAttribute("data-upright"));
  }

  #clearProgressPointer() {
    this.#markProgressNear(false);
    this.#parts.seekbar.removeAttribute("data-hover");
    this.#previewPoint = null;
    this.#pointAtSeek(null);
  }

  #updateProgressPointer(event) {
    const root = this.#root;
    if ((!root.hasAttribute("data-progress-states") && !root.hasAttribute("data-bottom-shade"))
        || this.#pointer !== null || (this.#wheel?.finger && this.#wheel.state === "drag")) {
      return;
    }
    if (this.#layout === "tv" || root.hasAttribute("data-ad") || root.hasAttribute("data-ending-line-hidden")
        || (event.pointerType !== "mouse" && event.pointerType !== "pen")) {
      this.#clearProgressPointer();
      return;
    }
    const bounds = elementRect(root);
    const space = this.#rotationSpace(bounds);
    const player = space?.rect(bounds, root) ?? bounds;
    const { clientX: x, clientY: y } = this.#playerPoint(event, space);
    const nearTop = player.height > player.width ? player.top : player.top + player.height * .66;
    const near = x >= player.left && x <= player.right && y > nearTop && y <= player.bottom;
    this.#markProgressNear(near);
    if (!root.hasAttribute("data-progress-states")) {
      return;
    }
    const { track, seek, seekbar } = this.#parts;
    const rect = this.#rectReader(space);
    const bar = rect(track);
    const progress = this.#sections.progress;
    const withinWakeArea = progress.wake === "proximity"
      ? Math.hypot(Math.max(bar.left - x, x - bar.right, 0),
          Math.max(bar.top - y, y - bar.bottom, 0)) <= progress.proximity_px
      : x > bar.left - 4 && x < bar.right + 4 && y > bar.top - 14 && y < bar.bottom + 14;
    const over = this.#chromeVisible() && !seek.disabled && bar.width > 0
      && withinWakeArea
      && !event.target.closest?.(".menu, .stats, .volume");
    const wasOver = seekbar.hasAttribute("data-hover");
    seekbar.toggleAttribute("data-hover", over);
    const onLine = over && x > bar.left - 4 && x < bar.right + 4 && y > bar.top - 14 && y < bar.bottom + 14;
    const line = over ? rect(seekbar) : null;
    const fraction = line === null ? null : this.#fractionAt(x, line);
    const previewGeometry = onLine && wasOver ? { line, trackTop: bar.top } : undefined;
    const previewChanged = this.#previewPoint !== (onLine ? fraction : null);
    this.#previewPoint = onLine ? fraction : null;
    if (this.#seekPoint === fraction && previewChanged) {
      this.#paintSeek(previewGeometry);
    }
    this.#pointAtSeek(fraction, previewGeometry);
  }

  #setSeekContact(pointerType) {
    this.#parts.seekbar.toggleAttribute("data-contact", pointerType !== null);
    this.#parts.seekbar.toggleAttribute("data-touch-contact", pointerType === "touch");
  }

  #onSeekPointerDown(event) {
    if (this.#pointer !== null || event.button !== 0 || this.#parts.seek.disabled
      || this.#root.hasAttribute("data-ending-line-hidden")) {
      return;
    }
    if (event.pointerType === "touch" && (!event.isPrimary || this.#touchPointers.size > 1)) {
      return;
    }
    this.#seekLanding = null;
    const finger = this.#isFingerPress(event);
    this.#finishWheel();
    if (finger) {
      this.#clearProgressPointer();
      this.#usePointer("touch");
    }
    this.#setSeekContact(finger ? "touch" : event.pointerType);
    const { clientX: x } = this.#playerPoint(event);
    const press = this.#fractionAt(x, finger ? this.#fingerSeekRect() : undefined);
    const fraction = finger ? press : null;
    this.#pointer = { id: event.pointerId, type: finger ? "touch" : event.pointerType, x, finger, fraction, press };
    if (finger) {
      this.#send("SCRUB_BEGIN", { value: fraction });
    }
    this.#paintSeek();
    if (event.isTrusted) {
      this.#parts.seekbar.setPointerCapture(event.pointerId);
    }
  }

  #onSeekPointerMove(event) {
    const pointer = this.#pointer;
    if (pointer === null || pointer.id !== event.pointerId) {
      return;
    }
    const { clientX } = this.#playerPoint(event);
    if (pointer.fraction === null) {
      if (Math.abs(clientX - pointer.x) < SCRUB_THRESHOLD_PX) {
        return;
      }
      this.#send("SCRUB_BEGIN", { value: this.#fractionAt(pointer.x) });
    }
    if (pointer.finger) {
      pointer.x = clientX;
    }
    pointer.fraction = this.#fractionAt(clientX, pointer.finger ? this.#fingerSeekRect() : undefined);
    this.#send("SCRUB_MOVE", { value: pointer.fraction });
    if (pointer.finger) {
      this.#paintSeek();
    }
  }

  #onSeekPointerUp(event) {
    const pointer = this.#pointer;
    if (pointer === null || pointer.id !== event.pointerId) {
      return;
    }
    this.#syncFingerSeek(pointer);
    this.#pointer = null;
    this.#setSeekContact(null);
    const { clientX } = this.#playerPoint(event);
    if (pointer.fraction === null) {
      this.#landSeek(this.#fractionAt(clientX));
    }
    if (pointer.finger) {
      this.#clearProgressPointer();
    } else {
      this.#updateProgressPointer(event);
    }
    if (this.#parts.seekbar.hasPointerCapture(event.pointerId)) {
      this.#parts.seekbar.releasePointerCapture(event.pointerId);
    }
    if (pointer.fraction === null) {
      this.#send("SEEK_TO_FRACTION", { value: this.#fractionAt(clientX) });
    } else {
      this.#send("SCRUB_END");
    }
    this.#usePointer(pointer.finger ? "touch" : event.pointerType);
    this.#endFingerFeedback();
  }

  #endFingerFeedback() {
    this.#parts.seekbar.removeAttribute("data-finger-scrub");
    this.#showSeekPreview(false);
    if (this.#lineFrame !== null && !this.#seekLine.active) {
      globalThis.cancelAnimationFrame(this.#lineFrame);
      this.#lineFrame = null;
    }
  }

  #onSeekPointerCancel(event) {
    if (this.#pointer?.id === event.pointerId) {
      this.#endSeek();
    }
  }

  #endSeek() {
    const pointer = this.#pointer;
    if (pointer === null) {
      return;
    }
    this.#syncFingerSeek(pointer);
    this.#pointer = null;
    this.#setSeekContact(null);
    if (pointer.fraction === null) {
      this.#landSeek(pointer.press);
    }
    this.#clearProgressPointer();
    if (this.#parts.seekbar.hasPointerCapture(pointer.id)) {
      this.#parts.seekbar.releasePointerCapture(pointer.id);
    }
    if (pointer.fraction === null) {
      this.#send("SEEK_TO_FRACTION", { value: pointer.press });
    } else {
      this.#send("SCRUB_END");
    }
    this.#endFingerFeedback();
    this.#paintSeek();
  }

  #syncFingerSeek(pointer) {
    if (!pointer.finger || pointer.fraction === null) {
      return;
    }
    const fraction = this.#fractionAt(pointer.x, this.#fingerSeekRect());
    if (fraction !== pointer.fraction) {
      pointer.fraction = fraction;
      this.#send("SCRUB_MOVE", { value: fraction });
    }
  }

  #cancelSeek() {
    const pointer = this.#pointer;
    this.#pointer = null;
    this.#setSeekContact(null);
    this.#clearProgressPointer();
    if (pointer === null) {
      return;
    }
    if (this.#parts.seekbar.hasPointerCapture(pointer.id)) {
      this.#parts.seekbar.releasePointerCapture(pointer.id);
    }
    if (pointer.fraction !== null) {
      this.#send("SCRUB_CANCEL");
      this.#endFingerFeedback();
    }
  }

  #watchCursor() {
    this.#unwatchCursor();
    this.#cursorWatch = new AbortController();
    const options = { capture: true, passive: true, signal: this.#cursorWatch.signal };
    const view = this.ownerDocument.defaultView;
    view?.addEventListener("pointermove", (event) => this.#rememberCursor(event), options);
    view?.addEventListener("pointerdown", () => this.#root.removeAttribute("data-keyboard-focus"), options);
    view?.addEventListener("keydown", (event) => {
      if (event.key === "Tab") this.#root.setAttribute("data-keyboard-focus", "");
    }, options);
    this.ownerDocument.defaultView?.addEventListener("blur", () => this.#root.removeAttribute("data-cursor-hidden"), options);
    this.ownerDocument.defaultView?.addEventListener("wheel", (event) => this.#wheelOrigin.observe(event), options);
  }

  #unwatchCursor() {
    this.#cursorWatch?.abort();
    this.#cursorWatch = null;
    this.#cursorMoves = [];
    this.#cursorEvent = null;
    this.#root.removeAttribute("data-cursor-hidden");
    this.#wheelOrigin = new WheelOrigin();
  }

  #rememberCursor(event) {
    if (event.pointerType !== "mouse" || event.buttons !== 0) return;
    const last = this.#cursorMoves.at(-1);
    const stationary = event.movementX === 0 && event.movementY === 0;
    if (stationary && (this.#root.hasAttribute("data-touch-input")
      || (event.isTrusted && last !== undefined && this.#cursorIsElsewhere(event, last)))) return;
    this.#cursorEvent = event;
    this.#cursorMoves.push({ x: event.clientX, y: event.clientY, time: globalThis.performance.now() });
    if (this.#cursorMoves.length > CURSOR_HISTORY) {
      this.#cursorMoves.shift();
    }
  }

  #cursorIsElsewhere(event, cursor) {
    if (cursor === undefined) {
      const now = globalThis.performance.now();
      cursor = this.#cursorMoves.findLast((move) => now - move.time > CURSOR_SETTLE_MS);
    }
    if (cursor === undefined) return false;
    const x = cursor.x - event.clientX;
    const y = cursor.y - event.clientY;
    const mapped = this.#rotationSpace()?.vector(x, y);
    return Math.hypot(mapped?.x ?? x, mapped?.y ?? y) > CURSOR_SLOP_PX;
  }

  #wheelIsFinger(event) {
    if (event.deltaMode === 1 && isWheelNotch(event)) return false;
    const last = this.#cursorMoves.at(-1);
    const touch = this.#root.hasAttribute("data-touch-input");
    if (last !== undefined) {
      return this.#cursorIsElsewhere(event, last) && (touch || this.#cursorIsElsewhere(event));
    }
    return touch || (event.isTrusted && !this.#root.matches(":hover") && !isWheelNotch(event));
  }

  #onSeekWheel(event) {
    if (event.ctrlKey || this.#root.hasAttribute("data-ending-line-hidden") || this.#ui === null || this.#pointer !== null
      || this.#root.hasAttribute("data-width-minimal")) {
      return;
    }
    const scrollMode = this.#setting("ui.scroll_on_line");
    const seekAllowed = scrollMode === "both" || scrollMode === "seek";
    if (this.#wheel?.finger === false && !seekAllowed) {
      this.#finishWheel();
      this.#wheel = null;
    }
    let wheel = this.#wheel;
    const age = event.timeStamp - (wheel?.time ?? Number.NEGATIVE_INFINITY);
    if (event.momentum === true) {
      if (wheel !== null && wheel.state !== "page" && age < WHEEL_MOMENTUM_MS) {
        event.preventDefault();
        wheel.time = event.timeStamp;
        wheel.byMomentum = true;
        this.#finishWheel();
      }
      return;
    }
    if (this.#parts.seek.disabled || this.#root.hasAttribute("data-ad")) {
      this.#cancelWheel();
      return;
    }
    if (wheel?.state === "drag" && age >= wheel.idle) {
      this.#finishWheel();
    }
    const point = this.#playerPoint(event);
    const target = event.composedPath()[0];
    const landed = this.#wheelIsFinger(event);
    if (wheel?.state === "drag" && !wheel.finger && landed
      && this.#inWheelGrabArea(target, point, this.#fingerSeekRect())) {
      this.#finishWheel();
    }
    const active = wheel?.state === "drag";
    const finger = active ? wheel.finger : landed;
    let rect = finger ? this.#fingerSeekRect() : this.#playerRect(this.#parts.seekbar);
    if (rect.width <= 0) {
      if (!active) {
        this.#wheel = null;
      }
      return;
    }
    const unit = event.deltaMode === 1 ? WHEEL_LINE_PX : !finger && event.deltaMode === 2 ? rect.width : 1;
    const deltas = this.#playerWheel(event);
    const deltaX = deltas.deltaX * unit;
    const deltaY = deltas.deltaY * unit;
    const { clientX, clientY } = point;
    if (!active) {
      const onBar = finger ? this.#inWheelGrabArea(target, point, rect) : this.#nearSeekLine(target, point);
      if (!event.cancelable || !onBar) {
        this.#wheel = null;
        return;
      }
      if (!finger && wheel?.state === "page" && age < FINGER_WHEEL_IDLE_MS) {
        wheel.time = event.timeStamp;
        return;
      }
      if (!finger && !seekAllowed) {
        this.#wheel = null;
        return;
      }
      if (!finger && !this.#wheelOrigin.allows("seek")) {
        return;
      }
      if (!finger && isWheelNotch(event)) {
        const track = this.#playerRect(this.#parts.track);
        if (clientY < track.top - 14 || clientY > track.bottom + 14) {
          return;
        }
        event.preventDefault();
        this.#wheelOrigin.use("seek");
        const natural = event.webkitDirectionInvertedFromDevice ?? /^Mac/.test(navigator.platform);
        const delta = Math.abs(deltaX) > Math.abs(deltaY) ? -deltaX : deltaY;
        this.#send("SEEK_STEPS", { argument: Math.sign(delta) * (natural ? 1 : -1) });
        return;
      }
      const resume = finger && wheel?.state === "done" && wheel.finger && !wheel.byMomentum
        && age < WHEEL_RESUME_MS && Math.abs(clientX - wheel.clientX) < 2;
      if (resume) {
        wheel.state = "drag";
        wheel.fraction = null;
      } else {
        const fraction = clamp(Number(this.#parts.seek.value), 0, 1);
        const playhead = this.#parts.controls.dir === "rtl" ? rect.right - fraction * rect.width : rect.left + fraction * rect.width;
        const x = finger ? clientX : playhead;
        wheel = {
          state: "drag", finger, clientX, x, origin: x, rect, fraction: null,
          axis: Math.abs(deltaX) > Math.abs(deltaY) ? "horizontal" : "vertical",
          idle: finger ? FINGER_WHEEL_IDLE_MS : TRACKPAD_WHEEL_IDLE_MS,
          travelX: 0, travelY: 0, byMomentum: false, decay: [], lastDelta: 0, gliding: false, history: [],
        };
        this.#wheel = wheel;
      }
      if (finger) {
        this.#clearProgressPointer();
        this.#usePointer("touch");
        this.#setSeekContact("touch");
        rect = this.#fingerSeekRect();
        wheel.rect = rect;
        if (!resume) wheel.x = clientX;
        wheel.fraction = this.#fractionAt(wheel.x, rect);
        this.#send("SCRUB_BEGIN", { value: wheel.fraction });
        rect = this.#fingerSeekRect();
      }
    }
    wheel.rect = rect;
    this.#moveWheel(event, clientX, deltaX, deltaY);
  }

  #fingerSeekRect() {
    const rect = this.#playerRect(this.#parts.track);
    const insets = this.#hiddenSeekInsets;
    if (rect.width > 0 || this.#chromeVisible() || insets === null
      || !this.controls || !this.#parts.track.isConnected || this.#parts.seekbar.closest(".parked") !== null) {
      return rect;
    }
    const root = this.#playerRect(this.#root);
    const left = root.left + insets.left;
    const right = root.right - insets.right;
    return { left, right, width: right - left, top: root.bottom - insets.top, bottom: root.bottom - insets.bottom };
  }

  #inWheelGrabArea(target, point, rect) {
    if (this.#root.hasAttribute("data-pip-suspended") || target?.closest?.(".menu, .stats, .volume, [data-control=mute]")) {
      return false;
    }
    return this.#inSeekGrabArea(point, rect);
  }

  #nearSeekLine(target, { clientX, clientY }) {
    if (this.#root.hasAttribute("data-pip-suspended")
      || target?.closest?.(".menu, .stats, .volume, [data-control=mute]")) {
      return false;
    }
    const track = this.#playerRect(this.#parts.track);
    return track.width > 0 && clientX >= track.left - 14
      && clientX <= track.right + 14
      && clientY >= track.top - 14
      && clientY <= track.bottom + 14;
  }

  #inSeekGrabArea({ clientX, clientY }, rect) {
    return clientX > rect.left - 12 && clientX < rect.right + 12
      && clientY > rect.top - 30 && clientY < rect.bottom + 18;
  }

  #strayedFromSeekBar(event) {
    return this.#pointer?.beside === true && this.#pointer.id === event.pointerId
      && !this.#parts.seekbar.contains(event.composedPath()[0]);
  }

  #isFingerPress(event) {
    if (event.pointerType === "touch") return true;
    if (event.pointerType !== "mouse" || !event.isPrimary) return false;
    const last = this.#cursorMoves.at(-1);
    return last === undefined ? !this.#root.matches(":hover")
      : this.#cursorIsElsewhere(event) && this.#cursorIsElsewhere(event, last);
  }

  #startsBesideSeekBar(event) {
    if (!this.#isFingerPress(event) || !event.isPrimary || !event.isTrusted || event.button !== 0 || this.#touchPointers.size > 1
        || this.#ui === null || this.#pointer !== null || !this.controls || !this.#chromeVisible()) {
      return false;
    }
    const { surface, controls, centreRegions, seek, seekbar, track } = this.#parts;
    const target = event.composedPath()[0];
    const root = this.#root;
    if (seek.disabled || root.hasAttribute("data-ending-line-hidden") || !this.#menuGone() || root.hasAttribute("data-ad") || root.hasAttribute("data-width-minimal")
        || root.hasAttribute("data-pip-suspended") || seekbar.contains(target) || seekbar.closest(".parked") !== null
        || ![surface, controls, centreRegions].some((host) => host.contains(target))
        || target.closest("button, input, select, a, [role=button], [role=slider], .volume") !== null
        || (root.hasAttribute("data-touch-edge") && target.closest(".time") !== null)) {
      return false;
    }
    const rect = this.#playerRect(track);
    const point = this.#playerPoint(event);
    const { clientX, clientY } = point;
    if (root.hasAttribute("data-control-spacing") && seekbar.closest('.region[data-region="edge"]') !== null) {
      return rect.width > 0 && clientX > rect.left - 12 && clientX < rect.right + 12
        && clientY >= rect.bottom - SEEK_AREA.edge && clientY < rect.bottom;
    }
    return rect.width > 0 && this.#inSeekGrabArea(point, rect);
  }

  #moveWheel(event, clientX, deltaX, deltaY) {
    const wheel = this.#wheel;
    const movedContact = wheel.finger && Math.abs(clientX - wheel.clientX) > 1;
    if (!wheel.finger && wheel.fraction === null) {
      const verticalTravel = wheel.travelY + deltaY;
      const horizontalTravel = wheel.travelX + deltaX;
      const otherTravel = wheel.axis === "vertical" ? horizontalTravel : verticalTravel;
      const axisTravel = wheel.axis === "vertical" ? verticalTravel : horizontalTravel;
      if (Math.abs(otherTravel) > Math.abs(axisTravel)) {
        wheel.axis = wheel.axis === "vertical" ? "horizontal" : "vertical";
        wheel.x = wheel.origin;
        wheel.travelX = 0;
        wheel.travelY = 0;
        resetWheelGlide(wheel);
      }
    }
    const delta = wheel.finger ? deltaX : wheel.axis === "vertical" ? deltaY : deltaX;
    event.preventDefault();
    const { rect } = wheel;
    const natural = event.webkitDirectionInvertedFromDevice ?? /^Mac/.test(navigator.platform);
    const step = wheel.finger ? -deltaX : wheel.axis === "vertical"
      ? deltaY * (natural ? 1 : -1)
      : deltaX * (natural ? -1 : 1);
    if (movedContact) {
      resetWheelGlide(wheel);
      wheel.time = event.timeStamp;
      wheel.clientX = clientX;
      wheel.x = clientX;
    } else if (typeof event.momentum === "boolean") {
      wheel.time = event.timeStamp;
      wheel.x += step;
    } else if (!trackWheelGlide(wheel, delta, event.timeStamp)) {
      wheel.x += step;
    }
    wheel.x = clamp(wheel.x, rect.left, rect.right);
    if (!wheel.finger) {
      wheel.travelX += deltaX;
      wheel.travelY += deltaY;
    }
    const travel = wheel.axis === "vertical" ? wheel.travelY : wheel.travelX;
    if (wheel.fraction === null && Math.abs(travel) >= SCRUB_THRESHOLD_PX) {
      wheel.fraction = this.#fractionAt(wheel.origin, rect);
      this.#send("SCRUB_BEGIN", { value: wheel.fraction });
    }
    this.#publishWheelPosition(wheel);
    wheel.deadline = globalThis.performance.now() + wheel.idle;
    this.#watchWheel();
  }

  #watchWheel() {
    if (this.#wheelFrame !== null) {
      return;
    }
    this.#wheelFrame = globalThis.requestAnimationFrame((now) => {
      this.#wheelFrame = null;
      if (this.#wheel?.state === "drag") {
        if (now >= this.#wheel.deadline) {
          this.#finishWheel();
        } else {
          this.#watchWheel();
        }
      }
    });
  }

  #stopWatchingWheel() {
    if (this.#wheelFrame !== null) {
      globalThis.cancelAnimationFrame(this.#wheelFrame);
      this.#wheelFrame = null;
    }
  }

  #publishWheelPosition(wheel) {
    const fraction = this.#fractionAt(wheel.x, wheel.rect);
    if (wheel.fraction !== null && fraction !== wheel.fraction) {
      wheel.fraction = fraction;
      this.#send("SCRUB_MOVE", { value: fraction });
    }
    if (wheel.finger) {
      this.#paintSeek();
    }
  }

  #finishWheel() {
    this.#stopWatchingWheel();
    const wheel = this.#wheel;
    if (wheel?.state !== "drag") {
      return;
    }
    const lift = wheel.byMomentum ? null : wheelLift(wheel);
    if (lift !== null) {
      wheel.x = lift;
    }
    if (wheel.finger) {
      wheel.rect = this.#fingerSeekRect();
    }
    if (lift !== null || wheel.finger) {
      this.#publishWheelPosition(wheel);
    }
    resetWheelGlide(wheel);
    wheel.state = "done";
    if (wheel.fraction !== null) {
      this.#send("SCRUB_END");
    }
    if (wheel.finger) {
      this.#setSeekContact(null);
      this.#endFingerFeedback();
    }
  }

  #cancelWheel() {
    this.#stopWatchingWheel();
    const wheel = this.#wheel;
    this.#wheel = null;
    if (wheel?.state === "drag" && wheel.fraction !== null) {
      this.#send("SCRUB_CANCEL");
      if (wheel.finger) {
        this.#setSeekContact(null);
      }
      this.#endFingerFeedback();
    }
  }

  #onFocusIn(event) {
    const node = event.composedPath()[0];
    if (this.#root.hasAttribute("data-keyboard-focus") && this.#root.hasAttribute("data-touch-input")) {
      this.#usePointer("mouse");
      if (node === this.#centrePlay.node && !this.#visibleControl(node)) {
        this.#controlNodes.get("play_pause")?.node.focus({ preventScroll: true });
        return;
      }
    }
    const name = node?.getAttribute?.("data-control");
    if (name != null && this.#hiddenFocus !== null) {
      this.#hiddenFocus = null;
      this.#restoreHiddenFocus = false;
    }
    if (name === null || name === undefined || this.#sections.focus === undefined) {
      return;
    }
    if (this.#isVolumeControl(node)) {
      this.#syncVolumePopup(node);
    }
    if (!this.#root.hasAttribute("data-keyboard-focus") && this.#layout !== "tv"
      && !node.matches(":focus-visible")) {
      return;
    }
    if (this.#sections.focus.target === name) {
      return;
    }
    const id = Number(node.getAttribute("data-control-id"));
    if (Number.isInteger(id) && id > 0) {
      this.#send("FOCUS_CONTROL", { argument: id });
    }
  }

  #restoreFocusOnWake() {
    const saved = this.#hiddenFocus;
    if (!this.#restoreHiddenFocus || saved === null || !this.#chromeVisible()
      || this.#root.getRootNode().activeElement !== this.#root) {
      return;
    }
    const entry = this.#controlNodes.get(saved.name);
    const original = this.#visibleControl(saved.node) ? saved.node : entry?.input ?? entry?.node;
    const candidates = [...this.#controlNodes.values()]
      .map((control) => control.input ?? control.node)
      .filter((node) => this.#visibleControl(node));
    candidates.sort((a, b) => {
      const distance = (node) => {
        const bounds = this.#playerRect(node);
        return (bounds.left + bounds.width / 2 - saved.x) ** 2 + (bounds.top + bounds.height / 2 - saved.y) ** 2;
      };
      return distance(a) - distance(b);
    });
    const target = this.#visibleControl(original) ? original : candidates[0] ?? this.#root;
    this.#hiddenFocus = null;
    this.#restoreHiddenFocus = false;
    target.focus({ preventScroll: true });
  }

  #shortcutsEnabled() {
    return this.#setting("ui.keyboard_shortcuts.enabled") !== false;
  }

  #chromeVisible() {
    return this.#root.getAttribute("data-controls") !== "hidden";
  }

  #menuControls() {
    const root = this.#root;
    if (root.hasAttribute("data-upright")) {
      return ["mute"];
    }
    if (root.hasAttribute("data-width-narrow")) {
      return ["pip", "mute"];
    }
    return root.hasAttribute("data-width-compact") ? ["pip"] : [];
  }

  #hidesControls() {
    const root = this.#root;
    const menu = this.#parts.menu;
    const touchPanel = root.matches("[data-touch-input][data-touch-menu-width]:not([data-ad])")
      && menu.matches(':is([data-menu-style="panel"], [data-menu-style="sheet"]):not([data-portrait])');
    return root.hasAttribute("data-width-compact") || root.hasAttribute("data-upright") || touchPanel;
  }

  #skipHiddenFocus(target, key) {
    const name = target.getAttribute?.("data-control");
    const edges = this.#sections.focus?.edges ?? [];
    const side = key.slice("Arrow".length).toLowerCase();
    const horizontal = side === "left" || side === "right";
    const ad = this.#sections.modes?.ad.active;
    const minimal = this.#root.hasAttribute("data-width-minimal");
    if (!this.#hidesControls() || (ad && !minimal) || name == null
      || (name === "seek_bar" && horizontal) || (name === "volume" && !horizontal)) {
      return false;
    }
    let next = edges.find((edge) => edge.id === name)?.[side];
    const visited = new Set([name]);
    while (next != null && !visited.has(next)) {
      const entry = this.#controlNodes.get(next);
      if (this.#visibleControl(entry?.input ?? entry?.node)) {
        if (visited.size === 1) {
          return false;
        }
        (entry.input ?? entry.node).focus({ preventScroll: true });
        return true;
      }
      visited.add(next);
      next = edges.find((edge) => edge.id === next)?.[side];
    }
    if (minimal && !ad) {
      const alternate = this.#controlNodes.get(name === "play_pause" ? "fullscreen" : "play_pause")?.node;
      if (this.#visibleControl(alternate)) {
        alternate.focus({ preventScroll: true });
        return true;
      }
    }
    return visited.size > 1;
  }

  #onKeyUp(event) {
    if (event.key === " " && this.#swallowSpaceKeyUp) {
      this.#swallowSpaceKeyUp = false;
      event.preventDefault();
    }
  }

  #onKeyDown(event) {
    this.#finishWheel();
    this.#swallowSpaceKeyUp = false;
    if (event.defaultPrevented || event.altKey || event.ctrlKey || event.metaKey || this.#ui === null) {
      return;
    }
    if (this.#layout === "tv") {
      this.#root.setAttribute("data-keyboard-focus", "");
      if (this.#root.hasAttribute("data-touch-input")) {
        this.#root.removeAttribute("data-touch-input");
        this.#renderCentrePlay();
        this.#scheduleFit();
      }
      this.#reportInput("remote");
    }
    if (this.#hiddenFocus !== null && !this.#sections.modes?.pip.suspended
      && this.#root.getRootNode().activeElement === this.#root
      && event.key !== "Tab" && event.key !== "Shift" && event.key !== "Escape") {
      this.#restoreHiddenFocus = true;
      this.#swallowSpaceKeyUp = event.key === " ";
      if (this.#layout === "tv" || event.key === "Enter" || !this.#shortcutsEnabled()) {
        this.#send("SHOW_CONTROLS");
        this.#restoreFocusOnWake();
        event.preventDefault();
        return;
      }
    }
    const key = event.key;
    const target = event.composedPath()[0];
    const movingInMenu = ARROW_DIRECTIONS.has(key)
      && this.#sections.menu?.open && this.#parts.menu.contains(target);
    if (key === "Tab" || movingInMenu || this.#layout === "tv") {
      this.#root.setAttribute("data-keyboard-focus", "");
    }
    if (this.#root.hasAttribute("data-touch-input") && this.#layout !== "tv") {
      this.#usePointer("mouse");
    }
    if (key === " " || key === "Enter") {
      if (target instanceof HTMLButtonElement) {
        return;
      }
      if (target?.matches?.("[role^=menuitem]") && this.#parts.menu.contains(target)) {
        this.#activateMenuItem(target);
        this.#swallowSpaceKeyUp = key === " ";
        event.preventDefault();
        return;
      }
    }
    const tv = this.#layout === "tv";
    const direction = ARROW_DIRECTIONS.get(key);
    if (!this.#parts.error.hidden) {
      if (key === "Escape" && this.#parts.errorDetails.open) {
        this.#send("TOGGLE_ERROR_DETAILS");
        event.preventDefault();
      } else if (key === "Escape" && !this.#parts.errorExit.hidden) {
        this.#parts.errorExit.click();
        event.preventDefault();
      } else if (tv && direction !== undefined) {
        const available = this.#errorActions();
        const index = available.indexOf(target);
        if (index < 0) this.#focusErrorAction();
        else {
          const horizontal = key === "ArrowLeft" || key === "ArrowRight";
          const rtl = horizontal && this.#parts.error.matches(":dir(rtl)");
          const forward = (key === "ArrowRight" || key === "ArrowDown") !== rtl;
          available[index + (forward ? 1 : -1)]?.focus({ preventScroll: true });
        }
        event.preventDefault();
      }
      return;
    }
    if (this.#sections.menu?.open && this.#parts.menu.contains(target)) {
      if (key === "Tab") {
        const menu = this.#parts.menu;
        if (this.#hidesControls() || menu.getAttribute("data-menu-style") === "list") {
          const close = this.#parts.menuClose;
          const back = menu.querySelector(".menu-back");
          const current = menu.querySelector('[role^="menuitem"][tabindex="0"]');
          const stops = [close, back, current].filter((entry) => entry !== null && this.#visibleControl(entry));
          const next = stops.indexOf(target) + (event.shiftKey ? -1 : 1);
          stops[(next + stops.length) % stops.length].focus();
          event.preventDefault();
          return;
        }
        menu.inert = true;
        const opener = menu.hasAttribute("data-plugin") ? this.#menuOpener : this.#controlNodes.get("settings")?.node;
        (this.#visibleControl(opener) ? opener : this.#compactFocusTarget()).focus({ preventScroll: true });
        this.#send("OPEN_MENU");
        globalThis.requestAnimationFrame(() => {
          if (menu.inert) {
            this.#renderMenu();
          }
        });
        return;
      }
      if (direction !== undefined) {
        if (!this.#moveMenuWidthFocus(target, direction)) {
          this.#send("MENU_NAVIGATE", { argument: direction });
        }
        event.preventDefault();
        return;
      }
      if (key === "Escape") {
        this.#send("MENU_BACK");
        event.preventDefault();
        return;
      }
    }
    if (key === "Escape" && this.#presentationController.fullscreen
      && this.#presentationController.fullscreenMode === "pseudo") {
      event.preventDefault();
      this.#requestPresentation(0);
      return;
    }
    if (key === "Tab" && this.#chromeVisible()) {
      return;
    }
    if (key === "ArrowUp" && tv && this.#sections.modes?.ad.active
      && !this.dispatchEvent(new CustomEvent("adfocusrequest", { cancelable: true }))) {
      event.preventDefault();
      return;
    }
    const volumeAxis = target?.hasAttribute?.("data-volume-open") && target.getAttribute("aria-orientation");
    if ((volumeAxis === "vertical" && (key === "ArrowUp" || key === "ArrowDown"))
      || (volumeAxis === "horizontal" && (key === "ArrowLeft" || key === "ArrowRight"))) {
      this.#onSliderKey(event, target, key);
      event.preventDefault();
      return;
    }
    const shortcuts = this.#shortcutsEnabled();
    if (direction !== undefined && (shortcuts || tv) && this.#skipHiddenFocus(target, key)) {
      event.preventDefault();
      return;
    }
    let handled = false;
    if (shortcuts) {
      handled = this.#sendKey(key === "C" ? "c" : event);
      if (!handled) {
        handled = this.#onSliderKey(event, target, key);
      }
    } else if (tv && direction !== undefined) {
      this.#send("NAVIGATE", { argument: direction });
      handled = true;
    } else if (tv && key === "Enter") {
      this.#send("ACTIVATE_FOCUSED");
      handled = true;
    } else {
      handled = this.#onSliderKey(event, target, key);
    }
    if (handled) {
      event.preventDefault();
      if (!tv && (key === "ArrowUp" || key === "ArrowDown") && !this.#sections.menu?.open
        && !target?.closest?.("[data-control]")) {
        this.#revealVolume();
      }
    }
  }

  #onSliderKey(event, target, key) {
    const parts = this.#parts;
    const right = parts.controls.dir === "rtl" ? -1 : 1;
    if (target === parts.seek) {
      const steps = { ArrowLeft: -right, ArrowDown: -1, ArrowRight: right, ArrowUp: 1, PageDown: -SEEK_PAGE_STEPS, PageUp: SEEK_PAGE_STEPS }[key];
      if (steps !== undefined) {
        this.#send("SEEK_STEPS", { argument: steps });
        return true;
      }
      if (key === "Home" || key === "End") {
        this.#send("SEEK_TO_FRACTION", { value: key === "Home" ? 0 : 1 });
        return true;
      }
      return false;
    }
    if (target?.getAttribute?.("data-control") === "volume") {
      const steps = { ArrowLeft: -right, ArrowDown: -1, ArrowRight: right, ArrowUp: 1 }[key];
      if (steps !== undefined) {
        this.#send("VOLUME_STEPS", { argument: steps });
        return true;
      }
    }
    return false;
  }

  #textTracks() {
    if (this.#player === null || typeof this.#player.getTextTracks !== "function") {
      return [];
    }
    try {
      return [...this.#player.getTextTracks()].filter((track) => CAPTION_KINDS.has(track.kind));
    } catch {
      return [];
    }
  }

  #onMenuClick(event) {
    const target = event.target;
    if (this.#parts.menuClose.contains(target)) {
      this.#send("OPEN_MENU");
      return;
    }
    if (target.closest?.(".menu-back") !== null && target.closest?.(".menu-back") !== undefined) {
      this.#send("MENU_BACK");
      return;
    }
    const item = target.closest?.("[data-index], [data-category], [data-menu-control]");
    if (item !== null && item !== undefined) {
      this.#activateMenuItem(item);
    }
  }

  #activateMenuItem(item) {
    const control = item.getAttribute("data-menu-control");
    if (control !== null) {
      this.#send("ACTIVATE", { argument: Number(control) });
      return;
    }
    const category = item.getAttribute("data-category");
    const index = Number(category ?? item.getAttribute("data-index"));
    const section = item.getAttribute("data-section");
    if (section !== null) {
      this.#send("MENU_PICK", { argument: (Number(section) + 1) * PICK_SECTION + index });
      return;
    }
    const inside = (this.#sections.menu?.path.length ?? 0) > 0;
    if (this.#showsColumns() && inside === (category !== null)) {
      const towards = this.#sections.modes?.rtl === true ? "ArrowLeft" : "ArrowRight";
      const away = towards === "ArrowLeft" ? "ArrowRight" : "ArrowLeft";
      this.#send("MENU_NAVIGATE", { argument: ARROW_DIRECTIONS.get(inside ? away : towards) });
    }
    this.#send("MENU_PICK", { argument: index });
  }

  #renderChrome() {
    const parts = this.#parts;
    const player = this.#player;
    for (const chrome of [parts.controls, parts.topRegions, parts.centreRegions, parts.minimalChrome]) {
      chrome.hidden = !this.controls;
    }
    parts.shade.hidden = !this.controls;
    this.#renderReplay();
    this.#renderCentrePlay();
    parts.controls.setAttribute("aria-label", this.#labels.player);
    this.#root.setAttribute("aria-label", this.#labels.player);
    parts.dialog.setAttribute("aria-label", this.#labels.player);
    const presentation = this.#presentationController;
    presentation.refresh();
    this.#reportFullscreenAvailability();
    this.#reportPresentationAvailability("PICTURE_IN_PICTURE", player !== null && presentation.pictureInPictureAvailable);
    this.#syncCaptions();
  }

  #renderReplay() {
    const replay = this.#controlNodes.get("replay_centre");
    this.#parts.replayOverlay.hidden = !this.controls || replay === undefined || replay.node.hidden || replay.shown === false;
  }

  #renderEnding() {
    const parts = this.#parts;
    const modes = this.#sections.modes;
    const video = this.#nextVideo;
    const card = this.controls && modes?.pip.suspended !== true ? modes?.up_next : undefined;
    const wasHidden = parts.upNext.hidden;
    parts.upNext.hidden = card === undefined || video === null;
    this.#root.toggleAttribute("data-up-next", !parts.upNext.hidden);
    this.#syncEndingLine();
    const ended = this.controls ? modes?.live_ended : undefined;
    parts.liveEnded.hidden = ended === undefined;
    parts.liveEnded.textContent = ended === undefined ? "" : this.#text(ended);
    parts.liveEnded.toggleAttribute("data-alone", parts.replayOverlay.hidden);
    if (parts.upNext.hidden) {
      return;
    }
    const main = this.#controlNodes.get("up_next_play")?.node;
    const quiet = this.#controlNodes.get("up_next_cancel")?.node;
    if (main && quiet) this.orderActionPair(main, quiet);
    this.#syncUpNextClearance();
    const seconds = card.countdown_seconds;
    parts.upNext.setAttribute("aria-label", this.#text("notice.up_next"));
    parts.upNext.toggleAttribute("data-stopped", seconds === 0);
    parts.upNext.toggleAttribute("data-held",
      this.#sections.menu?.open === true || Boolean(this.#sections.seek_bar?.scrub));
    if (wasHidden && seconds > 0) {
      parts.upNext.style.setProperty("--up-next-duration", `${seconds}s`);
      for (const animation of parts.upNext.getAnimations?.({ subtree: true }) ?? []) {
        animation.currentTime = 0;
      }
    }
    parts.upNextLabel.textContent = this.#text(card.label_key, seconds > 0 ? { seconds } : {});
    parts.upNextTitle.textContent = video.title;
    const duration = Number.isFinite(video.duration) && video.duration > 0
      ? formatClock(Math.round(video.duration)) : "";
    parts.upNextDuration.textContent = duration;
    const poster = typeof video.poster === "string" ? video.poster : "";
    parts.upNextImage.hidden = poster === "";
    if (parts.upNextImage.getAttribute("src") !== poster) {
      parts.upNextImage.setAttribute("src", poster);
    }
  }

  #syncEndingLine() {
    const root = this.#root;
    const modes = this.#sections.modes;
    const hide = root.hasAttribute("data-compact-player") && root.hasAttribute("data-compact-replay")
      && modes?.phase === "ended" && !modes.ad.active && modes.live_ended === undefined;
    if (hide && !root.hasAttribute("data-ending-line-hidden")) {
      this.#cancelSeek();
      this.#cancelWheel();
    }
    root.toggleAttribute("data-ending-line-hidden", hide);
    this.#parts.seekbar.inert = hide;
  }

  #reportUpNext() {
    this.#ui?.dispatch("REPORT_UP_NEXT", { value: this.#nextVideo === null ? 0 : 1 });
  }

  #playNext() {
    const video = this.#nextVideo;
    if (video === null) {
      return;
    }
    this.nextVideo = null;
    const event = new CustomEvent("playnext", { detail: video, cancelable: true });
    if (this.dispatchEvent(event) && typeof video.src === "string" && video.src !== "") {
      this.src = video.src;
      const played = this.play();
      played?.catch?.(() => {});
    }
  }

  get nextVideo() {
    return this.#nextVideo;
  }

  set nextVideo(value) {
    const valid = value !== null && typeof value === "object" && typeof value.title === "string" && value.title !== "";
    this.#nextVideo = valid ? Object.freeze({ ...value }) : null;
    this.#reportUpNext();
    this.#renderEnding();
    this.#renderCentrePlay();
  }

  #statisticsAllowed() {
    const root = this.#root;
    return this.#setting("ui.statistics.enabled") !== false
      && !root.hasAttribute("data-width-minimal") && !root.hasAttribute("data-ad") && this.#parts.error.hidden;
  }

  #showStatistics(visible) {
    const stats = this.#parts.stats;
    const focused = stats.contains(this.#root.getRootNode().activeElement);
    this.statsVisible = visible;
    if (visible && !stats.hidden) {
      this.#parts.statsClose.focus({ preventScroll: true });
    } else if (!visible && focused) {
      this.#focusAfterStatistics(null);
    }
  }

  #focusAfterStatistics(target) {
    const destination = target !== null && this.#visibleControl(target)
      ? target : this.#controlNodes.get("settings")?.node;
    (destination !== undefined && this.#visibleControl(destination) ? destination : this.#root)
      .focus({ preventScroll: true });
  }

  #copyStatistics() {
    const { statsCopy } = this.#parts;
    const model = this.#statisticsModel();
    const text = statisticsText(statisticsRows({ ...model, all: true }),
      [...statisticsDiagnostics(model, this.#labels), ...this.#statisticsExtraRows()]);
    globalThis.navigator?.clipboard?.writeText(text).then(() => {
      statsCopy.setAttribute("data-copied", "");
      statsCopy.setAttribute("aria-label", this.#text("statistics.copied"));
      this.#setIcon(statsCopy.firstChild, "icon.check");
    }).catch(() => {});
  }

  #resetStatisticsCopy() {
    const { statsCopy } = this.#parts;
    if (statsCopy.hasAttribute("data-copied")) {
      statsCopy.removeAttribute("data-copied");
      this.#setIcon(statsCopy.firstChild, "icon.copy");
    }
  }

  #collectStatistics() {
    const player = this.#player;
    if (player === null || typeof player.setPlaybackReportEnabled !== "function") {
      return;
    }
    const enabled = this.#setting("ui.statistics.enabled") !== false;
    if (enabled !== this.#collecting) {
      this.#setCollecting(enabled);
    }
  }

  #setCollecting(enabled) {
    try {
      this.#player.setPlaybackReportEnabled(enabled);
      this.#collecting = enabled;
    } catch {
      this.#collecting = false;
    }
  }

  #statisticsModel() {
    const video = this.#parts.video;
    return {
      ...readStatistics(this.#player),
      lastCode: this.#lastErrorCode,
      pictureSize: video === undefined ? null : { width: video.videoWidth, height: video.videoHeight },
      locale: this.#locale(),
      text: (key, args) => this.#text(key, args),
      label: (override, key) => (override !== undefined && this.#labels[override] !== DEFAULT_LABELS[override]
        ? this.#labels[override] : this.#text(key)),
      all: this.#root.hasAttribute("data-width-small") && this.#root.clientHeight <= this.#root.clientWidth,
    };
  }

  #statisticsExtraRows() {
    return Object.entries(this.#statsExtras)
      .map(([label, value]) => ({ id: `extra:${label}`, label, value: String(value) }));
  }

  #statisticsControlsTop(rect, origin) {
    if (!this.controls || !this.#chromeVisible()) return null;
    const { controls, minimalChrome } = this.#parts;
    let top = Infinity;
    for (const bar of [controls, minimalChrome]) {
      for (const node of bar.querySelectorAll(".track, button[data-control], .time:not(:empty)")) {
        if (node.closest(".minimal-play") !== null || getComputedStyle(node).visibility !== "visible") continue;
        const box = rect(node);
        if (box.width > 0 && box.height > 0) top = Math.min(top, box.top - origin);
      }
    }
    return Number.isFinite(top) ? top : null;
  }

  #renderStats() {
    this.#statisticsEntry.sync();
    this.#statisticsEntry.place();
    this.#statisticsEntry.element.toggleAttribute("data-glass",
      statisticsSurface(this.#sections.theme_animations?.statistics_surface) === "glass");
    this.#collectStatistics();
    const { stats, statsClose, statsCopy } = this.#parts;
    const root = this.#root;
    const menuOpen = this.#sections.menu?.open === true;
    const portrait = root.clientHeight > root.clientWidth;
    stats.hidden = !this.#statsOn || !this.#statisticsAllowed()
      || (menuOpen && (portrait || root.hasAttribute("data-width-compact")));
    if (stats.hidden) {
      this.#placeStatisticsShade(false, portrait);
      this.#statisticsPanel.clear();
      this.#resetStatisticsCopy();
      return;
    }
    this.#applyStatisticsSurface(portrait);
    this.#syncStatisticsBar();
    stats.toggleAttribute("data-slim", menuOpen);
    stats.toggleAttribute("data-portrait", portrait);
    stats.dir = root.hasAttribute("data-compact-player") && root.hasAttribute("data-compact-statistics")
      && this.#sections.modes?.rtl ? "rtl" : "ltr";
    stats.setAttribute("aria-label", this.#labels.stats);
    statsClose.setAttribute("aria-label", this.#text("statistics.close"));
    if (!statsCopy.hasAttribute("data-copied")) {
      statsCopy.setAttribute("aria-label", this.#text("statistics.copy"));
    }
    statsCopy.hidden = this.#layout === "tv";
    this.#setIcon(statsClose.firstChild, "icon.close");
    this.#setIcon(statsCopy.firstChild, statsCopy.hasAttribute("data-copied") ? "icon.check" : "icon.copy");
    this.#refreshStatistics();
    this.#statisticsPanel.follow(() => this.#refreshStatistics());
  }

  #syncStatisticsBar() {
    const { controls, stats } = this.#parts;
    if (stats.hidden || !this.#root.hasAttribute("data-width-small")
      || !this.#root.hasAttribute("data-touch-input")) return;
    const bounds = elementRect(this.#root);
    const space = this.#rotationSpace(bounds);
    const player = space?.rect(bounds, this.#root) ?? bounds;
    const bar = this.#rectReader(space)(controls);
    if (bar.height > 0) stats.style.setProperty("--statistics-touch-bar", `${player.bottom - bar.top}px`);
  }

  #applyStatisticsSurface(portrait) {
    const { stats } = this.#parts;
    if (!portrait && this.#root.hasAttribute("data-width-small")) {
      stats.removeAttribute("data-surface");
      stats.removeAttribute("data-backdrop");
      return;
    }
    const surface = statisticsSurface(this.#sections.theme_animations?.statistics_surface);
    stats.setAttribute("data-surface", surface);
    stats.toggleAttribute("data-backdrop", surface === "glass"
      && this.#setting("ui.surface.glass.enabled") !== false && this.#contexts().contrast !== "high"
      && !GLASS_QUERIES.some((query) => globalThis.matchMedia?.(query).matches === true));
  }

  #placeStatisticsShade(visible, portrait) {
    const { stats, statsShade } = this.#parts;
    placeStatisticsShade(statsShade, stats, {
      visible: visible && stats.getAttribute("data-surface") === "bare", portrait,
      compact: this.#root.hasAttribute("data-width-compact"),
    });
  }

  #refreshStatistics() {
    if (this.#root === null || this.#parts.stats.hidden) {
      return;
    }
    const model = this.#statisticsModel();
    const motion = this.#root.getAttribute("data-motion");
    this.#statisticsPanel.update({
      groups: statisticsRows(model),
      points: model.report?.points ?? [],
      live: model.live,
      text: model.text,
      still: motion === "reduced"
        || (motion === null && globalThis.matchMedia?.("(prefers-reduced-motion: reduce)").matches === true),
    });
    this.#placeStatisticsShade(true, this.#root.clientHeight > this.#root.clientWidth);
  }

  #render() {
    if (this.#root === null) {
      return;
    }
    this.#applyMotion();
    this.#renderChrome();
    this.#renderModes();
    this.#renderStats();
    this.#glass.refresh();
  }

  #applyMotion() {
    if (this.#root === null) {
      return;
    }
    const context = motionContext(this.#setting("ui.motion.reduce"));
    if (context === this.#root.getAttribute("data-motion")) {
      return;
    }
    if (context === null) {
      this.#root.removeAttribute("data-motion");
    } else {
      this.#root.setAttribute("data-motion", context);
    }
    this.#reportEnvironment();
  }
}

export function defineLuxPlayer(name = "lux-player", registry = globalThis.customElements) {
  const existing = registry.get(name);
  if (existing !== undefined) {
    return existing;
  }
  registry.define(name, LuxPlayerElement);
  return LuxPlayerElement;
}
