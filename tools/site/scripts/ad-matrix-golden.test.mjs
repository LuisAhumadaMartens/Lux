import assert from "node:assert/strict";
import { test } from "node:test";

import {
  describeEvent, eventSequence, goldenResponse, goldenTags, requestTally,
} from "./ad-matrix-golden.mjs";
import goldens from "./ad-matrix-golden.json" with { type: "json" };

const media = Object.freeze({ media: "http://media/ad.mp4", shortAd: "http://media/short.mp4", adType: "video/mp4" });

const ad = (type, extra = {}) => ({
  type, detail: { breakId: "ima-break-1", adId: "preroll", podPosition: 0, podSize: 1, ...extra },
});

test("every golden tag has a response and a recorded sequence", () => {
  assert.deepEqual(Object.keys(goldens).sort(), goldenTags.map(({ id }) => id).sort());
  for (const { id, ends } of goldenTags) {
    assert.match(goldenResponse(id, media), /<VAST|<vmap:VMAP/, id);
    assert.ok(goldens[id].events.some((line) => line.startsWith(ends)), id);
    assert.equal(goldens[id].requests["/ad"], 1, id);
  }
  assert.throws(() => goldenResponse("missing", media), RangeError);
});

test("the recorded requests hold every tracking beacon once", () => {
  for (const [id, { requests }] of Object.entries(goldens)) {
    assert.deepEqual(Object.values(requests).filter((times) => times !== 1), [], id);
  }
});

test("an event is described by its type, break, ad and position in the pod", () => {
  assert.equal(describeEvent(ad("adquartile", { quartile: 2 })), "adquartile ima-break-1 preroll 0/1 quartile=2");
  assert.equal(describeEvent(ad("adskippablestatechange", { skippable: true })),
    "adskippablestatechange ima-break-1 preroll 0/1 skippable=true");
  assert.equal(describeEvent({ type: "adbreakend", detail: { breakId: "ima-break-2" } }), "adbreakend ima-break-2");
  assert.equal(describeEvent({ type: "aderror" }), "aderror");
});

test("a sequence starts with the cue points and drops an immediate repeat", () => {
  assert.deepEqual(eventSequence({ cuePoints: [-1, 0, 3], events: [ad("adstart"), ad("adstart"), ad("adcomplete")] }), [
    "adsloaded cues=-1,0,3", "adstart ima-break-1 preroll 0/1", "adcomplete ima-break-1 preroll 0/1",
  ]);
});

test("quartiles before a skip depend on when the viewer presses, so a skipped tag leaves them out", () => {
  const events = [ad("adstart"), ad("adquartile", { quartile: 1 }), ad("adskip")];
  assert.equal(eventSequence({ cuePoints: [], events }).length, 3);
  assert.deepEqual(eventSequence({ cuePoints: [], events, skips: true }),
    ["adstart ima-break-1 preroll 0/1", "adskip ima-break-1 preroll 0/1"]);
});

test("a tally counts each path and orders the paths", () => {
  assert.deepEqual(Object.entries(requestTally(["/b", "/a", "/b"])), [["/a", 1], ["/b", 2]]);
});
