import assert from "node:assert/strict";
import { test } from "node:test";
import { translator } from "../src/website/languages.mjs";
import { themeFacts } from "../src/website/theme-facts.mjs";
import { picturesOf, screens } from "../src/website/theme-pictures.mjs";
import { websiteThemes } from "../src/website/themes.mjs";

const paths = websiteThemes().map(({ path }) => path);

test("a new theme joins the homepage row without a list to edit", () => {
  const row = picturesOf([...paths, "brand-new", "another"]);
  assert.deepEqual(row.slice(-2).map(({ theme }) => theme), ["brand-new", "another"]);
  for (const { screen, film, time } of row) assert.ok(screens[screen] && film && time > 0);
  assert.equal(new Set(row.map(({ theme }) => theme)).size, paths.length + 2);
});

test("the homepage row names a theme that was removed", () => {
  assert.throws(() => picturesOf(paths.filter((path) => path !== "dawn")), /does not exist: dawn/);
});

test("the demo leaves out a theme setting that it has no words for", () => {
  const [theme] = websiteThemes();
  const t = translator("en");
  const all = themeFacts(theme, t);
  assert.equal(all.length, 9);
  const unusual = { ...theme, layout: "spiral", clock: undefined, settings: { ...theme.settings, "ui.progress.knob": "sometimes" } };
  const names = themeFacts(unusual, t).map(([name]) => name);
  assert.equal(names.includes("Layout") || names.includes("Handle on the bar"), false);
  assert.equal(names.includes("Settings menu"), true);
});
