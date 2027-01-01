import assert from "node:assert/strict";
import test from "node:test";

import {
  adMarkAt, captionClearance, hidesCaptionsWhileDragging, placeSeekPreview, SEEK_PREVIEW, SEEK_PREVIEW_STYLE,
  seekPreviewBottom, seekPreviewLeft, writeSeekPreview,
} from "./seek_preview.mjs";

function fakeNode() {
  const properties = new Map();
  return {
    properties,
    children: [],
    style: { setProperty: (name, value) => properties.set(name, value) },
  };
}

function fakeDocument() {
  const make = (tag) => {
    const node = {
      tagName: tag, className: "", textContent: "", attributes: new Map(), children: [],
      setAttribute(name, value) { this.attributes.set(name, value); if (name === "class") this.className = value; },
      replaceChildren(...children) { this.children = children; },
    };
    return node;
  };
  return {
    createElement: make,
    createTextNode: (text) => ({ text }),
  };
}

test("the numbers are the approved design's", () => {
  assert.equal(SEEK_PREVIEW.textPx, 12);
  assert.equal(SEEK_PREVIEW.nameWeight, 650);
  assert.equal(SEEK_PREVIEW.nameWidthPx, 148);
  assert.equal(SEEK_PREVIEW.nameGapPx, 1);
  assert.equal(SEEK_PREVIEW.abovePx, 14);
  assert.equal(SEEK_PREVIEW.endClearancePx, 60);
  assert.equal(SEEK_PREVIEW.fadeMs, 120);
  assert.equal(SEEK_PREVIEW.captionGapPx, 6);
  assert.equal(SEEK_PREVIEW.fingerCaptionWidthPx, 480);
  assert.equal(SEEK_PREVIEW.ink, "#fff");
  assert.equal(SEEK_PREVIEW.shadow, "0 1px 3px #000");
  assert.equal(SEEK_PREVIEW.adInk, "#ffc83d");
  assert.deepEqual({ ...SEEK_PREVIEW.image }, { widthPx: 120, aspect: 16 / 9, radiusPx: 10, borderPx: 1.5, gapPx: 5 });
});

test("the label has no box, takes no presses and uses tabular figures", () => {
  const rule = SEEK_PREVIEW_STYLE.slice(0, SEEK_PREVIEW_STYLE.indexOf("}"));
  assert.doesNotMatch(rule, /background|padding|border/);
  assert.match(rule, /pointer-events: none/);
  assert.match(rule, /font-variant-numeric: tabular-nums/);
  assert.match(rule, /transform: translateX\(-50%\)/);
  assert.match(rule, /text-shadow: var\(--seek-preview-shadow\)/);
});

test("the centre follows the pointer and stays 60 px from either end", () => {
  assert.equal(seekPreviewLeft(0.5, { width: 600 }), 300);
  assert.equal(seekPreviewLeft(0, { width: 600 }), 60);
  assert.equal(seekPreviewLeft(1, { width: 600 }), 540);
  assert.equal(seekPreviewLeft(0.05, { width: 600 }), 60);
  assert.equal(seekPreviewLeft(0.95, { width: 600 }), 540);
  assert.equal(seekPreviewLeft(0.25, { width: 600, rtl: true }), 450);
  assert.equal(seekPreviewLeft(1, { width: 600, rtl: true }), 60);
  assert.equal(seekPreviewLeft(0.1, { width: 100 }), 50);
  assert.equal(seekPreviewLeft(0, { width: 1200, tv: true }), 90);
  assert.equal(seekPreviewLeft(0, { width: 600, finger: true }), 80);
  assert.equal(seekPreviewLeft(1, { width: 600, finger: true }), 520);
});

test("the lower edge is 14 px above the line", () => {
  assert.equal(seekPreviewBottom({ seekbarBottom: 500, lineTop: 480 }), 34);
  assert.equal(seekPreviewBottom({ seekbarBottom: 500, lineTop: 480, tv: true }), 41);
  assert.equal(seekPreviewBottom({ seekbarBottom: 500, lineTop: 480, finger: true }), 54);
  assert.equal(seekPreviewBottom({ seekbarBottom: 500, lineTop: 496, edge: true }), 54);
  assert.equal(seekPreviewBottom({ seekbarBottom: 500, lineTop: 496, edge: true, finger: true }), 61);
});

test("an ad mark not yet passed shows Ad beside the time", () => {
  const line = { start: 0, end: 100e6, width: 1000 };
  const mark = { start_us: 40e6, duration_us: 10e6, played: false };
  assert.equal(adMarkAt([mark], { ...line, position: 45e6, playhead: 0 }), true);
  assert.equal(adMarkAt([mark], { ...line, position: 39.6e6, playhead: 0 }), true);
  assert.equal(adMarkAt([mark], { ...line, position: 30e6, playhead: 0 }), false);
  assert.equal(adMarkAt([{ ...mark, played: true }], { ...line, position: 45e6, playhead: 0 }), false);
  assert.equal(adMarkAt([mark], { ...line, position: 45e6, playhead: 60e6 }), false);
  const point = { start_us: 40e6, duration_us: 0, played: false };
  assert.equal(adMarkAt([point], { ...line, position: 40.4e6, playhead: 0 }), true);
  assert.equal(adMarkAt([point], { ...line, position: 41e6, playhead: 0 }), false);
});

test("captions keep 5 px away and hide under 480 px while a finger drags", () => {
  assert.deepEqual(captionClearance({ left: 100, top: 200, width: 40, height: 16 }),
    { left: 94, top: 194, width: 52, height: 28 });
  assert.equal(captionClearance(null), null);
  assert.equal(hidesCaptionsWhileDragging({ finger: true, width: 479 }), true);
  assert.equal(hidesCaptionsWhileDragging({ finger: true, width: 480 }), false);
  assert.equal(hidesCaptionsWhileDragging({ finger: false, width: 320 }), false);
});

test("the label is placed with the design's sizes and fades in 0.12 s, at once with reduced motion", () => {
  const node = fakeNode();
  placeSeekPreview(node, { left: 120, bottom: 34 });
  assert.equal(node.properties.get("--seek-preview-left"), "120px");
  assert.equal(node.properties.get("--seek-preview-bottom"), "34px");
  assert.equal(node.properties.get("--seek-preview-text"), "12px");
  assert.equal(node.properties.get("--seek-preview-name-gap"), "1px");
  assert.equal(node.properties.get("--seek-preview-name-weight"), "650");
  assert.equal(node.properties.get("--seek-preview-ink"), "#fff");
  assert.equal(node.properties.get("--seek-preview-shadow"), "0 1px 3px #000");
  assert.equal(node.properties.get("--seek-preview-ad-ink"), "#ffc83d");
  assert.equal(node.properties.get("--seek-preview-fade"), "120ms");
  placeSeekPreview(node, { left: 120, bottom: 34, reducedMotion: true, tv: true });
  assert.equal(node.properties.get("--seek-preview-fade"), "0s");
  assert.equal(node.properties.get("--seek-preview-text"), "18px");
});

test("the time line holds the time and, over an ad, a bold Ad", () => {
  const document = fakeDocument();
  const clock = document.createElement("span");
  const node = { querySelector: () => clock };
  writeSeekPreview(node, { time: "1:05" }, document);
  assert.deepEqual(clock.children, [{ text: "1:05" }]);
  writeSeekPreview(node, { time: "1:05", ad: "Ad" }, document);
  assert.equal(clock.children[0].text, "1:05 ");
  assert.equal(clock.children[1].className, "scrub-ad");
  assert.equal(clock.children[1].textContent, "Ad");
});
