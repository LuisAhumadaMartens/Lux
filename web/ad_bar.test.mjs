import assert from "node:assert/strict";
import test from "node:test";

import { adBarContent, adBarSpacing } from "./ad_bar.mjs";

const DAWN = { gap_px: 16, button_gap_px: 20, row_gap_px: 12, side_px: 20, bottom_px: 14 };
const WIDE = {
  width: 960, height: 540, touch: false, tv: false, target: 44, edge: false, rows: 1, glass: "full", track: 4, pills: true,
};
const TOUCH = { touch: true, target: 48 };
const SMALL = { width: 400, height: 225 };
const UPRIGHT = { width: 330, height: 587 };

test("the band follows the design and grows to hold its controls", () => {
  for (const [player, band] of [
    [{ rows: 2 }, 66],
    [{}, 60],
    [{ rows: 2, edge: true }, 56],
    [{ glass: "inset" }, 66],
    [{ rows: 2, glass: "inset" }, 82],
    [{ ...TOUCH, rows: 2 }, 88],
    [{ ...TOUCH, rows: 2, edge: true }, 94],
    [{ ...SMALL, rows: 2 }, 58],
    [SMALL, 46],
    [{ ...SMALL, glass: "inset" }, 56],
    [{ ...UPRIGHT, rows: 2 }, 66],
  ]) {
    assert.equal(adBarSpacing(DAWN, { ...WIDE, ...player }).band, band, JSON.stringify(player));
  }
});

test("the click areas never reach above the band", () => {
  for (const size of [{}, SMALL, UPRIGHT, { width: 300, height: 169 }]) {
    for (const input of [{}, TOUCH]) {
      for (const shape of [{}, { rows: 2 }, { rows: 2, edge: true }, { glass: "inset" }]) {
        const sizes = adBarSpacing(DAWN, { ...WIDE, ...size, ...input, ...shape });
        const row = Math.max(sizes.box, sizes["pill-height"], sizes["icon-pill-height"]);
        const centre = sizes.bottom + sizes["glass-bottom"] + (shape.glass ? 1 : 0) + row / 2;
        for (const [height, over] of [
          [sizes.box, sizes["button-over"]],
          [sizes["pill-height"], sizes["pill-over"]],
          [sizes["icon-pill-height"], sizes["icon-pill-over"]],
        ]) {
          assert.ok(over >= 0 && centre + height / 2 + over <= sizes.band + 1e-9, JSON.stringify({ size, input, shape }));
        }
      }
    }
  }
});

test("a television bar is one and a half times as large", () => {
  const plain = adBarSpacing(DAWN, { ...WIDE, rows: 2 });
  const tv = adBarSpacing(DAWN, { ...WIDE, width: 1440, height: 810, tv: true, target: 66, rows: 2 });
  for (const name of ["band", "gap", "button-gap", "pill-height", "status-text", "badge-text"]) {
    assert.equal(tv[name], plain[name] * 1.5, name);
  }
});

test("a glass theme keeps its panel off the edges", () => {
  const sizes = adBarSpacing(DAWN, { ...WIDE, glass: "inset" });
  assert.deepEqual([sizes["glass-side"], sizes["glass-bottom"]], [10, 8]);
  assert.deepEqual(["glass-side", "glass-bottom"].map((name) => adBarSpacing(DAWN, WIDE)[name]), [0, 0]);
});

test("the volume button leaves upright, narrow and small touch players", () => {
  const volume = (player) => adBarContent({ ...WIDE, ...player }).volume;
  assert.equal(volume({}), true);
  assert.equal(volume(TOUCH), true);
  assert.equal(volume(SMALL), true);
  assert.equal(volume(UPRIGHT), false);
  assert.equal(volume({ width: 300, height: 169 }), false);
  assert.equal(volume({ ...SMALL, ...TOUCH }), false);
});

test("the width and the shape choose what the bar shows", () => {
  const content = (player) => {
    const { volume, ...rest } = adBarContent({ ...WIDE, ...player });
    return rest;
  };
  assert.deepEqual(content({}), { fit: [], badge: true, shortBadge: false, learnMoreText: true, skipIcon: true });
  assert.deepEqual(content(SMALL), { fit: [], badge: true, shortBadge: true, learnMoreText: false, skipIcon: true });
  assert.deepEqual(content({ width: 300, height: 169 }),
    { fit: [], badge: false, shortBadge: true, learnMoreText: false, skipIcon: true });
  assert.deepEqual(content(UPRIGHT),
    { fit: ["track"], badge: true, shortBadge: false, learnMoreText: false, skipIcon: false });
  assert.deepEqual(content({ ...UPRIGHT, rows: 2 }).fit, []);
  assert.deepEqual(content({ ...UPRIGHT, edge: true }).fit, []);
});
