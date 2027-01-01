import assert from "node:assert/strict";
import { test } from "node:test";
import { isWheelNotch } from "./wheel_notch.mjs";

test("recognises wheel notches without mistaking ordinary trackpad motion", () => {
  for (const event of [
    { deltaX: 0, deltaY: 3, deltaMode: 1 },
    { deltaX: 0, deltaY: -100, deltaMode: 0 },
    { deltaX: 0, deltaY: 40, deltaMode: 0, wheelDeltaY: 240 },
    { deltaX: 0, deltaY: 4.000244140625, deltaMode: 0 },
  ]) {
    assert.equal(isWheelNotch(event), true);
  }
  for (const event of [
    { deltaX: 0, deltaY: 0, deltaMode: 1 },
    { deltaX: 1, deltaY: 100, deltaMode: 0 },
    { deltaX: 0, deltaY: 12.5, deltaMode: 0 },
    { deltaX: 0, deltaY: 40, deltaMode: 0, wheelDeltaY: 120 },
  ]) {
    assert.equal(isWheelNotch(event), false);
  }
});
