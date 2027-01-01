import assert from "node:assert/strict";
import test from "node:test";

import { captionPlacement, controlSpacing, liveKind, spinnerSize } from "./control_spacing.mjs";

const COMET = { gap_px: 22, button_gap_px: 26, row_gap_px: 12, side_px: 36, bottom_px: 24 };
const DAWN = { gap_px: 16, button_gap_px: 20, row_gap_px: 12, side_px: 20, bottom_px: 14 };
const WIDE = { width: 960, height: 540, touch: false, tv: false, target: 44, edge: false };

test("a wide player uses the theme's distances", () => {
  assert.deepEqual(controlSpacing(COMET, WIDE),
    {
      box: 24, gap: 22, buttonGap: 26, muteGap: 22, rowGap: 12, side: 36, bottom: 24, buttonAbove: 10, buttonAcross: 8, buttonBelow: 10, rowReach: 10, seekReach: 6,
      glassTop: 12, edgeInset: 17, separatorMargin: 6, glass: null, text: null,
    });
});

test("a narrow player limits the distances and the text", () => {
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 619, height: 348 }),
    {
      box: 24, gap: 14, buttonGap: 16, muteGap: 14, rowGap: 12, side: 18, bottom: 14, buttonAbove: 10, buttonAcross: 8, buttonBelow: 10, rowReach: 10, seekReach: 6,
      glassTop: 12, edgeInset: 17, separatorMargin: 6, glass: null, text: 13,
    });
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 479, height: 270 }),
    {
      box: 24, gap: 11, buttonGap: 14, muteGap: 11, rowGap: 9, side: 12, bottom: 10, buttonAbove: 10, buttonAcross: 7, buttonBelow: 10, rowReach: 10, seekReach: 5,
      glassTop: 12, edgeInset: 17, separatorMargin: 6, glass: null, text: 12,
    });
  assert.equal(controlSpacing(COMET, { ...WIDE, width: 620, height: 348 }).side, 36);
});

test("the area under a button stops above a bar along the edge", () => {
  const sides = ({ buttonAbove, buttonBelow }) => [buttonAbove, buttonBelow];
  assert.deepEqual(sides(controlSpacing(COMET, { ...WIDE, width: 240, height: 135, edge: true })), [14, 6]);
  assert.deepEqual(sides(controlSpacing(COMET, { ...WIDE, width: 620, height: 348, edge: true })), [10, 10]);
});

test("an upright player has its own distances", () => {
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 360, height: 640 }),
    {
      box: 24, gap: 12, buttonGap: 16, muteGap: 12, rowGap: 12, side: 16, bottom: 18, buttonAbove: 10, buttonAcross: 8, buttonBelow: 10, rowReach: 10, seekReach: 6,
      glassTop: 12, edgeInset: 23, separatorMargin: 6, glass: null, text: null,
    });
});

test("touch spreads the buttons and the rows, and lifts them off a bar at the edge", () => {
  const phone = { ...WIDE, touch: true, target: 48, edge: true };
  const sizes = controlSpacing(DAWN, phone);
  assert.deepEqual([sizes.buttonGap, sizes.rowGap, sizes.bottom], [23, 18, 23]);
  const small = controlSpacing(COMET, { ...phone, width: 400, height: 225 });
  assert.deepEqual([small.buttonGap, small.rowGap, small.bottom], [20, 9, 19]);
  assert.equal(controlSpacing(COMET, phone).buttonGap, 26);
  assert.deepEqual([sizes, small, controlSpacing(COMET, phone)].map(({ muteGap }) => muteGap), [23, 23, 23]);
});

test("touch edge targets extend around the glyph at every width and orientation", () => {
  for (const [width, height] of [[960, 540], [600, 338], [400, 225], [390, 693]]) {
    const pointer = controlSpacing(DAWN, { width, height, target: 44, touch: false, tv: false, edge: true });
    for (const target of [44, 48]) {
      const sizes = controlSpacing(DAWN, { width, height, target, touch: true, tv: false, edge: true });
      assert.deepEqual([sizes.buttonAbove, sizes.buttonAcross, sizes.buttonBelow], [20, width === 400 ? 10 : 11, 3]);
      assert.equal(sizes.bottom, pointer.bottom + 9);
    }
  }
});

test("a television scales the distances by one and a half", () => {
  assert.deepEqual(controlSpacing(COMET, { ...WIDE, width: 1920, height: 1080, tv: true, target: 72 }),
    {
      box: 36, gap: 33, buttonGap: 39, muteGap: 33, rowGap: 18, side: 54, bottom: 36, buttonAbove: 18, buttonAcross: 18, buttonBelow: 18, rowReach: 9, seekReach: 9,
      glassTop: 18, edgeInset: 25.5, separatorMargin: 9, glass: null, text: null,
    });
});

test("neighbouring pointer targets meet in the middle of the space between them", () => {
  for (const [tv, target] of [[false, 44], [false, 48], [true, 72]]) {
    for (const [gap, row] of [[4, 6], [20, 12], [20, 10], [40, 30]]) {
      const spacing = { ...DAWN, button_gap_px: gap, row_gap_px: row };
      const { box, buttonGap, buttonAbove, buttonAcross, rowGap, rowReach, seekReach } = controlSpacing(spacing, { ...WIDE, tv, target });
      const reach = (target - box) / 2;
      assert.equal(buttonAcross, Math.min(buttonGap / 2, tv ? reach : reach - 2));
      assert.equal(buttonAbove, reach);
      assert.equal(rowReach, tv ? Math.min(Math.floor(rowGap / 2), reach) : reach);
      assert.equal(seekReach, Math.min(Math.ceil(rowGap / 2), reach));
    }
  }
});

test("large pointer targets stop at the gap to the row of the seek bar", () => {
  const { buttonAbove, rowGap, rowReach } = controlSpacing(DAWN, { ...WIDE, target: 66 });
  assert.ok(buttonAbove > rowReach);
  assert.equal(rowReach, Math.max(rowGap, 12));
});

test("touch buttons have the design's area around their icon", () => {
  const sides = ({ buttonAbove, buttonAcross, buttonBelow }) => [buttonAbove, buttonAcross, buttonBelow];
  for (const target of [44, 48]) {
    const touch = { ...WIDE, touch: true, target };
    assert.deepEqual(sides(controlSpacing(DAWN, touch)), [10, 11, 14]);
    assert.deepEqual(sides(controlSpacing(DAWN, { ...touch, width: 360, height: 640 })), [10, 11, 14]);
    assert.deepEqual(sides(controlSpacing(DAWN, { ...touch, width: 400, height: 225 })), [10, 10, 10]);
  }
  assert.deepEqual(sides(controlSpacing(DAWN, { ...WIDE, touch: true, target: 56 })), [14, 11.5, 14]);
});

test("the targets on a small phone stay inside the player and off the middle of the bar", () => {
  const phone = { ...WIDE, width: 360, height: 203, touch: true, target: 48 };
  const { side, bottom, rowGap, buttonAcross, buttonBelow } = controlSpacing(DAWN, phone);
  assert.deepEqual([side, bottom, rowGap], [12, 10, 9]);
  assert.deepEqual([buttonAcross, buttonBelow], [10, 10]);
  assert.equal(controlSpacing(DAWN, { ...phone, glass: "inset" }).buttonBelow, 14);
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
    [66, { width: 400, height: 225, rows: 1, touch: true, edge: true }, 57, 24, 13],
    [104, { width: 600, height: 338, rows: 2, glass: "inset" }, 92, 24, 15],
    [80, { width: 960, height: 540, rows: 2, live: "fixed" }, 62, 24, null],
    [104, { width: 960, height: 540, rows: 2, glass: "inset", live: "fixed" }, 84, 24, null],
    [72, { width: 960, height: 540, rows: 1, live: "fixed" }, 72, 24, null],
    [72, { width: 360, height: 640, rows: 1, touch: true, live: "rewind" }, 124, 24, 15],
    [88, { width: 360, height: 640, rows: 1, glass: "inset", live: "rewind" }, 112, 24, 15],
    [72, { width: 600, height: 338, rows: 1, live: "rewind" }, 82, 24, 15],
    [88, { width: 600, height: 338, rows: 1, glass: "inset", live: "rewind" }, 96, 24, 15],
    [72, { width: 400, height: 225, rows: 1, live: "rewind" }, 58, 12, 13],
    [66, { width: 960, height: 540, rows: 1, touch: true, edge: true }, 75, 24, null],
    [80, { width: 1920, height: 1080, rows: 2, tv: true }, 120, 36, null],
  ];
  for (const [captions, player, shown, hidden, text] of cases) {
    const conditions = { ...WIDE, ...player };
    const showing = captionPlacement(captions, { ...conditions, shown: true });
    const resting = captionPlacement(captions, { ...conditions, shown: false });
    assert.deepEqual([showing.bottom, showing.text], [shown, text], JSON.stringify(player));
    assert.deepEqual([resting.bottom, resting.text], [hidden, text], JSON.stringify(player));
    assert.equal(resting.card, showing.card, JSON.stringify(player));
  }
});

test("the Up next card rests where captions do and clears an edge seek bar only in a small touch player", () => {
  const cases = [
    [80, { width: 960, height: 540, rows: 2 }, 80],
    [66, { width: 960, height: 540, rows: 1, touch: true, edge: true }, 66],
    [66, { width: 560, height: 315, rows: 1, touch: true, edge: true }, 66],
    [66, { width: 400, height: 225, rows: 1, edge: true }, 48],
    [66, { width: 400, height: 225, rows: 1, touch: true, edge: true }, 78],
    [66, { width: 330, height: 587, rows: 1, touch: true, edge: true }, 66],
    [104, { width: 560, height: 315, rows: 2, glass: "inset" }, 92],
    [98, { width: 300, height: 169, rows: 3 }, 72],
    [88, { width: 1920, height: 1080, rows: 1, tv: true, glass: "inset" }, 132],
  ];
  for (const [captions, player, card] of cases) {
    assert.equal(captionPlacement(captions, { ...WIDE, ...player, shown: false }).card, card, JSON.stringify(player));
  }
});

test("a live stream can rewind when its window lasts at least thirty seconds", () => {
  assert.equal(liveKind({ live: false, start: 0, end: 60e6 }), "none");
  assert.equal(liveKind({ live: true, start: 0, end: 29e6 }), "fixed");
  assert.equal(liveKind({ live: true, start: 5e6, end: 35e6 }), "rewind");
});
