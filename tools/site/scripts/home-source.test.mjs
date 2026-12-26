import assert from "node:assert/strict";
import test from "node:test";
import { homeSource, requiresManagedMediaSource } from "../public/demo/home-source.mjs";

const base = "https://lux.cat/demo/home.mjs";

class MediaSource {}
class ManagedMediaSource {}

test("browsers with Media Source Extensions keep the WebCodecs clip", () => {
  assert.deepEqual(homeSource(base, { MediaSource, ManagedMediaSource }), {
    url: "https://lux.cat/demo/media/vp8-vorbis.webm",
    outputPath: "webcodecs",
  });
  assert.equal(homeSource(base, { MediaSource }).outputPath, "webcodecs");
});

test("browsers with only ManagedMediaSource get fragmented MP4 over HLS", () => {
  assert.equal(requiresManagedMediaSource({ ManagedMediaSource }), true);
  assert.deepEqual(homeSource(base, { ManagedMediaSource }), {
    url: "https://lux.cat/demo/media/av-markers/index.m3u8",
    outputPath: null,
  });
});

test("browsers with neither keep the WebCodecs clip", () => {
  assert.equal(requiresManagedMediaSource({}), false);
  assert.equal(homeSource(base, {}).outputPath, "webcodecs");
});
