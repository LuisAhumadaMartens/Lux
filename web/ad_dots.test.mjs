import assert from "node:assert/strict";
import test from "node:test";

import { AdDots, gapsMask } from "./ad_dots.mjs";

function fakeElement() {
  return {
    attributes: new Map(),
    children: [],
    style: {
      values: new Map(),
      setProperty(name, value) { this.values.set(name, value); },
      removeProperty(name) { this.values.delete(name); },
    },
    setAttribute(name, value) { this.attributes.set(name, value); },
    toggleAttribute(name, on) { if (on) this.attributes.set(name, ""); else this.attributes.delete(name); },
    replaceChildren(...nodes) { this.children = nodes; },
  };
}

const document = { createElement: fakeElement };
const ad = (start, changes) => ({ style: "highlight", start_us: start, duration_us: 1, played: false, ...changes });
const LINE = { rtl: false, edge: false };

function dotsFor(markers) {
  const seekbar = fakeElement();
  const dots = new AdDots({ document, seekbar });
  dots.render(markers, { document, start: 0, end: 100 });
  const passed = () => dots.node.children.map((node) => node.attributes.has("data-passed"));
  return { dots, seekbar, passed, gaps: () => seekbar.style.values.get("--ad-gaps") };
}

test("a gap follows its break in both directions and on both kinds of track", () => {
  assert.match(gapsMask([.25], LINE), /^radial-gradient\(circle at 25% 50%, .*\/ 2 \+ 2\.5px - \.4px/);
  assert.match(gapsMask([.25], { rtl: true, edge: false }), /circle at 75% 50%/);
  assert.match(gapsMask([.25], { rtl: false, edge: true }), /circle at 25% 100%, .*\* \.75 \+ 2\.5px/);
  assert.equal(gapsMask([.25, .5], LINE).split("radial-gradient").length, 3);
});

test("a dot and its gap go away once the break has passed", () => {
  const { dots, passed, gaps } = dotsFor([ad(0), ad(40), ad(80)]);
  dots.paint(10, LINE);
  assert.deepEqual(passed(), [true, false, false]);
  assert.match(gaps(), /40% 50%.*80% 50%/);
  dots.paint(40, LINE);
  assert.deepEqual(passed(), [true, true, false]);
  assert.doesNotMatch(gaps(), /40% 50%/);
  dots.paint(90, LINE);
  assert.equal(gaps(), undefined);
  dots.paint(10, LINE);
  assert.deepEqual(passed(), [true, false, false]);
});

test("a break that has played or that hides its mark has no dot to come", () => {
  const { dots, passed, seekbar } = dotsFor([ad(40, { played: true }), ad(50, { style: "none" }), ad(140)]);
  dots.paint(10, LINE);
  assert.deepEqual(passed(), [true]);
  dots.render([ad(5), ad(20)], { document, start: 0, end: 100 });
  assert.deepEqual(passed(), [true, false]);
  dots.render([], { document, start: 0, end: 100 });
  assert.equal(seekbar.attributes.has("data-ad-dots"), false);
  dots.render([ad(1)], { document, start: 0, end: 0 });
  assert.equal(dots.node.children.length, 0);
});
