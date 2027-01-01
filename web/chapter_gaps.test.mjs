import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";

import {
  adClearSpaces, chapterGaps, chapterGapWidth, chapterMask, chaptersDrawn, chapterTitleAt, labelChapter,
} from "./chapter_gaps.mjs";

const themesRoot = new URL("../themes/", import.meta.url);
const OFFICIAL = JSON.parse(readFileSync(new URL("index.json", themesRoot), "utf8")).themes
  .filter(({ path }) => !["classic", "edge", "inline"].includes(path));
const CHAPTERS = [
  { start_us: 0, end_us: 30e6, title: "Opening" },
  { start_us: 30e6, end_us: 60e6, title: "" },
  { start_us: 60e6, end_us: 100e6, title: "نهاية الفيلم" },
];
const LINE = { start: 0, end: 100e6, width: 1000 };

test("all seventeen official themes cut the seek line at chapters", () => {
  assert.equal(OFFICIAL.length, 17);
  for (const { path } of OFFICIAL) {
    const manifest = JSON.parse(readFileSync(new URL(`${path}/theme.json`, themesRoot), "utf8"));
    assert.equal(manifest.settings["ui.progress.segments"], "chapters", path);
  }
});

test("the gap is 3 px on a line up to 5 px high and 4 px on thicker lines", () => {
  assert.equal(chapterGapWidth(3), 3);
  assert.equal(chapterGapWidth(5), 3);
  assert.equal(chapterGapWidth(6), 4);
  assert.equal(chapterGapWidth(8), 4);
  assert.equal(chapterGapWidth(4, { tv: true }), 4.5);
});

test("each inner chapter boundary becomes one gap centred on it", () => {
  const gaps = chapterGaps(CHAPTERS, { ...LINE, gap: 4 });
  assert.deepEqual(gaps.map(({ start, end }) => [start, end]), [[298, 302], [598, 602]]);
});

test("the mask lets the picture through at each gap and keeps straight cut ends", () => {
  const gaps = chapterGaps(CHAPTERS, { ...LINE, gap: 3 });
  const mask = chapterMask(gaps, { width: 1000, gap: 3 });
  assert.equal(mask, "linear-gradient(to right, #000 0, "
    + "#000 calc(30% - 1.5px), transparent calc(30% - 1.5px), transparent calc(30% + 1.5px), #000 calc(30% + 1.5px), "
    + "#000 calc(60% - 1.5px), transparent calc(60% - 1.5px), transparent calc(60% + 1.5px), #000 calc(60% + 1.5px), "
    + "#000 100%)");
  const mirrored = chapterMask(gaps, { width: 1000, gap: 3, rtl: true });
  assert.ok(mirrored.indexOf("calc(40% - 1.5px)") < mirrored.indexOf("calc(70% - 1.5px)"));
  assert.equal(chapterMask([], { width: 1000, gap: 3 }), null);
});

test("a cut closer than 16 px to an ad mark's clear space is left out and returns after that ad", () => {
  const marker = { style: "highlight", start_us: 31e6, duration_us: 15e6, played: false };
  const dots = { ...LINE, position: 0, dots: true, edge: false, awakeHeight: 8 };
  const clear = adClearSpaces([marker], dots);
  assert.equal(clear.length, 1);
  assert.ok(Math.abs(clear[0].start - (310 - 4.5 - 2.5)) < 1e-9);
  assert.deepEqual(chapterGaps(CHAPTERS, { ...LINE, gap: 4, clear }).map(({ time }) => time), [60e6]);
  assert.deepEqual(adClearSpaces([marker], { ...dots, position: 32e6 }), []);
  assert.deepEqual(adClearSpaces([{ ...marker, played: true }], dots), []);
  const after = adClearSpaces([{ ...marker, start_us: 28e6 }], dots);
  assert.deepEqual(chapterGaps(CHAPTERS, { ...LINE, gap: 4, clear: after }).map(({ time }) => time), [60e6]);
  const far = adClearSpaces([{ ...marker, start_us: 35e6 }], dots);
  assert.deepEqual(chapterGaps(CHAPTERS, { ...LINE, gap: 4, clear: far }).map(({ time }) => time), [30e6, 60e6]);
  const block = adClearSpaces([{ ...marker, start_us: 20e6, duration_us: 9e6 }], { ...dots, dots: false });
  assert.deepEqual(block, [{ start: 200, end: 290 }]);
  assert.deepEqual(chapterGaps(CHAPTERS, { ...LINE, gap: 4, clear: block }).map(({ time }) => time), [60e6]);
});

test("no chapters on live, in ads, under 240 px or without the chapters setting", () => {
  const base = { segments: "chapters", live: false, ad: false, width: 640 };
  assert.equal(chaptersDrawn(base), true);
  assert.equal(chaptersDrawn({ ...base, live: true }), false);
  assert.equal(chaptersDrawn({ ...base, ad: true }), false);
  assert.equal(chaptersDrawn({ ...base, width: 239 }), false);
  assert.equal(chaptersDrawn({ ...base, width: 240 }), true);
  assert.equal(chaptersDrawn({ ...base, segments: "none" }), false);
});

test("content without chapters draws the line as before", () => {
  assert.deepEqual(chapterGaps([], { ...LINE, gap: 4 }), []);
  assert.deepEqual(chapterGaps([{ start_us: 0, end_us: 100e6, title: "All" }], { ...LINE, gap: 4 }), []);
});

test("the preview names the chapter in bold, and a chapter without a title shows no name", () => {
  assert.equal(chapterTitleAt(CHAPTERS, 10e6), "Opening");
  assert.equal(chapterTitleAt(CHAPTERS, 45e6), "");
  assert.equal(chapterTitleAt(CHAPTERS, 70e6), "نهاية الفيلم");
  assert.equal(chapterTitleAt(CHAPTERS, 200e6), "");
  const made = [];
  const document = {
    createElement: (tag) => {
      const node = {
        tag,
        attributes: new Map(),
        style: { values: new Map(), setProperty(name, value) { this.values.set(name, value); } },
        setAttribute(name, value) { this.attributes.set(name, value); },
      };
      made.push(node);
      return node;
    },
  };
  let prepended = null;
  const preview = { querySelector: () => null, prepend: (node) => { prepended = node; } };
  labelChapter(preview, "A very long chapter title that goes on well past the width of the preview", document);
  assert.equal(prepended.tag, "b");
  assert.equal(prepended.attributes.get("class"), "scrub-chapter");
  assert.equal(prepended.attributes.get("dir"), "auto");
  assert.equal(prepended.style.values.get("--chapter-title-width"), "148px");
  prepended = null;
  labelChapter(preview, "", document);
  assert.equal(prepended, null);
});
