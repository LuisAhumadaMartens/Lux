import assert from "node:assert/strict";
import test from "node:test";

import {
  applySheetMenu, isSheetStyle, opensPage, sheetContent, sheetPageContent, sheetView,
} from "./menu_sheet.mjs";

const choice = (id, selected = false, video) => ({ kind: "choice", id, label_key: id, selected, video, children: [] });
const submenu = (id, children) => ({ kind: "submenu", id, label_key: id, selected: false, children });

const UHD = { width: 3840, height: 2160, range: "hdr10" };
const HD = { width: 1920, height: 1080, range: "sdr" };

const ROOT = submenu("root", [
  submenu("quality", [choice("quality:auto", true, HD), choice("uhd", false, UHD), choice("hd", false, HD)]),
  submenu("audio", [choice("en", true), choice("es")]),
  submenu("captions", [choice("off", true), choice("english"), choice("spanish")]),
  submenu("speed", [choice("0.5\u00d7"), choice("1\u00d7", true)]),
]);

function element(tag, properties = {}, children = []) {
  const node = {
    tag, attributes: {}, children: [], textContent: "", className: "",
    classList: { add: (name) => { node.className = `${node.className} ${name}`.trim(); } },
    append: (...added) => node.children.push(...added),
    prepend: (...added) => node.children.unshift(...added),
    querySelector: (selector) => node.children.find((child) => `.${child.className.split(" ")[0]}` === selector),
  };
  for (const [name, value] of Object.entries(properties)) {
    if (name === "class") node.className = value;
    else if (name === "text") node.textContent = value;
    else node.attributes[name] = value;
  }
  node.append(...children);
  return node;
}

const tools = (style) => ({
  style, element, icon: (token) => element("span", { class: "icon", "data-token": token }),
  label: (node) => node.label_key, text: (name, args) => args === undefined ? name : `${name} ${args.value}`,
});

const all = (nodes) => nodes.flatMap((node) => [node, ...all(node.children)]);
const items = (nodes) => all(nodes).filter(({ attributes }) => attributes.role?.startsWith("menuitem"));
const groups = (nodes) => all(nodes).filter(({ attributes }) => attributes.role === "group");
const words = (node) => all([node]).map(({ textContent }) => textContent).filter(Boolean).join(" ");

test("the sheet and the drawer are the two styles that show every section", () => {
  assert.deepEqual(["sheet", "drawer", "panel", "list", undefined].map(isSheetStyle), [true, true, false, false, false]);
});

test("only a long list of tracks opens a page", () => {
  const long = [choice("a"), choice("b"), choice("c")];
  assert.equal(opensPage(submenu("captions", long)), true);
  assert.equal(opensPage(submenu("audio", long.slice(1))), false);
  assert.equal(opensPage(submenu("quality", long)), false);
  assert.equal(opensPage(submenu("speed", long)), false);
});

test("the first page holds every section also while the engine stands inside one", () => {
  for (const path of [[], [0], [1], [3]]) {
    assert.deepEqual(sheetView({ root: ROOT, path, plugin: false }), { node: ROOT, paged: false });
  }
  assert.deepEqual(sheetView({ root: ROOT, path: [2], plugin: false }), { node: ROOT.children[2], paged: true });
  assert.deepEqual(sheetView({ root: ROOT, path: [], plugin: true }), { node: ROOT, paged: true });
  assert.equal(sheetView({ root: ROOT, path: [9], plugin: false }), null);
});

test("every choice of a section is named by its group and carries its section", () => {
  for (const style of ["sheet", "drawer"]) {
    const blocks = sheetContent(ROOT, [], tools(style));
    const named = Object.fromEntries(groups(blocks).map((group) => [group.attributes["aria-label"], items([group])]));
    assert.deepEqual(Object.keys(named).sort(), ["audio", "captions", "quality", "speed"]);
    assert.deepEqual(named.speed.map(({ attributes }) => [attributes["data-section"], attributes["data-index"], attributes["aria-checked"]]),
      [["3", "0", "false"], ["3", "1", "true"]]);
    assert.deepEqual(named.captions.map(({ attributes }) => [attributes.role, attributes["data-index"], attributes["aria-haspopup"]]),
      [["menuitem", "2", "menu"]]);
    assert.equal(named.captions[0].attributes["aria-label"], "captions, off");
  }
});

test("the sheet heads the quality with what plays and shortens 4K, the drawer tags it", () => {
  const sheet = sheetContent(ROOT, [], tools("sheet"));
  assert.equal(words(sheet[0]), "menu.quality.now 1080p SDR quality:auto 4K hd");
  const drawer = sheetContent(ROOT, [], tools("drawer"));
  assert.equal(words(drawer[0]), "quality quality:auto 1080p uhd 4K hd HD");
  assert.equal(words(drawer.at(-1)), "speed 0.5 1");
});

test("a toggle stays a checkbox and a command does not", () => {
  const commands = [
    { control: 4, kind: "toggle", icon: "icon.pip", label: "Picture in picture", selected: true },
    { control: 5, kind: "command", label: "Mute", selected: false },
  ];
  for (const style of ["sheet", "drawer"]) {
    const added = items(sheetContent(ROOT, commands, tools(style))).filter(({ attributes }) => "data-menu-control" in attributes);
    assert.deepEqual(added.map(({ attributes }) => [attributes.role, attributes["data-menu-control"], attributes["aria-checked"]]),
      [["menuitemcheckbox", "4", "true"], ["menuitem", "5", undefined]]);
  }
});

test("an entry that the menu holds itself is a button after the sections, ahead of the added ones", () => {
  const root = submenu("root", [...ROOT.children.slice(0, 4), choice("control:statistics")]);
  const commands = [{ control: 4, kind: "toggle", label: "Picture in picture", selected: false }];
  for (const style of ["sheet", "drawer"]) {
    const added = items(sheetContent(root, commands, tools(style))).slice(-2);
    assert.deepEqual(added.map(({ attributes }) => [attributes.role, attributes["data-index"], attributes["data-menu-control"]]),
      [["menuitem", "4", undefined], ["menuitemcheckbox", undefined, "4"]]);
    assert.equal(all([added[0]]).filter(({ attributes }) => attributes["data-token"] === "icon.stats").length, 1);
    assert.equal(words(added[0]), style === "sheet" ? "statistics.short" : "control:statistics");
  }
});

test("a page lists its choices with one tick", () => {
  const [page] = sheetPageContent(ROOT.children[2], tools("sheet"));
  const rows = items([page]);
  assert.deepEqual(rows.map(({ attributes }) => [attributes.role, attributes["data-index"], attributes["aria-checked"]]),
    [["menuitemradio", "0", "true"], ["menuitemradio", "1", "false"], ["menuitemradio", "2", "false"]]);
  assert.deepEqual(rows.map((row) => all([row]).filter(({ attributes }) => attributes["data-token"] === "icon.check").length),
    [1, 0, 0]);
});

test("a plug-in toggle is checked independently of the choices on its page", () => {
  const toggle = { ...choice("notifications", true), kind: "toggle" };
  for (const style of ["sheet", "drawer"]) {
    const [row] = items(sheetPageContent(submenu("plugin", [toggle]), tools(style)));
    assert.equal(row.attributes.role, "menuitemcheckbox");
    assert.equal(row.attributes["aria-checked"], "true");
    assert.equal(all([row]).filter(({ attributes }) => attributes["data-token"] === "icon.check").length, 1);
  }
});

test("the sheet takes its size from the player and rests above the controls", () => {
  const attributes = new Set();
  const styles = new Map();
  const menu = {
    setAttribute: (name) => attributes.add(name),
    toggleAttribute: (name, on) => { if (on) attributes.add(name); else attributes.delete(name); },
    style: { setProperty: (name, value) => styles.set(name, value) },
  };
  const wide = { tv: false, touch: false, width: 960, portrait: false, small: false, compact: false, narrow: false, mirrored: false, rows: 1, fixedLive: false };
  applySheetMenu(menu, "sheet", wide);
  assert.deepEqual([styles.get("--menu-rest"), styles.get("--menu-end")], ["84px", "20px"]);
  applySheetMenu(menu, "sheet", { ...wide, tv: true, rows: 2 });
  assert.deepEqual([styles.get("--menu-rest"), styles.get("--menu-end")], ["147px", "30px"]);
  applySheetMenu(menu, "sheet", { ...wide, portrait: true, small: true, compact: true });
  assert.deepEqual(["data-portrait", "data-small", "data-compact"].map((name) => attributes.has(name)), [true, false, false]);
});
