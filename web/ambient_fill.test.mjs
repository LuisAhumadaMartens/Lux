import assert from "node:assert/strict";
import { test } from "node:test";
import {
  AMBIENT_FRAME_EVENT, AMBIENT_MAX_EFFECT_PARAMETERS, AMBIENT_NOISE_TILE, AMBIENT_SETTLE_MS, AmbientFill,
  AmbientRenderer, AmbientSchedule, VideoEffectRegistry,
  ambientBlurRadius, ambientCrop, ambientEffectPlan, ambientExposed, ambientFilterStack, ambientNoiseTile,
  ambientWorkingSize, checkVideoEffect,
} from "./ambient_fill.mjs";

const landscape = { width: 1920, height: 1080 };

test("the working image keeps a long edge of at most 256 pixels", () => {
  const cases = [
    [1920, 1080, 256, 144],
    [1080, 1920, 144, 256],
    [1, 8192, 1, 256],
    [8192, 1, 256, 1],
    [200, 100, 200, 100],
    [256, 256, 256, 256],
    [3840, 2160, 256, 144],
    [2147483647, 2147483647, 256, 256],
    [0, 1080, 0, 0],
    [1920, 0, 0, 0],
    [-1, 5, 0, 0],
    [Number.NaN, 5, 0, 0],
  ];
  for (const [width, height, workingWidth, workingHeight] of cases) {
    assert.deepEqual(ambientWorkingSize({ width, height }), { width: workingWidth, height: workingHeight },
      `${width}x${height}`);
  }
});

test("a blur radius is a share of the shorter box side, scaled into working pixels on each axis", () => {
  const working = ambientWorkingSize(landscape);
  const radius = ambientBlurRadius(landscape, working, 10);
  assert.ok(Math.abs(radius.x - 14.4) < 1e-9);
  assert.ok(Math.abs(radius.y - 14.4) < 1e-9);
  const portrait = { width: 1080, height: 1920 };
  const turned = ambientBlurRadius(portrait, ambientWorkingSize(portrait), 25);
  assert.ok(Math.abs(turned.x - 36) < 1e-9);
  assert.ok(Math.abs(turned.y - 36) < 1e-9);
  assert.deepEqual(ambientBlurRadius(landscape, working, 40), ambientBlurRadius(landscape, working, 25));
  assert.deepEqual(ambientBlurRadius(landscape, working, 0), { x: 0, y: 0 });
  assert.deepEqual(ambientBlurRadius({ width: 0, height: 0 }, working, 10), { x: 0, y: 0 });
});

test("a stack is one leading percentage blur and up to eight operations, and no name means no filter", () => {
  const filters = {
    soft: { operations: [{ op: "blur", radius_percent: 8 }] },
    wide: { operations: [{ op: "blur", radius_percent: 90 }] },
    empty: { operations: [] },
    dim: { operations: [{ op: "blur", radius_percent: 8 }, { op: "brightness", amount: 0.5 }] },
    ordered: {
      operations: [{ op: "vignette", amount: 0.5 }, {
        op: "tint", amount: 0.25, color: { space: "srgb", red: 0, green: 0.5, blue: 1, alpha: 1 },
      }, { op: "noise", amount: 0.1 }],
    },
    glass: { operations: [{ op: "blur", radius_px: 12 }] },
    late: { operations: [{ op: "opacity", amount: 1 }, { op: "blur", radius_percent: 1 }] },
    unknown: { operations: [{ op: "sepia", amount: 1 }] },
    colourless: { operations: [{ op: "tint", amount: 1 }] },
    long: { operations: Array.from({ length: 9 }, () => ({ op: "opacity", amount: 1 })) },
  };
  const none = { blur: 0, operations: [], effect: null };
  assert.deepEqual(ambientFilterStack("", filters), none);
  assert.deepEqual(ambientFilterStack(undefined, undefined), none);
  assert.deepEqual(ambientFilterStack("empty", filters), none);
  assert.deepEqual(ambientFilterStack("soft", filters), { blur: 8, operations: [], effect: null });
  assert.deepEqual(ambientFilterStack("wide", filters), { blur: 25, operations: [], effect: null });
  assert.deepEqual(ambientFilterStack("dim", filters),
    { blur: 8, operations: [{ kind: 0, amount: 0.5, tint: [0, 0, 0, 0] }], effect: null });
  assert.deepEqual(ambientFilterStack("ordered", filters).operations, [
    { kind: 5, amount: 0.5, tint: [0, 0, 0, 0] },
    { kind: 3, amount: 0.25, tint: [0, 128 / 255, 1, 1] },
    { kind: 6, amount: 0.1, tint: [0, 0, 0, 0] },
  ]);
  for (const name of ["glass", "late", "unknown", "colourless", "long", "missing", "toString"]) {
    assert.equal(ambientFilterStack(name, filters), null, name);
  }
  assert.equal(ambientFilterStack("soft", undefined), null);
});

test("a tint from a wider palette is converted to sRGB and clipped", () => {
  const tint = (space, red, green, blue) => ambientFilterStack("t", {
    t: { operations: [{ op: "tint", amount: 1, color: { space, red, green, blue, alpha: 0.5 } }] },
  })?.operations[0].tint.map((value) => Math.round(value * 255));
  assert.deepEqual(tint("display-p3", 1, 0, 0), [255, 0, 0, 128]);
  assert.deepEqual(tint("display-p3", 0.6, 0.6, 0.6), [153, 153, 153, 128]);
  assert.deepEqual(tint("display-p3", 0.8, 0.4, 0.3), [219, 94, 68, 128]);
  assert.deepEqual(tint("rec2020", 0.6, 0.5, 0.4), [163, 117, 89, 128]);
  assert.equal(tint("lab", 0, 0, 0), undefined);
});

test("the noise tile is the integer hash every renderer uses", () => {
  const tile = ambientNoiseTile();
  assert.equal(tile.length, AMBIENT_NOISE_TILE * AMBIENT_NOISE_TILE);
  assert.equal(tile[0], 0);
  const mean = tile.reduce((total, value) => total + value, 0) / tile.length;
  assert.ok(Math.abs(mean - 127.5) < 6, `${mean}`);
});

test("the pass runs only when the picture leaves part of the box exposed", () => {
  const box = { width: 320, height: 180 };
  assert.equal(ambientExposed(box, { width: 4, height: 3 }, "contain"), true);
  assert.equal(ambientExposed(box, { width: 21, height: 9 }, "contain"), true);
  assert.equal(ambientExposed(box, landscape, "contain"), false);
  assert.equal(ambientExposed(box, { width: 4, height: 3 }, "cover"), false);
  assert.equal(ambientExposed(box, { width: 4, height: 3 }, "stretch"), false);
  assert.equal(ambientExposed(box, { width: 0, height: 0 }, "contain"), false);
  assert.equal(ambientExposed({ width: 0, height: 0 }, landscape, "contain"), false);
});

test("the copy is cropped to cover the box from the middle of the picture", () => {
  const wide = ambientCrop({ width: 320, height: 180 }, { width: 4, height: 3 });
  assert.equal(wide.x, 0);
  assert.equal(wide.width, 1);
  assert.ok(Math.abs(wide.height - 0.75) < 1e-9);
  assert.ok(Math.abs(wide.y - 0.125) < 1e-9);
  const tall = ambientCrop({ width: 180, height: 320 }, { width: 16, height: 9 });
  assert.equal(tall.height, 1);
  assert.ok(tall.width < 0.32 && tall.width > 0.31);
  assert.ok(Math.abs(tall.x * 2 + tall.width - 1) < 1e-9);
});

function advance(schedule, now, overrides = {}) {
  return schedule.advance({
    requested: true, source: 1, newFrame: true, canSample: true, box: landscape, now, ...overrides,
  });
}

test("the first sample fades in from the solid colour over 200 ms", () => {
  const schedule = new AmbientSchedule();
  const first = advance(schedule, 1000);
  assert.deepEqual([first.sample, first.under, first.over, first.overOpacity], [0, null, 0, 0]);
  assert.equal(advance(schedule, 1100, { newFrame: false }).overOpacity, 0.5);
  const done = advance(schedule, 1200, { newFrame: false });
  assert.deepEqual([done.sample, done.overOpacity, done.fading], [null, 1, false]);
});

test("later samples are at most every 100 ms and cross-fade from the last one", () => {
  const schedule = new AmbientSchedule();
  advance(schedule, 0);
  assert.equal(advance(schedule, 150).sample, null);
  const second = advance(schedule, 200);
  assert.deepEqual([second.sample, second.under, second.over, second.overOpacity], [1, 0, 1, 0]);
  const half = advance(schedule, 250);
  assert.deepEqual([half.sample, half.under, half.overOpacity], [null, 0, 0.5]);
  const third = advance(schedule, 300);
  assert.deepEqual([third.sample, third.under, third.over], [0, 1, 0]);
  assert.equal(advance(schedule, 399).sample, null);
});

test("a picture that does not change is sampled once and its fade settles", () => {
  const schedule = new AmbientSchedule();
  advance(schedule, 0);
  for (const now of [200, 400, 1000, 5000]) {
    const plan = advance(schedule, now, { newFrame: false });
    assert.deepEqual([plan.sample, plan.fading, plan.over], [null, false, 0]);
  }
});

test("a new source, a new box or a lost request discards every sample", () => {
  const schedule = new AmbientSchedule();
  advance(schedule, 0);
  advance(schedule, 300);
  const other = advance(schedule, 310, { source: 2 });
  assert.deepEqual([other.sample, other.under, other.overOpacity], [0, null, 0]);
  const resized = advance(schedule, 320, { source: 2, box: { width: 1080, height: 1920 } });
  assert.deepEqual([resized.sample, resized.under, resized.overOpacity], [0, null, 0]);
  assert.equal(advance(schedule, 330, { source: 2, requested: false }), null);
  assert.equal(schedule.sampled, false);
  assert.equal(advance(schedule, 340, { source: 2, box: { width: 0, height: 10 } }), null);
  const waiting = advance(schedule, 350, { source: 2, canSample: false });
  assert.deepEqual([waiting.sample, waiting.over], [null, null]);
});

test("a disabled schedule stays solid until the source changes", () => {
  const schedule = new AmbientSchedule();
  advance(schedule, 0);
  schedule.disable();
  assert.equal(advance(schedule, 500), null);
  assert.equal(advance(schedule, 1000), null);
  assert.equal(advance(schedule, 1100, { source: 2 }).sample, 0);
});

class FakeElement extends EventTarget {
  constructor() {
    super();
    this.attributes = new Map();
    this.hidden = false;
    this.style = { values: new Map(), setProperty(name, value) { this.values.set(name, value); } };
  }

  setAttribute(name, value) {
    this.attributes.set(name, value);
  }

  removeAttribute(name) {
    this.attributes.delete(name);
  }

  hasAttribute(name) {
    return this.attributes.has(name);
  }
}

class FakeQuery extends EventTarget {
  matches = false;

  set(matches) {
    this.matches = matches;
    this.dispatchEvent(new Event("change"));
  }
}

function makeHarness({ settings = {}, filters, supported = true, memory = 8, effects } = {}) {
  const video = new FakeElement();
  Object.assign(video, { videoWidth: 640, videoHeight: 480, readyState: 4, seeking: false, currentTime: 0, mediaKeys: null });
  const picture = new FakeElement();
  const surface = new FakeElement();
  const children = [];
  surface.prepend = (child) => children.unshift(child);
  surface.getBoundingClientRect = () => ({ width: 640, height: 360 });
  const document = new EventTarget();
  document.createElement = () => new FakeElement();
  const queries = new Map();
  const frames = new Map();
  const renderer = {
    supported, available: true, samples: [], composites: [], sampleResult: true, compiles: true, prepared: [],
    effectReady(description) {
      this.prepared.push(description.name);
      return this.compiles;
    },
    sample(slot, source, options) {
      this.samples.push({ slot, source, ...options });
      return this.sampleResult;
    },
    composite(plan) {
      this.composites.push(plan);
      return true;
    },
  };
  const observers = [];
  const pressures = [];
  const state = { now: 0, playing: false, dropped: 0n, fit: "contain", requests: 0 };
  const values = { "perf.profile": "auto", "ui.motion.reduce": "system", "ui.video.fill.filter": "", ...settings };
  const ambient = new AmbientFill({
    surface, video, picture,
    setting: (key) => values[key],
    filters: () => filters,
    playing: () => state.playing,
    droppedFrames: () => state.dropped,
    fit: () => state.fit,
    ...(effects === undefined ? {} : { effects: () => effects }),
  }, {
    document,
    matchMedia: (query) => {
      if (!queries.has(query)) queries.set(query, new FakeQuery());
      return queries.get(query);
    },
    requestAnimationFrame: (callback) => {
      state.requests += 1;
      frames.set(state.requests, callback);
      return state.requests;
    },
    cancelAnimationFrame: (id) => frames.delete(id),
    ResizeObserver: class {
      constructor(callback) {
        this.callback = callback;
        observers.push(this);
      }
      observe() {}
      disconnect() {
        this.disconnected = true;
      }
    },
    PressureObserver: class {
      constructor(callback) {
        this.callback = callback;
        pressures.push(this);
      }
      observe() {
        return Promise.resolve();
      }
      disconnect() {
        this.disconnected = true;
      }
    },
    devicePixelRatio: () => 2,
    deviceMemory: () => memory,
    now: () => state.now,
    createRenderer: () => renderer,
  });
  const step = (milliseconds) => {
    state.now += milliseconds;
    const [entry] = frames;
    if (!entry) return false;
    frames.delete(entry[0]);
    entry[1]();
    return true;
  };
  const play = (milliseconds, every = 50) => {
    for (let elapsed = 0; elapsed < milliseconds; elapsed += every) {
      video.currentTime += every / 1000;
      step(every);
    }
  };
  return { ambient, video, picture, surface, children, document, queries, frames, renderer, observers, pressures, state, values, step, play };
}

function shown(harness) {
  const { ambient, picture } = harness;
  assert.equal(picture.hasAttribute("data-lux-backdrop"), ambient.shown);
  assert.equal(ambient.canvas?.hidden ?? true, !ambient.shown);
  return ambient.shown;
}

test("nothing is created until ambient fill is requested", () => {
  const harness = makeHarness();
  assert.equal(harness.ambient.canvas, null);
  harness.ambient.setRequested(false);
  harness.video.dispatchEvent(new Event("playing"));
  assert.equal(harness.children.length, 0);
  assert.equal(harness.frames.size, 0);
});

test("a requested fill goes behind the picture and samples the working image in backing pixels", () => {
  const harness = makeHarness();
  harness.ambient.setRequested(true);
  const { ambient, children, picture, renderer } = harness;
  assert.equal(children[0], ambient.canvas);
  assert.equal(ambient.canvas.attributes.get("part"), "ambient");
  assert.equal(ambient.canvas.attributes.get("aria-hidden"), "true");
  assert.equal(ambient.canvas.style.values.get("pointer-events"), "none");
  assert.equal(picture.hasAttribute("data-lux-frames"), true);
  assert.equal(shown(harness), true);
  assert.deepEqual(renderer.samples[0].working, { width: 256, height: 144 });
  assert.equal(renderer.samples[0].source, harness.video);
  assert.equal(renderer.composites[0].overOpacity, 0);
});

test("a paused picture finishes its fade and then stops asking for frames", () => {
  const harness = makeHarness();
  harness.ambient.setRequested(true);
  harness.step(100);
  harness.step(100);
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 1);
  assert.equal(harness.frames.size, 0);
  assert.equal(harness.renderer.samples.length, 1);
});

test("a playing picture is sampled every 100 ms, and a seek while paused samples the new picture", () => {
  const harness = makeHarness();
  harness.state.playing = true;
  harness.ambient.setRequested(true);
  harness.play(1000);
  assert.ok(harness.renderer.samples.length >= 5 && harness.renderer.samples.length <= 11,
    `${harness.renderer.samples.length}`);
  harness.state.playing = false;
  harness.ambient.refresh();
  harness.play(0);
  while (harness.step(100)) { continue; }
  const before = harness.renderer.samples.length;
  harness.video.currentTime += 30;
  harness.video.dispatchEvent(new Event("seeked"));
  while (harness.step(100)) { continue; }
  assert.equal(harness.renderer.samples.length, before + 1);
});

test("a fit that covers the box skips the pass", () => {
  const harness = makeHarness();
  harness.state.fit = "cover";
  harness.ambient.setRequested(true);
  assert.equal(shown(harness), false);
  assert.equal(harness.renderer.samples.length, 0);
  assert.equal(harness.frames.size, 0);
});

test("protected media is solid from the first protected frame and a new load starts from a fresh sample", () => {
  const harness = makeHarness();
  harness.ambient.setRequested(true);
  harness.step(300);
  assert.equal(shown(harness), true);
  harness.video.dispatchEvent(new Event("encrypted"));
  assert.equal(shown(harness), false);
  const before = harness.renderer.samples.length;
  harness.video.currentTime = 5;
  harness.video.dispatchEvent(new Event("seeked"));
  harness.step(500);
  assert.equal(shown(harness), false);
  assert.equal(harness.renderer.samples.length, before);
  harness.video.dispatchEvent(new Event("emptied"));
  assert.equal(shown(harness), true);
  assert.equal(harness.renderer.samples.length, before + 1);
  assert.equal(harness.renderer.composites.at(-1).under, null);
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 0);
});

test("a video with media keys is never sampled", () => {
  const harness = makeHarness();
  harness.video.mediaKeys = {};
  harness.ambient.setRequested(true);
  assert.equal(shown(harness), false);
  assert.equal(harness.renderer.samples.length, 0);
});

test("each accessibility preference turns the fill solid at once and back with a fresh sample", () => {
  for (const query of ["(prefers-reduced-motion: reduce)", "(prefers-reduced-transparency: reduce)",
    "(prefers-contrast: more)", "(forced-colors: active)"]) {
    const harness = makeHarness();
    harness.ambient.setRequested(true);
    harness.step(300);
    harness.queries.get(query).set(true);
    assert.equal(shown(harness), false, query);
    const before = harness.renderer.samples.length;
    harness.queries.get(query).set(false);
    assert.equal(shown(harness), true, query);
    assert.equal(harness.renderer.samples.length, before + 1, query);
    assert.equal(harness.renderer.composites.at(-1).overOpacity, 0, query);
  }
});

test("reduced motion by setting, the low-memory profile and a low-memory device stay solid", () => {
  for (const options of [
    { settings: { "ui.motion.reduce": "always" } },
    { settings: { "perf.profile": "low_memory" } },
    { memory: 1 },
  ]) {
    const harness = makeHarness(options);
    harness.ambient.setRequested(true);
    assert.equal(shown(harness), false, JSON.stringify(options));
    assert.equal(harness.renderer.samples.length, 0);
  }
  const standard = makeHarness({ settings: { "perf.profile": "standard" }, memory: 1 });
  standard.ambient.setRequested(true);
  assert.equal(shown(standard), true);
});

test("serious thermal pressure turns the fill solid until it eases", () => {
  const harness = makeHarness();
  harness.ambient.setRequested(true);
  harness.pressures[0].callback([{ state: "nominal" }, { state: "serious" }]);
  assert.equal(shown(harness), false);
  harness.pressures[0].callback([{ state: "critical" }]);
  assert.equal(shown(harness), false);
  harness.pressures[0].callback([{ state: "fair" }]);
  assert.equal(shown(harness), true);
});

test("a sampling failure keeps the load solid", () => {
  const harness = makeHarness();
  harness.renderer.sampleResult = false;
  harness.ambient.setRequested(true);
  assert.equal(shown(harness), false);
  harness.renderer.sampleResult = true;
  harness.step(500);
  harness.ambient.refresh();
  assert.equal(harness.renderer.samples.length, 1);
  harness.ambient.newLoad();
  assert.equal(shown(harness), true);
});

test("a lost context is solid and samples afresh once restored", () => {
  const harness = makeHarness();
  harness.ambient.setRequested(true);
  harness.renderer.available = false;
  harness.ambient.refresh();
  assert.equal(shown(harness), false);
  harness.renderer.available = true;
  harness.ambient.refresh();
  assert.equal(shown(harness), true);
  assert.equal(harness.renderer.samples.length, 2);
});

test("a dropped frame after playback has settled keeps the load solid", () => {
  const harness = makeHarness();
  harness.state.playing = true;
  harness.ambient.setRequested(true);
  harness.play(AMBIENT_SETTLE_MS / 2);
  harness.state.dropped = 4n;
  harness.play(AMBIENT_SETTLE_MS);
  assert.equal(shown(harness), true);
  harness.state.dropped = 5n;
  harness.play(300);
  assert.equal(shown(harness), false);
  harness.play(1000);
  assert.equal(shown(harness), false);
  harness.ambient.newLoad();
  assert.equal(shown(harness), true);
});

test("frames dropped across a seek or while the page was hidden do not count", () => {
  const harness = makeHarness();
  harness.state.playing = true;
  harness.ambient.setRequested(true);
  harness.play(AMBIENT_SETTLE_MS * 2);
  harness.video.dispatchEvent(new Event("seeking"));
  harness.state.dropped = 3n;
  harness.play(AMBIENT_SETTLE_MS * 2);
  harness.document.dispatchEvent(new Event("visibilitychange"));
  harness.state.dropped = 9n;
  harness.play(AMBIENT_SETTLE_MS * 2);
  assert.equal(shown(harness), true);
});

test("a theme stack sets the radius and the operations, and an unusable stack stays solid", () => {
  const filters = {
    soft: { operations: [{ op: "blur", radius_percent: 10 }] },
    dim: { operations: [{ op: "brightness", amount: 0.5 }] },
    glass: { operations: [{ op: "blur", radius_px: 24 }] },
  };
  const soft = makeHarness({ settings: { "ui.video.fill.filter": "soft" }, filters });
  soft.ambient.setRequested(true);
  assert.ok(Math.abs(soft.renderer.samples[0].radius.x - 14.4) < 1e-9);
  assert.deepEqual(soft.renderer.samples[0].operations, []);
  const dim = makeHarness({ settings: { "ui.video.fill.filter": "dim" }, filters });
  dim.ambient.setRequested(true);
  assert.deepEqual(dim.renderer.samples[0].operations, [{ kind: 0, amount: 0.5, tint: [0, 0, 0, 0] }]);
  const glass = makeHarness({ settings: { "ui.video.fill.filter": "glass" }, filters });
  glass.ambient.setRequested(true);
  assert.equal(shown(glass), false);
});

const wash = Object.freeze({
  name: "com.example.effect.wash",
  blurPercent: 10,
  passes: [{ fragment: "#version 300 es\nvoid main() {}" }],
  parameters: [{ name: "strength", default: 0.5 }, { name: "warmth" }],
});

function washFilters(parameters) {
  return {
    washed: {
      effect: { name: wash.name, parameters },
      operations: [{ op: "blur", radius_percent: 20 }, { op: "brightness", amount: 0.5 }],
    },
  };
}

test("a description is checked for its name, parameters, blur and single pass, in that order", () => {
  assert.equal(checkVideoEffect(wash), "usable");
  assert.equal(checkVideoEffect({ name: wash.name, passes: wash.passes }), "usable");
  const names = [
    undefined, "", "wash", "com.example", "Com.example.wash", "com.example.Wash", "c_om.example.wash", "com..wash",
    "1com.example.wash", "com.example.wash\n", "a.b.c.d.e.f.g.h.i", `com.example.${"w".repeat(120)}`,
  ];
  for (const name of names) {
    assert.equal(checkVideoEffect({ ...wash, name }), "name", String(name));
  }
  assert.equal(checkVideoEffect(null), "name");
  assert.equal(checkVideoEffect("com.example.effect.wash"), "name");
  assert.equal(checkVideoEffect({ ...wash, name: "a.b.c.d.e.f.g.h" }), "usable");
  assert.equal(checkVideoEffect({ ...wash, name: "com.example.effect_2.wash_1" }), "usable");
  const seventeen = Array.from({ length: AMBIENT_MAX_EFFECT_PARAMETERS + 1 }, (_, index) => ({ name: `p${index}` }));
  assert.equal(checkVideoEffect({ ...wash, parameters: seventeen }), "parameters");
  assert.equal(checkVideoEffect({ ...wash, parameters: seventeen.slice(1) }), "usable");
  const parameterLists = [
    {}, "strength", [null], ["strength"], [{}], [{ name: "Strength" }], [{ name: "1st" }], [{ name: "" }],
    [{ name: "s".repeat(33) }], [{ name: "strength" }, { name: "strength" }],
    [{ name: "strength", default: Number.NaN }], [{ name: "strength", default: "1" }],
    [{ name: "strength", default: Number.POSITIVE_INFINITY }],
  ];
  for (const parameters of parameterLists) {
    assert.equal(checkVideoEffect({ ...wash, parameters }), "parameters", JSON.stringify(parameters));
  }
  assert.equal(checkVideoEffect({ ...wash, parameters: [{ name: "s".repeat(32) }] }), "usable");
  for (const blurPercent of [-1, 25.5, Number.NaN, "4", Number.POSITIVE_INFINITY]) {
    assert.equal(checkVideoEffect({ ...wash, blurPercent }), "blur", String(blurPercent));
  }
  assert.equal(checkVideoEffect({ ...wash, blurPercent: 0 }), "usable");
  assert.equal(checkVideoEffect({ ...wash, blurPercent: 25 }), "usable");
  const passLists = [
    undefined, [], [wash.passes[0], wash.passes[0]], [{}], [{ fragment: "" }], [{ fragment: 1 }], [null], wash.passes[0],
  ];
  for (const passes of passLists) {
    assert.equal(checkVideoEffect({ ...wash, passes }), "passes", JSON.stringify(passes));
  }
  assert.equal(checkVideoEffect({ name: "wash", parameters: seventeen, blurPercent: 90, passes: [] }), "name");
  assert.equal(checkVideoEffect({ ...wash, parameters: seventeen, blurPercent: 90, passes: [] }), "parameters");
  assert.equal(checkVideoEffect({ ...wash, blurPercent: 90, passes: [] }), "blur");
});

test("a registry keeps the first usable description of a name and a copy that later edits cannot reach", () => {
  const registry = new VideoEffectRegistry();
  assert.equal(registry.find(wash.name), null);
  assert.equal(registry.register({ ...wash, passes: [wash.passes[0], wash.passes[0]] }), "passes");
  assert.equal(registry.find(wash.name), null);
  const mutable = { ...wash, passes: [{ ...wash.passes[0] }], parameters: wash.parameters.map((entry) => ({ ...entry })) };
  assert.equal(registry.register(mutable), "registered");
  assert.equal(registry.register({ ...wash, blurPercent: 0 }), "duplicate");
  mutable.blurPercent = 0;
  mutable.passes[0].fragment = "changed";
  mutable.parameters[0].default = 9;
  mutable.parameters.push({ name: "late" });
  const kept = registry.find(wash.name);
  assert.deepEqual(kept, {
    name: wash.name,
    blurPercent: 10,
    fragment: wash.passes[0].fragment,
    parameters: [{ name: "strength", default: 0.5 }, { name: "warmth", default: 0 }],
  });
  assert.equal(Object.isFrozen(kept) && Object.isFrozen(kept.parameters) && Object.isFrozen(kept.parameters[0]), true);
  const other = new VideoEffectRegistry();
  assert.equal(other.find(wash.name), null);
  assert.equal(other.register(wash), "registered");
});

test("a stack carries the effect a theme names beside its fallback", () => {
  const stack = ambientFilterStack("washed", washFilters({ warmth: 0.25 }));
  assert.deepEqual(stack, {
    blur: 20,
    operations: [{ kind: 0, amount: 0.5, tint: [0, 0, 0, 0] }],
    effect: { name: wash.name, parameters: { warmth: 0.25 } },
  });
  const bare = { washed: { effect: { name: wash.name }, operations: [{ op: "opacity", amount: 1 }] } };
  assert.deepEqual(ambientFilterStack("washed", bare).effect, { name: wash.name, parameters: {} });
  for (const effect of [null, "wash", [], { parameters: {} }, { name: 4 }]) {
    assert.equal(ambientFilterStack("washed", { washed: { effect, operations: [] } }).effect, null);
  }
  const glass = { washed: { effect: { name: wash.name }, operations: [{ op: "blur", radius_px: 24 }] } };
  assert.equal(ambientFilterStack("washed", glass), null);
});

test("an effect is planned only when it is registered and declares every parameter the theme passes", () => {
  const registry = new VideoEffectRegistry();
  const plan = (parameters, effects = registry) =>
    ambientEffectPlan(ambientFilterStack("washed", washFilters(parameters)), effects);
  assert.equal(plan({ warmth: 0.25 }), null);
  assert.equal(registry.register(wash), "registered");
  const planned = plan({ warmth: 0.25 });
  assert.equal(planned.effect, registry.find(wash.name));
  assert.equal(planned.blur, 10);
  assert.equal(planned.values.length, AMBIENT_MAX_EFFECT_PARAMETERS);
  assert.deepEqual(planned.values.slice(0, 3), [0.5, 0.25, 0]);
  assert.deepEqual(plan({}).values.slice(0, 2), [0.5, 0]);
  assert.deepEqual(plan({ warmth: 1, strength: 2 }).values.slice(0, 2), [2, 1]);
  assert.equal(plan({ strength: 1, hue: 0.5 }), null);
  assert.equal(plan({ strength: "1" }), null);
  assert.equal(plan({ strength: Number.NaN }), null);
  assert.equal(plan({ warmth: 0.25 }, null), null);
  assert.equal(plan({ warmth: 0.25 }, new VideoEffectRegistry()), null);
  assert.equal(ambientEffectPlan(null, registry), null);
  assert.equal(ambientEffectPlan(ambientFilterStack("", undefined), registry), null);
  const glass = { washed: { effect: { name: wash.name }, operations: [{ op: "blur", radius_px: 24 }] } };
  assert.equal(ambientEffectPlan(ambientFilterStack("washed", glass), registry), null);
});

test("a registered effect is sampled with its own blur and values, and anything else gets the fallback", () => {
  const settings = { "ui.video.fill.filter": "washed" };
  const fallback = [{ kind: 0, amount: 0.5, tint: [0, 0, 0, 0] }];
  const registry = new VideoEffectRegistry();
  assert.equal(registry.register(wash), "registered");
  const drawn = makeHarness({ settings, filters: washFilters({ warmth: 0.25 }), effects: registry });
  drawn.ambient.setRequested(true);
  const [sample] = drawn.renderer.samples;
  assert.ok(Math.abs(sample.radius.x - 14.4) < 1e-9);
  assert.deepEqual(sample.operations, []);
  assert.equal(sample.effect.description, registry.find(wash.name));
  assert.deepEqual(sample.effect.values.slice(0, 2), [0.5, 0.25]);
  assert.deepEqual(sample.effect.box, { width: 1280, height: 720 });
  assert.equal(shown(drawn), true);

  const expectFallback = (harness, label) => {
    harness.ambient.setRequested(true);
    const [fell] = harness.renderer.samples;
    assert.ok(Math.abs(fell.radius.x - 28.8) < 1e-9, label);
    assert.deepEqual(fell.operations, fallback, label);
    assert.equal(fell.effect, null, label);
    assert.equal(shown(harness), true, label);
  };
  expectFallback(makeHarness({ settings, filters: washFilters({}) }), "no registry");
  expectFallback(makeHarness({ settings, filters: washFilters({}), effects: new VideoEffectRegistry() }), "unregistered");
  expectFallback(makeHarness({ settings, filters: washFilters({ hue: 1 }), effects: registry }), "undeclared parameter");
  const extra = new VideoEffectRegistry();
  assert.equal(extra.register({ ...wash, passes: [wash.passes[0], wash.passes[0]] }), "passes");
  expectFallback(makeHarness({ settings, filters: washFilters({}), effects: extra }), "an extra pass");
  const broken = makeHarness({ settings, filters: washFilters({}), effects: registry });
  broken.renderer.compiles = false;
  expectFallback(broken, "a pass that does not compile");
  assert.deepEqual(broken.renderer.prepared, [wash.name]);
});

test("an effect registered after the theme replaces the fallback of a paused picture", () => {
  const registry = new VideoEffectRegistry();
  const harness = makeHarness({
    settings: { "ui.video.fill.filter": "washed" }, filters: washFilters({}), effects: registry,
  });
  const wait = () => {
    for (let elapsed = 0; elapsed < AMBIENT_SETTLE_MS; elapsed += 50) harness.step(50);
  };
  harness.ambient.setRequested(true);
  wait();
  assert.equal(harness.renderer.samples.length, 1);
  assert.equal(harness.renderer.samples[0].effect, null);
  assert.equal(registry.register(wash), "registered");
  harness.ambient.refresh();
  assert.equal(harness.renderer.samples.length, 2);
  assert.equal(harness.renderer.samples[1].effect.description.name, wash.name);
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 0);
  wait();
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 1);
  assert.equal(harness.renderer.samples.length, 2);
  assert.equal(harness.frames.size, 0);
});

test("a new stack filters a paused video again and cross-fades to it", () => {
  const harness = makeHarness({ filters: { dim: { operations: [{ op: "brightness", amount: 0.5 }] } } });
  const wait = () => {
    for (let elapsed = 0; elapsed < AMBIENT_SETTLE_MS; elapsed += 50) harness.step(50);
  };
  harness.ambient.setRequested(true);
  wait();
  assert.equal(harness.renderer.samples.length, 1);
  assert.equal(harness.frames.size, 0);
  harness.values["ui.video.fill.filter"] = "dim";
  harness.ambient.refresh();
  assert.equal(harness.renderer.samples.length, 2);
  assert.equal(harness.renderer.samples[1].source, harness.video);
  assert.equal(harness.renderer.samples[1].operations.length, 1);
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 0);
  wait();
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 1);
  assert.equal(harness.renderer.samples.length, 2);
  harness.ambient.refresh();
  assert.equal(harness.renderer.samples.length, 2);
});

test("a new stack filters a paused canvas picture again from the last upload", () => {
  const harness = makeHarness({ filters: { dim: { operations: [{ op: "brightness", amount: 0.5 }] } } });
  harness.video.hidden = true;
  const frame = { frame: { clone: () => ({ close() {} }) }, displayWidth: 640, displayHeight: 480 };
  harness.ambient.setRequested(true);
  harness.picture.dispatchEvent(new CustomEvent(AMBIENT_FRAME_EVENT, { detail: frame }));
  harness.play(AMBIENT_SETTLE_MS);
  assert.equal(harness.renderer.samples.length, 1);
  harness.values["ui.video.fill.filter"] = "dim";
  harness.state.now += 20;
  harness.ambient.refresh();
  harness.play(AMBIENT_SETTLE_MS);
  assert.equal(harness.renderer.samples.length, 2);
  assert.equal(harness.renderer.samples[1].source, null);
  assert.deepEqual(harness.renderer.samples[1].crop, harness.renderer.samples[0].crop);
  assert.equal(harness.renderer.composites.at(-1).overOpacity, 1);
  assert.equal(harness.frames.size, 0);
});

test("a restored context drops the slots it lost, so a new stack cannot filter them", () => {
  const harness = makeHarness({ filters: { dim: { operations: [{ op: "brightness", amount: 0.5 }] } } });
  let restored;
  const create = harness.renderer;
  harness.video.hidden = true;
  const ambient = new AmbientFill({
    surface: harness.surface, video: harness.video, picture: harness.picture,
    setting: (key) => harness.values[key],
    filters: () => ({ dim: { operations: [{ op: "brightness", amount: 0.5 }] } }),
    playing: () => false,
    droppedFrames: () => 0n,
    fit: () => "contain",
  }, {
    document: harness.document,
    matchMedia: undefined,
    requestAnimationFrame: () => 1,
    cancelAnimationFrame() {},
    ResizeObserver: undefined,
    PressureObserver: undefined,
    devicePixelRatio: () => 1,
    deviceMemory: () => 8,
    now: () => harness.state.now,
    createRenderer: (canvas, onRestored) => {
      restored = onRestored;
      return create;
    },
  });
  const frame = { frame: { clone: () => ({ close() {} }) }, displayWidth: 640, displayHeight: 480 };
  ambient.setRequested(true);
  harness.picture.dispatchEvent(new CustomEvent(AMBIENT_FRAME_EVENT, { detail: frame }));
  assert.equal(create.samples.length, 1);
  restored();
  harness.values["ui.video.fill.filter"] = "dim";
  harness.state.now += AMBIENT_SETTLE_MS;
  ambient.refresh();
  assert.equal(create.samples.length, 1);
  assert.equal(ambient.shown, false);
  ambient.dispose();
});

test("a new stack never reuses the upload of an earlier load", () => {
  const harness = makeHarness({ filters: { dim: { operations: [{ op: "brightness", amount: 0.5 }] } } });
  harness.video.hidden = true;
  const frame = { frame: { clone: () => ({ close() {} }) }, displayWidth: 640, displayHeight: 480 };
  harness.ambient.setRequested(true);
  harness.picture.dispatchEvent(new CustomEvent(AMBIENT_FRAME_EVENT, { detail: frame }));
  harness.ambient.newLoad();
  harness.values["ui.video.fill.filter"] = "dim";
  harness.ambient.refresh();
  harness.play(AMBIENT_SETTLE_MS);
  assert.equal(harness.renderer.samples.length, 1);
  assert.equal(shown(harness), false);
});

test("the canvas output is sampled from each announced frame", () => {
  const harness = makeHarness();
  harness.video.hidden = true;
  harness.state.playing = true;
  harness.ambient.setRequested(true);
  assert.equal(shown(harness), false);
  const image = {};
  const announce = () => harness.picture.dispatchEvent(new CustomEvent(AMBIENT_FRAME_EVENT, {
    detail: { frame: image, displayWidth: 640, displayHeight: 480 },
  }));
  announce();
  assert.equal(shown(harness), true);
  assert.equal(harness.renderer.samples.at(-1).source, image);
  harness.step(250);
  assert.equal(harness.renderer.samples.length, 1);
  announce();
  assert.equal(harness.renderer.samples.length, 2);
});

test("a canvas frame that arrives too soon to sample is held until it can be", () => {
  const harness = makeHarness();
  harness.video.hidden = true;
  harness.ambient.setRequested(true);
  const clones = [];
  const frame = () => ({
    clone() {
      const clone = { closed: false, close() { this.closed = true; } };
      clones.push(clone);
      return clone;
    },
  });
  const announce = () => harness.picture.dispatchEvent(new CustomEvent(AMBIENT_FRAME_EVENT, {
    detail: { frame: frame(), displayWidth: 640, displayHeight: 480 },
  }));
  announce();
  assert.equal(clones.length, 0);
  harness.state.now += 20;
  announce();
  harness.state.now += 20;
  announce();
  assert.deepEqual(clones.map((clone) => clone.closed), [true, false]);
  while (harness.step(100)) { continue; }
  assert.equal(harness.renderer.samples.length, 2);
  assert.equal(harness.renderer.samples[1].source, clones[1]);
  assert.equal(clones[1].closed, true);
  assert.equal(harness.frames.size, 0);
  harness.state.now += 20;
  announce();
  announce();
  harness.ambient.newLoad();
  assert.ok(clones.every((clone) => clone.closed));
});

test("turning the fill off releases the observers, the loop and the picture attributes", () => {
  const harness = makeHarness();
  harness.state.playing = true;
  harness.ambient.setRequested(true);
  harness.ambient.setRequested(false);
  assert.equal(shown(harness), false);
  assert.equal(harness.picture.hasAttribute("data-lux-frames"), false);
  assert.equal(harness.frames.size, 0);
  assert.equal(harness.observers[0].disconnected, true);
  assert.equal(harness.pressures[0].disconnected, true);
  const samples = harness.renderer.samples.length;
  harness.queries.get("(prefers-contrast: more)").set(false);
  harness.video.dispatchEvent(new Event("playing"));
  assert.equal(harness.renderer.samples.length, samples);
  harness.ambient.setRequested(true);
  assert.equal(shown(harness), true);
  harness.ambient.dispose();
  harness.video.dispatchEvent(new Event("encrypted"));
  assert.equal(harness.frames.size, 0);
});

test("a page without WebGL 2 keeps the solid fill", () => {
  const harness = makeHarness({ supported: false });
  harness.ambient.setRequested(true);
  assert.equal(harness.ambient.canvas, null);
  assert.equal(harness.children.length, 0);
  assert.equal(harness.picture.hasAttribute("data-lux-frames"), false);
  assert.equal(new AmbientRenderer({ getContext: () => null }).supported, false);
});

test("the renderer asks for a standard-range canvas so the copy never exceeds reference white", () => {
  const requests = [];
  const renderer = new AmbientRenderer({
    getContext: (type, attributes) => {
      requests.push([type, attributes]);
      return null;
    },
  });
  assert.equal(renderer.sample(0, {}, {}), false);
  assert.equal(renderer.composite({}), false);
  renderer.dispose();
  assert.equal(requests.length, 1);
  assert.equal(requests[0][0], "webgl2");
  assert.equal("colorSpace" in requests[0][1], false);
});

test("the page keeps no listener on an element whose fill is off", () => {
  const harness = makeHarness();
  const listening = new Set();
  harness.document.addEventListener = (type) => listening.add(type);
  harness.document.removeEventListener = (type) => listening.delete(type);
  assert.equal(listening.size, 0);
  harness.ambient.setRequested(true);
  assert.deepEqual([...listening], ["visibilitychange"]);
  harness.ambient.setRequested(false);
  assert.equal(listening.size, 0);
});

test("a new working size releases the intermediate textures of the old one", () => {
  const live = new Set();
  const answers = {
    getContext: () => null,
    createTexture: () => {
      const texture = {};
      live.add(texture);
      return texture;
    },
    deleteTexture: (texture) => live.delete(texture),
    isContextLost: () => false,
    getShaderParameter: () => true,
    getProgramParameter: () => true,
    getError: () => 0,
    NO_ERROR: 0,
  };
  const gl = new Proxy(answers, { get: (target, name) => (name in target ? target[name] : () => ({})) });
  const renderer = new AmbientRenderer({ getContext: () => gl, addEventListener() {}, removeEventListener() {} });
  const sample = (height) => renderer.sample(0, {}, {
    working: { width: 256, height }, crop: { x: 0, y: 0, width: 1, height: 1 }, radius: { x: 0, y: 0 },
  });
  assert.equal(sample(144), true);
  const held = live.size;
  for (let height = 100; height < 140; height += 1) {
    assert.equal(sample(height), true);
  }
  assert.equal(live.size, held);
});
