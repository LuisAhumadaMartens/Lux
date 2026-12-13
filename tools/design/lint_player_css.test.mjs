import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdtempSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";

const script = new URL("./lint_player_css.mjs", import.meta.url).pathname;

function lint(declaration) {
  const directory = mkdtempSync(join(tmpdir(), "lux-player-css-"));
  const file = join(directory, "element.mjs");
  writeFileSync(file, `const STYLE = \`\n.a {\n  ${declaration}\n}\n\`;\n`);
  return spawnSync(process.execPath, [script, file], { encoding: "utf8" });
}

test("the shipped player stylesheet passes", () => {
  const result = spawnSync(process.execPath, [script], { encoding: "utf8" });
  assert.equal(result.status, 0, result.stderr);
});

test("tokens, the clip sizes and unit-free values pass", () => {
  for (const declaration of [
    "color: var(--lux-color-text-primary);",
    "margin: -1px;",
    "width: 1px;",
    "width: 100dvh;",
    "opacity: 0.5;",
    "padding: calc(var(--lux-spacing-small) * 2);",
  ]) {
    const result = lint(declaration);
    assert.equal(result.status, 0, `${declaration} ${result.stderr}`);
  }
});

test("literal colours fail", () => {
  for (const declaration of [
    "color: #fff;",
    "color: #ffffff80;",
    "color: white;",
    "color: rgb(0 0 0);",
    "background: hsl(10 20% 30%);",
    "background: color-mix(in srgb, red, blue);",
  ]) {
    assert.notEqual(lint(declaration).status, 0, declaration);
  }
});

test("literal lengths fail", () => {
  for (const declaration of [
    "padding: 4px;",
    "margin: -2px;",
    "gap: 0.5rem;",
    "width: calc(100% - 8px);",
    "font-size: 1.2em;",
    "border: 2px solid var(--lux-color-text-primary);",
    "width: var(--lux-spacing-small, 4px);",
    "border-width: 1px;",
    "padding: 1px;",
  ]) {
    assert.notEqual(lint(declaration).status, 0, declaration);
  }
});

test("a source without a stylesheet fails", () => {
  const directory = mkdtempSync(join(tmpdir(), "lux-player-css-"));
  const file = join(directory, "element.mjs");
  writeFileSync(file, "export const x = 1;\n");
  assert.notEqual(spawnSync(process.execPath, [script, file], { encoding: "utf8" }).status, 0);
});
