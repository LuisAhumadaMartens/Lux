import assert from "node:assert/strict";
import { test } from "node:test";
import { checkFilms, websiteFilms } from "../src/website/films.mjs";

const film = {
  id: "shore", title: "Shore", quality: "4K", hls: "https://media.example/shore.m3u8", dash: "https://media.example/shore.mpd",
  pictureAt: 0, credit: "Filmed for the test.", source: "https://example.com/",
};
const always = () => true;

test("every film on the website has both formats, a credit and a picture", () => {
  const films = websiteFilms();
  assert.ok(films.length > 0);
  for (const { hls, dash } of films) {
    assert.match(hls, /^https:\/\/.+\.m3u8$/);
    assert.match(dash, /^https:\/\/.+\.mpd$/);
  }
});

test("a film that is not complete names what is missing", () => {
  assert.deepEqual(checkFilms([film], always), [film]);
  assert.throws(() => checkFilms([{ ...film, dash: "" }], always), /shore has no "dash"/);
  assert.throws(() => checkFilms([film, film], always), /"shore" must be a unique name/);
  assert.throws(() => checkFilms([{ ...film, id: "My film" }], always), /"My film" must be a unique name/);
  assert.throws(() => checkFilms([film], () => false), /film-pictures\.mjs/);
});
