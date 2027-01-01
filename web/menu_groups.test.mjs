import assert from "node:assert/strict";
import { test } from "node:test";
import { barText, megabitsText, playingText } from "./menu_groups.mjs";
import { menuRowText } from "./settings_menu.mjs";

test("a bit rate has one decimal and none is written when unknown", () => {
  assert.equal(megabitsText(3_900_000), "3.9 Mbit/s");
  assert.equal(megabitsText(900_000), "0.9 Mbit/s");
  assert.equal(megabitsText(0), undefined);
  assert.equal(megabitsText(undefined), undefined);
});

test("the playing line names resolution, range, codec and bit rate", () => {
  assert.equal(playingText({ height: 1440, range: "pq", codec: "av1", bitrate_bps: 3_900_000 }),
    "1440p HDR, AV1, 3.9 Mbit/s");
  assert.equal(playingText({ height: 720, range: "sdr", codec: "unknown", bitrate_bps: 0 }), "720p SDR");
  assert.equal(playingText(undefined), "");
});

test("a bar is labelled by its lines", () => {
  assert.equal(barText({ height: 2160 }, "2160p"), "4K");
  assert.equal(barText({ height: 540 }, "540p"), "540");
  assert.equal(barText(undefined, "Source"), "Source");
});

test("only a detailed theme writes the bit rate beside a quality", () => {
  const node = { id: "quality:track:a", kind: "choice", video: { height: 1440, bitrate_bps: 3_900_000 } };
  const texts = { label: () => "1440p", automatic: String, usualSpeed: () => "Normal" };
  assert.equal(menuRowText(node, { children: [] }, { ...texts, detailed: true }).value, "3.9 Mbit/s");
  assert.equal(menuRowText(node, { children: [] }, texts).value, undefined);
});

test("a segment inside a page does not become the value of its row", () => {
  const quality = {
    id: "quality", kind: "submenu", children: [
      { id: "quality:auto", kind: "choice", selected: false },
      { id: "quality:track:a", kind: "choice", selected: true, group: "menu.quality", video: { height: 720, range: "sdr" } },
      { id: "codec:auto", kind: "choice", selected: true, group: "menu.codec" },
    ],
  };
  const texts = { label: (node) => node.id, automatic: String, usualSpeed: () => "Normal" };
  assert.equal(menuRowText(quality, { children: [quality] }, texts).value, "quality:track:a");
});
