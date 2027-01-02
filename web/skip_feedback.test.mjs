import assert from "node:assert/strict";
import test from "node:test";

import { skipPlace, skipStroke, skipText } from "./skip_feedback.mjs";

const WIDE = {
  side: "forward", width: 1000, height: 562, upright: false, edge: false, material: "bare",
  playSize: 72, playTop: .5, captionRest: 80, clearBottom: 482, statistics: false,
};

test("the ring and the number follow the thickness of the seek bar", () => {
  assert.deepEqual(skipStroke(4), { ring: 1.55, weight: 600 });
  assert.deepEqual(skipStroke(5), { ring: 1.8, weight: 700 });
  assert.deepEqual(skipStroke(6), { ring: 2.05, weight: 700 });
  assert.deepEqual(skipStroke(8), { ring: 2.05, weight: 800 });
});

test("the number carries its sign and the arrow does not", () => {
  assert.equal(skipText("number", "forward", 15), "+15");
  assert.equal(skipText("number", "back", 10), "\u221210");
  assert.equal(skipText("arrow", "back", 10), "10");
});

test("the size and the side follow the width of the player", () => {
  assert.deepEqual(skipPlace(WIDE), { x: 800, y: 281, size: 72 });
  assert.deepEqual(skipPlace({ ...WIDE, side: "back" }), { x: 200, y: 281, size: 72 });
  assert.equal(skipPlace({ ...WIDE, edge: true }).size, 64);
  assert.equal(skipPlace({ ...WIDE, width: 620 }).size, 72);
  assert.equal(skipPlace({ ...WIDE, width: 619 }).size, 62);
  assert.equal(skipPlace({ ...WIDE, width: 479, playSize: 56, playTop: .41 }).size, 56);
  assert.equal(skipPlace({ ...WIDE, width: 339, playSize: 0 }).size, 40);
  const smallest = skipPlace({ ...WIDE, width: 239, height: 134, playSize: 0, captionRest: 20, clearBottom: 134 });
  assert.equal(smallest.size, 40);
  assert.ok(Math.abs(smallest.x - 239 * .83) < 1e-9);
  assert.ok(Math.abs(smallest.y - 134 * .46) < 1e-9);
});

test("a disc takes the size of the big play button", () => {
  assert.equal(skipPlace({ ...WIDE, width: 619, material: "disc", playSize: 56 }).size, 56);
  assert.equal(skipPlace({ ...WIDE, width: 619, material: "bare", playSize: 56 }).size, 62);
  assert.equal(skipPlace({ ...WIDE, width: 339, material: "glass", playSize: 0 }).size, 40);
});

test("an upright player brings both sides a little inwards", () => {
  const upright = { ...WIDE, width: 390, height: 693, upright: true, captionRest: 90, clearBottom: 603 };
  assert.ok(Math.abs(skipPlace(upright).x - 390 * .81) < 1e-9);
  assert.equal(skipPlace(upright).size, 72);
  assert.equal(skipPlace(upright).y, 346.5);
});

test("a narrow landscape player centres it above the captions, an upright one keeps the middle", () => {
  const narrow = { ...WIDE, width: 260, height: 146, playSize: 0, captionRest: 58, clearBottom: 99 };
  assert.deepEqual(skipPlace(narrow), { x: 208, y: 37, size: 40 });
  const tall = skipPlace({ ...narrow, height: 462, upright: true, clearBottom: 400 });
  assert.equal(tall.size, 72);
  assert.equal(tall.y, 231);
});

test("the look stays above the controls, and leaves when there is no room", () => {
  assert.deepEqual(skipPlace({ ...WIDE, clearBottom: 300 }), { x: 800, y: 264, size: 72 });
  assert.equal(skipPlace({ ...WIDE, clearBottom: 20 }), null);
});

test("statistics move it below the panel, and hide it where they fill the player", () => {
  const moved = skipPlace({ ...WIDE, statistics: true });
  assert.equal(moved.size, 62);
  assert.ok(moved.y > 281);
  assert.equal(skipPlace({ ...WIDE, width: 479, statistics: true }), null);
  assert.notEqual(skipPlace({ ...WIDE, width: 390, height: 693, upright: true, statistics: true }), null);
});
