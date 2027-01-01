import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";

import { drawsThemeFont, SYSTEM_FONTS, tokenProperties } from "./theme_values.mjs";

const themesRoot = new URL("../themes/", import.meta.url);
const OFFICIAL = JSON.parse(readFileSync(new URL("index.json", themesRoot), "utf8")).themes
  .filter(({ path }) => !["classic", "edge", "inline"].includes(path));
const read = (path, file) => JSON.parse(readFileSync(new URL(`${path}/tokens/${file}`, themesRoot), "utf8"));

test("the system font is Inter, then the platform's interface font, then any sans-serif", () => {
  assert.equal(SYSTEM_FONTS, 'Inter, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif');
  const written = tokenProperties({ "typography.font_family.ui": { type: "fontFamily", value: ["system"] } });
  assert.deepEqual(written, [["--lux-typography-font_family-ui", SYSTEM_FONTS]]);
});

test("every official theme names its own sans-serif order at weight 500 and never the page's font", () => {
  assert.equal(OFFICIAL.length, 17);
  for (const { path } of OFFICIAL) {
    const primitives = read(path, "primitives.tokens.json").typography;
    const semantic = read(path, "semantic.tokens.json").typography;
    assert.deepEqual(primitives.font_family.player.$value, ["system"], path);
    assert.equal(semantic.font_family.ui.$value, "{typography.font_family.player}", path);
    assert.equal(semantic.font_weight.regular.$value, "{typography.weight.medium}", path);
    assert.equal(primitives.weight.medium.$value, 500, path);
  }
});

test("the player draws a theme's font unless the theme starts with the page's font and bundles none", () => {
  const order = (value) => ({ "typography.font_family.ui": { type: "fontFamily", value } });
  assert.equal(drawsThemeFont(order(["system"])), true);
  assert.equal(drawsThemeFont(order(["inherit", "system"])), false);
  assert.equal(drawsThemeFont(order(["inherit", "system"]), new Map([["hebrew", "lux-theme-font-1-0"]])), true);
  assert.equal(drawsThemeFont(undefined), false);
  assert.equal(drawsThemeFont({}), false);
});
