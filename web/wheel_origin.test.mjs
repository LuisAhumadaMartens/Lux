import assert from "node:assert/strict";
import { test } from "node:test";
import { WheelOrigin } from "./wheel_origin.mjs";

test("page scrolling must pause before a line takes over", () => {
  const origin = new WheelOrigin();
  origin.observe({ timeStamp: 0 });
  assert.equal(origin.fresh, true);
  origin.observe({ timeStamp: 100 });
  assert.equal(origin.fresh, false);
  origin.observe({ timeStamp: 400 });
  assert.equal(origin.fresh, false);
  origin.observe({ timeStamp: 701 });
  assert.equal(origin.fresh, true);
  origin.use();
  origin.observe({ timeStamp: 710 });
  assert.equal(origin.fresh, true);
  origin.use();
  origin.observe({ timeStamp: 720 });
  assert.equal(origin.fresh, true);
});
