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
const COMPACT_WIDTH = 620;
const SMALL_WIDTH = 480;
const PORTRAIT = Object.freeze({ side_px: 16, bottom_px: 18, gap_px: 12, button_gap_px: 16 });
const COMPACT = Object.freeze({ side_px: 18, bottom_px: 14, gap_px: 14, button_gap_px: 16, text_px: 13 });
const SMALL = Object.freeze({ side_px: 12, bottom_px: 10, gap_px: 11, button_gap_px: 14, text_px: 12 });

export function controlSpacing(spacing, { width, height, touch, tv, target, edge }) {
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
  const lifted = touch && edge;
  const bottom = Math.max(sizes.bottom_px * scale, lifted ? target : reach);
  const rowGap = Math.max(sizes.row_gap_px * scale, touch ? reach : 0);
  return {
    box,
    gap: sizes.gap_px * scale,
    buttonGap: Math.max(sizes.button_gap_px * scale, target - box),
    rowGap,
    side: Math.max(sizes.side_px * scale, reach),
    bottom,
    buttonBelow: lifted ? Math.min(reach, bottom - target) : reach,
    seekBelow: Math.min(rowGap - reach - TARGET_CLEARANCE, reach),
    glassTop: GLASS_TOP * scale,
    edgeInset: (portrait ? PORTRAIT_EDGE_INSET : EDGE_INSET) * scale,
    separatorMargin: SEPARATOR_MARGIN * scale,
    text: sizes.text_px === null ? null : sizes.text_px * scale,
  };
}
