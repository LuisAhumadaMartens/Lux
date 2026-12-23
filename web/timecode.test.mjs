import assert from "node:assert/strict";
import test from "node:test";

import { measureDigitCell, renderTimecode, timecodeSegments, timecodeWidth } from "./timecode.mjs";

const PROPORTIONAL = new Map([
  ["0", 10], ["1", 6], ["2", 9], ["3", 9], ["4", 10], ["5", 9], ["6", 10], ["7", 8], ["8", 10], ["9", 10],
  [":", 4], [" ", 3], ["/", 5],
]);

function proportional(text) {
  let width = 0;
  for (const character of text) {
    width += PROPORTIONAL.get(character);
  }
  return width;
}

function tabular(text) {
  let width = 0;
  for (const character of text) {
    width += character >= "0" && character <= "9" ? 10 : PROPORTIONAL.get(character);
  }
  return width;
}

test("a font with tabular figures is detected and needs no cells", () => {
  assert.deepEqual(measureDigitCell(tabular), { cell: 10, uniform: true });
});

test("a font without tabular figures gets a cell as wide as its widest digit", () => {
  assert.deepEqual(measureDigitCell(proportional), { cell: 10, uniform: false });
});

test("a failed or empty measurement keeps the text as it is", () => {
  assert.deepEqual(measureDigitCell(() => 0), { cell: 0, uniform: true });
  assert.deepEqual(measureDigitCell(() => Number.NaN), { cell: 0, uniform: true });
});

test("segments separate every digit from the text around it", () => {
  assert.deepEqual(timecodeSegments("1:05 / 10:00"), [
    { text: "1", digit: true }, { text: ":", digit: false }, { text: "0", digit: true }, { text: "5", digit: true },
    { text: " / ", digit: false }, { text: "1", digit: true }, { text: "0", digit: true }, { text: ":", digit: false },
    { text: "0", digit: true }, { text: "0", digit: true },
  ]);
});

test("the width stays the same from 0:00 to 9:59 and from 10:00 to 59:59 with cells", () => {
  const cells = measureDigitCell(proportional);
  const short = ["0:00", "1:11", "4:44", "7:07", "9:59"].map((text) => timecodeWidth(text, proportional, cells.cell));
  const long = ["10:00", "11:11", "27:48", "59:59"].map((text) => timecodeWidth(text, proportional, cells.cell));
  assert.equal(new Set(short).size, 1);
  assert.equal(new Set(long).size, 1);
  assert.ok(long[0] > short[0]);
});

test("without cells the width of a proportional font changes as the digits do", () => {
  const widths = ["0:00", "1:11", "9:59"].map((text) => timecodeWidth(text, proportional, 0));
  assert.ok(new Set(widths).size > 1);
});

test("rendering writes plain text for tabular fonts and cells for the others", () => {
  const container = { textContent: "", children: null, replaceChildren(...nodes) { this.children = nodes; } };
  const create = (text, cell) => ({ text, cell });
  renderTimecode(container, "1:05", { cell: 10, uniform: true }, create);
  assert.equal(container.textContent, "1:05");
  assert.equal(container.children, null);
  renderTimecode(container, "1:05", { cell: 10, uniform: false }, create);
  assert.deepEqual(container.children, [
    { text: "1", cell: 10 }, { text: ":", cell: null }, { text: "0", cell: 10 }, { text: "5", cell: 10 },
  ]);
  renderTimecode(container, "2:00", null, create);
  assert.equal(container.textContent, "2:00");
});
