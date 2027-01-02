import assert from "node:assert/strict";
import test from "node:test";

import { LIST_SHADE, listChoiceLabel, listColumns, listSizes, openList } from "./menu_list.mjs";

const WIDE = { tv: false, touch: false, portrait: false, small: false };

test("a list is narrower and tighter in a small or an upright player", () => {
  const wide = listSizes(WIDE);
  assert.equal(wide.font, 16);
  assert.equal(wide.width, 200);
  const small = listSizes({ ...WIDE, small: true });
  assert.equal(small.font, 14);
  assert.equal(small.width, 140);
  const narrow = listSizes({ ...WIDE, small: true, narrow: true });
  assert.equal(narrow["category-max"], 90);
  assert.deepEqual([narrow["pad-start"], narrow.gap, narrow["pad-end"]], [4, 4, 4]);
  const upright = listSizes({ ...WIDE, small: true, portrait: true });
  assert.equal(upright.font, 16);
  assert.equal(upright.width, 140);
});

test("touch makes the rows of a list taller and a television pads them without enlarging", () => {
  assert.equal(listSizes(WIDE)["row-y"], 4);
  assert.equal(listSizes({ ...WIDE, touch: true })["row-y"], 9);
  assert.equal(listSizes({ ...WIDE, touch: true, small: true })["row-y"], 8);
  const television = listSizes({ ...WIDE, tv: true, touch: true });
  assert.equal(television.font, 16);
  assert.equal(television.width, 200);
  assert.equal(television["row-y"], 5);
  assert.equal(television["row-x"], 13);
  assert.equal(television.lead, 0);
  assert.equal(television.gap, 16);
  assert.equal(television.radius, 11);
});

test("the choices of a list are those of the category that holds them", () => {
  const menu = { root: { children: ["quality", "audio", "speed"] }, path: [] };
  assert.deepEqual(listColumns({ ...menu, category: 2 }, { trail: [] }),
    { shown: 2, category: "speed", inside: false });
  assert.deepEqual(listColumns({ ...menu, path: [1], category: 2 }, { trail: [1] }),
    { shown: 1, category: "audio", inside: true });
  assert.deepEqual(listColumns(menu, { trail: [] }), { shown: 0, category: "quality", inside: false });
  assert.equal(listColumns({ ...menu, category: 7 }, { trail: [] }).shown, 0);
});

test("a choice of a list names its picture in one line", () => {
  const label = (node) => node.text;
  assert.equal(listChoiceLabel({ text: "2160p", video: { height: 2160 } }, label), "4K");
  assert.equal(listChoiceLabel({ text: "1080p", video: { height: 1080 } }, label), "1080p");
  assert.equal(listChoiceLabel({ id: "quality:auto", text: "Auto", video: { height: 1080 } }, label),
    "Auto, 1080p");
  assert.equal(listChoiceLabel({ text: "English" }, label), "English");
});

test("both columns of a list come from the trailing side", () => {
  for (const mirrored of [false, true]) {
    const entered = [];
    const motion = { enter: (node, from, duration, options = {}) => entered.push([node, from, duration, options]) };
    openList(motion, { categories: "categories", options: "options", mirrored });
    const way = mirrored ? -1 : 1;
    assert.deepEqual(entered, [
      ["categories", { opacity: 0, translate: `${way * 22}px 0` }, 200, {}],
      ["options", { opacity: 0, translate: `${way * 34}px 0` }, 200, { delay: 20 }],
    ]);
  }
});

test("the shade behind a list eases from its side without an edge", () => {
  assert.deepEqual(LIST_SHADE,
    [[0, .93], [20, .925], [30, .905], [40, .85], [50, .76], [62, .62], [75, .42], [88, .22], [100, .1]]);
  const slopes = LIST_SHADE.slice(1).map(([at, opacity], index) => (LIST_SHADE[index][1] - opacity) / (at - LIST_SHADE[index][0]));
  assert.ok(slopes.every((slope) => slope > 0));
  slopes.slice(1).forEach((slope, index) => assert.ok(Math.abs(slope - slopes[index]) <= .006, `step ${index + 1}`));
});
