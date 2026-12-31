import assert from "node:assert/strict";
import { test } from "node:test";

import {
  STATISTICS_PANEL_STYLE,
  placeStatisticsShade,
  statisticsPlots,
  statisticsPointAt,
  statisticsReading,
  statisticsRows,
  statisticsSurface,
  statisticsText,
} from "./statistics_panel.mjs";

const text = (key, args = {}) => (Object.keys(args).length === 0 ? key : `${key} ${Object.values(args).join(" ")}`);

const point = (age, values = {}) => ({
  age, buffer: 12, bandwidth: 14_000_000, quality: 8_000_000, dropped: 0, latency: null, stalled: false, ...values,
});

const report = (values = {}) => ({
  session: "7f3a91c2",
  version: "1.0.0",
  startup: 0.84,
  stalls: 0,
  stalledTime: 0,
  switches: 2,
  dropped: 3,
  presented: 1853,
  chosen: false,
  video: { width: 1920, height: 1080, fps: 30000 / 1001, range: "HDR10", codec: "AV1", codecString: "av01.0.08M.10" },
  audio: { language: "en", codec: "AAC", codecString: "mp4a.40.2" },
  points: [point(0.2), point(1.2, { bandwidth: 9_000_000 })],
  ...values,
});

const model = (values = {}) => ({
  report: report(),
  snapshot: { averagePlaybackBitrateKbps: 5200, renditionCapReason: null },
  probes: [{ type: "video", supported: true, powerEfficient: true }],
  live: false,
  lastCode: "",
  audioName: "",
  pictureSize: null,
  locale: "en",
  text,
  label: (_, key) => key,
  all: false,
  ...values,
});

const values = (groups) => Object.fromEntries(groups.flat().map((row) => [row.id, row.value]));

test("the rows follow the design's three groups with real values", () => {
  const groups = statisticsRows(model());
  assert.deepEqual(groups.map((group) => group.map((row) => row.id)), [
    ["video", "quality", "codec", "audio"],
    ["stalls", "switches", "dropped", "decoder"],
    ["startup", "lux"],
  ]);
  assert.deepEqual(values(groups), {
    video: "1920 × 1080, 29.97 fps",
    quality: "statistics.quality_auto",
    codec: "AV1, HDR10 (av01.0.08M.10)",
    audio: "English, AAC",
    stalls: "0",
    switches: "2",
    dropped: "statistics.value_dropped 3 1,856",
    decoder: "statistics.hardware",
    startup: "0.8 s",
    lux: "1.0.0, 7f3a91c2",
  });
});

test("the numbers without graphs add bit rate, network, buffer and live delay", () => {
  const groups = statisticsRows(model({
    all: true, live: true, lastCode: "LUX-1001", report: report({ points: [point(0.4, { latency: 4.25 })] }),
  }));
  assert.deepEqual(groups.map((group) => group.map((row) => row.id)), [
    ["video", "quality", "codec", "bitrate", "audio"],
    ["network", "buffer", "stalls", "switches", "dropped", "decoder"],
    ["startup", "latency", "code", "lux"],
  ]);
  const rows = values(groups);
  assert.equal(rows.bitrate, "statistics.value_average 5.2");
  assert.equal(rows.network, "14.0 Mbit/s");
  assert.equal(rows.buffer, "statistics.value_ahead 12.0");
  assert.equal(rows.latency, "4.3 s");
  assert.equal(rows.code, "LUX-1001");
});

test("the quality row says why it plays", () => {
  const reason = (changes, capReason = null) => values(statisticsRows(model({
    report: report(changes), snapshot: { renditionCapReason: capReason },
  }))).quality;
  assert.equal(reason({ chosen: true }, "display"), "statistics.quality_chosen");
  assert.equal(reason({}, "display"), "statistics.quality_auto_size");
  assert.equal(reason({}, "decode"), "statistics.quality_auto_device");
  assert.equal(reason({}, "setting"), "statistics.quality_auto_setting");
});

test("unknown values read as missing instead of as zero", () => {
  const rows = values(statisticsRows(model({ report: null, snapshot: null, probes: [], all: true })));
  for (const id of ["video", "codec", "audio", "network", "buffer", "stalls", "switches", "dropped", "decoder", "startup"]) {
    assert.equal(rows[id], "–", id);
  }
  assert.equal(rows.lux, undefined);
});

test("without a report the engine snapshot still gives its counters", () => {
  const rows = values(statisticsRows(model({
    report: null,
    snapshot: { renditionSwitchCount: 2n, droppedFrames: 3n, averageInitialStartupTimeSeconds: 1.25 },
    pictureSize: { width: 640, height: 360 },
    audioName: "Commentary",
  })));
  assert.equal(rows.switches, "2");
  assert.equal(rows.dropped, "3");
  assert.equal(rows.startup, "1.3 s");
  assert.equal(rows.video, "640 × 360");
  assert.equal(rows.audio, "Commentary");
});

test("stalls report their count and time", () => {
  assert.equal(values(statisticsRows(model({ report: report({ stalls: 2, stalledTime: 3.46 }) }))).stalls, "2, 3.5 s");
});

test("the copied text holds every row and the extras", () => {
  const copied = statisticsText(statisticsRows(model({ all: true })), [{ label: "Output path", value: "mse" }]);
  assert.match(copied, /^statistics\.video: 1920 × 1080, 29\.97 fps\n/);
  assert.match(copied, /\nstatistics\.network: 14\.0 Mbit\/s\n/);
  assert.match(copied, /\nOutput path: mse$/);
});

const commands = (path) => path.d.split(/(?=[LHVZ])/);

test("the graphs place the newest second at the right edge", () => {
  const [buffer, network, dropped] = statisticsPlots([point(0, { dropped: 4 }), point(1, { buffer: 17 })], false);
  assert.deepEqual(buffer.paths.map((path) => [path.kind, commands(path)]), [
    ["stats-area", ["M60 16.5", "L61 20.47", "L62 20.47", "V30", "H60", "Z"]],
    ["stats-line", ["M60 16.5", "L61 20.47", "L62 20.47"]],
  ]);
  assert.deepEqual(network.paths.map((path) => path.kind), ["stats-area quality", "stats-line"]);
  assert.deepEqual(commands(network.paths[0]), ["M60 19.2", "H61", "V19.2", "H62", "V19.2", "V30", "H60", "Z"]);
  assert.deepEqual(dropped.rects, [{ x: 60.15, y: 3, width: 0.7, height: 27, kind: "stats-bar" }]);
});

test("a second without a value breaks the line and a stall marks it", () => {
  const [buffer] = statisticsPlots([
    point(0), point(1, { buffer: null }), point(2), point(3, { stalled: true }),
  ], false);
  assert.equal(buffer.paths.filter((path) => path.kind === "stats-line").length, 2);
  assert.deepEqual(buffer.rects, [{ x: 57, y: 0, width: 1, height: 30, kind: "stats-stall" }]);
});

test("a live stream draws its delay in the third graph", () => {
  const [, , live] = statisticsPlots([point(0, { latency: 5, dropped: 2 }), point(1, { latency: 4 })], true);
  assert.equal(live.rects.length, 0);
  assert.equal(live.paths.length, 1);
});

test("the reading line picks one second of the shared timeline", () => {
  assert.equal(statisticsReading(1), 0);
  assert.equal(statisticsReading(0.5), 30);
  assert.equal(statisticsReading(0), 60);
  assert.equal(statisticsReading(-1), 60);
  const points = [point(0.2), point(1.3), point(10.4)];
  assert.equal(statisticsPointAt(points, null).age, 0.2);
  assert.equal(statisticsPointAt(points, 10).age, 10.4);
  assert.equal(statisticsPointAt([], null), null);
});

test("the panel styles keep their lengths and colours in variables", () => {
  assert.doesNotMatch(STATISTICS_PANEL_STYLE, /rgb|#[0-9a-f]{3}|\d(px|rem|em)\b/i);
});

const panelStandIn = (attributes = []) => ({
  offsetLeft: 18, offsetTop: 18, offsetWidth: 600, offsetHeight: 220,
  hasAttribute: (name) => attributes.includes(name),
});

const shadeStandIn = () => {
  const attributes = new Set();
  return {
    hidden: false,
    style: {},
    attributes,
    toggleAttribute(name, on) {
      if (on) {
        attributes.add(name);
      } else {
        attributes.delete(name);
      }
    },
  };
};

test("a theme names one of four statistics surfaces and anything else is a box", () => {
  for (const surface of ["bare", "box", "glass", "corner"]) {
    assert.equal(statisticsSurface(surface), surface);
  }
  assert.equal(statisticsSurface(undefined), "box");
  assert.equal(statisticsSurface("card"), "box");
});

test("the shade of a bare panel reaches past it on every side", () => {
  const shade = shadeStandIn();
  placeStatisticsShade(shade, panelStandIn(), { visible: true, portrait: false, compact: false });
  assert.equal(shade.hidden, false);
  assert.ok(Number.parseFloat(shade.style.left) < 18);
  assert.ok(Number.parseFloat(shade.style.top) < 18);
  assert.ok(Number.parseFloat(shade.style.width) > 600);
  assert.ok(Number.parseFloat(shade.style.height) > 220);
  assert.deepEqual([...shade.attributes], []);
});

test("the shade follows an upright or slim panel and leaves with a hidden one", () => {
  const shade = shadeStandIn();
  placeStatisticsShade(shade, panelStandIn(["data-slim"]), { visible: true, portrait: true, compact: false });
  assert.deepEqual([...shade.attributes].sort(), ["data-portrait", "data-slim"]);
  placeStatisticsShade(shade, panelStandIn(), { visible: false, portrait: false, compact: false });
  assert.equal(shade.hidden, true);
});
