import assert from "node:assert/strict";
import { test } from "node:test";
import { frameRateShortfalls } from "./ambient-fill-cadence.mjs";

const run = (changes) => ({ animationRate: 60, videoRate: 60, dropped: 0, shown: true, ...changes });

test("ambient fill that keeps 60 frames per second passes", () => {
  assert.deepEqual(frameRateShortfalls(run(), run()), []);
  assert.deepEqual(frameRateShortfalls(run(), run({ animationRate: 57, videoRate: 57, dropped: 3 })), []);
});

test("a lower page rate, video rate, more drops or a hidden copy fail", () => {
  assert.deepEqual(frameRateShortfalls(run(), run({ animationRate: 35 })), ["animationRate 35.0 below 57.0"]);
  assert.deepEqual(frameRateShortfalls(run(), run({ videoRate: 56.9 })), ["videoRate 56.9 below 57.0"]);
  assert.deepEqual(frameRateShortfalls(run(), run({ dropped: 4 })), ["dropped 4 against 0"]);
  assert.deepEqual(frameRateShortfalls(run(), run({ shown: false })), ["the ambient copy was not shown"]);
  assert.deepEqual(frameRateShortfalls(run(), run({ videoRate: Number.NaN })), ["videoRate NaN below 57.0"]);
});

test("a machine that cannot hold the rate with solid fill is held to its own rate", () => {
  const slow = run({ animationRate: 30, videoRate: 24, dropped: 40 });
  assert.deepEqual(frameRateShortfalls(slow, run({ animationRate: 27, videoRate: 21, dropped: 43 })), []);
  assert.deepEqual(frameRateShortfalls(slow, run({ animationRate: 26, videoRate: 24, dropped: 40 })),
    ["animationRate 26.0 below 27.0"]);
});

test("combined cadence requires both effects even when playback stays smooth", () => {
  const options = { requireGlass: true };
  const solid = run();
  assert.deepEqual(frameRateShortfalls(solid, run({ glassShown: true }), options), []);
  assert.deepEqual(frameRateShortfalls(solid, run({ glassShown: false }), options),
    ["the glass backdrop was not drawn"]);
  assert.deepEqual(frameRateShortfalls(solid, run({ shown: false, glassShown: true }), options),
    ["the ambient copy was not shown"]);
  assert.deepEqual(frameRateShortfalls(solid, run({ animationRate: 56, glassShown: true }), options),
    ["animationRate 56.0 below 57.0"]);
});
