import assert from "node:assert/strict";
import { mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";

import { boundedText, browserVersion, maxEvidenceText, plainValue, pngFromBase64, writeEvidence } from "./browser-evidence.mjs";

const png = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0]);

test("a screenshot must be base64 text that decodes to a PNG image", () => {
  assert.deepEqual(pngFromBase64(png.toString("base64")), png);
  for (const refused of ["", "not base64!", "<html>", Buffer.from("GIF89a-not-png").toString("base64"), 42, null]) {
    assert.throws(() => pngFromBase64(refused), /screenshot/, String(refused));
  }
});

test("page source is cut to a bounded size and must be text", () => {
  assert.equal(boundedText("<html></html>"), "<html></html>");
  assert.equal(boundedText("x".repeat(maxEvidenceText + 10)).length, maxEvidenceText);
  assert.throws(() => boundedText({ html: true }), TypeError);
});

test("a browser version is kept only when it looks like one", () => {
  assert.equal(browserVersion("26.1 (21622.2.11)"), "26.1 (21622.2.11)");
  for (const refused of ["../../etc", "a\nb", "", "x".repeat(65), null, 26]) {
    assert.equal(browserVersion(refused), null, String(refused));
  }
});

test("page state is reduced to bounded plain JSON values", () => {
  const deep = { a: { b: { c: { d: { e: { f: { g: 1 } } } } } } };
  assert.deepEqual(plainValue({ n: 1, s: "x", t: true, z: null, list: [1, "y"], u: undefined, f: () => 1, inf: Infinity }), {
    n: 1, s: "x", t: true, z: null, list: [1, "y"], u: null, f: null, inf: null,
  });
  assert.equal(plainValue("x".repeat(5000)).length, 2000);
  assert.equal(plainValue(Array.from({ length: 900 }, (_, index) => index)).length, 500);
  assert.equal(plainValue(deep).a.b.c.d.e.f, null);
});

test("evidence is written only under fixed names in the chosen directory", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    const directory = join(root, "nested", "traces");
    await writeEvidence(directory, "safari-clip.mp4", "json", "{}\n");
    await writeEvidence(directory, "safari-clip.mp4", "png", png);
    assert.deepEqual(readdirSync(directory).sort(), ["safari-clip.mp4.json", "safari-clip.mp4.png"]);
    assert.equal(readFileSync(join(directory, "safari-clip.mp4.json"), "utf8"), "{}\n");
    for (const [stem, extension] of [["../escape", "json"], ["a/b", "json"], ["", "json"], ["ok", "sh"], ["ok", "../x"]]) {
      await assert.rejects(writeEvidence(directory, stem, extension, "x"), /evidence file name/, `${stem}.${extension}`);
    }
    assert.deepEqual(readdirSync(root), ["nested"]);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});
