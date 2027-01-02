import assert from "node:assert/strict";
import { test } from "node:test";
import { applyThemeStyle, themeStyle } from "./themed_cards.mjs";

function fakeRoot() {
  const attributes = new Map();
  return {
    attributes,
    getAttribute: (name) => attributes.get(name) ?? null,
    setAttribute: (name, value) => attributes.set(name, value),
    removeAttribute: (name) => attributes.delete(name),
    toggleAttribute: (name, on) => on ? attributes.set(name, "") : attributes.delete(name),
  };
}

const marks = (name, width, height) => {
  const root = fakeRoot();
  applyThemeStyle(root, { settings_menu: name }, { width, height, fullWidth: 480 });
  return Object.fromEntries(root.attributes);
};

test("only the four menu styles of a theme choose a card", () => {
  for (const name of ["panel", "sheet", "drawer", "list"]) assert.equal(themeStyle(name), name);
  for (const name of [undefined, null, "", "toast"]) assert.equal(themeStyle(name), null);
});

test("wide and upright players take the full card, small ones the centred one", () => {
  assert.ok("data-theme-full" in marks("sheet", 960, 540));
  assert.ok("data-theme-full" in marks("sheet", 480, 270));
  assert.ok(!("data-theme-full" in marks("sheet", 479, 269)));
  assert.ok("data-theme-portrait" in marks("drawer", 390, 693));
  assert.ok("data-theme-full" in marks("drawer", 390, 693));
});

test("error and notice styles fall back to the menu when their slots are absent", () => {
  const root = fakeRoot();
  const viewport = { width: 960, height: 540, fullWidth: 480 };
  applyThemeStyle(root, { settings_menu: "sheet", error_style: "list", notice_style: "drawer" }, viewport);
  assert.deepEqual(Object.fromEntries(root.attributes), {
    "data-theme-style": "sheet", "data-error-style": "list", "data-notice-style": "drawer",
    "data-end-card-style": "sheet", "data-theme-full": "",
  });
  applyThemeStyle(root, { settings_menu: "panel", error_style: "toast" }, viewport);
  assert.deepEqual(Object.fromEntries(root.attributes), {
    "data-theme-style": "panel", "data-error-style": "panel", "data-notice-style": "panel",
    "data-end-card-style": "panel", "data-theme-full": "",
  });
});

test("reconnecting and end-card styles can differ from the settings menu", () => {
  const root = fakeRoot();
  const viewport = { width: 960, height: 540, fullWidth: 480 };
  applyThemeStyle(root, {
    settings_menu: "sheet",
    themed_reconnecting: true,
    notice_style: "drawer",
  }, viewport);
  assert.equal(root.getAttribute("data-reconnecting-style"), "drawer");
  applyThemeStyle(root, {
    settings_menu: "sheet",
    themed_reconnecting: true,
    notice_style: "drawer",
    reconnecting_style: "list",
    end_card_style: "drawer",
  }, viewport);
  assert.equal(root.getAttribute("data-reconnecting-style"), "list");
  assert.equal(root.getAttribute("data-end-card-style"), "drawer");
});

test("a player without a theme style carries no card marks", () => {
  const root = fakeRoot();
  applyThemeStyle(root, { settings_menu: "list" }, { width: 390, height: 693, fullWidth: 480 });
  applyThemeStyle(root, undefined, { width: 390, height: 693, fullWidth: 480 });
  assert.deepEqual([...root.attributes], []);
});
