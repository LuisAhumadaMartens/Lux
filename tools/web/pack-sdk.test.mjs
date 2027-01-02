import assert from "node:assert/strict";
import { mkdir, mkdtemp, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { PLAYER_STYLE } from "../../web/lux_player_element.mjs";
import { checkSdkImports } from "./check-sdk-imports.mjs";

test("the SDK checks relative imports and assets through nested modules", async (t) => {
  const directory = await mkdtemp(join(tmpdir(), "lux-sdk-imports-"));
  t.after(() => rm(directory, { recursive: true, force: true }));
  await mkdir(join(directory, "nested"));
  await writeFile(join(directory, "lux_player_element.mjs"), 'export { value } from "./nested/dependency.mjs";');
  await writeFile(join(directory, "nested/dependency.mjs"), [
    'import "external"; import "../register.mjs";',
    'export const value = import ("./implementation.mjs");',
    'import("./config.json", { with: { type: "json" } });',
    'new URL("../engine.wasm", import.meta.url);',
  ].join("\n"));
  await assert.rejects(checkSdkImports(directory), {
    message: [
      "Missing SDK package imports:",
      "nested/dependency.mjs imports ../engine.wasm",
      "nested/dependency.mjs imports ../register.mjs",
      "nested/dependency.mjs imports ./config.json",
      "nested/dependency.mjs imports ./implementation.mjs",
    ].join("\n"),
  });
  await writeFile(join(directory, "engine.wasm"), "");
  await writeFile(join(directory, "register.mjs"), "");
  await writeFile(join(directory, "nested/implementation.mjs"), "");
  await writeFile(join(directory, "nested/config.json"), "{}");
  await checkSdkImports(directory);
});

test("the player exports its stylesheet without a DOM", () => {
  assert.match(PLAYER_STYLE, /:host\s*\{/);
  assert.match(PLAYER_STYLE, /\.replay-overlay/);
});
