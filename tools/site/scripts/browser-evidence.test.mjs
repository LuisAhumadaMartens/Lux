import assert from "node:assert/strict";
import { mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";

import { browserVersion, evidence, pngFromBase64, trustedText, writeJsonEvidence, writePngEvidence } from "./browser-evidence.mjs";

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

const schema = evidence.record({
  ok: evidence.boolean,
  count: evidence.number,
  browser: evidence.version,
  commit: evidence.hexadecimal,
  run: evidence.digits,
  status: evidence.oneOf(["passed", "failed"]),
  fixed: evidence.constant(1),
  items: evidence.list(evidence.record({ id: evidence.number })),
});

test("a record is rebuilt from the schema and takes nothing else from the page", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    await writeJsonEvidence(root, "state", {
      ok: true,
      count: 3,
      browser: "26.1 (21622.2.11)",
      commit: "0123abcdef",
      run: "0042",
      status: "passed",
      fixed: "<script>alert(1)</script>",
      items: [{ id: 1, html: "<b>x</b>" }, { id: "2" }, null],
      html: "<script>alert(1)</script>",
    }, schema);
    assert.deepEqual(JSON.parse(readFileSync(join(root, "state.json"), "utf8")), {
      ok: true,
      count: 3,
      browser: "26.1.21622.2.11",
      commit: "0123abcdef",
      run: "42",
      status: "passed",
      fixed: 1,
      items: [{ id: 1 }, { id: null }, { id: null }],
    });
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("values outside the schema's vocabulary become null", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    await writeJsonEvidence(root, "state", {
      ok: "yes",
      count: Infinity,
      browser: "../../etc",
      commit: "XYZ\n",
      run: "1; rm -rf",
      status: "<img src=x>",
      items: "not a list",
    }, schema);
    assert.deepEqual(JSON.parse(readFileSync(join(root, "state.json"), "utf8")), {
      ok: null, count: null, browser: null, commit: null, run: null, status: null, fixed: 1, items: [],
    });
    await writeJsonEvidence(root, "bounded", { items: Array.from({ length: 900 }, (_, id) => ({ id })) }, schema);
    assert.equal(JSON.parse(readFileSync(join(root, "bounded.json"), "utf8")).items.length, 500);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("a schema that nests too deeply or uses an unknown rule is refused", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    let deep = evidence.number;
    let value = 1;
    for (let level = 0; level < 8; level += 1) {
      deep = evidence.list(deep);
      value = [value];
    }
    await assert.rejects(writeJsonEvidence(root, "deep", value, deep), /nested too deeply/);
    await assert.rejects(writeJsonEvidence(root, "odd", {}, { kind: "free-text" }), /unknown rule/);
    assert.deepEqual(readdirSync(root), []);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("page text keeps only printable ASCII and everything else becomes a question mark", () => {
  assert.equal(trustedText("a\tb\nc <é\u0000>\u{1f600}"), "a\tb\nc <??>?");
  assert.equal(trustedText("x".repeat(5000)).length, 2000);
  assert.equal(trustedText("x".repeat(5000), 4000).length, 4000);
});

test("evidence is written only under fixed names in the chosen directory", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    const directory = join(root, "nested", "traces");
    await writeJsonEvidence(directory, "safari-clip.mp4", { ok: true, extra: () => 1 }, evidence.record({ ok: evidence.boolean, extra: evidence.number }));
    await writePngEvidence(directory, "safari-clip.mp4", png.toString("base64"));
    assert.deepEqual(readdirSync(directory).sort(), ["safari-clip.mp4.json", "safari-clip.mp4.png"]);
    assert.deepEqual(JSON.parse(readFileSync(join(directory, "safari-clip.mp4.json"), "utf8")), { ok: true, extra: null });
    assert.deepEqual(readFileSync(join(directory, "safari-clip.mp4.png")), png);
    for (const stem of ["../escape", "a/b", "", "a\\b", null]) {
      await assert.rejects(writeJsonEvidence(directory, stem, {}, evidence.record({})), /evidence file name/, String(stem));
      await assert.rejects(writePngEvidence(directory, stem, png.toString("base64")), /evidence file name/, String(stem));
    }
    assert.deepEqual(readdirSync(root), ["nested"]);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("a record larger than the size limit is refused and the PNG writer checks its bytes", async () => {
  const root = mkdtempSync(join(tmpdir(), "lux-evidence-"));
  try {
    const list = evidence.list(evidence.list(evidence.list(evidence.number)));
    const nested = Array.from({ length: 500 }, () => Array.from({ length: 500 }, () => Array.from({ length: 10 }, () => 123456789)));
    await assert.rejects(writeJsonEvidence(root, "wide", nested, list), /size limit/);
    await assert.rejects(writePngEvidence(root, "bad", Buffer.from("GIF89a").toString("base64")), /screenshot/);
    assert.deepEqual(readdirSync(root), []);
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});
