import assert from "node:assert/strict";
import { cpSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { spawnSync } from "node:child_process";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";
import {
  ExportError, exportOverrides, serialiseTokens, toDtcgValue, unifiedDiff,
} from "../playground/export.mjs";
import { editableTokens, parseEdit, readEdits, writeEdits } from "../playground/theme.mjs";

const repository = fileURLToPath(new URL("../../../", import.meta.url));
const sources = Object.fromEntries(["primitives", "semantic", "components"].map((name) =>
  [name, readFileSync(join(repository, `themes/classic/tokens/${name}.tokens.json`), "utf8")]));
const catalog = editableTokens(JSON.parse(sources.semantic), JSON.parse(sources.components));
const tokens = new Map(catalog.map((token) => [token.name, token]));

function edits(inputs) {
  return new Map(Object.entries(inputs).map(([name, input]) => {
    const value = parseEdit(tokens.get(name), input);
    assert.notEqual(value, null, `${name} accepts ${input}`);
    return [name, value];
  }));
}

const validEdits = {
  "color.accent.played": "#ff8800",
  "player.seekbar.track": "oklch(32% 0.04 250)",
  "player.captions.window": "oklch(0 0 0 / 80%)",
  "typography.font_family.ui": "Avenir Next, sans-serif",
  "typography.font_weight.medium": "550",
  "typography.line_height.body": "1.4",
  "typography.font_size.body": "1.125rem",
  "radius.small": "6px",
  "motion.easing.standard": "cubic-bezier(0.1, 0, 0.2, 1)",
  "elevation.raised": "0px 4px 8px 0px oklch(0% 0 0 / 0.5), inset 0px 1px 2px 0px rgb(0 0 0 / 0.5)",
};

function git(directory, ...args) {
  return spawnSync("git", args, { cwd: directory, encoding: "utf8" });
}

function validate(root) {
  return spawnSync("python3", [join(repository, "tools/design/check_tokens.py"), "--root", root],
    { encoding: "utf8" });
}

function workspace(t, files) {
  const root = mkdtempSync(join(tmpdir(), "lux-token-export-"));
  t.after(() => rmSync(root, { recursive: true, force: true }));
  cpSync(join(repository, "themes/classic/tokens"), join(root, "themes/classic/tokens"), { recursive: true });
  cpSync(join(repository, "design/contract/contract.json"), join(root, "design/contract/contract.json"));
  cpSync(join(repository, "tools/design/classic.resolver.json"), join(root, "tools/design/classic.resolver.json"));
  for (const file of files ?? []) {
    writeFileSync(join(root, file.path), file.text);
  }
  return root;
}

test("the export layout reproduces the shipped semantic and component files byte for byte", () => {
  assert.equal(serialiseTokens(JSON.parse(sources.semantic)), sources.semantic);
  assert.equal(serialiseTokens(JSON.parse(sources.components)), sources.components);
});

test("an export without edits changes nothing", () => {
  const result = exportOverrides(sources, catalog, new Map());
  assert.equal(result.patch, "");
  assert.deepEqual(result.changes, []);
  assert.ok(result.files.every((file) => !file.changed));
});

test("semantic edits alias a new primitive and component edits add a semantic hop", () => {
  const result = exportOverrides(sources, catalog, edits({
    "color.accent.played": "#ff8800",
    "player.seekbar.track": "#223344",
  }));
  const [primitives, semantic, components] = result.files.map((file) => JSON.parse(file.text));
  assert.equal(semantic.color.accent.played.$value, "{playground.color.accent.played.value}");
  assert.equal(components.player.seekbar.track.$root.$value, "{playground.player.seekbar.track.alias}");
  assert.deepEqual(primitives.playground.color.accent.played.value.$value, {
    colorSpace: "srgb", components: [1, 0.533333, 0], hex: "#ff8800",
  });
  assert.equal(primitives.playground.player.seekbar.track.value.$type, "color");
  assert.equal(semantic.playground.player.seekbar.track.alias.$value, "{playground.player.seekbar.track.value}");
  assert.equal(semantic.playground.player.seekbar.track.alias.$extensions["com.lux"].tier, "semantic");
  assert.deepEqual(result.changes.map((change) => change.name), ["color.accent.played", "player.seekbar.track"]);
  assert.equal(result.changes[0].tier, "semantic");
  assert.equal(result.changes[1].tier, "component");
  assert.equal(result.files[0].path, "themes/classic/tokens/primitives.tokens.json");
  assert.ok(result.files.every((file) => file.changed));
});

test("root component tokens and their state tokens do not collide", () => {
  const result = exportOverrides(sources, catalog, edits({
    "player.button.background": "#101010",
    "player.button.background.hover": "#202020",
  }));
  const primitives = JSON.parse(result.files[0].text).playground.player.button.background;
  assert.equal(primitives.value.$value.hex, "#101010");
  assert.equal(primitives.hover.value.$value.hex, "#202020");
});

test("OKLCH preview, permalink and exported components agree at small magnitudes", () => {
  const name = "player.captions.text";
  for (const [input, expected] of [
    ["oklch(0.000049% 0.1 20)", { colorSpace: "oklch", components: [0.00000049, 0.1, 20] }],
    ["oklch(60% 0.00000009 10 / 0.99999999)",
      { colorSpace: "oklch", components: [0.6, 9e-8, 10], alpha: 0.99999999 }],
    ["oklch(50% 1 20)", { colorSpace: "oklch", components: [0.5, 1, 20] }],
  ]) {
    const preview = edits({ [name]: input });
    const restored = readEdits(writeEdits(preview), catalog);
    assert.deepEqual(restored, preview);
    const result = exportOverrides(sources, catalog, restored);
    assert.deepEqual(JSON.parse(result.files[0].text).playground.player.captions.text.value.$value, expected);
  }
  for (const input of ["oklch(50% 1e140 20)", "oklch(50% 1.000001 20)"]) {
    assert.equal(parseEdit(tokens.get(name), input), null);
    assert.throws(() => toDtcgValue("color", input), ExportError);
  }
});

test("every editable type converts to its DTCG value", () => {
  assert.deepEqual(toDtcgValue("color", "#11223380"), {
    colorSpace: "srgb", components: [0.066667, 0.133333, 0.2], alpha: 0.501961, hex: "#112233",
  });
  assert.deepEqual(toDtcgValue("color", "oklch(66.2% 0.187 249.8)"), {
    colorSpace: "oklch", components: [0.662, 0.187, 249.8],
  });
  assert.deepEqual(toDtcgValue("color", "oklch(70.16% 0.3225 328.363 / 0.5)"), {
    colorSpace: "oklch", components: [0.7016, 0.3225, 328.363], alpha: 0.5,
  });
  assert.deepEqual(toDtcgValue("dimension", "-1.5rem"), { value: -1.5, unit: "rem" });
  assert.deepEqual(toDtcgValue("duration", "0.12s"), { value: 0.12, unit: "s" });
  assert.deepEqual(toDtcgValue("cubicBezier", "cubic-bezier(0, -0.6, 1, 1.5)"), [0, -0.6, 1, 1.5]);
  assert.deepEqual(toDtcgValue("fontFamily", '"Avenir Next", sans-serif'), ["Avenir Next", "sans-serif"]);
  assert.equal(toDtcgValue("fontWeight", "650"), 650);
  assert.equal(toDtcgValue("number", "1.4"), 1.4);
  assert.deepEqual(toDtcgValue("shadow", "0px 1px 2px 0px oklch(0% 0 0 / 0.5)")[0].color, {
    colorSpace: "oklch", components: [0, 0, 0], alpha: 0.5,
  });
  assert.deepEqual(toDtcgValue("color", "oklch(100% 0.25 30)"), {
    colorSpace: "oklch", components: [1, 0, 0],
  });
  assert.deepEqual(toDtcgValue("shadow", "0px 1px 2px 0px oklch(0% 0.25 30 / 0.5)")[0].color, {
    colorSpace: "oklch", components: [0, 0, 0], alpha: 0.5,
  });
  assert.deepEqual(toDtcgValue("shadow", "inset 0px 1px 2px -1px rgb(1.5 0 255 / 25%)"), [{
    color: { colorSpace: "srgb", components: [0.005882, 0, 1], alpha: 0.25 },
    offsetX: { value: 0, unit: "px" },
    offsetY: { value: 1, unit: "px" },
    blur: { value: 2, unit: "px" },
    spread: { value: -1, unit: "px" },
    inset: true,
  }]);
  assert.throws(() => toDtcgValue("shadow", "none"), ExportError);
  assert.throws(() => toDtcgValue("colour", "#000000"), ExportError);
  assert.throws(() => toDtcgValue("color", "red"), ExportError);
});

test("the exporter rejects unknown tokens and unexpected source layouts", () => {
  assert.throws(() => exportOverrides(sources, catalog, new Map([["colour.unknown", "#000000"]])), ExportError);
  assert.throws(() => exportOverrides({ ...sources, semantic: sources.semantic.replace(/ {2}/, "   ") }, catalog,
    new Map()), ExportError);
  assert.throws(() => exportOverrides({ ...sources, primitives: `${sources.primitives}\n` }, catalog,
    edits({ "color.accent.played": "#ff8800" })), ExportError);
  assert.throws(() => exportOverrides(sources, catalog, new Map([["elevation.raised", "none"]])), ExportError);
});

test("the unified diff handles separate hunks, additions and removals", () => {
  const before = `${Array.from({ length: 30 }, (_, index) => `line ${index}`).join("\n")}\n`;
  const lines = before.trimEnd().split("\n");
  lines[2] = "changed 2";
  lines.splice(20, 1);
  lines.push("added");
  const after = `${lines.join("\n")}\n`;
  const patch = unifiedDiff("file.txt", before, after);
  assert.equal(patch.match(/^@@ /gm).length, 3);
  assert.equal(unifiedDiff("file.txt", before, before), "");
});

test("the patch applies to the shipped tokens and the exported files pass the token validator", (t) => {
  const result = exportOverrides(sources, catalog, edits(validEdits));
  const root = workspace(t);
  const patch = join(root, "export.patch");
  writeFileSync(patch, result.patch);
  assert.equal(git(root, "init", "-q").status, 0);
  const applied = git(root, "apply", "--check", patch);
  assert.equal(applied.status, 0, applied.stderr);
  assert.equal(git(root, "apply", patch).status, 0);
  for (const file of result.files) {
    assert.equal(readFileSync(join(root, file.path), "utf8"), file.text);
  }
  const verdict = validate(root);
  assert.equal(verdict.status, 0, verdict.stderr);
  assert.match(verdict.stdout, /validated \d+ primitive, \d+ semantic and \d+ component tokens/);
});

test("the token validator still rejects an exported theme that breaks a contrast rule", (t) => {
  const result = exportOverrides(sources, catalog, edits({ "color.text.primary": "#101010" }));
  const root = workspace(t, result.files);
  const verdict = validate(root);
  assert.notEqual(verdict.status, 0);
  assert.match(verdict.stderr, /contrast/i);
});

test("the validator checks an exported pair across gamuts even when the sRGB preview meets its minimum", (t) => {
  const result = exportOverrides(sources, catalog, edits({
    "color.control.foreground": "oklch(76% 0.27 220)",
    "color.control.background": "#484848",
  }));
  const verdict = validate(workspace(t, result.files));
  assert.notEqual(verdict.status, 0);
  assert.match(verdict.stderr, /4\.451/);
});
