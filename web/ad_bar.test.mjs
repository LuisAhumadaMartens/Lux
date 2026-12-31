import assert from "node:assert/strict";
import test from "node:test";

import { AD_BAR_FIT, adBarContent, adBarSpacing } from "./ad_bar.mjs";

const DAWN = { gap_px: 16, button_gap_px: 20, row_gap_px: 12, side_px: 20, bottom_px: 14 };
const WIDE = {
  width: 960, height: 540, touch: false, tv: false, target: 44, edge: false, rows: 1, glass: "full", track: 4, pills: true,
};
const TOUCH = { touch: true, target: 48 };
const SMALL = { width: 400, height: 225 };
const UPRIGHT = { width: 330, height: 587 };
const THIN = { width: 200, height: 113 };

test("the strip ends a fixed step above the measured bar", () => {
  for (const [player, band] of [
    [{ rows: 2 }, 65],
    [{}, 53],
    [{ rows: 2, edge: true }, 53],
    [{ glass: "inset" }, 65],
    [{ rows: 2, glass: "inset" }, 81],
    [{ ...TOUCH, rows: 2 }, 88],
    [{ ...TOUCH, rows: 2, edge: true }, 102],
    [{ ...SMALL, rows: 2 }, 59],
    [SMALL, 54],
    [{ ...SMALL, glass: "inset" }, 60],
    [{ ...UPRIGHT, rows: 2 }, 70],
    [THIN, 47],
    [{ ...THIN, glass: "inset" }, 47],
    [{ ...THIN, ...TOUCH }, 53],
  ]) {
    assert.equal(adBarSpacing(DAWN, { ...WIDE, ...player }).band, band, JSON.stringify(player));
  }
});

test("the click areas never reach above the band", () => {
  for (const size of [{}, SMALL, UPRIGHT, { width: 300, height: 169 }]) {
    for (const input of [{}, TOUCH]) {
      for (const shape of [{}, { rows: 2 }, { rows: 2, edge: true }, { glass: "inset" }]) {
        const sizes = adBarSpacing(DAWN, { ...WIDE, ...size, ...input, ...shape });
        const areas = [[sizes.box, sizes["button-over"]], [sizes.box, sizes["sound-over"]], [sizes["pill-height"], sizes["pill-over"]]];
        if (size.width !== undefined) {
          areas.push([sizes["icon-pill-height"], sizes["icon-pill-over"]]);
        }
        const row = Math.max(...areas.map(([height]) => height));
        const centre = sizes.bottom + sizes["glass-bottom"] + (shape.glass ? 1 : 0) + row / 2;
        for (const [height, over] of areas) {
          assert.ok(over >= 0 && centre + height / 2 + over <= sizes.band + 1e-9, JSON.stringify({ size, input, shape }));
        }
      }
    }
  }
});

test("the sound button has the touch area of the design", () => {
  const sound = (player) => {
    const sizes = adBarSpacing(DAWN, { ...WIDE, ...player });
    return [
      sizes.box + sizes["sound-before"] + sizes["sound-after"], sizes.box + sizes["sound-over"] + sizes["sound-under"],
      sizes["button-gap"],
    ];
  };
  assert.deepEqual(sound({ ...UPRIGHT, ...TOUCH }), [46, 48, 10]);
  assert.deepEqual(sound({ ...SMALL, ...TOUCH }), [46, 48, 14]);
  assert.deepEqual(sound({ ...THIN, ...TOUCH }), [39, 48, 8]);
  assert.deepEqual(sound({ ...UPRIGHT, ...TOUCH, pills: false }), [34, 48, 10]);
  assert.deepEqual(sound({ ...SMALL, ...TOUCH, pills: false }), [38, 48, 14]);
  assert.equal(sound({ ...THIN, ...TOUCH, pills: false })[0], 32);
  assert.deepEqual([UPRIGHT, { width: 300, height: 169 }, THIN].map((player) => sound(player)[2]), [10, 10, 8]);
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
  const wide = {
    fit: [], thin: false, inLine: true, badge: true, shortBadge: false, learnMoreText: true, skipIcon: true,
  };
  const small = { ...wide, shortBadge: true, learnMoreText: false };
  const upright = { ...wide, fit: ["track"], learnMoreText: false, skipIcon: false };
  assert.deepEqual(content({}), wide);
  assert.deepEqual(content(SMALL), small);
  assert.deepEqual(content({ width: 300, height: 169 }), { ...small, badge: false });
  assert.deepEqual(content(THIN), { ...small, badge: false, thin: true, inLine: false });
  assert.deepEqual(content(UPRIGHT), upright);
  assert.deepEqual(content({ ...UPRIGHT, rows: 2 }), { ...upright, fit: [], inLine: false });
  assert.deepEqual(content({ ...UPRIGHT, edge: true }), { ...upright, fit: [], inLine: false });
});

test("the contents give way in one order", () => {
  assert.deepEqual(AD_BAR_FIT, ["track", "short", "time", "badge"]);
});
