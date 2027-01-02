const CONTROL_BOX = 24;
const TOUCH_REACH = 12;
const POINTER_TRIM = Object.freeze({ above: 0, across: 2, below: 0 });
const TOUCH_TRIM = Object.freeze({ above: 2, across: 1, below: -2 });
const TV_SCALE = 1.5;
const TOUCH_BUTTON_GAP = 23;
const SMALL_TOUCH_BUTTON_GAP = 20;
const TOUCH_ROW_GAP = 18;
const TOUCH_EDGE_LIFT = 9;
export const EDGE_TOUCH_REACH = Object.freeze({
  time: Object.freeze({ above: 20, across: 8, below: 4 }),
  badge: Object.freeze({ above: 20, across: 8, below: 6 }),
});
const EDGE_TOUCH_BUTTON = Object.freeze({ above: 20, across: 11, below: 3 });
const GLASS_TOP = 12;
const SEPARATOR_MARGIN = 6;
export const LIVE_CLOCK_SEPARATOR_MARGIN = 8;
const EDGE_INSET = 17;
const PORTRAIT_EDGE_INSET = 23;
export const CONTROL_FOCUS = Object.freeze({
  fill: "#fff", ring: "2px", gap: "3px", corner: "8px", ink: "#0c1020", shade: "rgb(0 0 0 / 35%)",
  "icon-room": "6px", "small-icon-room": "5px",
  "shadow-y": "4px", "shadow-wide": "16px", "shadow-small": "14px", "shadow-keyboard": "rgb(0 0 0 / 30%)",
  "list-corner": "11px", "row-room": "7px", "main-idle": "rgb(255 255 255 / 26%)",
  "volume-spread": "5px", "volume-halo": "rgb(255 255 255 / 34%)",
});
export const TV_LIVE_BADGE = Object.freeze({
  face: "rgb(255 255 255)", edge: "rgb(255 255 255 / 20%)", radius: "6px",
  shadow: "0 0 0 4px rgb(255 255 255), 0 4px 16px 4px rgb(0 0 0 / 30%)",
  density: TV_SCALE,
});
export const SEEK_AREA = Object.freeze({
  pointer: 14, "touch-above": 26, "touch-below": 14, "split-above": 12, "split-below": 16, edge: 46,
});
const INSET_GLASS = Object.freeze({ side: 20, bottom: 16, block: 12, inline: 18, radius: 18 });
const PORTRAIT_GLASS = Object.freeze({ side: 12, bottom: 12, block: 12, inline: 14, radius: 18 });
const SMALL_GLASS = Object.freeze({ side: 8, bottom: 8, block: 9, inline: 12, radius: 14 });
const SMALL_SPINNER = 40;
const SMALLEST_SPINNER = 28;
const COMPACT_WIDTH = 620;
const SMALL_WIDTH = 480;
const NARROW_WIDTH = 340;
const SMALLEST_WIDTH = 240;
const REWIND_SECONDS = 30;
const CAPTIONS = Object.freeze({
  rest: 24,
  smallRest: 12,
  touchEdgeCard: 30,
  touchPortraitLive: 24,
  narrowLive: 12,
  smallThreeRows: 72,
  smallTwoRows: Object.freeze({ plain: 58, glass: 74 }),
  smallOneRow: Object.freeze({ plain: 48, glass: 58 }),
  fixedLive: Object.freeze({ plain: 62, glass: 84 }),
  portraitRewind: Object.freeze({ plain: 100, glass: 112 }),
  compactRewind: Object.freeze({ plain: 82, glass: 96 }),
  compactGlassRows: 92,
});
const CAPTION_TEXT = Object.freeze({ compact: 15, small: 13, narrow: 12 });
const PORTRAIT = Object.freeze({ side_px: 16, bottom_px: 18, gap_px: 12, button_gap_px: 16 });
const COMPACT = Object.freeze({ side_px: 18, bottom_px: 14, gap_px: 14, button_gap_px: 16, text_px: 13 });
const SMALL = Object.freeze({ side_px: 12, bottom_px: 10, gap_px: 11, button_gap_px: 14, text_px: 12 });
const EDGE_TRACK = 4;

function buttonReach(reach, { touch, tv }) {
  if (tv) return { above: reach, across: reach, below: reach };
  const base = touch ? Math.max(reach, TOUCH_REACH) : reach;
  const trim = touch ? TOUCH_TRIM : POINTER_TRIM;
  return Object.fromEntries(Object.entries(trim).map(([side, less]) => [side, Math.max(base - less, 0)]));
}

export function tvLiveClockLimit(width) {
  if (width < SMALL_WIDTH) return `${SMALL.text_px}px`;
  if (width < COMPACT_WIDTH) return `${COMPACT.text_px}px`;
  return "100%";
}

export function controlSpacing(spacing, { width, height, touch, tv, target, edge, glass = "full" }) {
  const scale = tv ? TV_SCALE : 1;
  const across = width / scale;
  let sizes = { ...spacing, text_px: null };
  let small = false;
  const portrait = height > width;
  const touchEdge = touch && edge && !tv;
  if (portrait) {
    sizes = { ...sizes, ...PORTRAIT };
  } else if (across < COMPACT_WIDTH) {
    small = across < SMALL_WIDTH;
    const limits = small ? SMALL : COMPACT;
    for (const [name, limit] of Object.entries(limits)) {
      sizes[name] = Math.min(sizes[name] ?? limit, limit);
    }
  }
  if (small) {
    sizes.row_gap_px = Math.min(sizes.row_gap_px, Math.round(sizes.row_gap_px * 0.75));
  } else if (touch) {
    sizes.row_gap_px = Math.max(sizes.row_gap_px, TOUCH_ROW_GAP);
  }
  if (touch) {
    sizes.button_gap_px = small ? SMALL_TOUCH_BUTTON_GAP : Math.max(sizes.button_gap_px, TOUCH_BUTTON_GAP);
  }
  const box = CONTROL_BOX * scale;
  const reach = (target - box) / 2;
  let inset = null;
  if (glass !== "full") {
    const size = portrait ? PORTRAIT_GLASS : small ? SMALL_GLASS : INSET_GLASS;
    inset = Object.fromEntries(Object.entries(size).map(([name, value]) => [name, value * scale]));
    sizes.side_px = size.inline;
    sizes.bottom_px = size.block;
  }
  const buttonGap = sizes.button_gap_px * scale;
  const rowGap = sizes.row_gap_px * scale;
  const bottom = (sizes.bottom_px + (touchEdge ? TOUCH_EDGE_LIFT : 0)) * scale;
  const button = touchEdge ? EDGE_TOUCH_BUTTON : buttonReach(reach, { touch, tv });
  const room = bottom + (inset?.bottom ?? 0);
  const below = Math.min(edge ? Math.max(room - EDGE_TRACK * scale, 0) : room, button.below);
  const halfRow = Math.floor(rowGap / 2);
  return {
    box,
    gap: sizes.gap_px * scale,
    buttonGap,
    muteGap: (touch ? Math.max(sizes.gap_px, TOUCH_BUTTON_GAP) : sizes.gap_px) * scale,
    rowGap,
    side: sizes.side_px * scale,
    bottom,
    buttonAbove: button.above + Math.min(room, button.below) - below,
    buttonAcross: Math.min(buttonGap / 2, button.across),
    buttonBelow: below,
    rowReach: tv ? Math.min(halfRow, reach) : Math.min(button.above, Math.max(rowGap, TOUCH_REACH)),
    seekReach: Math.min(rowGap - halfRow, reach),
    glassTop: inset === null ? GLASS_TOP * scale : inset.block,
    glass: inset,
    edgeInset: (portrait ? PORTRAIT_EDGE_INSET : EDGE_INSET) * scale,
    separatorMargin: SEPARATOR_MARGIN * scale,
    text: sizes.text_px === null ? null : sizes.text_px * scale,
  };
}

export function spinnerSize(size, { width, height, tv }) {
  const scale = tv ? TV_SCALE : 1;
  const across = width / scale;
  const limit = height > width || across >= SMALL_WIDTH ? size
    : across < SMALLEST_WIDTH ? SMALLEST_SPINNER : SMALL_SPINNER;
  return Math.min(size, limit) * scale;
}

export function liveKind({ live, start, end }) {
  if (!live) return "none";
  return end - start >= REWIND_SECONDS * 1e6 ? "rewind" : "fixed";
}

export function captionPlacement(captions, { width, height, touch, tv, edge, rows, glass = "full", live = "none", shown }) {
  const scale = tv ? TV_SCALE : 1;
  const across = width / scale;
  const portrait = height > width;
  const small = !portrait && across < SMALL_WIDTH;
  const narrow = !portrait && across < NARROW_WIDTH;
  const compact = !portrait && across < COMPACT_WIDTH;
  const kind = glass === "full" ? "plain" : "glass";
  const inline = rows === 1 && !edge;
  const wraps = inline && live === "rewind";
  let bar = captions;
  if (small) {
    bar = rows > 2 ? CAPTIONS.smallThreeRows
      : (rows === 2 || wraps ? CAPTIONS.smallTwoRows : CAPTIONS.smallOneRow)[kind];
  } else if (live === "fixed" && !inline) {
    bar = CAPTIONS.fixedLive[kind];
  } else if (wraps && (portrait || compact)) {
    bar = (portrait ? CAPTIONS.portraitRewind : CAPTIONS.compactRewind)[kind];
  } else if (compact && rows === 2 && kind === "glass") {
    bar = CAPTIONS.compactGlassRows;
  }
  let bottom = bar;
  if (!shown) {
    bottom = small && !touch ? CAPTIONS.smallRest : CAPTIONS.rest;
  }
  if (shown) {
    bottom += touch && edge && !tv ? TOUCH_EDGE_LIFT : 0;
    bottom += touch && portrait && live !== "none" && !edge ? CAPTIONS.touchPortraitLive : 0;
    bottom += narrow && live !== "none" && rows > 2 ? CAPTIONS.narrowLive : 0;
  }
  const text = narrow ? CAPTION_TEXT.narrow : small ? CAPTION_TEXT.small
    : compact || portrait ? CAPTION_TEXT.compact : null;
  const card = bar + (small && touch && edge ? CAPTIONS.touchEdgeCard : 0);
  return { bottom: bottom * scale, card: card * scale, text: text === null ? null : text * scale };
}
