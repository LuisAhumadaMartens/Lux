import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import { contrastRatio, editableTokens, editHints, parseEdit, propertyName, readEdits, writeEdits } from "../playground/theme.mjs";

function tokenDocument(name) {
  return JSON.parse(readFileSync(new URL(`../../../themes/classic/tokens/${name}.tokens.json`, import.meta.url), "utf8"));
}

const catalog = editableTokens(tokenDocument("semantic"), tokenDocument("components"));
const tokens = new Map(catalog.map((token) => [token.name, token]));

test("the editor uses the shipped taxonomy, inherited types and resting token names", () => {
  assert.deepEqual(tokens.get("typography.font_family.ui"), {
    name: "typography.font_family.ui",
    group: "Semantic",
    type: "fontFamily",
    description: "Platform-neutral system UI font family.",
  });
  assert.equal(tokens.get("typography.font_size.body").type, "dimension");
  assert.equal(tokens.get("player.button.background").group, "Component");
  assert.equal(tokens.get("player.button.background.hover").type, "color");
  assert.deepEqual(new Set(catalog.map((token) => token.type)), new Set(Object.keys(editHints)));
  assert.equal(tokens.size, catalog.length);
  assert.ok(catalog.every((token) => !token.name.includes("$root")));
  assert.equal(propertyName("player.ad_band.background"), "--lux-player-ad_band-background");
  assert.equal(propertyName("player.ad.band.background"), "--lux-player-ad-band-background");
});

test("motion and elevation edits validate CSS literals and round-trip", () => {
  const parse = (name, input) => parseEdit(tokens.get(name), input);
  assert.equal(parse("motion.duration.short", ".15S"), "0.15s");
  assert.equal(parse("motion.duration.short", "-1ms"), null);
  assert.equal(parse("motion.easing.standard", "CUBIC-BEZIER(0,-.6,1,1.5)"), "cubic-bezier(0, -0.6, 1, 1.5)");
  assert.equal(parse("motion.easing.standard", "cubic-bezier(1.1, 0, 0, 1)"), null);
  assert.equal(parse("motion.easing.standard", "cubic-bezier(0, 0, 1)"), null);
  assert.equal(parse("elevation.raised", "none"), "none");
  assert.equal(parse("elevation.raised", "0px 2px -6px 0px #000000"), null);
  assert.equal(parse("elevation.raised", "0px 2px 6px 0px rgba(300 0 0 / 2)"), null);
  assert.equal(parse("elevation.raised", "0px 2px 6px 0px rgb(300 0 0 / 2)"), null);
  const shadows = "0px 2px 6px 0px #00000080, inset -1px 0px 2px -1px rgb(15% 20% 50% / 0.5)";
  assert.equal(parse("elevation.raised", shadows), shadows);
  const edits = new Map([
    ["elevation.raised", shadows],
    ["motion.duration.short", "150ms"],
    ["motion.easing.standard", "cubic-bezier(0, 0, 1, 1)"],
  ]);
  assert.deepEqual(readEdits(writeEdits(edits), catalog), edits);
});

test("text edits accept typed CSS literals and reject unintended declarations", () => {
  const parse = (name, input) => parseEdit(tokens.get(name), input);
  assert.equal(parse("player.captions.text", " #AABBCCDD "), "#aabbccdd");
  assert.equal(parse("player.captions.text", "red"), null);
  assert.equal(parse("typography.font_size.body", "01.5REM"), "1.5rem");
  assert.equal(parse("typography.font_size.body", "15px !important"), null);
  assert.equal(parse("typography.font_size.body", "1e999px"), null);
  assert.equal(parse("typography.font_family.ui", "Avenir Next, SANS-SERIF"), '"Avenir Next", sans-serif');
  assert.equal(parse("typography.font_family.ui", "url(https://example.test/font)"), null);
  assert.equal(parse("typography.font_family.ui", "Arial, "), null);
  assert.equal(parse("typography.font_family.ui", Array(150).fill("A").join(",")), null);
  assert.equal(parse("typography.font_weight.bold", "1000"), "1000");
  assert.equal(parse("typography.font_weight.bold", "1001"), null);
  assert.equal(parse("typography.line_height.body", "+1.5"), "1.5");
  assert.equal(parse("typography.line_height.body", "0xFF"), null);
});

test("colour edits accept OKLCH and canonicalise it", () => {
  const parse = (input) => parseEdit(tokens.get("player.captions.text"), input);
  assert.equal(parse("oklch(66.2% 0.187 249.8)"), "oklch(66.2% 0.187 249.8)");
  assert.equal(parse(" OKLCH( 0.7016  0.3225  328.363 ) "), "oklch(70.16% 0.3225 328.363)");
  assert.equal(parse("oklch(70% 0.15 250deg / 50%)"), "oklch(70% 0.15 250 / 0.5)");
  assert.equal(parse("oklch(70% 0.15 -110 / 1)"), "oklch(70% 0.15 250)");
  assert.equal(parse("oklch(70% 0.15 359.9999999)"), "oklch(70% 0.15 0)");
  assert.equal(parse("oklch(100% 0 0)"), "oklch(100% 0 0)");
  assert.equal(parse("oklch(100% 0.25 30)"), "oklch(100% 0 0)");
  assert.equal(parse("oklch(1 0.25 30)"), "oklch(100% 0 0)");
  assert.equal(parse("oklch(0 0.25 30 / 50%)"), "oklch(0% 0 0 / 0.5)");
  assert.equal(parse("oklch(0.000049% 0.1 20)"), "oklch(0.000049% 0.1 20)");
  for (const input of [
    "oklch(101% 0.1 20)", "oklch(1.2 0.1 20)", "oklch(70% -0.1 20)", "oklch(70% 0.1 20 / 1.5)",
    "oklch(70% 0.1)", "oklch(70% 0.1 20 30)", "oklch(70% 10% 20)", "oklch(none 0.1 20)",
    "oklch(70% 0.1 20); color: red", "oklab(70% 0.1 0.1)",
  ]) {
    assert.equal(parse(input), null, input);
  }
  assert.equal(parse(parse("oklch(0.5 0.1 20 / 25%)")), "oklch(50% 0.1 20 / 0.25)");
  const shadow = "0px 2px 6px 0px oklch(0% 0 0 / 0.5), inset 0px 1px 2px 0px #00000080";
  assert.equal(parseEdit(tokens.get("elevation.raised"), shadow), shadow);
  assert.equal(parseEdit(tokens.get("elevation.raised"), "0px 2px 6px 0px oklch(2 0 0)"), null);
  assert.match(editHints.color, /^oklch\(/);
});

test("share fragments round-trip canonical overrides and ignore invalid or unknown inputs", () => {
  const edits = new Map([
    ["typography.font_size.body", "1.5rem"],
    ["typography.font_family.ui", '"Avenir Next", sans-serif'],
    ["player.captions.text", "#aabbccdd"],
    ["player.captions.window", "oklch(20% 0.04 260 / 0.8)"],
  ]);
  const hash = writeEdits(edits);
  assert.match(hash, /^#player\.captions\.text=%23aabbccdd&/);
  assert.deepEqual(readEdits(hash, catalog), edits);
  assert.deepEqual(readEdits("#unknown=1&player.captions.text=hello&typography.font_size.body=16px", catalog),
    new Map([["typography.font_size.body", "16px"]]));
  assert.equal(writeEdits(new Map()), "");
  assert.deepEqual(readEdits("", catalog), new Map());
});

test("the preview contrast ratio agrees with the shared colour vectors in sRGB", () => {
  const vectors = JSON.parse(
    readFileSync(new URL("../../design/fixtures/colour-vectors.json", import.meta.url), "utf8"));
  assert.ok(vectors.contrast.length >= 4);
  for (const { name, srgb_preview: preview, ratios, tolerance } of vectors.contrast) {
    const ratio = contrastRatio([...preview.foreground, 1], [...preview.background, 1]);
    assert.ok(Math.abs(ratio - ratios.srgb) <= tolerance, `${name}: ${ratio} against ${ratios.srgb}`);
  }
});

test("a translucent foreground is composited over its background before the ratio is taken", () => {
  assert.ok(Math.abs(contrastRatio([1, 1, 1, 0], [0, 0, 0]) - 1) < 1e-12);
  assert.ok(Math.abs(contrastRatio([1, 1, 1, 1], [0, 0, 0]) - 21) < 1e-9);
});
