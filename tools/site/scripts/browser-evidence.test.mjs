import assert from "node:assert/strict";
import { mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";

import { browserVersion, maxEvidenceText, plainValue, pngFromBase64, trustedText, writeJsonEvidence, writePngEvidence } from "./browser-evidence.mjs";

const png = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0]);

test("a screenshot must be base64 text that decodes to a PNG image", () => {
  assert.deepEqual(pngFromBase64(png.toString("base64")), png);
  for (const refused of ["", "not base64!", "<html>", Buffer.from("GIF89a-not-png").toString("base64"), 42, null]) {
    assert.throws(() => pngFromBase64(refused), /screenshot/, String(refused));
  }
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

test("page text keeps only printable ASCII and everything else becomes a question mark", () => {
  assert.equal(trustedText("a\tb\nc <é\u0000>\u{1f600}"), "a\tb\nc <??>?");
  assert.deepEqual(plainValue({ "k\u00e9y": "v\u00e9" }), { "k?y": "v?" });
});

test("page strings can use a larger limit than the default", () => {
  assert.equal(plainValue({ text: "x".repeat(5000) }, 0, 4000).text.length, 4000);
  assert.equal(plainValue({ text: ["x".repeat(5000)] }).text[0].length, 2000);
});

test("evidence is written only under fixed names in the chosen directory", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    const directory = join(root, "nested", "traces");
    await writeJsonEvidence(directory, "safari-clip.mp4", { ok: true, extra: () => 1 });
    await writePngEvidence(directory, "safari-clip.mp4", png.toString("base64"));
    assert.deepEqual(readdirSync(directory).sort(), ["safari-clip.mp4.json", "safari-clip.mp4.png"]);
    assert.deepEqual(JSON.parse(readFileSync(join(directory, "safari-clip.mp4.json"), "utf8")), { ok: true, extra: null });
    assert.deepEqual(readFileSync(join(directory, "safari-clip.mp4.png")), png);
    for (const stem of ["../escape", "a/b", "", "a\\b", null]) {
      await assert.rejects(writeJsonEvidence(directory, stem, {}), /evidence file name/, String(stem));
      await assert.rejects(writePngEvidence(directory, stem, png.toString("base64")), /evidence file name/, String(stem));
    }
    assert.deepEqual(readdirSync(root), ["nested"]);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("page data is serialised by the writer and bounded in size", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    await writeJsonEvidence(root, "state", { html: "<script>alert(1)</script>", nested: { list: [1, 2] } });
    assert.deepEqual(JSON.parse(readFileSync(join(root, "state.json"), "utf8")), {
      html: "<script>alert(1)</script>", nested: { list: [1, 2] },
    });
    const wide = Object.fromEntries(Array.from({ length: 400 }, (_, index) => [`key${index}`, "y".repeat(maxEvidenceText / 100)]));
    await assert.rejects(writeJsonEvidence(root, "wide", wide, maxEvidenceText), /size limit/);
    await assert.rejects(writePngEvidence(root, "bad", Buffer.from("GIF89a").toString("base64")), /screenshot/);
    assert.deepEqual(readdirSync(root).sort(), ["state.json"]);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});
