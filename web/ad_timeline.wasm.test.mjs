import assert from "node:assert/strict";
import { pathToFileURL } from "node:url";

import { LuxPlayer } from "./lux.mjs";
import { loadAdTimelineFixtures } from "../test/api_conformance/ad_timeline_fixture.mjs";

const { default: createModule } = await import(pathToFileURL(process.argv[2]));
const module = await createModule();
const fixtures = loadAdTimelineFixtures(process.argv[3])
  .filter((fixture) => fixture.model !== "stitched-live");
assert.ok(fixtures.length > 0);

function setBreaks(player, fixture) {
  switch (fixture.model) {
    case "stitched":
      return player.setStitchedAdBreaks(fixture.breaks.map((adBreak) => ({
        id: adBreak.id, start: adBreak.start, duration: adBreak.duration
      })));
    case "server-guided":
      return player.setServerGuidedAdBreaks(fixture.breaks.map((adBreak) => ({
        id: adBreak.id,
        contentStart: adBreak.content_start,
        duration: adBreak.duration,
        ...(adBreak.resume_offset === undefined ? {} : { resumeOffset: adBreak.resume_offset })
      })));
    case "client-side":
      return player.setClientSideAdBreaks(fixture.breaks.map((adBreak) => ({
        id: adBreak.id, contentStart: adBreak.content_start
      })));
    default:
      throw new Error(`unknown model ${fixture.model}`);
  }
}

for (const fixture of fixtures) {
  const player = LuxPlayer.create(module);
  try {
    assert.equal(setBreaks(player, fixture), true, fixture.name);
    assert.deepEqual(
      player.adBreaks.map(({ id, start, end, contentStart, contentResume }) =>
        ({ id, start, end, contentStart, contentResume })),
      fixture.expectedBreaks,
      fixture.name);
  } finally {
    player.dispose();
  }
}
