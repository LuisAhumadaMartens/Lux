import assert from "node:assert/strict";
import { test } from "node:test";

import { checkTheme, readSelection, selectedPath, themeCheckLimits } from "./theme_check.mjs";

const file = (webkitRelativePath, size = 1) => ({
  name: webkitRelativePath.split("/").at(-1),
  webkitRelativePath,
  size,
  arrayBuffer: async () => new ArrayBuffer(size),
});

function fakeModule(answer) {
  const calls = [];
  const create = async () => ({
    FS: {
      mkdir: (path) => calls.push(["mkdir", path]),
      writeFile: (path, bytes) => calls.push(["writeFile", path, bytes.length]),
    },
    ccall: (name, returnType, argumentTypes, values) => {
      calls.push([name, ...values]);
      return JSON.stringify(answer);
    },
  });
  return { calls, create };
}

test("paths are relative to the chosen folder", () => {
  assert.equal(selectedPath(file("daylight/theme.json")), "theme.json");
  assert.equal(selectedPath(file("daylight/icons/play.svg")), "icons/play.svg");
  assert.equal(selectedPath({ name: "theme.json", webkitRelativePath: "" }), "theme.json");
});

test("a folder selection is read with its relative paths", async () => {
  const { theme, rejection } = await readSelection({ files: [file("a/theme.json", 2), file("a/icons/play.svg", 3)] });
  assert.equal(rejection, undefined);
  assert.deepEqual(theme.files.map(({ path, bytes }) => [path, bytes.length]), [["theme.json", 2], ["icons/play.svg", 3]]);
});

test("a selection that cannot be a theme is rejected before it is read", async () => {
  const unread = { size: themeCheckLimits.bundleBytes + 1, arrayBuffer: () => assert.fail("read an oversized file") };
  const many = Array.from({ length: themeCheckLimits.files + 1 }, (_, index) => file(`a/${index}`));
  const rules = await Promise.all([
    { bundle: unread },
    { files: many },
    { files: [{ ...unread, size: themeCheckLimits.folderBytes + 1 }] },
  ].map(async (selection) => (await readSelection(selection)).rejection.diagnostics[0].rule));
  assert.deepEqual(rules, ["theme.bundle.size", "theme.limit.files", "theme.limit.size"]);
});

test("a folder is written under one root and checked there", async () => {
  const { calls, create } = fakeModule({ ok: true, diagnostics: [] });
  const bytes = new Uint8Array(4);
  const result = await checkTheme(create, {
    files: [{ path: "theme.json", bytes }, { path: "icons/play.svg", bytes }, { path: "icons/pause.svg", bytes }],
  }, { strict: true });
  assert.deepEqual(result, { ok: true, diagnostics: [] });
  assert.deepEqual(calls, [
    ["mkdir", "/theme"],
    ["writeFile", "/theme/theme.json", 4],
    ["mkdir", "/theme/icons"],
    ["writeFile", "/theme/icons/play.svg", 4],
    ["writeFile", "/theme/icons/pause.svg", 4],
    ["lux_theme_check", "/theme", 1],
  ]);
});

test("a bundle is written and checked as a file", async () => {
  const { calls, create } = fakeModule({ ok: false, diagnostics: [] });
  await checkTheme(create, { bundle: new Uint8Array(3) });
  assert.deepEqual(calls, [["writeFile", "/theme.lux", 3], ["lux_theme_check", "/theme.lux", 0]]);
});

test("a path that leaves the theme folder is refused", async () => {
  for (const path of ["../theme.json", "/theme.json", "icons//play.svg", "./theme.json"]) {
    const { create } = fakeModule({});
    await assert.rejects(checkTheme(create, { files: [{ path, bytes: new Uint8Array() }] }), RangeError);
  }
});
