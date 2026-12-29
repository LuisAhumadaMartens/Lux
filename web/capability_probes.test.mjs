import assert from "node:assert/strict";
import test from "node:test";

import {
  CapabilitySession, capabilityProbesFor, clearCapabilityProbes, observeCapabilityProbes, reportCapabilityProbe,
} from "./capability_probes.mjs";
import { createMediaOutputs } from "./media_output.mjs";

const video = (extra = {}) => ({
  type: "video",
  codec: "avc1.640028",
  mimeType: "video/mp4; codecs=\"avc1.640028\"",
  width: 1920,
  height: 1080,
  bitrate: 5000000,
  frameRate: 120,
  ...extra,
});

const audio = (extra = {}) => ({
  type: "audio",
  codec: "mp4a.40.2",
  mimeType: "audio/mp4; codecs=\"mp4a.40.2\"",
  channels: 2,
  bitrate: 128000,
  sampleRate: 44100,
  ...extra,
});

const browser = (decodingInfo) => {
  const calls = [];
  return {
    calls,
    MediaSource: { isTypeSupported: () => true },
    VideoDecoder: { isConfigSupported: async () => ({ supported: true }) },
    AudioDecoder: { isConfigSupported: async () => ({ supported: true }) },
    navigator: {
      mediaCapabilities: {
        decodingInfo: (configuration) => {
          calls.push(configuration);
          return decodingInfo(configuration);
        },
      },
    },
  };
};

const answering = () => browser(async ({ type, video: videoConfiguration }) => ({
  supported: true,
  smooth: type === "media-source" && videoConfiguration?.framerate === 120,
  powerEfficient: type === "file",
}));

const settled = () => new Promise((resolve) => {
  setImmediate(resolve);
});

const selected = (videoTrack, audioTrack) => ({
  video: videoTrack === undefined ? undefined : { id: videoTrack, height: 1080, bitrateBps: 5000000 },
  audio: audioTrack === undefined ? undefined : { id: audioTrack },
});

test("a reported stream is probed with its frame rate for both decoding types", async () => {
  const api = answering();
  const element = {};
  reportCapabilityProbe(element, new CapabilitySession(api), "v1080", video());
  await settled();
  assert.deepEqual(api.calls.map(({ type, video: asked }) => [type, asked]), [
    ["media-source", {
      contentType: "video/mp4; codecs=\"avc1.640028\"", width: 1920, height: 1080, bitrate: 5000000, framerate: 120,
    }],
    ["file", {
      contentType: "video/mp4; codecs=\"avc1.640028\"", width: 1920, height: 1080, bitrate: 5000000, framerate: 120,
    }],
  ]);
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), [{
    type: "video",
    contentType: "video/mp4; codecs=\"avc1.640028\"",
    supported: true,
    smooth: true,
    powerEfficient: false,
  }]);
  assert.deepEqual(capabilityProbesFor(element, "webcodecs", selected("v1080")), [{
    type: "video",
    contentType: "video/mp4; codecs=\"avc1.640028\"",
    supported: true,
    smooth: false,
    powerEfficient: true,
  }]);
});

test("a session probes each distinct stream once across tracks, loads and outputs", async () => {
  const api = answering();
  const session = new CapabilitySession(api);
  const first = {};
  const second = {};
  reportCapabilityProbe(first, session, "a", video());
  reportCapabilityProbe(first, session, "a", video());
  reportCapabilityProbe(first, session, "b", video());
  reportCapabilityProbe(second, session, "a", video());
  await settled();
  assert.equal(api.calls.length, 2);
  clearCapabilityProbes(first);
  reportCapabilityProbe(first, session, "a", video());
  await settled();
  assert.equal(api.calls.length, 2);
  assert.equal(capabilityProbesFor(first, "mse", selected("a")).length, 1);
  reportCapabilityProbe(first, session, "c", video({ frameRate: 60 }));
  await settled();
  assert.equal(api.calls.length, 4);
  assert.equal(api.calls[2].video.framerate, 60);
  assert.equal(session.cacheSize, 2);
  reportCapabilityProbe(first, new CapabilitySession(api), "a", video());
  await settled();
  assert.equal(api.calls.length, 4);
  reportCapabilityProbe(second, new CapabilitySession(api), "d", video());
  await settled();
  assert.equal(api.calls.length, 6);
});

test("only the selected video track and the enabled audio track have answers", async () => {
  const element = {};
  const session = new CapabilitySession(answering());
  reportCapabilityProbe(element, session, "v1080", video());
  reportCapabilityProbe(element, session, "v720", video({ height: 720, width: 1280, bitrate: 2500000 }));
  reportCapabilityProbe(element, session, "en", audio());
  reportCapabilityProbe(element, session, "es", audio({ codec: "opus", mimeType: "audio/mp4; codecs=\"opus\"" }));
  await settled();
  assert.deepEqual(
    capabilityProbesFor(element, "mse", selected("v1080", "es")).map(({ type, contentType }) => [type, contentType]),
    [["video", "video/mp4; codecs=\"avc1.640028\""], ["audio", "audio/mp4; codecs=\"opus\""]],
  );
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("missing", "missing")), []);
  assert.deepEqual(capabilityProbesFor(element, "mse", selected(undefined, undefined)), []);
  assert.deepEqual(capabilityProbesFor(element, "mse"), []);
  assert.deepEqual(capabilityProbesFor(element, null, selected("v1080", "en")), []);
  assert.deepEqual(capabilityProbesFor(element, "unsupported", selected("v1080", "en")), []);
  assert.deepEqual(capabilityProbesFor(null, "mse", selected("v1080", "en")), []);
  assert.deepEqual(capabilityProbesFor({}, "mse", selected("v1080", "en")), []);
});

test("audio muxed into the selected video track answers for a presentation without audio tracks", async () => {
  const element = {};
  const session = new CapabilitySession(answering());
  reportCapabilityProbe(element, session, "muxed", video());
  reportCapabilityProbe(element, session, "muxed", audio());
  reportCapabilityProbe(element, session, "en", audio({ codec: "opus", mimeType: "audio/mp4; codecs=\"opus\"" }));
  await settled();
  assert.deepEqual(
    capabilityProbesFor(element, "mse", selected("muxed")).map(({ type, contentType }) => [type, contentType]),
    [["video", "video/mp4; codecs=\"avc1.640028\""], ["audio", "audio/mp4; codecs=\"mp4a.40.2\""]],
  );
  assert.deepEqual(
    capabilityProbesFor(element, "mse", selected("muxed", "en")).map(({ contentType }) => contentType),
    ["video/mp4; codecs=\"avc1.640028\"", "audio/mp4; codecs=\"opus\""],
  );
});

test("the latest description of a reused track identifier replaces the earlier one", async () => {
  const element = {};
  const api = answering();
  const session = new CapabilitySession(api);
  const firstPeriod = video();
  const secondPeriod = video({ codec: "avc1.64001f", mimeType: "video/mp4; codecs=\"avc1.64001f\"", frameRate: 60 });
  const contentTypes = () => capabilityProbesFor(element, "mse", selected("0", "1")).map(({ contentType }) => contentType);
  reportCapabilityProbe(element, session, "0", firstPeriod);
  reportCapabilityProbe(element, session, "1", audio());
  await settled();
  reportCapabilityProbe(element, session, "0", secondPeriod);
  reportCapabilityProbe(element, session, "1", audio({ codec: "opus", mimeType: "audio/mp4; codecs=\"opus\"" }));
  await settled();
  assert.deepEqual(contentTypes(), ["video/mp4; codecs=\"avc1.64001f\"", "audio/mp4; codecs=\"opus\""]);
  const calls = api.calls.length;
  reportCapabilityProbe(element, session, "0", firstPeriod);
  reportCapabilityProbe(element, session, "1", audio());
  await settled();
  assert.deepEqual(contentTypes(), ["video/mp4; codecs=\"avc1.640028\"", "audio/mp4; codecs=\"mp4a.40.2\""]);
  assert.equal(api.calls.length, calls);
});

test("an answer for a replaced description does not come back", async () => {
  const element = {};
  let release = () => {};
  const held = new Promise((resolve) => {
    release = resolve;
  });
  let changes = 0;
  const stop = observeCapabilityProbes(element, () => {
    changes += 1;
  });
  reportCapabilityProbe(element, { Probe: () => held }, "0", video());
  await settled();
  reportCapabilityProbe(element, { Probe: () => new Promise(() => {}) }, "0", video({ frameRate: 60 }));
  release({ decodingInfo: { mse: { supported: true, smooth: true, powerEfficient: true }, file: null } });
  await settled();
  assert.equal(changes, 0);
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("0")), []);
  stop();
});

test("a browser without decodingInfo has no answers", async () => {
  const element = {};
  const session = new CapabilitySession({
    MediaSource: { isTypeSupported: () => true },
    VideoDecoder: { isConfigSupported: async () => ({ supported: true }) },
    navigator: {},
  });
  reportCapabilityProbe(element, session, "v1080", video());
  await settled();
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), []);
  assert.deepEqual(capabilityProbesFor(element, "webcodecs", selected("v1080")), []);
  const result = await session.Probe(video());
  assert.deepEqual(result.decodingInfo, { mse: null, file: null });
  assert.equal(result.mse.supported, true);
  assert.equal(result.webcodecs.supported, true);
});

test("a probe that rejects, throws or answers nothing leaves no answer and no unhandled rejection", async () => {
  for (const decodingInfo of [
    async () => {
      throw new TypeError("invalid configuration");
    },
    () => {
      throw new TypeError("invalid configuration");
    },
    async () => undefined,
  ]) {
    const element = {};
    reportCapabilityProbe(element, new CapabilitySession(browser(decodingInfo)), "v1080", video());
    await settled();
    assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), []);
    assert.deepEqual(capabilityProbesFor(element, "webcodecs", selected("v1080")), []);
  }
  const element = {};
  reportCapabilityProbe(element, {
    Probe: () => {
      throw new Error("session failed");
    },
  }, "v1080", video());
  reportCapabilityProbe(element, { Probe: async () => undefined }, "v720", video({ height: 720 }));
  await settled();
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), []);
  assert.deepEqual(capabilityProbesFor(element, "mse", { video: { id: "v720" } }), []);
});

test("a slow probe returns at once and answers when it resolves", async () => {
  let release = null;
  const api = browser(() => new Promise((resolve) => {
    release = () => resolve({ supported: true, smooth: true, powerEfficient: true });
  }));
  const element = {};
  reportCapabilityProbe(element, new CapabilitySession(api), "v1080", video());
  await settled();
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), []);
  assert.equal(api.calls.length, 1);
  release();
  await settled();
  release();
  await settled();
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), [{
    type: "video",
    contentType: "video/mp4; codecs=\"avc1.640028\"",
    supported: true,
    smooth: true,
    powerEfficient: true,
  }]);
});

test("an answer that arrives after its load was cleared does not come back", async () => {
  let release = null;
  const api = browser(() => new Promise((resolve) => {
    release = () => resolve({ supported: true, smooth: true, powerEfficient: true });
  }));
  const element = {};
  reportCapabilityProbe(element, new CapabilitySession(api), "v1080", video());
  await settled();
  clearCapabilityProbes(element);
  release();
  await settled();
  release();
  await settled();
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080")), []);
  clearCapabilityProbes(null);
});

test("the WebCodecs path answers only when the browser supports the file type it was asked about", async () => {
  const element = {};
  const session = new CapabilitySession(browser(async ({ type }) => ({
    supported: type === "media-source",
    smooth: true,
    powerEfficient: true,
  })));
  reportCapabilityProbe(element, session, "v1080", video());
  await settled();
  assert.equal(capabilityProbesFor(element, "mse", selected("v1080")).length, 1);
  assert.deepEqual(capabilityProbesFor(element, "webcodecs", selected("v1080")), []);
});

test("observers hear each answered probe of the current load and nothing after they stop", async () => {
  const element = {};
  const session = new CapabilitySession(answering());
  let heard = 0;
  const stop = observeCapabilityProbes(element, () => {
    heard += 1;
  });
  reportCapabilityProbe(element, session, "v1080", video());
  reportCapabilityProbe(element, session, "en", audio());
  assert.equal(heard, 0);
  await settled();
  assert.equal(heard, 2);
  reportCapabilityProbe(element, session, "v1080", video());
  await settled();
  assert.equal(heard, 2);
  reportCapabilityProbe(element, session, "v720", video({ height: 720 }));
  clearCapabilityProbes(element);
  await settled();
  assert.equal(heard, 2);
  reportCapabilityProbe(element, new CapabilitySession({ navigator: {} }), "v480", video({ height: 480 }));
  reportCapabilityProbe(element, new CapabilitySession(browser(async () => {
    throw new TypeError("invalid configuration");
  })), "v360", video({ height: 360 }));
  await settled();
  assert.equal(heard, 2);
  stop();
  reportCapabilityProbe(element, session, "v240", video({ height: 240 }));
  await settled();
  assert.equal(heard, 2);
  assert.equal(capabilityProbesFor(element, "mse", { video: { id: "v240" } }).length, 1);
  observeCapabilityProbes(null, () => {
    heard += 1;
  })();
});

test("a report without an element or a track identifier is ignored", async () => {
  const api = answering();
  const session = new CapabilitySession(api);
  reportCapabilityProbe(null, session, "v1080", video());
  reportCapabilityProbe({}, session, "", video());
  reportCapabilityProbe({}, session, 7, video());
  await settled();
  assert.equal(api.calls.length, 0);
});

test("the media output probes what the port describes for the element of its output", async () => {
  const api = answering();
  const element = new EventTarget();
  const outputs = createMediaOutputs({}, api);
  outputs.offer({ element, mediaSource: "auto", preferredOutputPath: 0 });
  const id = outputs.claim();
  outputs.probe(id, "v1080", true, "video/mp4; codecs=\"avc1.640028\"", "avc1.640028", 1920, 1080, 5000000, 120, 0, 0);
  outputs.probe(id, "v1080", true, "video/mp4; codecs=\"avc1.640028\"", "avc1.640028", 1920, 1080, 5000000, 120, 0, 0);
  outputs.probe(id, "en", false, "audio/mp4; codecs=\"mp4a.40.2\"", "mp4a.40.2", 0, 0, 128000, 0, 2, 44100);
  outputs.probe(id, "und", false, "audio/mp4; codecs=\"opus\"", "opus", 0, 0, 0, 0, 0, 0);
  await settled();
  assert.deepEqual(api.calls.filter(({ type }) => type === "media-source").map((call) => call.video ?? call.audio), [
    { contentType: "video/mp4; codecs=\"avc1.640028\"", width: 1920, height: 1080, bitrate: 5000000, framerate: 120 },
    { contentType: "audio/mp4; codecs=\"mp4a.40.2\"", channels: 2, bitrate: 128000, samplerate: 44100 },
    { contentType: "audio/mp4; codecs=\"opus\"", channels: "2", bitrate: undefined, samplerate: 48000 },
  ]);
  assert.deepEqual(capabilityProbesFor(element, "mse", selected("v1080", "en")).map(({ type }) => type), ["video", "audio"]);
  assert.throws(() => outputs.probe(id + 1, "v1080", true, "video/mp4", "", 0, 0, 0, 30, 0, 0), /Unknown media output/);
  const other = createMediaOutputs({}, api);
  other.offer({ element: new EventTarget(), mediaSource: "auto", preferredOutputPath: 0 });
  other.probe(other.claim(), "v1080", true, "video/mp4; codecs=\"avc1.640028\"", "avc1.640028", 1920, 1080, 5000000, 120, 0, 0);
  await settled();
  assert.equal(api.calls.filter(({ video: asked }) => asked !== undefined).length, 4);
});
