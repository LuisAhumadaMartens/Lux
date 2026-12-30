import assert from "node:assert/strict";
import test from "node:test";
import { SlideMotion, SwipeGesture } from "./swipe_gesture.mjs";

const bounds = { top: 50, bottom: 850 };

function touch(overrides = {}) {
  return { pointerType: "touch", isPrimary: true, pointerId: 1, clientX: 100, clientY: 400, ...overrides };
}

test("a slide arms at 72 px and disarms on returning to 52 px", () => {
  const gesture = new SwipeGesture();
  gesture.begin(touch(), false);
  assert.equal(gesture.move(touch({ clientY: 387 })), null);
  assert.deepEqual(gesture.move(touch({ clientY: 386 })), { distance: 14, direction: -1, armed: false, snapped: false });
  assert.equal(gesture.move(touch({ clientY: 329 })).armed, false);
  assert.equal(gesture.move(touch({ clientY: 328 })).snapped, true);
  assert.equal(gesture.move(touch({ clientY: 347 })).armed, true);
  assert.equal(gesture.move(touch({ clientY: 348 })).armed, false);
  assert.equal(gesture.end(touch()), false);
});

test("a slide can leave fullscreen, while an inline downwards move scrolls", () => {
  const gesture = new SwipeGesture();
  const down = touch({ clientY: 480 });
  gesture.begin(touch(), false);
  assert.equal(gesture.blocksScroll(down), false);
  assert.equal(gesture.move(down), null);
  assert.equal(gesture.tracking, false);
  gesture.begin(touch(), true, bounds);
  assert.equal(gesture.blocksScroll(down), true);
  assert.equal(gesture.move(down).direction, 1);
  assert.equal(gesture.end(down), true);
});

test("release uses the final position when the last move was coalesced", () => {
  const gesture = new SwipeGesture();
  gesture.begin(touch(), false);
  gesture.move(touch({ clientY: 320 }));
  assert.equal(gesture.end(touch({ clientY: 348 })), false);
  gesture.begin(touch(), false);
  gesture.move(touch({ clientY: 350 }));
  assert.equal(gesture.end(touch({ clientY: 328 })), true);
});

test("an ambiguous or sideways start rejects the rest of the contact", () => {
  const gesture = new SwipeGesture();
  gesture.begin(touch(), false);
  const diagonal = touch({ clientX: 110, clientY: 385 });
  assert.equal(gesture.blocksScroll(diagonal), false);
  assert.equal(gesture.move(diagonal), null);
  assert.equal(gesture.move(touch({ clientY: 250 })), null);
  assert.equal(gesture.end(touch()), null);
  gesture.begin(touch(), false);
  assert.equal(gesture.move(touch({ clientX: 121, clientY: 358 })).distance, 42);
});

test("only a primary touch can start, with fullscreen system edges reserved", () => {
  const gesture = new SwipeGesture();
  assert.equal(gesture.begin(touch({ pointerType: "mouse" }), false), false);
  assert.equal(gesture.begin(touch({ pointerType: "pen" }), false), false);
  assert.equal(gesture.begin(touch({ isPrimary: false }), false), false);
  assert.equal(gesture.begin(touch({ clientY: 73 }), true, bounds), false);
  assert.equal(gesture.begin(touch({ clientY: 827 }), true, bounds), false);
  assert.equal(gesture.begin(touch({ clientY: 73 }), false), true);
});

test("other pointers neither advance nor release a tracked contact, and cancelling clears it", () => {
  const gesture = new SwipeGesture();
  gesture.begin(touch(), false);
  const other = touch({ pointerId: 2, clientY: 250 });
  assert.equal(gesture.move(other), null);
  assert.equal(gesture.end(other), null);
  assert.equal(gesture.tracking, true);
  gesture.move(touch({ clientY: 250 }));
  gesture.cancel();
  assert.equal(gesture.end(touch()), null);
  assert.equal(gesture.tracking, false);
});

test("the picture advances monotonically across the soft pull, then returns without overshoot", () => {
  const motion = new SlideMotion();
  let previous = 0;
  for (let distance = 14; distance <= 96; distance += 2) {
    const offset = motion.step(1000 / 60, 240, { distance, armed: distance >= 72 });
    assert.ok(offset >= previous);
    assert.ok(offset - previous < 8);
    previous = offset;
  }
  for (let frame = 0; frame < 30; ++frame) {
    const offset = motion.step(1000 / 60, 240, null);
    assert.ok(offset <= previous && offset >= 0);
    previous = offset;
  }
  assert.equal(previous, 0);
});
