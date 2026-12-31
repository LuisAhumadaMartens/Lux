import assert from "node:assert/strict";
import { test } from "node:test";
import { applyThemeStyle, themeStyle } from "./themed_cards.mjs";

function fakeRoot() {
  const attributes = new Map();
  return {
    attributes,
    setAttribute: (name, value) => attributes.set(name, value),
    removeAttribute: (name) => attributes.delete(name),
    toggleAttribute: (name, on) => on ? attributes.set(name, "") : attributes.delete(name),
  };
}

const marks = (name, width, height) => {
  const root = fakeRoot();
  applyThemeStyle(root, name, { width, height, fullWidth: 480 });
  return Object.fromEntries(root.attributes);
};

test("only the four menu styles of a theme choose a card", () => {
  for (const name of ["panel", "sheet", "drawer", "list"]) assert.equal(themeStyle(name), name);
  for (const name of [undefined, null, "", "toast"]) assert.equal(themeStyle(name), null);
});

test("wide and upright players take the full card, small ones the centred one", () => {
  assert.deepEqual(marks("sheet", 960, 540), { "data-theme-style": "sheet", "data-theme-full": "" });
  assert.deepEqual(marks("sheet", 480, 270), { "data-theme-style": "sheet", "data-theme-full": "" });
  assert.deepEqual(marks("sheet", 479, 269), { "data-theme-style": "sheet" });
  assert.deepEqual(marks("drawer", 390, 693),
    { "data-theme-style": "drawer", "data-theme-portrait": "", "data-theme-full": "" });
});

test("a player without a theme style carries no card marks", () => {
  const root = fakeRoot();
  applyThemeStyle(root, "list", { width: 390, height: 693, fullWidth: 480 });
  applyThemeStyle(root, undefined, { width: 390, height: 693, fullWidth: 480 });
  assert.deepEqual([...root.attributes], []);
});
