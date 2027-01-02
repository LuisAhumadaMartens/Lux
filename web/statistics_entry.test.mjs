import assert from "node:assert/strict";
import test from "node:test";

import {
  STATISTICS_CODE, STATISTICS_TIMES, StatisticsCodeEntry, StatisticsHold, StatisticsWheel, statisticsCodeLift, swipeDirection,
} from "./statistics_entry.mjs";

test("the code only moves when it has less than ten pixels above the controls", () => {
  assert.equal(statisticsCodeLift(135, 32, null), 0);
  assert.equal(statisticsCodeLift(135, 32, 93.5), 0);
  assert.equal(statisticsCodeLift(135, 32, 92.5), 21.25);
  assert.equal(statisticsCodeLift(135, 50, 93.5), 20.75);
  assert.equal(statisticsCodeLift(540, 58, 450), 0);
  assert.equal(statisticsCodeLift(587, 290, 438), 74.5);
});

function fakeTimers() {
  let now = 0;
  let next = 1;
  const pending = new Map();
  return {
    pending,
    set(callback, delay) {
      pending.set(next, { at: now + delay, callback });
      return next++;
    },
    clear(timer) {
      pending.delete(timer);
    },
    advance(milliseconds) {
      const end = now + milliseconds;
      for (;;) {
        const due = [...pending].filter(([, entry]) => entry.at <= end)
          .sort((left, right) => left[1].at - right[1].at || left[0] - right[0])[0];
        if (due === undefined) {
          break;
        }
        pending.delete(due[0]);
        now = due[1].at;
        due[1].callback();
      }
      now = end;
    },
  };
}

function hold() {
  const timers = fakeTimers();
  const events = [];
  const gesture = new StatisticsHold({
    reveal: () => events.push("reveal"),
    complete: () => events.push("complete"),
    end: () => events.push("end"),
    keepAwake: () => events.push("awake"),
    timers,
  });
  const seen = () => events.filter((event) => event !== "awake" && event !== "end");
  return { timers, events, gesture, seen };
}

test("a hold shows nothing for 0.6 s and completes at 5 s", () => {
  const { timers, gesture, seen } = hold();
  gesture.start({ id: 1, x: 10, y: 10 });
  timers.advance(STATISTICS_TIMES.reveal - 1);
  assert.deepEqual(seen(), []);
  timers.advance(1);
  assert.deepEqual(seen(), ["reveal"]);
  timers.advance(STATISTICS_TIMES.hold - STATISTICS_TIMES.reveal - 1);
  assert.deepEqual(seen(), ["reveal"]);
  timers.advance(1);
  assert.deepEqual(seen(), ["reveal", "complete"]);
  assert.equal(gesture.release(1), "held");
  assert.equal(timers.pending.size, 0);
});

test("an early release reports early and leaves no timer behind", () => {
  const { timers, gesture, seen } = hold();
  gesture.start({ id: 1 });
  timers.advance(4999);
  assert.equal(gesture.release(2), null);
  assert.equal(gesture.release(1), "early");
  assert.equal(timers.pending.size, 0);
  timers.advance(10000);
  assert.deepEqual(seen(), ["reveal"]);
});

test("the player is kept awake while the hold lasts", () => {
  const { timers, events, gesture } = hold();
  gesture.start({ id: 1 });
  timers.advance(2000);
  assert.equal(events.filter((event) => event === "awake").length, 1 + 2000 / STATISTICS_TIMES.awake);
});

test("a finger may drift 44 px and a mouse 24 px", () => {
  for (const [finger, within, beyond] of [[true, 44, 45], [false, 24, 25]]) {
    const { timers, gesture, seen } = hold();
    gesture.start({ id: 1, x: 100, y: 100, finger });
    gesture.move(1, 100 + within, 100);
    gesture.move(2, 900, 900);
    timers.advance(STATISTICS_TIMES.hold);
    assert.deepEqual(seen(), ["reveal", "complete"]);
    gesture.release(1);
    gesture.start({ id: 1, x: 100, y: 100, finger });
    gesture.move(1, 100, 100 + beyond);
    assert.equal(gesture.contactId, null);
    assert.equal(timers.pending.size, 0);
  }
});

function code() {
  const timers = fakeTimers();
  const events = [];
  const entry = new StatisticsCodeEntry({
    changed: () => events.push("changed"),
    accepted: () => events.push("accepted"),
    timers,
  });
  return { timers, events, entry };
}

test("the code is up, right, down, left, up and is accepted after its animation", () => {
  const { timers, events, entry } = code();
  assert.deepEqual(STATISTICS_CODE, ["up", "right", "down", "left", "up"]);
  for (const direction of STATISTICS_CODE) {
    entry.push(direction);
  }
  assert.equal(entry.result, "ok");
  entry.push("down");
  assert.equal(entry.entered.length, STATISTICS_CODE.length);
  timers.advance(STATISTICS_TIMES.accepted - 1);
  assert.equal(events.includes("accepted"), false);
  timers.advance(1);
  assert.equal(events.at(-1), "accepted");
  assert.deepEqual(entry.entered, []);
});

test("a wrong direction marks the code wrong and clears it", () => {
  const { timers, events, entry } = code();
  entry.push("up");
  entry.push("up");
  assert.equal(entry.result, "bad");
  timers.advance(STATISTICS_TIMES.wrong);
  assert.equal(entry.result, "");
  assert.deepEqual(entry.entered, []);
  assert.equal(events.includes("accepted"), false);
  assert.equal(timers.pending.size, 0);
});

test("an idle code is cleared and a reset cancels what is pending", () => {
  const { timers, entry } = code();
  entry.push("up");
  timers.advance(STATISTICS_TIMES.idle - 1);
  entry.push("right");
  timers.advance(STATISTICS_TIMES.idle - 1);
  assert.deepEqual(entry.entered, ["up", "right"]);
  timers.advance(1);
  assert.deepEqual(entry.entered, []);
  entry.push("up");
  entry.reset();
  assert.equal(timers.pending.size, 0);
});

test("a swipe needs more than 26 px and takes its longer axis", () => {
  assert.equal(swipeDirection(26, -26), null);
  assert.equal(swipeDirection(27, 0), "right");
  assert.equal(swipeDirection(-27, 5), "left");
  assert.equal(swipeDirection(10, 40), "down");
  assert.equal(swipeDirection(10, -40), "up");
});

function scroll(wheel, deltaX, deltaY, timeStamp, more = {}) {
  return wheel.push({ deltaX, deltaY, deltaMode: 0, timeStamp, ...more });
}

test("a scroll over the squares is one arrow until it pauses or speeds up again", () => {
  const wheel = new StatisticsWheel();
  assert.equal(scroll(wheel, 0, 20, 0), null);
  assert.equal(scroll(wheel, 0, 20, 16), "up");
  assert.equal(scroll(wheel, 0, 30, 32), null);
  assert.equal(scroll(wheel, 0, 10, 48), null);
  assert.equal(scroll(wheel, -50, 0, 64), "right");
  assert.equal(scroll(wheel, 50, 0, 300), "left");
  assert.equal(scroll(wheel, 0, -50, 316, { momentum: true }), null);
  assert.equal(scroll(wheel, 0, -3, 320, { deltaMode: 1 }), "down");
});
