const CONTROL_BOX = 24;
const TV_SCALE = 1.5;
const TOUCH_BUTTON_GAP = 23;
const TOUCH_ROW_GAP = 18;
const TOUCH_EDGE_LIFT = 32;
const GLASS_TOP = 12;
const SEPARATOR_MARGIN = 6;
const TARGET_CLEARANCE = 1;
const EDGE_INSET = 17;
const PORTRAIT_EDGE_INSET = 23;
const INSET_GLASS = Object.freeze({ side: 20, bottom: 16, block: 12, inline: 18, radius: 18 });
const PORTRAIT_GLASS = Object.freeze({ side: 12, bottom: 12, block: 12, inline: 14, radius: 18 });
const SMALL_GLASS = Object.freeze({ side: 8, bottom: 8, block: 9, inline: 12, radius: 14 });
const SMALL_SPINNER = 40;
const SMALLEST_SPINNER = 28;
const COMPACT_WIDTH = 620;
const SMALL_WIDTH = 480;
const SMALLEST_WIDTH = 240;
const PORTRAIT = Object.freeze({ side_px: 16, bottom_px: 18, gap_px: 12, button_gap_px: 16 });
const COMPACT = Object.freeze({ side_px: 18, bottom_px: 14, gap_px: 14, button_gap_px: 16, text_px: 13 });
const SMALL = Object.freeze({ side_px: 12, bottom_px: 10, gap_px: 11, button_gap_px: 14, text_px: 12 });

export function controlSpacing(spacing, { width, height, touch, tv, target, edge, glass = "full" }) {
  const scale = tv ? TV_SCALE : 1;
  const across = width / scale;
  let sizes = { ...spacing, text_px: null };
  let small = false;
  const portrait = height > width;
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
    sizes.button_gap_px = Math.max(sizes.button_gap_px, TOUCH_BUTTON_GAP);
    sizes.bottom_px += edge ? TOUCH_EDGE_LIFT : 0;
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
  const lifted = touch && edge;
  const bottom = Math.max(sizes.bottom_px * scale, lifted ? target : reach - (inset?.bottom ?? 0));
  const rowGap = Math.max(sizes.row_gap_px * scale, touch ? reach : 0);
  return {
    box,
    gap: sizes.gap_px * scale,
    buttonGap: Math.max(sizes.button_gap_px * scale, target - box),
    rowGap,
    side: Math.max(sizes.side_px * scale, reach - (inset?.side ?? 0)),
    bottom,
    buttonBelow: lifted ? Math.min(reach, bottom - target) : reach,
    seekBelow: Math.min(rowGap - reach - TARGET_CLEARANCE, reach),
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
