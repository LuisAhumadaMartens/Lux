import assert from "node:assert/strict";
import test from "node:test";
import { examples } from "../src/website/examples.mjs";
import { highlight } from "../src/website/highlight.mjs";

test("colouring an example never changes its text", () => {
  for (const { label, code } of examples()) {
    for (const line of code.split("\n")) {
      assert.equal(highlight(line, label).map(({ text }) => text).join(""), line);
    }
  }
});

test("every example has colour", () => {
  for (const { label, code } of examples()) {
    assert.ok(code.split("\n").flatMap((line) => highlight(line, label)).some(({ kind }) => kind), label);
  }
});

test("an element is split into its tag, its attributes and their values", () => {
  assert.deepEqual(highlight('<lux-player id="player" controls></lux-player>', "Web").filter(({ kind }) => kind), [
    { text: "<lux-player", kind: "tag" }, { text: "id", kind: "name" }, { text: '"player"', kind: "text" },
    { text: "controls", kind: "name" }, { text: ">", kind: "tag" }, { text: "</lux-player", kind: "tag" }, { text: ">", kind: "tag" },
  ]);
});
