import assert from "node:assert/strict";
import test from "node:test";
import { SwipeGesture } from "./swipe_gesture.mjs";

const HEIGHT = 800;

function touch(overrides = {}) {
  return { pointerType: "touch", isPrimary: true, pointerId: 1, clientX: 100, clientY: 400, timeStamp: 0, ...overrides };
}

function swipe(gesture, dx, dy, { duration = 200, start = {} } = {}) {
  const down = touch(start);
  gesture.begin(down, HEIGHT);
  return gesture.end(touch({ clientX: down.clientX + dx, clientY: down.clientY + dy, timeStamp: duration }));
}

test("a long vertical drag is a swipe in its direction", () => {
  assert.equal(swipe(new SwipeGesture(), 5, -120), "up");
  assert.equal(swipe(new SwipeGesture(), -10, 120), "down");
});

test("a short, slow or diagonal drag is not a swipe", () => {
  assert.equal(swipe(new SwipeGesture(), 0, -40), null);
  assert.equal(swipe(new SwipeGesture(), 0, -120, { duration: 1500 }), null);
  assert.equal(swipe(new SwipeGesture(), 90, -100), null);
  assert.equal(swipe(new SwipeGesture(), 120, 0), null);
});

test("only touch pointers start a gesture", () => {
  const gesture = new SwipeGesture();
  assert.equal(gesture.begin(touch({ pointerType: "mouse" }), HEIGHT), false);
  assert.equal(gesture.begin(touch({ pointerType: "pen" }), HEIGHT), false);
  assert.equal(gesture.active, false);
});

test("a drag that starts at the top or bottom screen edge is left to the system gestures", () => {
  assert.equal(swipe(new SwipeGesture(), 0, 200, { start: { clientY: 10 } }), null);
  assert.equal(swipe(new SwipeGesture(), 0, -200, { start: { clientY: HEIGHT - 10 } }), null);
  assert.equal(swipe(new SwipeGesture(), 0, -200, { start: { clientY: HEIGHT - 100 } }), "up");
});

test("a second finger or a cancellation abandons the gesture", () => {
  const gesture = new SwipeGesture();
  gesture.begin(touch(), HEIGHT);
  assert.equal(gesture.begin(touch({ pointerId: 2, isPrimary: false }), HEIGHT), false);
  assert.equal(gesture.active, false);
  assert.equal(gesture.end(touch({ clientY: 200, timeStamp: 100 })), null);
  gesture.begin(touch(), HEIGHT);
  gesture.cancel();
  assert.equal(gesture.end(touch({ clientY: 200, timeStamp: 100 })), null);
});

test("a release of another pointer does not end the gesture", () => {
  const gesture = new SwipeGesture();
  gesture.begin(touch(), HEIGHT);
  assert.equal(gesture.end(touch({ pointerId: 9, clientY: 200, timeStamp: 100 })), null);
  assert.equal(gesture.active, true);
  assert.equal(gesture.end(touch({ clientY: 200, timeStamp: 100 })), "up");
});
