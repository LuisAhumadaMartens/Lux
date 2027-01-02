import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import test from "node:test";
import { repositoryRoot } from "../demo/build.mjs";
import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "../public/demo/home-source.mjs";

const { disabled, hidden, showing } = captionMode;
const tracks = (...modes) => ["en", "es", "ca"].map((language, index) => ({ language, mode: modes[index] }));
const modes = (list) => list.map(({ mode }) => mode);

test("the homepage plays a film that the demo also offers", () => {
  const presets = JSON.parse(readFileSync(join(repositoryRoot, "tools/site/demo/presets.json"), "utf8"));
  assert.ok(presets.some(({ url }) => url === homeFilm));
});

test("every website language has a subtitle file with the same cue times", () => {
  assert.deepEqual(homeSubtitles.map(({ language }) => language), ["en", "es", "ca"]);
  const times = homeSubtitles.map(({ file }) => {
    const text = readFileSync(join(repositoryRoot, "tools/site/public/films", file), "utf8");
    assert.match(text, /^WEBVTT\n/);
    return text.match(/^.+ --> .+$/gm);
  });
  assert.ok(times[0].length > 0);
  assert.deepEqual(times[1], times[0]);
  assert.deepEqual(times[2], times[0]);
});

test("visible subtitles follow the page language", () => {
  const list = tracks(showing, disabled, disabled);
  assert.equal(followLanguage(list, "es-CL"), true);
  assert.deepEqual(modes(list), [disabled, showing, disabled]);
});

test("subtitles that are off stay off", () => {
  const list = tracks(disabled, hidden, disabled);
  assert.equal(followLanguage(list, "ca"), false);
  assert.deepEqual(modes(list), [disabled, hidden, disabled]);
});

test("a language without subtitles keeps the visible track", () => {
  const list = tracks(showing, disabled, disabled);
  assert.equal(followLanguage(list, "fr"), false);
  assert.deepEqual(modes(list), [showing, disabled, disabled]);
});

test("a screen without HDR gets the SDR version of the film", () => {
  const chosen = (matches) => {
    const calls = [];
    matchScreen({ setSetting: (...call) => calls.push(call) }, { matches });
    return calls;
  };
  assert.deepEqual(chosen(false), [["video.preferred_range", "sdr"]]);
  assert.deepEqual(chosen(true), [["video.preferred_range", "auto"]]);
});
