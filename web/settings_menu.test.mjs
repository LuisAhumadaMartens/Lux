import assert from "node:assert/strict";
import test from "node:test";

import { applyMenuStyle, menuStyle, panelSizes } from "./settings_menu.mjs";

const WIDE = { tv: false, touch: false, portrait: false, rows: 2, fixedLive: false };

test("only a style that the player draws replaces the built-in menu", () => {
  assert.equal(menuStyle("panel"), "panel");
  for (const name of [undefined, "", "list", "sheet", "drawer", "grid"]) {
    assert.equal(menuStyle(name), null);
  }
});

test("the panel rests above the rows of controls", () => {
  assert.equal(panelSizes(WIDE).rest, 72);
  assert.equal(panelSizes({ ...WIDE, rows: 1 }).rest, 72);
  assert.equal(panelSizes({ ...WIDE, rows: 3 }).rest, 94);
  assert.equal(panelSizes({ ...WIDE, fixedLive: true }).rest, 52);
  assert.equal(panelSizes({ ...WIDE, rows: 1, fixedLive: true }).rest, 72);
  assert.equal(panelSizes({ ...WIDE, tv: true }).rest, 108);
});

test("touch makes the rows and the header taller and a television enlarges every size", () => {
  assert.equal(panelSizes(WIDE).row, 29);
  assert.equal(panelSizes(WIDE).header, 32);
  assert.equal(panelSizes({ ...WIDE, touch: true }).row, 42);
  assert.equal(panelSizes({ ...WIDE, touch: true }).header, 42);
  const usual = panelSizes(WIDE);
  const television = panelSizes({ ...WIDE, tv: true });
  for (const [name, value] of Object.entries(usual)) {
    assert.equal(television[name], value * 1.5, name);
  }
});

function menuNode() {
  const attributes = new Map();
  const values = new Map();
  return {
    attributes, values,
    setAttribute: (name, value) => attributes.set(name, value),
    removeAttribute: (name) => attributes.delete(name),
    toggleAttribute: (name, on) => (on ? attributes.set(name, "") : attributes.delete(name)),
    style: { setProperty: (name, value) => values.set(name, value) },
  };
}

test("a theme without a style leaves the menu alone", () => {
  const node = menuNode();
  applyMenuStyle(node, null, WIDE);
  assert.equal(node.attributes.size, 0);
  assert.equal(node.values.size, 0);
});

test("the portrait panel is marked until the player turns or the theme changes", () => {
  const node = menuNode();
  applyMenuStyle(node, "panel", { ...WIDE, portrait: true });
  assert.deepEqual([...node.attributes], [["data-menu-style", "panel"], ["data-portrait", ""]]);
  assert.equal(node.values.get("--menu-portrait-inset"), "8px");
  assert.equal(node.values.get("--menu-panel-width"), "286px");
  applyMenuStyle(node, "panel", WIDE);
  assert.equal(node.attributes.has("data-portrait"), false);
  applyMenuStyle(node, null, WIDE);
  assert.equal(node.attributes.size, 0);
});
