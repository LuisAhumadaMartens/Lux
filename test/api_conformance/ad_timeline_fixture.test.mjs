import assert from "node:assert/strict";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

import { loadAdTimelineFixtures, parseAdTimelineFixture } from "./ad_timeline_fixture.mjs";

const directory = join(dirname(fileURLToPath(import.meta.url)), "ad_timelines");

test("every shared fixture parses and is named after its file", () => {
  const fixtures = loadAdTimelineFixtures(directory);
  assert.ok(fixtures.length > 0);
  for (const fixture of fixtures) {
    assert.equal(`${fixture.name}.timeline`, fixture.file);
    assert.match(fixture.provenance, /^ADR-0048 /);
  }
});

test("a fixture keeps every key", () => {
  const fixture = parseAdTimelineFixture([
    "scenario: sample",
    "provenance: written for this test",
    "model: server-guided",
    "break: one content_start=4 duration=6 resume_offset=0",
    "break: two content_start=9 duration=3",
    "expect_break: one start=4 end=10 content_start=4 content_resume=4",
    "expect_seek: to=8 current=7 content=7"
  ].join("\n"));
  assert.equal(fixture.model, "server-guided");
  assert.deepEqual(fixture.breaks, [
    { id: "one", content_start: 4, duration: 6, resume_offset: 0 },
    { id: "two", content_start: 9, duration: 3 }
  ]);
  assert.deepEqual(fixture.expectedBreaks, [
    { id: "one", start: 4, end: 10, contentStart: 4, contentResume: 4 }
  ]);
  assert.deepEqual(fixture.expectedSeeks, [{ to: 8, currentTime: 7, contentTime: 7 }]);
});

test("a malformed fixture is refused", () => {
  const broken = [
    "scenario: a\nprovenance: b\nmodel: stitched\n",
    "scenario: a\nprovenance: b\nmodel: stitched\nbreak: x start=1\n" +
      "expect_break: x start=1 end=2 content_start=1 content_resume=1\n",
    "scenario: a\nprovenance: b\nbreak: x start=1 duration=1\n",
    "scenario: a\nprovenance: b\nmodel: stitched\nbreak: x start=1 duration=1 content_start=1\n",
    "scenario: a\nprovenance: b\nmodel: stitched\nbreak: x start=one duration=1\n",
    "scenario: a\nprovenance: b\nmodel: stitched\nbreak: x start=1 start=2 duration=1\n",
    "scenario: a\nprovenance: b\nmodel: replaced\n",
    "scenario: a\nprovenance: b\nmodel: stitched\nmodel: stitched\n",
    "scenario: a\nprovenance: b\nmodel: client-side\nbreak: x content_start=1\n" +
      "expect_break: x start=1 end=1 content_start=1 content_resume=1\nexpect_seek: to=1 current=1\n",
    "scenario: a\nprovenance: b\nmodel: client-side\nunknown: 1\n",
    "scenario: a\nprovenance: b\nmodel: client-side\nno colon\n"
  ];
  for (const text of broken) {
    assert.throws(() => parseAdTimelineFixture(text), Error, text);
  }
});

test("a live stitched fixture takes the stitched break fields", () => {
  const fixture = parseAdTimelineFixture([
    "scenario: live",
    "provenance: written for this test",
    "model: stitched-live",
    "break: one start=20 duration=10",
    "expect_break: one start=20 end=30 content_start=20 content_resume=30"
  ].join("\n"));
  assert.equal(fixture.model, "stitched-live");
  assert.deepEqual(fixture.breaks, [{ id: "one", start: 20, duration: 10 }]);
  assert.throws(() => parseAdTimelineFixture([
    "scenario: live",
    "provenance: written for this test",
    "model: stitched-live",
    "break: one content_start=20 duration=10",
    "expect_break: one start=20 end=30 content_start=20 content_resume=30"
  ].join("\n")), Error);
});
