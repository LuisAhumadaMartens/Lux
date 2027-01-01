import assert from "node:assert/strict";
import test from "node:test";

import { applyMenuStyle, captionsBeside, menuRowText, menuStyle, menuTransitionScale, panelSizes } from "./settings_menu.mjs";

const WIDE = { tv: false, touch: false, portrait: false, rows: 2, fixedLive: false };

test("only a style that the player draws replaces the built-in menu", () => {
  assert.equal(menuStyle("panel"), "panel");
  assert.equal(menuStyle("list"), "list");
  assert.equal(menuStyle("sheet"), "sheet");
  assert.equal(menuStyle("drawer"), "drawer");
  for (const name of [undefined, "", "Sheet", "tray", "grid"]) {
    assert.equal(menuStyle(name), null);
  }
});

test("television page turns enlarge panels, but not lists, sheets, or drawers", () => {
  for (const style of ["list", "sheet", "drawer"]) {
    assert.equal(menuTransitionScale({ tv: true, style }), 1);
  }
  assert.equal(menuTransitionScale({ tv: true, style: "panel" }), 1.5);
  assert.equal(menuTransitionScale({ tv: false, style: "panel" }), 1);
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

const choice = (id, selected, video) => ({ id, label_key: "menu.literal", kind: "choice", selected, video, children: [] });
const submenu = (id, children) => ({ id, label_key: `menu.${id}`, kind: "submenu", selected: false, children });
const texts = { label: ({ id }) => id, automatic: (value) => `Auto, ${value}`, usualSpeed: () => "Normal" };
const settings = (automatic, range = "pq") => submenu("", [
  submenu("quality", [
    choice("quality:auto", automatic, { height: 2160, range }), choice("quality:1", !automatic, { height: 1080, range: "sdr" }),
    choice("quality:2", false, { height: 720, range: "sdr" }), choice("quality:3", false, { height: 2160, range }),
  ]),
  submenu("picture", [choice("picture:auto", true), choice("picture:hdr", false)]),
  submenu("audio", [choice("English", true)]),
  submenu("speed", [choice("speed:1", true)]),
  submenu("empty", []),
]);
const rows = (level) => level.children.map((node) => {
  const { label, value, tag } = menuRowText(node, level, texts);
  return [label, value, tag];
});

test("the rows of the menu name what plays", () => {
  assert.deepEqual(rows(settings(true)), [
    ["quality", "Auto, 2160p", "HDR"], ["picture", "Auto, HDR", undefined], ["audio", "English", undefined], ["speed", "Normal", undefined],
    ["empty", undefined, undefined],
  ]);
  assert.deepEqual(rows(settings(false)).slice(0, 2), [["quality", "quality:1", undefined], ["picture", "Auto, SDR", undefined]]);
  assert.deepEqual(rows(settings(true, "sdr")).slice(0, 2), [["quality", "Auto, 2160p", undefined], ["picture", "Auto, SDR", undefined]]);
});

test("a menu without details of the video shows the choices alone", () => {
  const level = submenu("", [submenu("quality", [choice("quality:auto", true)]), submenu("picture", [choice("picture:auto", true)])]);
  assert.deepEqual(rows(level), [["quality", "quality:auto", undefined], ["picture", "picture:auto", undefined]]);
});

test("a plug-in page uses its own labels for player choice identifiers", () => {
  const level = settings(true);
  const quality = level.children[0];
  assert.deepEqual(menuRowText(quality, level, texts, true), { label: "quality", value: "quality:auto" });
  assert.deepEqual(menuRowText(quality.children[0], quality, { ...texts, detailed: true }, true),
    { label: "quality:auto", value: undefined });
});

test("the quality page tags 4K and HD and shows the resolution beside Auto", () => {
  assert.deepEqual(rows(settings(true).children[0]), [
    ["quality:auto", "2160p", undefined], ["quality:1", undefined, "HD"], ["quality:2", undefined, undefined], ["quality:3", undefined, "4K"],
  ]);
});

test("captions keep clear of the settings on the side where they open", () => {
  const usual = { tv: false, rtl: false };
  assert.deepEqual(captionsBeside("panel", usual), { left: 12, right: 312 });
  assert.deepEqual(captionsBeside("panel", { ...usual, rtl: true }), { left: 312, right: 12 });
  assert.deepEqual(captionsBeside("panel", { ...usual, tv: true }), { left: 18, right: 468 });
  assert.deepEqual(captionsBeside("sheet", usual), { left: 12, right: 456 });
  assert.deepEqual(captionsBeside("drawer", usual), { left: 12, right: 316 });
  assert.equal(captionsBeside("list", usual), null);
  assert.equal(captionsBeside(null, usual), null);
});
