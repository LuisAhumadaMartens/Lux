import assert from "node:assert/strict";
import test from "node:test";

import { ErrorDetails, ErrorDetailsMotion } from "./error_details.mjs";

function node(box = { left: 0, top: 0, height: 100 }) {
  return {
    box, visible: true, animations: [],
    getClientRects() { return this.visible ? [this.box] : []; },
    getBoundingClientRect() { return this.box; },
    animate(frames, timing) {
      const animation = { frames, timing, cancelled: false, cancel() { this.cancelled = true; } };
      this.animations.push(animation);
      return animation;
    },
  };
}

function fixture(style, width, full = true) {
  const body = node();
  const title = node();
  const actions = node();
  const rows = node();
  const root = {
    clientWidth: width,
    dataset: { themeStyle: "panel", errorStyle: style },
    hasAttribute: (name) => name === "data-theme-full" && full,
  };
  const error = {
    closest: () => root,
    querySelector: (selector) => ({ ".error-body": body, ".error-rows": rows })[selector],
    querySelectorAll: (selector) => ({ ".error-title": [title], ".error-actions": [actions] })[selector] ?? [],
  };
  return { error, body, title, actions, rows };
}

test("compact details enter as a page", () => {
  const { error, body, rows } = fixture("panel", 400);
  const motion = new ErrorDetailsMotion();
  motion.move(error, motion.capture(error), true);
  assert.deepEqual(body.animations[0].frames[0], { opacity: 0, translate: "28px 0" });
  assert.equal(body.animations[0].timing.duration, 190);
  assert.deepEqual(rows.animations[0].frames[0], { opacity: 0, translate: "0 -8px" });
});

test("full sheets animate their height in both directions", () => {
  for (const [from, to, open] of [[100, 200, true], [200, 100, false]]) {
    const { error, body, rows } = fixture("sheet", 600);
    const motion = new ErrorDetailsMotion();
    body.box.height = from;
    const before = motion.capture(error);
    body.box = { ...body.box, height: to };
    motion.move(error, before, open);
    assert.deepEqual(body.animations[0].frames.map((frame) => frame.height), [`${from}px`, `${to}px`]);
    assert.equal(body.animations[0].timing.duration, 200);
    assert.equal(rows.animations.length, open ? 1 : 0);
  }
});

test("other styles move the summary and reveal details from the appropriate direction", () => {
  for (const style of ["panel", "drawer", "list"]) {
    const { error, title, actions, rows } = fixture(style, 960);
    const motion = new ErrorDetailsMotion();
    const before = motion.capture(error);
    title.box = { ...title.box, left: 12, top: 10 };
    actions.box = { ...actions.box, top: 20 };
    motion.move(error, before, true);
    assert.deepEqual(title.animations[0].frames[0], { translate: "-12px -10px" });
    assert.equal(actions.animations[0].timing.duration, 200);
    assert.equal(rows.animations[0].frames[0].translate, style === "list" ? "24px 0" : "0 -8px");
    const previous = title.animations[0];
    motion.move(error, motion.capture(error), false);
    assert.equal(previous.cancelled, true);
  }
});

test("reduced motion skips details transitions and cancels an active transition", () => {
  const make = (_tag, attributes = {}, children = []) => ({
    ...node(), children, hidden: false, dataset: {}, textContent: "",
    setAttribute() {}, addEventListener() {}, replaceChildren(...items) { this.children = items; },
    ...attributes,
  });
  const details = new ErrorDetails({ element: make, moreIcon: make("i"), backIcon: make("i"), toggle() {} });
  const { error, body } = fixture("panel", 400);
  error.dataset = {};
  const text = (key) => key;
  const closed = { open: false, rows: [] };
  const open = { open: true, rows: [] };
  details.render(error, closed, text);
  details.render(error, open, text);
  assert.equal(body.animations.length, 1);
  details.render(error, closed, text, false);
  assert.equal(body.animations[0].cancelled, true);
  details.render(error, open, text, false);
  assert.equal(body.animations.length, 1);
});
