import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";

import {
  IMA_DAI_SDK_URL, LuxImaDaiError, LuxImaDaiStream, createStreamRequest, loadImaDaiSdk,
} from "./lux_ima_dai.mjs";

const here = dirname(fileURLToPath(import.meta.url));

const Type = {
  LOADED: "loaded",
  ERROR: "error",
  CUEPOINTS_CHANGED: "cuepointsChanged",
  AD_BREAK_STARTED: "adBreakStarted",
  AD_BREAK_ENDED: "adBreakEnded",
};

function createApi() {
  const api = {
    managers: [],
    StreamEvent: { Type },
    LiveStreamRequest: class { kind = "live"; },
    VODStreamRequest: class { kind = "vod"; },
    PodStreamRequest: class { kind = "pod-live"; },
    PodVodStreamRequest: class { kind = "pod-vod"; },
    UiSettings: class {
      locale = "";
      setLocale(locale) { this.locale = locale; }
    },
    StreamManager: class {
      constructor(video, adUi, uiSettings) {
        this.video = video;
        this.adUi = adUi;
        this.uiSettings = uiSettings;
        this.listeners = [];
        this.requests = [];
        this.metadata = [];
        this.resets = 0;
        this.cues = [];
        api.managers.push(this);
      }
      addEventListener(types, listener) { this.listeners.push({ types, listener }); }
      removeEventListener(types, listener) {
        this.listeners = this.listeners.filter((entry) => entry.listener !== listener);
      }
      requestStream(request) { this.requests.push(request); }
      processMetadata(type, data, timestamp) { this.metadata.push({ type, data, timestamp }); }
      reset() { this.resets += 1; }
      contentTimeForStreamTime(time) {
        let content = time;
        for (const cue of this.cues) {
          if (time >= cue.end) {
            content -= cue.end - cue.start;
          } else if (time > cue.start) {
            content -= time - cue.start;
          }
        }
        return content;
      }
      streamTimeForContentTime(time) {
        let stream = time;
        for (const cue of this.cues) {
          if (cue.start <= stream) {
            stream += cue.end - cue.start;
          }
        }
        return stream;
      }
      previousCuePointForStreamTime(time) {
        const previous = this.cues.filter((cue) => cue.start <= time);
        return previous.length ? { ...previous.at(-1) } : null;
      }
      emit(type, data = {}) {
        if (type === Type.CUEPOINTS_CHANGED) {
          this.cues = [...data.cuepoints].sort((a, b) => a.start - b.start);
        }
        for (const { types, listener } of this.listeners) {
          if (types.includes(type)) {
            listener({ type, getStreamData: () => data });
          }
        }
      }
    },
  };
  return api;
}

function createStream(options = {}) {
  const api = createApi();
  const seeks = [];
  const stream = new LuxImaDaiStream({
    api,
    videoElement: { currentTime: 0 },
    adUiElement: { id: "ad-ui" },
    seek: (time) => seeks.push(time),
    ...options,
  });
  return { api, stream, seeks, manager: api.managers[0] };
}

const cuepoints = [
  { start: 0, end: 15, played: false },
  { start: 115, end: 145, played: false },
  { start: 245, end: 275, played: false },
];

test("builds each IMA request class with its required fields", () => {
  const api = createApi();
  const live = createStreamRequest(api, { kind: "live", assetKey: "c-rArva4ShKVIAkNfy6HUQ", format: "hls" });
  assert.equal(live.kind, "live");
  assert.equal(live.assetKey, "c-rArva4ShKVIAkNfy6HUQ");
  assert.equal(live.format, "hls");
  const vod = createStreamRequest(api, { kind: "vod", contentSourceId: "2548831", videoId: "tears-of-steel" });
  assert.equal(vod.kind, "vod");
  assert.equal(vod.videoId, "tears-of-steel");
  assert.equal(createStreamRequest(api, { kind: "pod-live", networkCode: "1", customAssetKey: "a" }).kind, "pod-live");
  assert.equal(createStreamRequest(api, { kind: "pod-vod", networkCode: "1" }).kind, "pod-vod");
  assert.throws(() => createStreamRequest(api, { kind: "vod", contentSourceId: "1" }), /needs videoId/);
  assert.throws(() => createStreamRequest(api, { kind: "client" }), LuxImaDaiError);
});

test("passes the media element, ad UI element and locale to the StreamManager", () => {
  const { manager } = createStream({ locale: "es" });
  assert.equal(manager.adUi.id, "ad-ui");
  assert.equal(manager.uiSettings.locale, "es");
  const plain = createStream();
  assert.equal(plain.manager.uiSettings, undefined);
});

test("resolves the stream URL from the LOADED event", async () => {
  const { stream, manager } = createStream();
  const loaded = stream.requestStream({ kind: "live", assetKey: "key" });
  assert.equal(manager.requests.length, 1);
  manager.emit(Type.LOADED, { url: "https://dai.example/master.m3u8", streamId: "s1" });
  assert.deepEqual(await loaded, { url: "https://dai.example/master.m3u8", streamId: "s1" });
});

test("rejects the request and reports an error event on ERROR", async () => {
  const { stream, manager } = createStream();
  const errors = [];
  stream.addEventListener("error", (event) => errors.push(event.error));
  const loaded = stream.requestStream({ kind: "live", assetKey: "key" });
  manager.emit(Type.ERROR, { errorMessage: "Stream not found" });
  await assert.rejects(loaded, (error) => error instanceof LuxImaDaiError && error.stage === "stream");
  assert.equal(errors.length, 1);
});

test("a newer request rejects the pending one", async () => {
  const { stream } = createStream();
  const first = stream.requestStream({ kind: "live", assetKey: "a" });
  stream.requestStream({ kind: "live", assetKey: "b" }).catch(() => {});
  await assert.rejects(first, /newer stream request/);
});

test("forwards ID3 metadata with its stream timestamp", () => {
  const { stream, manager } = createStream();
  const data = new Uint8Array([0x49, 0x44, 0x33]);
  stream.processTimedMetadata({ scheme: "id3", data, pts: 12.5 });
  stream.processTimedMetadata({ scheme: "urn:scte:scte35:2013:bin", data, pts: 13 });
  stream.processMetadata("ID3", data, 14);
  assert.deepEqual(manager.metadata, [
    { type: "ID3", data, timestamp: 12.5 },
    { type: "ID3", data, timestamp: 14 },
  ]);
});

test("forwards the player's ID3 metadata and ignores emsg events", () => {
  const { stream, manager } = createStream({ videoElement: { currentTime: 7.5 } });
  const payload = new Uint8Array([0x49, 0x44, 0x33]);
  const base = { schemeIdUri: "", value: "", id: 0, duration: Number.NaN, payload };
  stream.processTimedMetadata({ ...base, kind: "id3", startTime: 12.5 });
  stream.processTimedMetadata({ ...base, kind: "id3", startTime: Number.NaN });
  stream.processTimedMetadata({ ...base, kind: "emsg", schemeIdUri: "urn:example:ads", startTime: 13 });
  assert.deepEqual(manager.metadata, [
    { type: "ID3", data: payload, timestamp: 12.5 },
    { type: "ID3", data: payload, timestamp: 7.5 },
  ]);
});

test("attaches to a player's timed metadata and detaches on destroy", () => {
  const { stream, manager } = createStream();
  const calls = [];
  const player = { disposed: false, setTimedMetadataListener(listener) { calls.push(listener); } };
  const other = { disposed: false, setTimedMetadataListener(listener) { calls.push(listener); } };
  stream.attachTimedMetadata(player);
  assert.equal(typeof calls[0], "function");
  const payload = new Uint8Array([1]);
  calls[0]({ kind: "id3", schemeIdUri: "", value: "", id: 0, startTime: 3, duration: Number.NaN, payload });
  assert.deepEqual(manager.metadata, [{ type: "ID3", data: payload, timestamp: 3 }]);
  stream.attachTimedMetadata(other);
  assert.equal(calls[1], null);
  assert.equal(typeof calls[2], "function");
  other.disposed = true;
  stream.destroy();
  assert.equal(calls.length, 3);
  assert.throws(() => stream.attachTimedMetadata(player), LuxImaDaiError);
  const { stream: second } = createStream();
  assert.throws(() => second.attachTimedMetadata({}), TypeError);
  second.attachTimedMetadata(player);
  second.detachTimedMetadata();
  second.detachTimedMetadata();
  assert.equal(calls.at(-1), null);
  assert.equal(calls.length, 5);
});

test("keeps sorted cue points and content-time markers from CUEPOINTS_CHANGED", () => {
  const { stream, manager } = createStream();
  let changes = 0;
  stream.addEventListener("cuepointschange", () => { changes += 1; });
  manager.emit(Type.CUEPOINTS_CHANGED, { cuepoints: [cuepoints[2], cuepoints[0], cuepoints[1]] });
  assert.equal(changes, 1);
  assert.deepEqual(stream.cuePoints.map((cue) => cue.start), [0, 115, 245]);
  assert.deepEqual(stream.cueMarkers, [0, 100, 200]);
  assert.equal(stream.contentTimeForStreamTime(300), 225);
  assert.equal(stream.streamTimeForContentTime(225), 300);
  assert.deepEqual(stream.previousCuePointForStreamTime(200), cuepoints[1]);
});

test("snaps back to the last unplayed break and resumes at the target", () => {
  const { stream, manager, seeks } = createStream();
  manager.emit(Type.CUEPOINTS_CHANGED, { cuepoints });
  const plan = stream.seek(20, 300);
  assert.deepEqual(plan, { seekTo: 245, breaks: [cuepoints[2]], resumeAt: 300 });
  manager.emit(Type.AD_BREAK_STARTED);
  assert.equal(stream.adBreakActive, true);
  manager.emit(Type.AD_BREAK_ENDED);
  assert.deepEqual(seeks, [245, 300]);
});

test("a target inside a break resumes after the break", () => {
  const { stream, manager } = createStream();
  manager.emit(Type.CUEPOINTS_CHANGED, { cuepoints });
  assert.deepEqual(stream.planSeek(20, 120), { seekTo: 115, breaks: [cuepoints[1]], resumeAt: 145 });
});

test("does not replay watched breaks or snap back on backward seeks", () => {
  const { stream, manager } = createStream();
  manager.emit(Type.CUEPOINTS_CHANGED, {
    cuepoints: [cuepoints[0], cuepoints[1], { ...cuepoints[2], played: true }],
  });
  assert.deepEqual(stream.planSeek(20, 300), { seekTo: 300, breaks: [] });
  assert.deepEqual(stream.planSeek(300, 20), { seekTo: 20, breaks: [] });
});

test("the all policy plays every crossed break before resuming", () => {
  const { stream, manager, seeks } = createStream({ playSkippedBreaks: "all" });
  manager.emit(Type.CUEPOINTS_CHANGED, { cuepoints });
  const plan = stream.seek(20, 300);
  assert.deepEqual(plan.breaks.map((cue) => cue.start), [115, 245]);
  manager.emit(Type.AD_BREAK_ENDED);
  manager.emit(Type.AD_BREAK_ENDED);
  assert.deepEqual(seeks, [115, 245, 300]);
});

test("the none policy and seeks during a break go straight to the target", () => {
  const none = createStream({ playSkippedBreaks: "none" });
  none.manager.emit(Type.CUEPOINTS_CHANGED, { cuepoints });
  assert.deepEqual(none.stream.planSeek(20, 300), { seekTo: 300, breaks: [] });
  const active = createStream();
  active.manager.emit(Type.CUEPOINTS_CHANGED, { cuepoints });
  active.manager.emit(Type.AD_BREAK_STARTED);
  assert.deepEqual(active.stream.planSeek(20, 300), { seekTo: 300, breaks: [] });
  assert.throws(() => createStream({ playSkippedBreaks: "first" }), /skipped-break policy/);
});

test("destroy resets the StreamManager and removes its listeners", async () => {
  const { stream, manager } = createStream();
  const pending = stream.requestStream({ kind: "live", assetKey: "key" });
  stream.destroy();
  stream.destroy();
  assert.equal(manager.resets, 1);
  assert.equal(manager.listeners.length, 0);
  await assert.rejects(pending, /destroyed/);
  await assert.rejects(stream.requestStream({ kind: "live", assetKey: "key" }), /destroyed/);
});

function fakeDocument() {
  const scripts = [];
  return {
    scripts,
    head: { append: (script) => scripts.push(script) },
    createElement: () => ({ remove() { this.removed = true; } }),
  };
}

test("loads the SDK once from Google's URL and resolves the DAI namespace", async () => {
  const doc = fakeDocument();
  const scope = { setTimeout, clearTimeout };
  const first = loadImaDaiSdk({ document: doc, scope });
  const second = loadImaDaiSdk({ document: doc, scope });
  assert.equal(first, second);
  assert.equal(doc.scripts.length, 1);
  assert.equal(doc.scripts[0].src, IMA_DAI_SDK_URL);
  const api = createApi();
  scope.google = { ima: { dai: { api } } };
  doc.scripts[0].onload();
  assert.equal(await first, api);
  assert.equal(await loadImaDaiSdk({ document: doc, scope }), api);
});

test("a blocked SDK becomes a load error and a later call retries", async () => {
  const doc = fakeDocument();
  const scope = { setTimeout, clearTimeout };
  const failed = loadImaDaiSdk({ document: doc, scope });
  doc.scripts[0].onerror();
  await assert.rejects(failed, (error) => error.stage === "load");
  assert.equal(doc.scripts[0].removed, true);
  await assert.rejects(loadImaDaiSdk({ document: doc, scope, timeoutMs: 1 }), /did not load/);
  assert.equal(doc.scripts.length, 2);
});

test("an SDK that never loads times out", async () => {
  const doc = fakeDocument();
  await assert.rejects(
    loadImaDaiSdk({ document: doc, scope: { setTimeout, clearTimeout }, timeoutMs: 5 }),
    /did not load within 5 ms/,
  );
});

test("importing lux or its UI neither includes nor loads IMA", () => {
  const visited = new Set();
  const pending = ["lux.mjs", "lux_player_element.mjs"];
  while (pending.length) {
    const file = pending.pop();
    if (visited.has(file)) {
      continue;
    }
    visited.add(file);
    const source = readFileSync(join(here, file), "utf8");
    assert.doesNotMatch(source, /imasdk\.googleapis\.com|lux_ima_dai|google\.ima/, file);
    for (const match of source.matchAll(/(?:from|import\()\s*["']\.\/([^"']+\.mjs)["']/g)) {
      pending.push(match[1]);
    }
  }
  assert.ok(visited.size > 2);
  assert.ok(!visited.has("lux_ima_dai.mjs"));
});
