import assert from "node:assert/strict";
import test from "node:test";

import { captionPlacement, controlSpacing, liveKind, spinnerSize } from "./control_spacing.mjs";

const COMET = { gap_px: 22, button_gap_px: 26, row_gap_px: 12, side_px: 36, bottom_px: 24 };
const DAWN = { gap_px: 16, button_gap_px: 20, row_gap_px: 12, side_px: 20, bottom_px: 14 };
const WIDE = { width: 960, height: 540, touch: false, tv: false, target: 44, edge: false };

test("a wide player uses the theme's distances", () => {
  assert.deepEqual(controlSpacing(COMET, WIDE),
    {
      box: 24, gap: 22, buttonGap: 26, rowGap: 12, side: 36, bottom: 24, buttonBelow: 10, seekBelow: 1,
      glassTop: 12, edgeInset: 17, separatorMargin: 6, glass: null, text: null,
    });
});

test("a narrow player limits the distances and the text", () => {
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 619, height: 348 }),
    {
      box: 24, gap: 14, buttonGap: 20, rowGap: 12, side: 18, bottom: 14, buttonBelow: 10, seekBelow: 1,
      glassTop: 12, edgeInset: 17, separatorMargin: 6, glass: null, text: 13,
    });
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 479, height: 270 }),
    {
      box: 24, gap: 11, buttonGap: 20, rowGap: 9, side: 12, bottom: 10, buttonBelow: 10, seekBelow: -2,
      glassTop: 12, edgeInset: 17, separatorMargin: 6, glass: null, text: 12,
    });
  assert.equal(controlSpacing(COMET, { ...WIDE, width: 620, height: 348 }).side, 36);
});

test("an upright player has its own distances", () => {
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 360, height: 640 }),
    {
      box: 24, gap: 12, buttonGap: 20, rowGap: 12, side: 16, bottom: 18, buttonBelow: 10, seekBelow: 1,
      glassTop: 12, edgeInset: 23, separatorMargin: 6, glass: null, text: null,
    });
});

test("touch spreads the buttons and the rows, and lifts them off a bar at the edge", () => {
  const sizes = controlSpacing(DAWN, { ...WIDE, touch: true, target: 48, edge: true });
  assert.deepEqual([sizes.buttonGap, sizes.rowGap, sizes.bottom], [24, 18, 48]);
  assert.equal(controlSpacing(DAWN, { ...WIDE, touch: true }).buttonGap, 23);
});

test("a television scales the distances by one and a half", () => {
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 1920, height: 1080, tv: true, target: 72 }),
    {
      box: 36, gap: 33, buttonGap: 39, rowGap: 18, side: 54, bottom: 36, buttonBelow: 18, seekBelow: -1,
      glassTop: 18, edgeInset: 25.5, separatorMargin: 9, glass: null, text: null,
    });
});

test("two pointer targets never overlap", () => {
  const close = { ...DAWN, button_gap_px: 4 };
  for (const [tv, target] of [[false, 44], [false, 48], [true, 72]]) {
    const { box, buttonGap } = controlSpacing(close, { ...WIDE, tv, target });
    assert.equal(box + buttonGap, target);
  }
});

test("the targets on a small phone stay inside the player and off the middle of the bar", () => {
  const phone = { ...WIDE, width: 360, height: 203, touch: true, target: 48 };
  const { side, bottom, rowGap } = controlSpacing(DAWN, phone);
  assert.deepEqual([side, bottom, rowGap], [12, 12, 12]);
  assert.equal(controlSpacing(DAWN, { ...phone, target: 44 }).bottom, 10);
});

test("a glass panel stands off the edges and holds the controls", () => {
  const wide = controlSpacing(COMET, { ...WIDE, glass: "inset" });
  assert.deepEqual(wide.glass, { side: 20, bottom: 16, block: 12, inline: 18, radius: 18 });
  assert.deepEqual([wide.side, wide.bottom, wide.glassTop], [18, 12, 12]);
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 400, height: 225, glass: "awake" }).glass,
    { side: 8, bottom: 8, block: 9, inline: 12, radius: 14 });
  assert.equal(controlSpacing(COMET, { ...WIDE, width: 360, height: 640, glass: "inset" }).glass.side, 12);
  assert.equal(controlSpacing(COMET, { ...WIDE, width: 1920, height: 1080, tv: true, target: 72, glass: "inset" }).glass.side, 30);
});

test("the spinner is smaller on a small player and larger on a television", () => {
  assert.equal(spinnerSize(56, WIDE), 56);
  assert.equal(spinnerSize(56, { ...WIDE, width: 479, height: 270 }), 40);
  assert.equal(spinnerSize(32, { ...WIDE, width: 479, height: 270 }), 32);
  assert.equal(spinnerSize(56, { ...WIDE, width: 239, height: 135 }), 28);
  assert.equal(spinnerSize(56, { ...WIDE, width: 360, height: 640 }), 56);
  assert.equal(spinnerSize(56, { ...WIDE, width: 960, tv: true }), 84);
});

test("the target of a bar at the edge stays clear of the buttons above it", () => {
  const phone = { ...WIDE, touch: true, target: 48, edge: true };
  for (const [width, height] of [[360, 203], [412, 232], [360, 640], [960, 540]]) {
    const { box, bottom, buttonBelow } = controlSpacing(DAWN, { ...phone, width, height });
    assert.ok(bottom - buttonBelow >= phone.target);
    assert.ok(buttonBelow >= 0 && buttonBelow <= (phone.target - box) / 2);
  }
});

test("the target of a bar above the buttons ends where theirs begin", () => {
  for (const touch of [false, true]) {
    const { box, rowGap, seekBelow } = controlSpacing(DAWN, { ...WIDE, touch, target: 48 });
    assert.ok(seekBelow < rowGap - (48 - box) / 2);
  }
});

test("captions rest where the theme and the size of the player put them", () => {
  const cases = [
    [80, { width: 960, height: 540, rows: 2 }, 80, 24, null],
    [80, { width: 619, height: 348, rows: 2 }, 80, 24, 15],
    [80, { width: 479, height: 270, rows: 2 }, 58, 12, 13],
    [80, { width: 339, height: 191, rows: 2 }, 58, 12, 12],
    [80, { width: 360, height: 640, rows: 2, touch: true }, 80, 24, 15],
    [72, { width: 400, height: 225, rows: 1 }, 48, 12, 13],
    [88, { width: 400, height: 225, rows: 1, glass: "inset" }, 58, 12, 13],
    [104, { width: 400, height: 225, rows: 2, glass: "inset" }, 74, 12, 13],
    [98, { width: 400, height: 225, rows: 3 }, 72, 12, 13],
    [98, { width: 330, height: 186, rows: 3, live: "fixed" }, 84, 12, 12],
    [66, { width: 400, height: 225, rows: 1, touch: true, edge: true }, 78, 24, 13],
    [104, { width: 600, height: 338, rows: 2, glass: "inset" }, 92, 24, 15],
    [80, { width: 960, height: 540, rows: 2, live: "fixed" }, 62, 24, null],
    [104, { width: 960, height: 540, rows: 2, glass: "inset", live: "fixed" }, 84, 24, null],
    [72, { width: 960, height: 540, rows: 1, live: "fixed" }, 72, 24, null],
    [72, { width: 360, height: 640, rows: 1, touch: true, live: "rewind" }, 124, 24, 15],
    [88, { width: 360, height: 640, rows: 1, glass: "inset", live: "rewind" }, 112, 24, 15],
    [72, { width: 600, height: 338, rows: 1, live: "rewind" }, 82, 24, 15],
    [88, { width: 600, height: 338, rows: 1, glass: "inset", live: "rewind" }, 96, 24, 15],
    [72, { width: 400, height: 225, rows: 1, live: "rewind" }, 58, 12, 13],
    [66, { width: 960, height: 540, rows: 1, touch: true, edge: true }, 96, 24, null],
    [80, { width: 1920, height: 1080, rows: 2, tv: true }, 120, 36, null],
  ];
  for (const [captions, player, shown, hidden, text] of cases) {
    const conditions = { ...WIDE, ...player };
    assert.deepEqual(captionPlacement(captions, { ...conditions, shown: true }), { bottom: shown, text }, JSON.stringify(player));
    assert.deepEqual(captionPlacement(captions, { ...conditions, shown: false }), { bottom: hidden, text }, JSON.stringify(player));
  }
});

test("a live stream can rewind when its window lasts at least thirty seconds", () => {
  assert.equal(liveKind({ live: false, start: 0, end: 60e6 }), "none");
  assert.equal(liveKind({ live: true, start: 0, end: 29e6 }), "fixed");
  assert.equal(liveKind({ live: true, start: 5e6, end: 35e6 }), "rewind");
});
