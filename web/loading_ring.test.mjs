import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";

import { centrePlaySizes } from "./centre_play.mjs";
import { playerWidthMetrics } from "./generated/player_widths.mjs";
import { LoadingRing, loadingRingPlacement, REDUCED_TURN_MS, RING, ringPath, tallRingBar } from "./loading_ring.mjs";

const themesRoot = new URL("../themes/", import.meta.url);
const OFFICIAL = JSON.parse(readFileSync(new URL("index.json", themesRoot), "utf8")).themes
  .filter(({ path }) => !["classic", "edge", "inline"].includes(path))
  .map(({ id, path }) => {
    const manifest = JSON.parse(readFileSync(new URL(`${path}/theme.json`, themesRoot), "utf8"));
    const layouts = Object.values(manifest.layouts);
    const bottom = layouts.map(({ regions }) => regions?.bottom).find((region) => region !== undefined);
    return {
      id,
      path,
      kind: manifest.settings["ui.controls.centre_play"],
      glass: manifest.settings["ui.controls.glass"] ?? "full",
      rows: bottom?.rows.length ?? 0,
      edge: layouts.some(({ regions }) => regions?.edge !== undefined),
      spinner: readFileSync(new URL(`${path}/icons/spinner.svg`, themesRoot), "utf8"),
    };
  });
const WIDTHS = [200, 239, 240, 339, 340, 479, 480, 619, 620, 960];
const DISC_THEMES = ["daylight", "firefly", "haze", "lantern", "opal"];

function triangle(theme, width, upright) {
  if (!upright && width < 240) {
    const disc = theme.kind !== "bare";
    return { area: disc ? 28 : playerWidthMetrics.minimalPlayIconSize, top: playerWidthMetrics.minimalPlayCentreRatio };
  }
  const play = centrePlaySizes(theme.kind, { width, tv: false, edge: theme.edge, upright });
  return play.box === 0 ? null : { area: play.icon, top: Number.parseFloat(play.top) / 100 };
}

test("there are seventeen official themes, and the five with a disc are the ones the design names", () => {
  assert.equal(OFFICIAL.length, 17);
  assert.deepEqual(OFFICIAL.filter(({ kind }) => kind !== "bare").map(({ path }) => path).sort(), DISC_THEMES);
});

test("in every official theme and size the ring takes the centre and drawing area of the triangle", () => {
  for (const theme of OFFICIAL) {
    for (const upright of [false, true]) {
      for (const width of WIDTHS) {
        if (upright && width < 240) continue;
        const ring = loadingRingPlacement(theme.kind, { width, upright, edge: theme.edge });
        const play = triangle(theme, width, upright);
        const name = `${theme.path} at ${width}${upright ? " upright" : ""}`;
        if (play === null) {
          assert.equal(ring.top, 0.37, name);
          assert.equal(ring.area, theme.kind === "bare" ? 42 : 28, name);
          assert.equal(ring.disc, 0, name);
          continue;
        }
        assert.equal(ring.area, play.area, name);
        assert.equal(ring.top, play.top, name);
        const box = centrePlaySizes(theme.kind, { width, tv: false, edge: theme.edge, upright }).box;
        const expectedDisc = theme.kind === "bare" ? 0 : width < 240 && !upright ? playerWidthMetrics.minimalPlaySize : box;
        assert.equal(ring.disc, expectedDisc, name);
      }
    }
  }
});

test("the ring height and line follow the approved table", () => {
  const rows = [
    [960, 72, 49, 7.2], [960, 60, 41, 6, { edge: true }], [500, 54, 37, 5.4], [400, 52, 36, 5.2],
    [300, 42, 29, 4.2], [200, 36, 25, 3.6],
  ];
  for (const [width, area, height, line, extra] of rows) {
    const ring = loadingRingPlacement("bare", { width, ...extra });
    assert.equal(ring.area, area, `${width}`);
    assert.ok(Math.abs(ring.height - height) <= 0.5, `${width}: ${ring.height}`);
    assert.ok(Math.abs(ring.line - line) < 1e-9, `${width}: ${ring.line}`);
  }
  for (const [width, area] of [[960, 36], [500, 30], [400, 28], [300, 28], [200, 28]]) {
    assert.equal(loadingRingPlacement("glass", { width }).area, area, `${width}`);
    assert.equal(loadingRingPlacement("disc", { width }).area, area, `${width}`);
  }
  assert.equal(loadingRingPlacement("bare", { width: 330, upright: true }).area, 72);
  assert.equal(loadingRingPlacement("disc", { width: 1920, tv: true }).area, 54);
  assert.equal(loadingRingPlacement("disc", { width: 1920, tv: true }).disc, 108);
});

test("between 240 and 340 the ring rises where the bar is tall", () => {
  const tall = OFFICIAL.filter((theme) => tallRingBar({ ...theme, live: "none" })).map(({ path }) => path);
  assert.deepEqual(tall, ["opal"]);
  const tallLive = OFFICIAL.filter((theme) => tallRingBar({ ...theme, live: "rewind" })).map(({ path }) => path).sort();
  assert.deepEqual(tallLive, ["firefly", "haze", "horizon", "lantern", "opal"]);
  assert.deepEqual(OFFICIAL.filter((theme) => tallRingBar({ ...theme, live: "fixed" })).map(({ path }) => path), ["opal"]);
  assert.equal(loadingRingPlacement("bare", { width: 300, tallBar: true }).top, 0.28);
  assert.equal(loadingRingPlacement("bare", { width: 300, tallBar: false }).top, 0.37);
  assert.equal(loadingRingPlacement("bare", { width: 400, tallBar: true }).top, 0.41);
  assert.equal(loadingRingPlacement("bare", { width: 200, tallBar: true }).top, playerWidthMetrics.minimalPlayCentreRatio);
});

test("every official theme draws the approved ring: radius 7, line 2.4, round ends, 288 degrees", () => {
  const path = ringPath();
  const match = /^M12 5A7 7 0 1 1 ([\d.]+) ([\d.]+)$/.exec(path);
  assert.ok(match, path);
  const end = Math.atan2(Number(match[1]) - 12, 12 - Number(match[2]));
  assert.ok(Math.abs(((end * 180) / Math.PI + 360) % 360 - RING.arc) < 0.01);
  for (const theme of OFFICIAL) {
    assert.match(theme.spinner, /viewBox="0 0 24 24"/, theme.path);
    assert.ok(theme.spinner.includes(`d="${path}"`), theme.path);
    assert.match(theme.spinner, /stroke-width="2\.4"/, theme.path);
    assert.match(theme.spinner, /stroke-linecap="round"/, theme.path);
    assert.match(theme.spinner, /fill="none"/, theme.path);
  }
});

test("the ring turns once a second, and once every three seconds with reduced motion", () => {
  assert.equal(REDUCED_TURN_MS, 3000);
  for (const theme of OFFICIAL) {
    const manifest = JSON.parse(readFileSync(new URL(`${theme.path}/theme.json`, themesRoot), "utf8"));
    for (const slot of ["loading", "buffering"]) {
      const animation = manifest.animations[slot];
      assert.equal(animation.duration_ms, 1000, `${theme.path} ${slot}`);
      assert.deepEqual(animation.tracks.map(({ target, property }) => [target, property]), [["icon", "rotate"]]);
    }
  }
});

function fakeDocument() {
  const node = () => ({
    attributes: new Map(), children: [], hidden: false,
    setAttribute(name, value) { this.attributes.set(name, value); },
    append(...nodes) { this.children.push(...nodes); },
  });
  return { createElement: node, createElementNS: node };
}

function fakeRoot() {
  return {
    attributes: new Set(),
    style: { values: new Map(), setProperty(name, value) { this.values.set(name, value); }, removeProperty(name) { this.values.delete(name); } },
    toggleAttribute(name, on) { if (on) this.attributes.add(name); else this.attributes.delete(name); },
    removeAttribute(name) { this.attributes.delete(name); },
  };
}

test("the soft shadow is a still full ring that shows only with a spinning ring and no disc", () => {
  const ring = new LoadingRing({ document: fakeDocument() });
  const circle = ring.shadow.children[0].children[0];
  assert.equal(circle.attributes.get("r"), "7");
  assert.equal(circle.attributes.get("stroke-width"), "2.4");
  const bare = loadingRingPlacement("bare", { width: 960 });
  ring.render({ placement: bare, spinning: true, disc: false });
  assert.equal(ring.shadow.hidden, false);
  ring.render({ placement: bare, spinning: false, disc: false });
  assert.equal(ring.shadow.hidden, true);
  ring.render({ placement: loadingRingPlacement("disc", { width: 960 }), spinning: true, disc: true });
  assert.equal(ring.shadow.hidden, true);
  ring.render({ placement: null, spinning: true, disc: false });
  assert.equal(ring.shadow.hidden, true);
});

test("placing the ring sets where and how large it is, keeps reconnecting text below a disc, and clears it without a theme", () => {
  const ring = new LoadingRing({ document: fakeDocument() });
  const root = fakeRoot();
  ring.place(root, loadingRingPlacement("glass", { width: 400 }));
  assert.ok(root.attributes.has("data-loading-ring"));
  assert.ok(root.attributes.has("data-ring-disc"));
  assert.equal(root.style.values.get("--ring-top"), "0.41");
  assert.equal(root.style.values.get("--ring-area"), "28px");
  assert.equal(root.style.values.get("--ring-gap"), "10px");
  assert.equal(root.style.values.get("--ring-reach"), "56px");
  assert.equal(root.style.values.get("--ring-shadow-offset"), "3px");
  assert.equal(root.style.values.get("--ring-shadow-blur"), "5px");
  assert.equal(root.style.values.get("--ring-note-gap"), "0.4em");
  ring.place(root, loadingRingPlacement("bare", { width: 960 }));
  assert.equal(root.style.values.get("--ring-reach"), root.style.values.get("--ring-height"));
  ring.place(root, null);
  assert.equal(root.attributes.size, 0);
  assert.equal(root.style.values.size, 0);
});
