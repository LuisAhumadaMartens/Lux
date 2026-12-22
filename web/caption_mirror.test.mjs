import assert from "node:assert/strict";
import test from "node:test";

import { CaptionMirror } from "./caption_mirror.mjs";

class FakeCue {
  constructor(start, end, text) {
    this.startTime = start;
    this.endTime = end;
    this.text = text;
    this.id = "";
    this.align = "center";
    this.vertical = "";
  }
}

class FakeTrack {
  constructor(kind, label, language) {
    this.kind = kind;
    this.label = label;
    this.language = language;
    this.mode = "disabled";
    this.cues = [];
  }

  addCue(cue) {
    this.cues.push(cue);
  }

  removeCue(cue) {
    this.cues.splice(this.cues.indexOf(cue), 1);
  }
}

class FakeVideo {
  constructor() {
    this.textTracks = [];
  }

  addTextTrack(kind, label, language) {
    const track = new FakeTrack(kind, label, language);
    this.textTracks.push(track);
    return track;
  }
}

function cue(id, text, overrides = {}) {
  return {
    track: 0,
    id,
    start_us: 1_500_000,
    end_us: 4_000_000,
    text_align: "centre",
    writing_mode: "horizontal",
    runs: [{ text }],
    ...overrides,
  };
}

function documentOf(cues, preferences = { enabled: null }) {
  return { preferences, cues };
}

class FakeSource {
  constructor() {
    this.version = 1;
    this.showing = 1;
    this.document = documentOf([]);
    this.takes = 0;
    this.reads = 0;
  }

  publish(cues, showing = 1) {
    this.version += 1;
    this.showing = showing;
    this.document = documentOf(cues);
  }

  take() {
    this.takes += 1;
    return { changed: true, version: this.version, showing: this.showing, cueCount: this.document.cues.length };
  }

  read() {
    this.reads += 1;
    return this.document;
  }
}

function harness(options = {}) {
  const video = options.video ?? new FakeVideo();
  const source = options.source ?? new FakeSource();
  const timers = new Map();
  let next = 1;
  const mirror = new CaptionMirror(video, {
    source,
    createCue: (start, end, text) => new FakeCue(start, end, text),
    setTimer: (callback, delay) => {
      timers.set(next, { callback, delay });
      return next++;
    },
    clearTimer: (token) => timers.delete(token),
  });
  return { video, source, mirror, timers, tick: () => [...timers.values()].forEach((timer) => timer.callback()) };
}

test("a mirror creates one native captions track on start and shows it", () => {
  const { video, mirror, timers } = harness();
  assert.equal(video.textTracks.length, 0);
  mirror.start();
  assert.equal(video.textTracks.length, 1);
  assert.equal(video.textTracks[0].kind, "captions");
  assert.equal(video.textTracks[0].mode, "showing");
  assert.equal(timers.size, 1);
  assert.equal(mirror.running, true);
});

test("showing cues become native cues with the document times and alignment", () => {
  const { video, source, mirror, tick } = harness();
  source.publish([
    cue("7", "Hello"),
    cue("8", "Right", { text_align: "right", writing_mode: "vertical_rl", start_us: 0 }),
    cue("9", "Grows right", { writing_mode: "vertical_lr" }),
  ]);
  mirror.start();
  const [track] = video.textTracks;
  assert.equal(track.cues.length, 3);
  assert.deepEqual(track.cues.map((native) => [native.id, native.startTime, native.endTime, native.text, native.align, native.vertical]), [
    ["0:7", 1.5, 4, "Hello", "center", ""],
    ["0:8", 0, 4, "Right", "right", "rl"],
    ["0:9", 1.5, 4, "Grows right", "center", "lr"],
  ]);
  source.publish([cue("8", "Right")]);
  tick();
  assert.deepEqual(track.cues.map((native) => native.id), ["0:8"]);
});

test("cue text is escaped so a native track never parses markup", () => {
  const { video, source, mirror } = harness();
  source.publish([cue("1", "a < b & <i>c</i>", { runs: [{ text: "a < b & " }, { text: "<i>c</i>" }] })]);
  mirror.start();
  assert.equal(video.textTracks[0].cues[0].text, "a &lt; b &amp; &lt;i&gt;c&lt;/i&gt;");
});

test("a cue that changes under one identifier updates in place", () => {
  const { video, source, mirror, tick } = harness();
  source.publish([cue("1", "one")]);
  mirror.start();
  const native = video.textTracks[0].cues[0];
  source.publish([cue("1", "one two", { end_us: 5_000_000 })]);
  tick();
  assert.equal(video.textTracks[0].cues.length, 1);
  assert.equal(video.textTracks[0].cues[0], native);
  assert.equal(native.text, "one two");
  assert.equal(native.endTime, 5);
});

test("an unchanged version reads nothing", () => {
  const { source, mirror, tick } = harness();
  source.publish([cue("1", "one")]);
  mirror.start();
  tick();
  tick();
  assert.equal(source.reads, 1);
  assert.equal(source.takes, 3);
});

test("stopping removes every cue, disables the track and cancels the timer", () => {
  const { video, source, mirror, timers } = harness();
  source.publish([cue("1", "one"), cue("2", "two")]);
  mirror.start();
  mirror.stop();
  assert.equal(video.textTracks[0].cues.length, 0);
  assert.equal(video.textTracks[0].mode, "disabled");
  assert.equal(timers.size, 0);
  assert.equal(mirror.running, false);
});

test("starting again after a stop reuses the track and leaves no duplicate cues", () => {
  const { video, source, mirror } = harness();
  source.publish([cue("1", "one")]);
  mirror.start();
  mirror.stop();
  mirror.start();
  assert.equal(video.textTracks.length, 1);
  assert.equal(video.textTracks[0].cues.length, 1);
  assert.equal(video.textTracks[0].mode, "showing");
});

test("a second mirror on the same video reuses the first mirror's track", () => {
  const first = harness();
  first.source.publish([cue("1", "one")]);
  first.mirror.start();
  first.mirror.dispose();
  const second = harness({ video: first.video });
  second.source.publish([cue("1", "one")]);
  second.mirror.start();
  assert.equal(first.video.textTracks.length, 1);
  assert.equal(first.video.textTracks[0].cues.length, 1);
});

test("no cue is mirrored while no text track is showing or the preferences disable captions", () => {
  const { video, source, mirror, tick } = harness();
  source.publish([cue("1", "one")], 0);
  mirror.start();
  assert.equal(video.textTracks[0].cues.length, 0);
  source.publish([cue("1", "one")], 1);
  tick();
  assert.equal(video.textTracks[0].cues.length, 1);
  source.version += 1;
  source.document = documentOf([cue("1", "one")], { enabled: false });
  tick();
  assert.equal(video.textTracks[0].cues.length, 0);
});

test("a mirror without a source does nothing", () => {
  const video = new FakeVideo();
  const mirror = new CaptionMirror(video, {});
  mirror.start();
  assert.equal(video.textTracks.length, 0);
  assert.equal(mirror.running, false);
});

test("a disposed mirror stops, ignores later starts and ticks", () => {
  const { video, source, mirror, timers } = harness();
  source.publish([cue("1", "one")]);
  mirror.start();
  mirror.dispose();
  assert.equal(video.textTracks[0].cues.length, 0);
  assert.equal(timers.size, 0);
  mirror.start();
  mirror.poll();
  assert.equal(video.textTracks[0].cues.length, 0);
  assert.equal(mirror.running, false);
});
