import assert from "node:assert/strict";
import test from "node:test";
import { trackWheelGlide, wheelLift } from "./wheel_glide.mjs";

function gesture() {
  const wheel = { time: 0, x: 0, decay: [], lastDelta: 0, gliding: false, history: [] };
  return {
    wheel,
    sample(delta, elapsed) {
      if (!trackWheelGlide(wheel, delta, wheel.time + elapsed)) {
        wheel.x += delta;
      }
      return wheel.x;
    },
  };
}

test("steady glide stays at lift through a sharper decrease and releases on renewed input", () => {
  const { wheel, sample } = gesture();
  for (let index = 0; index < 5; ++index) sample(6, 16);
  const lift = wheel.x;
  let delta = 6;
  for (let index = 0; index < 10; ++index) sample(delta *= 0.89, 16);
  assert.equal(wheel.x, lift);
  assert.equal(sample(delta * 0.65, 16), lift);
  assert.equal(sample(5, 16), lift + 5);

  delta = 5;
  for (let index = 0; index < 8; ++index) sample(delta *= 0.89, 16);
  assert.equal(wheel.x, lift + 5);
  assert.equal(sample(-2, 16), lift + 3);
});

test("the uneven tail of a flick is traced back to the lift once the wheel rests", () => {
  const { wheel, sample } = gesture();
  for (const delta of [20, -10, 18, -8, 8]) sample(delta, 16);
  const lift = wheel.x;
  for (let count = 1; count <= 29; ++count) {
    sample(8 * 0.65 ** Math.floor(count / 2) * 0.94 ** Math.ceil(count / 2), 16);
  }
  assert.ok(wheel.x > lift);
  assert.ok(Math.abs(wheelLift(wheel) - lift) <= 8, `lift ${wheelLift(wheel)}, expected ${lift}`);
});

test("a finger that slows down unevenly keeps moving the line until it lifts", () => {
  const { sample } = gesture();
  let position = 0;
  for (let index = 0; index < 40; ++index) {
    const delta = Math.max(1, 9 - index * 0.25) * (index % 2 ? 1.2 : 0.8);
    assert.ok(Math.abs(sample(delta, 16) - (position += delta)) < 1e-9);
  }
});

for (const interval of [4, 8, 16, 24]) {
  test(`the lift of a long gesture sampled every ${interval} ms is found from a bounded history`, () => {
    const { wheel, sample } = gesture();
    for (let index = 0; index < 800; ++index) {
      assert.equal(sample(8, interval), (index + 1) * 8);
      assert.ok(wheel.history.length <= 512);
    }
    const lift = wheel.x;
    for (let index = 1; index * interval <= 400; ++index) {
      sample(8 * Math.exp(-Math.ceil(index / 2) * 2 * interval / 105), interval);
    }
    const found = wheelLift(wheel) ?? wheel.x;
    assert.ok(Math.abs(found - lift) <= 24, `found ${found}, lift ${lift}`);
  });
}
