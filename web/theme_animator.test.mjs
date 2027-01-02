import assert from "node:assert/strict";
import { test } from "node:test";
import { ThemeAnimator } from "./theme_animator.mjs";

function setup() {
  let progress = 0;
  const view = { getComputedStyle: () => ({ transformOrigin: "0px 0px" }) };
  const animations = [];
  const nodes = Object.fromEntries([["region.bottom", 56], ["region.edge", 4]].map(([name, height]) => [name, {
    isConnected: true,
    ownerDocument: { defaultView: view },
    getBoundingClientRect: () => ({ width: 960, height, left: 0, top: 0 }),
    animate(keyframes, timing) {
      animations.push({ name, keyframes, timing });
      return {
        cancel() {},
        effect: { getComputedTiming: () => ({ progress }) },
        finished: new Promise(() => {}),
      };
    },
  }]));
  const animator = new ThemeAnimator({ view, stage: {
    targets: (_slot, _start, target) => [{ node: nodes[target] }],
    holds: () => [],
    release() {},
  } });
  return { animator, animations, progressAt: (value) => { progress = value; } };
}

function transition(duration, amount, extra, hide = false) {
  const keyframes = (hidden, shown) => [
    { offset: 0, value: hide ? shown : hidden, easing: "linear" },
    { offset: 1, value: hide ? hidden : shown, easing: "linear" },
  ];
  return { loop: false, duration_ms: duration, delay_ms: 0, tracks: [
    ...["region.bottom", "region.edge"].flatMap((target) => [
      { target, property: "opacity", stagger_ms: 0, keyframes: keyframes(0, 1) },
      { target, property: "translate", stagger_ms: 0, origin: [0.5, 0.5],
        bottom_height: { extra_px: extra }, keyframes: keyframes([0, amount], [0, 0]) },
    ]),
  ] };
}

function play(animator, slot, definition, intent = {}) {
  animator.update({ starts: [{ sequence: 1, slot, ...intent }], loops: [] }, { [slot]: definition });
}

test("shares the bottom travel and fade with the edge region", () => {
  for (const hide of [false, true]) {
    const { animator, animations } = setup();
    const ms = hide ? 110 : 250;
    play(animator, hide ? "controls.hide" : "controls.show", transition(ms, 4 / 56, 0, hide));
    assert.equal(animations.length, 4);
    for (const { keyframes, timing } of animations) {
      const hidden = keyframes[hide ? 1 : 0];
      assert.equal(timing.duration, ms);
      if ("transform" in hidden) assert.equal(hidden.transform, "translate(0px, 4px)");
      else assert.equal(hidden.opacity, "0");
    }
  }
});

test("uses the television slide for both regions and samples its caption position", () => {
  const { animator, animations, progressAt } = setup();
  const base = { ...transition(250, 4 / 56, 0), tv: transition(360, 1, 45) };
  play(animator, "controls.show", base, { tv: true });
  assert.deepEqual(animations.filter(({ keyframes }) => "transform" in keyframes[0])
    .map(({ keyframes, timing }) => [keyframes[0].transform, timing.duration]),
  [["translate(0px, 101px)", 360], ["translate(0px, 101px)", 360]]);
  assert.equal(animator.captionDrop(), 1);
  progressAt(0.5);
  assert.equal(animator.captionDrop(), 0.5);
  progressAt(1);
  assert.equal(animator.captionDrop(), 0);
});

test("falls back to ordinary motion without a television variant and honours reduced motion", () => {
  const base = transition(250, 4 / 56, 0);
  const tv = transition(360, 1, 45);
  for (const [definition, intent] of [[base, { tv: true }], [{ ...base, tv }, { tv: true, reduced: true }]]) {
    const { animator, animations } = setup();
    play(animator, "controls.show", definition, intent);
    assert.equal(animations[0].timing.duration, 250);
    assert.equal(animator.captionDrop(), null);
  }
});
