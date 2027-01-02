import assert from "node:assert/strict";
import { test } from "node:test";

import { colourAt, placeOf, readCode } from "../public/demo/fields.mjs";

test("the colour line runs from white through the rainbow to black", () => {
  assert.deepEqual([0, 100, 150, 300, 800].map(colourAt), ["#ffffff", "#ff0000", "#ff8000", "#00ff00", "#000000"]);
});

test("a colour on the line keeps its place and any other takes the nearest one", () => {
  for (const place of [0, 150, 440, 560, 800]) assert.equal(colourAt(placeOf(colourAt(place))), colourAt(place));
  assert.equal(placeOf("#329dff"), 438);
});

test("a colour code is read with or without its sign", () => {
  assert.equal(readCode(" 329DFF "), "#329dff");
  assert.equal(readCode("#329dff"), "#329dff");
  assert.equal(readCode("#F0a"), "#ff00aa");
  for (const typed of ["", "#32", "#329d", "#329dfg", "red"]) assert.equal(readCode(typed), null);
});
