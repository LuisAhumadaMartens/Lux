import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { test } from "node:test";
import { pathToFileURL } from "node:url";

import { latinRanges, subsetFont, unicodeRange } from "./subset-font.mjs";
import { encodeWoff2 } from "./woff2.mjs";

const { chromium } = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");

const font = readFileSync(new URL("../public/fonts/open-sans/OpenSans.ttf", import.meta.url));
const original = Buffer.from(font);
const subset = subsetFont(font, latinRanges);
const before = encodeWoff2(original);
const after = encodeWoff2(subset);

function table(font, tag) {
  for (let i = 12; i < 12 + 16 * font.readUInt16BE(4); i += 16) {
    if (font.toString("latin1", i, i + 4) !== tag) continue;
    const start = font.readUInt32BE(i + 8);
    return font.subarray(start, start + font.readUInt32BE(i + 12));
  }
  assert.fail(`Missing ${tag}`);
}

function glyph(font, character) {
  const code = character.codePointAt(0);
  const cmap = table(font, "cmap");
  const data = cmap.subarray(cmap.readUInt32BE(8));
  assert.equal(data.readUInt16BE(0), 4);
  const size = data.readUInt16BE(6);
  for (let i = 14; i < 14 + size; i += 2) {
    if (data.readUInt16BE(i) < code) continue;
    const first = data.readUInt16BE(i + size + 2);
    if (first > code) return 0;
    const delta = data.readInt16BE(i + 2 * size + 2);
    const at = i + 3 * size + 2;
    const offset = data.readUInt16BE(at);
    if (!offset) return (code + delta) & 0xffff;
    const id = data.readUInt16BE(at + offset + 2 * (code - first));
    return id && ((id + delta) & 0xffff);
  }
  return 0;
}

test("formats CSS ranges and single code points", () => {
  assert.equal(unicodeRange([[0, 0x24f], [0xfeff, 0xfeff]]), "U+0000-024F, U+FEFF");
});

test("preserves the input, glyph numbering and sfnt checksum", () => {
  assert.deepEqual(font, original);
  assert.deepEqual(subsetFont(font, latinRanges), subset);
  assert.deepEqual(table(subset, "maxp"), table(font, "maxp"));
  assert.equal(glyph(subset, "Ç"), glyph(font, "Ç"));
  let sum = 0;
  for (let i = 0; i < subset.length; i += 4) sum += subset.readUInt32BE(i);
  assert.equal(sum >>> 0, 0xb1b0afba);
});

test("removes Cyrillic Ж from cmap, glyf and gvar", () => {
  const id = glyph(original, "Ж");
  assert.ok(id);
  assert.equal(glyph(subset, "Ж"), 0);
  for (const data of [original, subset]) {
    const loca = table(data, "loca");
    const gvar = table(data, "gvar");
    assert.equal(loca.readUInt16BE(id * 2) === loca.readUInt16BE(id * 2 + 2), data === subset);
    assert.equal(gvar.readUInt32BE(20 + id * 4) === gvar.readUInt32BE(24 + id * 4), data === subset);
  }
});

test("uses less than 60% of the original WOFF2 size", (t) => {
  t.diagnostic(`WOFF2 ${before.length} → ${after.length} bytes`);
  assert.ok(after.length < before.length * 0.6);
});

test("Chromium renders identical widths and pixels at each weight and numeral style", async (t) => {
  const browser = await chromium.launch();
  t.after(() => browser.close());
  const page = await browser.newPage({ viewport: { width: 1600, height: 360 }, offline: true });
  const urls = [before, after].map((data) => `data:font/woff2;base64,${data.toString("base64")}`);
  await page.evaluate(async (urls) => {
    for (const [i, url] of urls.entries()) {
      const family = i ? "Subset" : "Original";
      for (const numeric of ["normal", "tabular-nums"]) {
        const face = new FontFace(family + numeric, `url(${url})`, {
          weight: "300 800",
          featureSettings: numeric === "normal" ? "normal" : '"tnum" 1',
        });
        document.fonts.add(await face.load());
      }
    }
  }, urls);

  async function render(family) {
    const measurements = await page.evaluate((family) => {
      const text = "Reproductor de vídeo de código abierto ¿Qué? l·l Ça €5 → “fi” 0123456789";
      document.body.replaceChildren();
      const results = [];
      for (const weight of [400, 600, 700]) {
        for (const numeric of ["normal", "tabular-nums"]) {
          const row = document.createElement("div");
          row.style.font = `${weight} 36px/56px ${family}normal`;
          row.style.fontVariantNumeric = numeric;
          row.textContent = text;
          document.body.append(row);
          const canvas = document.createElement("canvas");
          canvas.width = 1580;
          canvas.height = 56;
          const context = canvas.getContext("2d");
          context.font = `${weight} 36px ${family}${numeric}`;
          context.fillText(text, 5, 41);
          results.push([context.measureText(text).width, canvas.toDataURL()]);
        }
      }
      return results;
    }, family);
    return { measurements, pixels: await page.screenshot() };
  }

  const reference = await render("Original");
  const result = await render("Subset");
  assert.ok(reference.pixels.equals(result.pixels), "CSS rendering differs");
  for (const [i, [width, pixels]] of reference.measurements.entries()) {
    assert.equal(result.measurements[i][0], width);
    assert.ok(result.measurements[i][1] === pixels, `Canvas rendering differs in row ${i}`);
  }
});
