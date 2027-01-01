import assert from "node:assert/strict";
import test from "node:test";

import { LINE_GLIDE_US, LineMotion, watchDragEnds } from "./line_pointing.mjs";

const HALF = LINE_GLIDE_US / 2;
const close = (actual, expected, label) => assert.ok(Math.abs(actual - expected) < 1e-9, `${label}: ${actual} is not ${expected}`);

function stepped() {
  const line = new LineMotion();
  return {
    line,
    at(nowUs, state) {
      return line.update({ tolerance: 1e-3, ...state, value: state.value ?? state.target }, nowUs);
    },
  };
}

test("the soft part grows out of the dot with a cubic ease and then follows the pointer", () => {
  const { line, at } = stepped();
  at(0, { target: .4 });
  const start = at(1000, { target: .4, pointer: .8 });
  close(start.soft, .4, "at the dot first");
  close(start.solid, .4, "solid stays");
  assert.equal(line.active, true);
  close(at(1000 + HALF, { target: .4, pointer: .8 }).soft, .8 - .4 / 8, "seven eighths of the way at half time");
  close(at(1000 + LINE_GLIDE_US, { target: .4, pointer: .8 }).soft, .8, "arrived");
  assert.equal(line.active, false);
  close(at(1001 + LINE_GLIDE_US, { target: .4, pointer: .9 }).soft, .9, "follows without delay");
  assert.equal(line.active, false);
});

test("pointing behind the dot leaves solid to the pointer and the dot where it is", () => {
  const { at } = stepped();
  at(0, { target: .6 });
  at(0, { target: .6, pointer: .2 });
  const drawn = at(LINE_GLIDE_US, { target: .6, pointer: .2 });
  close(drawn.dot, .6, "dot");
  close(drawn.solid, .2, "solid");
  close(drawn.soft, .2, "soft end");
});

test("leaving slides the soft part back into the dot", () => {
  const { line, at } = stepped();
  at(0, { target: .4 });
  at(0, { target: .4, pointer: .8 });
  at(LINE_GLIDE_US, { target: .4, pointer: .8 });
  close(at(200_000, { target: .4 }).soft, .8, "starts where it was");
  close(at(200_000 + HALF, { target: .4 }).soft, .4 + .4 / 8, "half time");
  assert.equal(at(200_000 + LINE_GLIDE_US, { target: .4 }).soft, null);
  assert.equal(line.active, false);
});

test("a jump glides from the drawn dot and a second step starts from there", () => {
  const { line, at } = stepped();
  at(0, { target: .2 });
  const first = at(1000, { target: .6 });
  close(first.dot, .2, "starts at the old place");
  const middle = at(1000 + HALF, { target: .6 });
  close(middle.dot, .6 - .4 / 8, "half time");
  const second = at(1000 + HALF, { target: .8 });
  close(second.dot, middle.dot, "no leap when another step arrives");
  close(at(1000 + HALF + LINE_GLIDE_US, { target: .8 }).dot, .8, "arrived");
  assert.equal(line.active, false);
});

test("playback does not glide and a skip while playing does", () => {
  const { line, at } = stepped();
  const playing = (nowUs, seconds) => at(nowUs, {
    target: seconds / 100, value: seconds * 1e6, ratePerUs: 1, tolerance: 750_000, fractionPerUnit: 1e-8,
  });
  playing(0, 10);
  close(playing(16_000, 10.016).dot, .10016, "follows the playhead");
  assert.equal(line.active, false);
  close(playing(32_000, 15.032).dot, .10032, "glides from where it would have been");
  assert.equal(line.active, true);
});

test("a held line stays under the pointer after landing", () => {
  const { line, at } = stepped();
  at(0, { target: .1 });
  close(at(1000, { target: .5, held: true }).dot, .1, "lands with a glide");
  close(at(1000 + LINE_GLIDE_US, { target: .5, held: true }).dot, .5, "landed");
  close(at(2000 + LINE_GLIDE_US, { target: .9, held: true }).dot, .9, "a drag has no glide");
  assert.equal(line.active, false);
  close(at(3000 + LINE_GLIDE_US, { target: .9 }).dot, .9, "letting go does not move it");
});

test("moving during the landing glide follows the held value at once", () => {
  const { line, at } = stepped();
  at(0, { target: .1 });
  close(at(1000, { target: .5, held: true }).dot, .1, "landing starts at the old value");
  close(at(1000 + HALF, { target: .7, held: true }).dot, .7, "moving follows the pointer");
  assert.equal(line.active, false);
});

test("reduced motion, ads and another kind of line never glide", () => {
  const { line, at } = stepped();
  at(0, { target: .2 });
  close(at(1000, { target: .7, still: true }).dot, .7, "still");
  close(at(2000, { target: .7, pointer: .9, still: true }).soft, .9, "soft appears at once");
  close(at(3000, { target: .1, fractionPerUnit: 2 }).dot, .1, "another line");
  assert.equal(line.active, false);
});

function dragged(type = "mouse") {
  const view = new EventTarget();
  const document = new EventTarget();
  document.documentElement = new EventTarget();
  document.hidden = false;
  const state = { drag: { id: 1, type, captured: () => state.captured }, captured: true, lost: 0 };
  const abort = new AbortController();
  watchDragEnds({
    view, document, signal: abort.signal,
    drag: () => state.drag,
    lose: () => { state.lost += 1; state.drag = null; },
  });
  const send = (target, name, fields = {}) => {
    const event = new Event(name, { bubbles: true, cancelable: true });
    for (const [key, value] of Object.entries(fields)) Object.defineProperty(event, key, { value });
    target.dispatchEvent(event);
    return event;
  };
  return { view, document, state, send, abort };
}

test("a mouse drag ends by each way a release can go missing", () => {
  const endings = [
    ["move without the button", ({ view, send }) => send(view, "pointermove", { pointerType: "mouse", pointerId: 1, buttons: 0 })],
    ["menu", ({ view, send }) => send(view, "contextmenu", { button: 2 })],
    ["page hide", ({ view, send }) => send(view, "pagehide")],
    ["native drag", ({ view, send }) => send(view, "dragstart")],
    ["window blur", ({ view, send }) => send(view, "blur")],
    ["hidden", ({ document, send }) => { document.hidden = true; send(document, "visibilitychange"); }],
    ["left the page without capture", ({ document, state, send }) => {
      state.captured = false;
      send(document.documentElement, "pointerleave", { pointerId: 1 });
    }],
  ];
  for (const [name, end] of endings) {
    const drag = dragged();
    end(drag);
    assert.equal(drag.state.lost, 1, name);
  }
});

test("another pointer, a held button, a captured leave and a finger's menu do not end a drag", () => {
  const mouse = dragged();
  mouse.send(mouse.view, "pointermove", { pointerType: "mouse", pointerId: 2, buttons: 0 });
  mouse.send(mouse.view, "pointermove", { pointerType: "mouse", pointerId: 1, buttons: 1 });
  mouse.send(mouse.view, "pointermove", { pointerType: "touch", pointerId: 1, buttons: 0 });
  mouse.send(mouse.view, "contextmenu", { pointerType: "touch", button: 2 });
  mouse.send(mouse.view, "contextmenu", { button: 0 });
  mouse.send(mouse.document.documentElement, "pointerleave", { pointerId: 1 });
  mouse.send(mouse.document, "visibilitychange");
  assert.equal(mouse.state.lost, 0);
  const finger = dragged("touch");
  assert.equal(finger.send(finger.view, "contextmenu").defaultPrevented, true);
  finger.send(finger.view, "pointermove", { pointerType: "mouse", pointerId: 1, buttons: 0 });
  assert.equal(finger.state.lost, 0);
  finger.send(finger.view, "blur");
  assert.equal(finger.state.lost, 1);
  const stopped = dragged();
  stopped.abort.abort();
  stopped.send(stopped.view, "blur");
  assert.equal(stopped.state.lost, 0);
});
