import assert from "node:assert/strict";
import test from "node:test";

import { MenuMotion, menuMoves } from "./menu_motion.mjs";

function node({ name = "", box = { x: 0, width: 0 }, height = 0 } = {}) {
  const attributes = new Map();
  const children = [];
  const made = {
    name, inert: false, hidden: false, style: {}, animations: [], children, attributes, height,
    classList: { contains: (value) => value === name },
    getBoundingClientRect: () => box,
    setAttribute: (key, value) => attributes.set(key, value),
    removeAttribute: (key) => attributes.delete(key),
    append: (child) => { child.parent = made; children.push(child); },
    after: (child) => { child.parent = made; children.push(child); },
    remove: () => { made.parent.children.splice(made.parent.children.indexOf(made), 1); },
    cloneNode: () => node({ name }),
    animate: (keyframes, timing) => {
      const animation = { keyframes, timing, cancelled: false, onfinish: null, cancel: () => { animation.cancelled = true; } };
      made.animations.push(animation);
      return animation;
    },
  };
  return made;
}

function motion() {
  const timers = new Map();
  let next = 0;
  const view = {
    setTimeout: (run, delay) => { timers.set(++next, { run, delay }); return next; },
    clearTimeout: (id) => timers.delete(id),
    getComputedStyle: ({ height }) => ({ height: `${height}px` }),
  };
  return { timers, moves: new MenuMotion({ view }) };
}

const starts = ({ animations }) => animations.map(({ keyframes, timing }) => [keyframes[0], timing.duration, timing.delay ?? 0]);

test("each menu event requires its own declared track and a drawn style", () => {
  const slots = ["open", "page", "choice", "close"];
  for (const declared of slots) {
    const animations = { [`menu.${declared}`]: {} };
    for (const slot of slots) {
      assert.equal(menuMoves("panel", animations, slot), declared === slot);
      assert.equal(menuMoves("panel", undefined, slot), false);
      assert.equal(menuMoves(null, animations, slot), false);
    }
  }
});

test("the panel opens from the gear and the covered controls leave", () => {
  const { moves } = motion();
  const menu = node({ box: { x: 600, width: 286 } });
  const gear = node({ box: { x: 800, width: 22 } });
  const controls = node({ name: "controls" });
  moves.open({ menu, style: "panel", gear, vanished: [controls] });
  assert.equal(menu.style.transformOrigin, "211px 100%");
  assert.deepEqual(starts(menu), [[{ opacity: 0, scale: ".9" }, 180, 0]]);
  assert.deepEqual(starts(gear), [[{ rotate: "-45deg" }, 220, 0]]);
  assert.deepEqual(controls.animations[0].keyframes.at(-1),
    { visibility: "visible", pointerEvents: "none", opacity: 0, translate: "0 8px" });
  assert.equal(controls.animations[0].timing.duration, 110);
});

test("the sheet rises and the drawer comes from the edge that it sits on", () => {
  for (const [style, mirrored, from, duration, to] of [
    ["sheet", false, { opacity: 0, scale: ".96", translate: "0 14px" }, 180, { opacity: 0, scale: ".97", translate: "0 8px" }],
    ["sheet", true, { opacity: 0, scale: ".96", translate: "0 14px" }, 180, { opacity: 0, scale: ".97", translate: "0 8px" }],
    ["drawer", false, { translate: "100% 0" }, 220, { translate: "100% 0" }],
    ["drawer", true, { translate: "-100% 0" }, 220, { translate: "-100% 0" }],
  ]) {
    const { moves } = motion();
    const menu = node();
    moves.open({ menu, style, gear: null, vanished: [], mirrored });
    assert.deepEqual(starts(menu), [[from, duration, 0]]);
    moves.stop();
    moves.close({ menu, style, gear: null, appeared: [], done: () => {}, mirrored });
    assert.deepEqual(menu.animations.at(-1).keyframes.at(-1), to);
    assert.equal(menu.animations.at(-1).timing.duration, 110);
  }
});

test("without a visible gear the panel opens from its middle", () => {
  const { moves } = motion();
  const menu = node({ box: { x: 8, width: 314 } });
  moves.open({ menu, style: "panel", gear: null, vanished: [] });
  assert.equal(menu.style.transformOrigin, "50% 100%");
});

test("a closing panel is inert until its motion finishes, is cancelled or is never reported", () => {
  for (const event of ["onfinish", "oncancel", "late"]) {
    const { moves, timers } = motion();
    const menu = node();
    let done = 0;
    moves.close({ menu, style: "panel", gear: null, appeared: [], done: () => { done += 1; } });
    assert.deepEqual([moves.leaving, menu.inert, menu.attributes.has("data-leaving"), done], [true, true, true, 0]);
    if (event === "late") {
      [...timers.values()][0].run();
    } else {
      menu.animations[0][event]();
    }
    assert.deepEqual([moves.leaving, menu.inert, menu.attributes.has("data-leaving"), done], [false, false, false, 1]);
    assert.equal(menu.animations[0].cancelled, true);
    assert.equal(timers.size, 0);
    moves.stop();
    assert.equal(done, 1);
  }
});

test("a page comes from the side that it lies on, and right-to-left turns it round", () => {
  for (const [forwards, mirrored, shift] of [[true, false, 32], [false, false, -32], [true, true, -32], [false, true, 32]]) {
    const { moves } = motion();
    const menu = node({ height: 247 });
    const scroller = node();
    const past = node();
    const row = node();
    moves.turn({ menu, scroller, content: [row], past, height: 157, forwards, mirrored, scale: 1 });
    assert.deepEqual(starts(row), [[{ translate: `${shift}px 0` }, 200, 0], [{ opacity: 0 }, 130, 45]]);
    assert.deepEqual(past.animations[0].keyframes.at(-1), { opacity: 0, translate: `${-shift * 14 / 32}px 0` });
    assert.deepEqual(menu.animations[0].keyframes, [{ height: "157px" }, { height: "247px" }]);
    assert.deepEqual([scroller.children, menu.attributes.has("data-turning")], [[past], true]);
    moves.stop();
    assert.deepEqual([scroller.children, menu.attributes.has("data-turning")], [[], false]);
  }
});

test("a page of the same height only slides", () => {
  const { moves } = motion();
  const menu = node({ height: 157 });
  moves.turn({ menu, scroller: node(), content: [], past: node(), height: 157.5, forwards: true, mirrored: false, scale: 1.5 });
  assert.deepEqual(menu.animations.map(({ timing }) => timing.duration), [240]);
});

test("the centre button leaves as a copy that takes no pointer", () => {
  const { moves } = motion();
  const button = node();
  moves.centre(button, false);
  const [copy] = button.children;
  assert.deepEqual([copy.hidden, copy.style.pointerEvents], [false, "none"]);
  assert.deepEqual(copy.animations[0].keyframes.at(-1), { opacity: 0, scale: ".86" });
  copy.animations[0].onfinish();
  assert.equal(button.children.length, 0);
  moves.centre(button, true);
  assert.deepEqual(starts(button), [[{ opacity: 0, scale: ".86" }, 160, 0]]);
});
