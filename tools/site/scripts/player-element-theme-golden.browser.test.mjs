import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { mkdir, readdir, readFile, rm, writeFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";

import { blockFont } from "./block-font.mjs";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");

const repositoryRoot = resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const bindingsDirectory = resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web");
const goldenDirectory = resolve(repositoryRoot, "test/web/theme_golden");
const outputDirectory = resolve(repositoryRoot, "build/web-theme-golden");
const update = process.env.LUX_UPDATE_GOLDENS === "1";
const skip = process.env.LUX_TEST_WASM_BINDINGS !== "1" && "needs the wasm-release module; set LUX_TEST_WASM_BINDINGS=1";
const volumeTokens = readFileSync(resolve(repositoryRoot, "antumbra/generated/design-tokens.css"), "utf8");

const channelLimit = 24;
const pixelLimit = 48;
const meanLimit = 0.5;
const captionAvoidanceSettlingMs = 160;

const state = JSON.parse(readFileSync(resolve(repositoryRoot, "test/fixtures/themes/golden_state.json"), "utf8"));
const frameColour = (colour) => (colour.length === 7 ? `${colour}ff` : colour).toLowerCase();
const frameStyle = (path) => {
  const style = JSON.parse(readFileSync(resolve(repositoryRoot, path), "utf8"));
  const shadows = [style.shadow].flat().map(({ colour, x, y, blur = 0, unit, opacity }) =>
    ({ colour: frameColour(colour), x, y, blur, unit, opacity }));
  return {
    id: style.id, text: frameColour(style.text.colour), edge_style: null, outline: null,
    shadow: shadows.length === 0 ? null : { colour: shadows[0].colour, x: shadows[0].x, y: shadows[0].y },
    shadows,
    background: { ...style.background, colour: frameColour(style.background.colour) },
    window: "#00000000", font_family: "default", font_size_scale: 1,
  };
};
const buildStyles = { "cat.lux.captions.soft": frameStyle("captions/soft.json") };
const themes = JSON.parse(readFileSync(resolve(repositoryRoot, "themes/index.json"), "utf8")).themes.map((theme) => {
  const manifest = JSON.parse(readFileSync(resolve(repositoryRoot, "themes", theme.path, "theme.json"), "utf8"));
  return { ...theme, schemes: manifest.schemes, captionStyle: buildStyles[manifest.captionStyle] ?? null };
});
const frames = Object.entries(state.frames).map(([name, frame]) => ({ name, ...frame }));
const matrix = themes.flatMap((theme) => frames.flatMap((frame) => theme.schemes.map((scheme) => ({
  theme,
  frame,
  scheme,
  name: `theme_${theme.path}_${frame.name}_${scheme}`,
}))));
const volumePositions = {
  "beside play, sideways": ["dawn", "aurora", "daylight", "twilight", "comet"],
  "end group, sideways": ["eclipse", "spectrum", "opal", "horizon", "glimmer"],
  "beside play, upwards": ["lantern", "meridian", "beam"],
  "end group, upwards": ["laser", "lumen", "haze", "firefly"],
};
const volumeSizes = [[960, 540], [600, 338], [400, 225]];
const volumeGoldens = themes
  .filter(({ path }) => Object.values(volumePositions).flat().includes(path))
  .flatMap(({ path }) => volumeSizes.map(([width, height]) => `volume_${path}_${width}x${height}.png`));
const progressFrames = ["rest", "near", "awake"].map((progressState) => ({
  theme: themes.find(({ path }) => path === "daylight"),
  frame: { ...frames.find(({ name }) => name === "desktop"), width: 960, height: 540 },
  scheme: "dark",
  name: `progress_${progressState}`,
  progressState,
}));
const pointFrames = ["dawn", "lantern", "daylight"].flatMap((path) => [["ahead", .8], ["behind", .2]].map(([side, pointer]) => ({
  theme: themes.find((theme) => theme.path === path),
  frame: { ...frames.find(({ name }) => name === "desktop"), width: 600, height: 338 },
  scheme: themes.find((theme) => theme.path === path).schemes[0],
  name: `point_${side}_${path}`,
  pointer,
})));
const volumePointFrames = ["dawn", "lantern", "daylight"].flatMap((path) => [["ahead", .8], ["behind", .2]].map(([side, volumePoint]) => ({
  theme: themes.find((theme) => theme.path === path),
  frame: { ...frames.find(({ name }) => name === "desktop"), width: 600, height: 338 },
  scheme: themes.find((theme) => theme.path === path).schemes[0],
  name: `volume_point_${side}_${path}`,
  volume: true,
  volumePoint,
})));
const contentFrames = ["chapters", "ad_bar"].flatMap((content) => ["spectrum", "lantern"].map((path) => ({
  theme: themes.find((theme) => theme.path === path),
  frame: { ...frames.find(({ name }) => name === "desktop"), width: 960, height: 540 },
  scheme: "dark",
  name: `${content}_${path}`,
  content,
})));
const menuChoice = (text, selected = false, video = undefined, id = text) => ({
  id, video, label_key: "menu.literal", label_args: { text }, kind: "choice", selected, children: [],
});
const menuPage = (id, children) => ({
  id, label_key: `menu.${id}`, label_args: {}, kind: "submenu", selected: false, children,
});
const menuTree = {
  id: "", label_key: "", label_args: {}, kind: "submenu", selected: false, children: [
    menuPage("quality", [
      menuChoice("Auto", true, { height: 2160, range: "pq" }, "quality:auto"),
      ...[2160, 1080, 720].map((height) => menuChoice(`${height}p`, false, { height, range: "sdr" })),
    ]),
    menuPage("audio", [menuChoice("English", true), menuChoice("Nederlands")]),
    menuPage("subtitles", [menuChoice("Off"), menuChoice("English", true)]),
    menuPage("speed", [menuChoice("1\u00d7", true), menuChoice("2\u00d7")]),
  ],
};
const menuFrames = [
  { state: "root", frame: "desktop", width: 960, height: 540, path: [],
    box: { right: 16, bottom: 72, width: 286, height: 128, close: 0, padding: 6, corner: "16px", font: "13.5px" } },
  { state: "page", frame: "desktop", width: 560, height: 315, path: [0],
    box: { right: 16, bottom: 10, width: 286, height: 160, close: 26, padding: 6, corner: "16px", font: "13.5px" } },
  { state: "portrait", frame: "mobile", width: 330, height: 587, path: [],
    box: { right: 8, bottom: 8, width: 314, height: 235, close: 0, padding: 6, corner: "20px", font: "13.5px" } },
  { state: "tv", frame: "tv", width: 1920, height: 1080, path: [0],
    box: { right: 24, bottom: 108, width: 429, height: 240, close: 0, padding: 9, corner: "24px", font: "20.25px" } },
].map(({ state: name, frame, width, height, path, box }) => ({
  theme: themes.find((theme) => theme.path === "dawn"),
  frame: { ...frames.find((entry) => entry.name === frame), width, height },
  scheme: "dark",
  name: `menu_panel_${name}`,
  menu: { path, root: menuTree },
  box,
}));

const types = new Map([[".mjs", "text/javascript"], [".svg", "image/svg+xml"], [".wasm", "application/wasm"]]);
const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/engine/", bindingsDirectory],
  ["/scripts/", resolve(repositoryRoot, "tools/site/scripts")],
];

let browser;
let server;
let origin;

before(async () => {
  if (skip) {
    return;
  }
  const font = blockFont();
  server = createServer(async (request, response) => {
    const path = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
    if (path === "/") {
      response.writeHead(200, { "content-type": "text/html" }).end(
        "<!doctype html><html lang=\"en\"><head><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><title>theme goldens</title><link rel=\"icon\" href=\"/web/generated/icons/play.svg\"><style>body { margin: 0; overflow: hidden; }</style></head><body></body></html>");
      return;
    }
    if (path === "/blocks.ttf") {
      response.writeHead(200, { "content-type": "font/ttf" }).end(font);
      return;
    }
    for (const [prefix, target] of routes) {
      if (path.startsWith(prefix)) {
        const file = resolve(target, path.slice(prefix.length));
        if (!file.startsWith(target + sep)) {
          break;
        }
        try {
          const body = await readFile(file);
          response.writeHead(200, { "content-type": types.get(extname(file)) ?? "application/octet-stream" }).end(body);
          return;
        } catch {
          break;
        }
      }
    }
    response.writeHead(404).end();
  });
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  browser = await playwright.chromium.launch({
    args: ["--disable-gpu", "--force-color-profile=srgb", "--font-render-hinting=none"],
  });
  await rm(outputDirectory, { recursive: true, force: true });
  await mkdir(outputDirectory, { recursive: true });
  if (update) {
    await mkdir(goldenDirectory, { recursive: true });
  }
});

test("volume positions have matching goldens at wide, compact and narrow sizes", { skip }, async () => {
  const official = themes.filter(({ path }) => Object.values(volumePositions).flat().includes(path));
  for (const theme of official) {
    const [position] = Object.entries(volumePositions).find(([, names]) => names.includes(theme.path));
    const beside = position.startsWith("beside play");
    for (const [width, height] of volumeSizes) {
      const frame = { ...frames.find(({ name }) => name === "desktop"), width, height };
      const seen = await renderFrame({ theme, frame, scheme: theme.schemes[0], volume: true });
      assert.equal(seen.besidePlay, beside, `${theme.path} at ${width}: beside play`);
      if (!beside) assert.equal(seen.endGroup, true, `${theme.path} at ${width}: in the end group`);
      if (seen.orientation === null) {
        assert.equal(width, 400, `${theme.path}: unexpected hidden slider at ${width}`);
        assert.equal(seen.width, 0, `${theme.path}: hidden slider has no width`);
      } else {
        assert.equal(seen.orientation, width === 400 ? "horizontal" : (position.endsWith("upwards") ? "vertical" : "horizontal"),
          `${theme.path} at ${width}: orientation`);
        if (width === 960 && !position.endsWith("upwards")) {
          assert.equal(seen.width, seen.sharesLine ? 84 : 96, `${theme.path}: wide length`);
        }
        if (width === 600) {
          if (position.endsWith("upwards") && seen.orientation === "vertical") {
            assert.equal(seen.width, ["lantern", "haze", "firefly"].includes(theme.path) ? 38 : 44,
              `${theme.path}: upward width`);
          } else {
            assert.ok([44, 48, 52, 56, 60, 64, 68, 72].includes(seen.width),
              `${theme.path}: compact length is ${seen.width}`);
          }
        }
        if (width === 400) assert.ok([44, 46, 50, 54, 58].includes(seen.width),
          `${theme.path}: narrow length is ${seen.width}`);
      }
      const name = `volume_${theme.path}_${width}x${height}.png`;
      const golden = resolve(goldenDirectory, name);
      if (update) {
        await writeFile(golden, seen.image);
        continue;
      }
      const outcome = await compare(await readFile(golden), seen.image);
      if (!within(outcome)) {
        await writeFile(resolve(outputDirectory, `${name}.actual.png`), seen.image);
        if (outcome.difference !== null) {
          await writeFile(resolve(outputDirectory, `${name}.diff.png`), Buffer.from(outcome.difference, "base64"));
        }
      }
      assert.ok(within(outcome),
        `${name}: ${outcome.pixels} pixels differ, mean difference ${outcome.mean.toFixed(3)}; see ${outputDirectory}`);
    }
  }
});

after(async () => {
  try {
    await browser?.close();
  } finally {
    server?.close();
  }
});

async function renderFrame({ theme, frame, scheme, progressState, content, menu, box, edges, volume, pointer, volumePoint, touchTargets }, changedTheme = null) {
  const context = await browser.newContext({
    viewport: { width: frame.width, height: frame.height },
    deviceScaleFactor: 1,
    colorScheme: scheme,
    reducedMotion: "reduce",
    hasTouch: frame.name === "mobile" || touchTargets !== undefined,
    isMobile: frame.name === "mobile",
  });
  try {
    const tab = await context.newPage();
    const problems = [];
    tab.on("pageerror", (error) => problems.push(String(error)));
    await tab.goto(`${origin}/`);
    if (volume) {
      await tab.addStyleTag({ content: volumeTokens });
    }
    await tab.clock.install();
    await tab.evaluate(async ({ themeId, shared, size, density, layout, wantedScheme, changedTheme, progressState, content, menu, volume, captionStyle }) => {
      const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
      const { LuxPlayer } = await import("/web/lux.mjs");
      const { LuxUi, LuxUiViewSection } = await import("/web/lux_ui.mjs");
      const { FakeMediaPlayer } = await import("/scripts/fake-media-player.mjs");
      const { FakeLuxUi, defaultSections } = await import("/scripts/fake-ui.mjs");
      const { default: create } = await import("/engine/lux_web_bindings.mjs");
      const module = await create();
      const engine = LuxPlayer.create(module, { video: document.createElement("video") });
      engine.setSetting("ui.theme.id", themeId);
      engine.setSetting("ui.spatial_navigation", layout === "tv" ? "on" : "off");

      const microseconds = (seconds) => seconds * 1_000_000;
      const fixedSections = defaultSections({
        layout,
        duration: microseconds(shared.duration_seconds),
        position: microseconds(shared.position_seconds),
        buffered: [[0, microseconds(shared.buffered_seconds)]],
        fraction: shared.position_seconds / shared.duration_seconds,
        elapsed: shared.position_seconds,
        total: shared.duration_seconds,
        volume: shared.volume_percent / 100,
        live: content === "live",
        liveOffset: content === "live" ? -30_000_000 : undefined,
      });
      const fixedNames = ["controls", "menu", "seek_bar", "focus", "announcements", "modes"];
      const barStates = progressState === undefined ? {} : {
        rest: "line",
        wake: "hover",
        knob: "awake",
        rest_height_px: 4,
        awake_height_px: 8,
        rest_opacity: 0,
        near_opacity: .2,
        show_buffered: false,
        ad_marks: "block",
        bottom_shade: { height: .42, rest_strength: .85, near_strength: 1, smallest_height: .6 },
      };
      if (layout === "tv") {
        for (const item of fixedSections.controls.items.filter(({ name }) => name === "mute" || name === "volume")) {
          Object.assign(item, { visible: false, enabled: false, focusable: false });
        }
      }
      let barStateChanges = 0;
      if (menu !== undefined) {
        fixedSections.menu = { ...fixedSections.menu, ...menu, open: true };
      }
      if (progressState !== undefined) {
        fixedSections.seek_bar.ad_markers = [{
          start_us: microseconds(450), duration_us: 0, style: "highlight", occupies: "point", played: false,
        }];
      }

      if (content === "chapters") {
        const cuts = [0, .24, .49, .76, 1].map((at) => microseconds(at * shared.duration_seconds));
        fixedSections.seek_bar.chapters = cuts.slice(1).map((end, index) => ({
          start_us: cuts[index], end_us: end, title: "",
        }));
      }
      if (content === "ad_bar") {
        fixedSections.seek_bar.ad = { position_us: microseconds(6), rate: 0, anchor_us: 0, duration_us: microseconds(15) };
        fixedSections.modes.ad = {
          ...fixedSections.modes.ad, active: true, owner: "ui", phase: "playing", skip: "waiting", countdown_seconds: 4,
          pod_index: 1, pod_size: 2, show_countdown: true, show_pod_position: true,
        };
        for (const item of fixedSections.controls.items) {
          if (["seek_bar", "settings", "captions"].includes(item.name)) {
            item.visible = false;
          } else if (["ad_learn_more", "skip_ad"].includes(item.name)) {
            item.visible = true;
            item.enabled = item.name === "ad_learn_more";
          }
        }
      }

      class SharedStateUi extends FakeLuxUi {
        constructor(media, options) {
          super(media, options, fixedSections);
          this.clock = 0;
          this.engineUi = LuxUi.create(engine, options);
          this.engineUi.addEventListener("frame", (event) => {
            this.dispatchEvent(new CustomEvent("frame", { detail: event.detail }));
          });
        }

        takeFrame() {
          const fixed = super.takeFrame();
          const themed = this.engineUi.takeFrame();
          return { ...themed, changed: themed.changed | fixed.changed };
        }

        section(name) {
          if (fixedNames.includes(name)) {
            return super.section(name);
          }
          const section = this.engineUi.section(name);
          if (name === "progress" && progressState !== undefined) {
            return { ...section, ...barStates, version: section.version + barStateChanges };
          }
          if (name === "theme_tokens" && themeId === changedTheme && wantedScheme === "dark") {
            const tokens = structuredClone(section);
            tokens.tokens["player.seekbar.played"].value = { space: "srgb", red: 1, green: 0, blue: 1, alpha: 1 };
            return tokens;
          }
          return section;
        }

        reportContexts(contexts) {
          this.engineUi.reportContexts(contexts);
        }

        reportGamut(gamut) {
          this.engineUi.reportGamut(gamut);
        }

        dispose() {
          this.engineUi.dispose();
          super.dispose();
        }
      }

      const media = new FakeMediaPlayer();
      media.getSetting = (key) => engine.getSetting(key);
      media.duration = shared.duration_seconds;
      media.currentTime = shared.position_seconds;
      media.volume = shared.volume_percent / 100;
      media.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];

      const captions = {
        version: 1, showing: 1, safe_area: { inset_percent: 0 }, avoid_controls: true,
        preferences: {
          enabled: null, font_family: null, font_size_scale: null, text_color: null, text_opacity: null,
          background_color: null, background_opacity: null, window_color: null, window_opacity: null,
          edge_style: null, position_offset_percent: null,
        },
        ...(captionStyle === null ? {} : { style: captionStyle }),
        cues: [{
          id: "1", start_us: 0, end_us: microseconds(shared.duration_seconds), region: null,
          writing_mode: "horizontal", direction: "ltr", text_align: "centre", placement: "flow",
          box: {
            horizontal: { from: "start", anchor: "centre", unit: "percent", offset: 50, extent: 100 },
            vertical: { from: "end", anchor: "end", unit: "lines", offset: 0, extent: null },
          },
          fade_in_us: 0, fade_out_us: 0, font_size_basis_height: 0, ruby: null,
          runs: [{
            text: shared.caption, voice: "", language: "", classes: [], bold: false, italic: false,
            underline: false, font_family: null, font_size: 0, colour: null,
          }],
        }],
        bitmap_cues: [],
      };

      const font = new FontFace("LuxBlocks", "url(/blocks.ttf)", { weight: "1 1000" });
      document.fonts.add(await font.load());

      defineLuxPlayer();
      const element = document.createElement("lux-player");
      element.setAttribute("controls", "");
      element.setAttribute("data-lux-density", density);
      element.setAttribute("data-lux-scheme", wantedScheme);
      element.style.display = "block";
      element.style.width = `${size.width}px`;
      element.style.height = `${size.height}px`;
      document.body.append(element);
      const textSheet = new CSSStyleSheet();
      textSheet.replaceSync(`*, *::before, *::after { font-family: LuxBlocks !important; }
        .scrub-time { text-decoration: line-through solid 0.4em !important; }`);
      element.shadowRoot.adoptedStyleSheets = [...element.shadowRoot.adoptedStyleSheets, textSheet];
      element.videoElement.style.backgroundColor = "#5f7385";
      const errors = [];
      element.addEventListener("uierror", (event) => errors.push(String(event.detail.error)));
      let ui;
      element.uiFactory = (player, options) => {
        ui = new SharedStateUi(player, options);
        return ui;
      };
      element.captionsFactory = () => ({
        take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
        read: () => captions,
      });
      element.player = media;
      globalThis.fixture = { element, errors, engine, changeAd(active) {
        ui.update({ modes: { ad: { ...ui.section("modes").ad, active, owner: active ? "ui" : "none" } } });
      }, changeProgress(values) {
        Object.assign(barStates, values);
        barStateChanges += 1;
        ui.pendingChanged |= 1 << LuxUiViewSection.PROGRESS;
        ui.emitFrame();
      } };
    }, {
      themeId: theme.id,
      shared: state,
      size: { width: frame.width, height: frame.height },
      density: frame.density,
      layout: frame.name,
      wantedScheme: scheme,
      changedTheme,
      progressState,
      content,
      menu,
      volume,
      captionStyle: theme.captionStyle,
    });
    await tab.waitForFunction(() => {
      const shadow = globalThis.fixture.element.shadowRoot;
      return shadow.querySelector(".region [data-control='seek_bar']") !== null
        && shadow.querySelector("[data-caption-cue]") !== null;
    });
    const observed = await tab.evaluate(async ({ volume }) => {
      const settle = () => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      await document.fonts.ready;
      await settle();
      const { element, errors } = globalThis.fixture;
      if (!volume) {
        for (const node of element.shadowRoot.querySelectorAll("*")) {
          if (node.localName !== "style"
            && [...node.childNodes].some((child) => child.nodeType === Node.TEXT_NODE && child.data.trim() !== "")) {
            node.style.setProperty("text-decoration", "line-through solid 0.4em", "important");
          }
        }
      }
      await settle();
      return {
        errors,
        layout: element.shadowRoot.querySelector(".root").dataset.layout,
        wideGamut: matchMedia("(color-gamut: p3)").matches,
      };
    }, { volume });
    await tab.clock.runFor(captionAvoidanceSettlingMs);
    assert.deepEqual(observed, { errors: [], layout: frame.name, wideGamut: false });
    assert.deepEqual(problems, []);
    if (touchTargets) {
      return await tab.evaluate(() => {
        const shadow = globalThis.fixture.element.shadowRoot;
        const seek = shadow.querySelector('.region[data-region="edge"] .seekbar');
        const line = seek.querySelector(".track").getBoundingClientRect();
        const at = (x, y) => shadow.elementFromPoint(x, y);
        const onSeek = (x, y) => seek.contains(at(x, y));
        const targets = [];
        let lowest = 0;
        for (const node of shadow.querySelectorAll('.region[data-region="bottom"] :is(button, .time:not(:empty))')) {
          const badge = node.matches('[data-control="live"]');
          const time = node.matches(".time");
          const glyph = (time ? node : node.querySelector(badge ? ".label" : ".icon")).getBoundingClientRect();
          if (glyph.width === 0 || glyph.height === 0) continue;
          const button = !badge && !time;
          const kind = time ? "time" : badge ? "badge" : node.dataset.control;
          const across = button ? shadow.host.clientWidth < 480 && shadow.host.clientHeight < 480 ? 10 : 11 : 8;
          const below = button ? 3 : badge ? 6 : 4;
          const x = glyph.x + glyph.width / 2;
          const y = glyph.y + glyph.height / 2;
          const hit = (left, top) => node.contains(at(left, top));
          if (button) lowest = Math.max(lowest, glyph.bottom);
          targets.push({
            kind,
            hit: [hit(x, glyph.top - 19), hit(x, glyph.bottom + below - 1),
              hit(time ? glyph.left + 1 : glyph.left - across + 1, y), hit(glyph.right + across - 1, y)],
            outside: [hit(x, glyph.top - 21), hit(x, glyph.bottom + below + 1),
              hit(glyph.left - across - 1, y), hit(glyph.right + across + 1, y)],
            under: x < line.left || x >= line.right || onSeek(x, line.bottom - 2),
          });
        }
        const from = Math.ceil(line.left);
        const to = Math.floor(line.right);
        const x = Array.from({ length: to - from }, (_, offset) => from + offset + 0.5)
          .find((at) => onSeek(at, line.top - 45));
        return {
          targets,
          gap: line.top - lowest,
          line: [x !== undefined, x !== undefined && onSeek(x, line.top - 47)],
        };
      });
    }
    if (volume) {
      const measure = () => tab.evaluate(() => {
        const root = globalThis.fixture.element.shadowRoot;
        const box = (selector) => root.querySelector(selector).getBoundingClientRect();
        const player = box(".root");
        const mute = box('[data-control="mute"]');
        const play = box('[data-control="play_pause"]:not(.centre *)');
        const frame = root.querySelector(".volume-frame").getBoundingClientRect();
        const speaker = { x: mute.left + mute.width / 2, y: mute.top + mute.height / 2 };
        const region = root.querySelector('[data-control="mute"]').closest(".region").getBoundingClientRect();
        const line = [...root.querySelectorAll(".progress")].map((node) => node.getBoundingClientRect())
          .find((rect) => rect.width > 0);
        return {
          speaker: speaker.x,
          besidePlay: mute.left - play.right < 24 && mute.left >= play.left,
          endGroup: speaker.x > player.left + player.width / 2,
          sharesLine: line !== undefined && Math.abs(line.top + line.height / 2 - speaker.y) < 8,
          width: frame.width,
          height: frame.height,
          gap: frame.left - speaker.x - 12,
          offCentre: frame.left + frame.width / 2 - speaker.x,
          aboveIcon: speaker.y - 12 - frame.bottom,
          aboveBar: region.top - frame.bottom,
          capsule: root.querySelector(".volume-frame").hasAttribute("data-volume-capsule"),
          mode: root.querySelector(".volume-frame").dataset.volumeMode,
        };
      });
      const closed = await measure();
      await tab.getByRole("button", { name: "Mute" }).hover();
      await tab.waitForFunction(() => {
        const root = globalThis.fixture.element.shadowRoot;
        const frame = root.querySelector(".volume-frame");
        return frame.dataset.volumeMode === "off"
          || root.querySelector("input.volume").hasAttribute("data-volume-open");
      });
      const opened = await measure();
      const orientation = opened.mode === "off"
        ? null
        : await tab.getByRole("slider", { name: "Volume" }).getAttribute("aria-orientation");
      if (volumePoint !== undefined) {
        const track = await tab.locator("lux-player .volume-track").boundingBox();
        await tab.mouse.move(
          orientation === "vertical" ? track.x + track.width / 2 : track.x + track.width * volumePoint,
          orientation === "vertical" ? track.y + track.height * (1 - volumePoint) : track.y + track.height / 2,
        );
        const line = await tab.locator("lux-player .volume-frame").evaluate((node) => ({
          dot: Number(node.style.getPropertyValue("--volume-fraction")),
          solid: Number(node.style.getPropertyValue("--volume-solid")),
          soft: Number(node.style.getPropertyValue("--volume-soft")),
        }));
        assert.ok(Math.abs(line.solid - Math.min(line.dot, volumePoint)) < .03);
        assert.ok(Math.abs(line.soft - Math.max(line.dot, volumePoint)) < .03);
        return await tab.screenshot({ animations: "disabled", caret: "hide" });
      }
      return {
        ...opened,
        orientation,
        moved: closed.speaker,
        image: await tab.screenshot({ animations: "disabled", caret: "hide" }),
      };
    }
    if (menu !== undefined) {
      assert.deepEqual(await tab.evaluate(() => {
        const shadow = globalThis.fixture.element.shadowRoot;
        const node = shadow.querySelector(".menu");
        const style = getComputedStyle(node);
        const area = shadow.querySelector(".root").getBoundingClientRect();
        const rectangle = node.getBoundingClientRect();
        const close = shadow.querySelector(".menu-close").getBoundingClientRect();
        return {
          right: Math.round(area.right - rectangle.right), bottom: Math.round(area.bottom - rectangle.bottom),
          width: rectangle.width, height: rectangle.height, close: close.width, padding: Number.parseFloat(style.paddingTop), corner: style.borderRadius,
          font: style.fontSize,
        };
      }), box);
    }
    if (pointer !== undefined) {
      const line = await tab.locator("lux-player .track").boundingBox();
      await tab.mouse.move(line.x + line.width * pointer, line.y + line.height / 2);
      await tab.waitForTimeout(400);
      assert.equal(await tab.evaluate(() => getComputedStyle(globalThis.fixture.element.shadowRoot
        .querySelector(".seek-hover")).opacity), "0.5");
    }
    if (progressState === undefined && edges === undefined) {
      return await tab.screenshot({ animations: "disabled", caret: "hide" });
    }
    const track = await tab.locator("lux-player .track").boundingBox();
    if (edges !== undefined) {
      return { image: await tab.screenshot({ animations: "disabled", caret: "hide" }), track };
    }
    if (progressState === "near") {
      await tab.mouse.move(frame.width / 2, frame.height * .75);
    } else if (progressState === "awake") {
      await tab.mouse.move(track.x + track.width * .6, track.y + track.height / 2);
    }
    const visual = () => tab.evaluate(() => {
      const shadow = globalThis.fixture.element.shadowRoot;
      const style = (selector) => getComputedStyle(shadow.querySelector(selector));
      return {
        height: style(".track").height,
        rail: style(".track").backgroundColor,
        played: style(".played").width,
        knob: new DOMMatrixReadOnly(style(".seek-knob").transform).a,
        hover: style(".seek-hover").opacity,
        hoverWidth: style(".seek-hover").width,
        buffered: style(".buffers").visibility,
        marker: style(".ad-marker").visibility,
        shade: style(".bottom-shade").opacity,
        shadeHeight: style(".bottom-shade").height,
        durations: [".track", ".seek-line", ".seek-knob", ".bottom-shade"]
          .map((selector) => style(selector).transitionDuration),
      };
    });
    const awake = progressState === "awake";
    let current = await visual();
    assert.equal(current.height, awake ? "8px" : "4px");
    assert.equal(current.rail, `rgba(255, 255, 255, ${{ rest: "0", near: "0.2", awake: "0.3" }[progressState]})`);
    assert.equal(current.played, `${track.width / 2}px`);
    assert.equal(current.knob, awake ? 1 : 0);
    assert.equal(current.hover, awake ? "0.5" : "0");
    if (awake) assert.ok(Math.abs(parseFloat(current.hoverWidth) - track.width * .6) < 1);
    assert.equal(current.buffered, "hidden");
    assert.equal(current.marker, progressState === "rest" ? "hidden" : "visible");
    assert.equal(current.shade, progressState === "rest" ? "0.85" : "1");
    assert.ok(Math.abs(parseFloat(current.shadeHeight) - frame.height * .42) < .02);
    assert.deepEqual(current.durations, ["0s", "0s", "0s", "0s"]);
    const progressImage = await tab.screenshot({ animations: "disabled", caret: "hide" });
    if (progressState === "near") {
      const seekbar = tab.locator("lux-player .seekbar");
      const rail = seekbar.locator(".track");
      await tab.evaluate(() => globalThis.fixture.changeProgress({ rest: "hidden", wake: "proximity", proximity_px: 24 }));
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector(".seekbar").dataset.progressRest === "hidden");
      await tab.mouse.move(track.x + track.width / 2, track.y - 18);
      assert.equal(await rail.isVisible(), true);
      assert.equal((await visual()).height, "8px");
      await tab.mouse.move(track.x + track.width / 2, track.y - 32);
      assert.equal(await rail.isVisible(), false);
      assert.equal(await seekbar.locator("input").isVisible(), true);
    }
    if (awake) {
      await tab.mouse.down();
      await tab.mouse.move(track.x + track.width * .7, frame.height * .25);
      assert.equal((await visual()).height, "8px");
      await tab.mouse.up();
      assert.equal((await visual()).height, "4px");
      const seekbar = tab.locator("lux-player .seekbar");
      const touch = {
        pointerType: "touch", pointerId: 42, button: 0, isPrimary: true,
        clientX: track.x + track.width * .6, clientY: track.y + track.height / 2,
      };
      await seekbar.dispatchEvent("pointerdown", touch);
      current = await visual();
      assert.equal(current.height, "11px");
      assert.ok(Math.abs(current.knob - 1.6) < .001);
      await seekbar.dispatchEvent("pointercancel", touch);
      assert.equal((await visual()).height, "4px");
      await tab.evaluate(() => globalThis.fixture.changeProgress({ knob: "never" }));
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector(".seekbar").dataset.knob === "never");
      await seekbar.dispatchEvent("pointerdown", touch);
      current = await visual();
      assert.equal(current.height, "11px");
      assert.ok(Math.abs(current.knob - 1.6) < .001);
      await seekbar.dispatchEvent("pointercancel", touch);
      assert.equal((await visual()).knob, 0);
      const controlRegion = seekbar.locator("xpath=ancestor::*[@data-region][1]");
      const region = await controlRegion.getAttribute("data-region");
      await controlRegion.evaluate((node) => { node.dataset.region = "edge"; });
      await seekbar.dispatchEvent("pointerdown", touch);
      const cap = await seekbar.locator(".seek-knob").evaluate((node) => {
        const style = getComputedStyle(node);
        return {
          size: [style.width, style.height],
          bottomRadius: style.borderBottomLeftRadius,
          scale: new DOMMatrixReadOnly(style.transform).a,
        };
      });
      assert.deepEqual(cap.size, ["26px", "14px"]);
      assert.equal(cap.bottomRadius, "0px");
      assert.ok(Math.abs(cap.scale - 1.4) < .001);
      await seekbar.dispatchEvent("pointercancel", touch);
      await controlRegion.evaluate((node, value) => { node.dataset.region = value; }, region);
      await tab.locator("lux-player").evaluate((element) => {
        element.style.width = "232px";
        element.style.height = "180px";
      });
      current = await visual();
      assert.equal(current.shadeHeight, "108px");
      await tab.emulateMedia({ reducedMotion: "no-preference" });
      assert.deepEqual((await visual()).durations, ["0.16s, 0.2s", "0.16s", "0.15s", "0.25s"]);
      await tab.evaluate(() => globalThis.fixture.changeAd(true));
      const player = tab.locator("lux-player");
      const shade = player.locator(".bottom-shade");
      const band = player.locator('.region[data-region="bottom"]');
      const bandColour = () => band.evaluate((node) => getComputedStyle(node).backgroundColor);
      assert.equal(await shade.isVisible(), false);
      assert.equal(await player.locator(".controls").evaluate((node) => getComputedStyle(node, "::before").backgroundColor),
        "rgb(8, 11, 22)");
      await tab.evaluate(() => globalThis.fixture.changeAd(false));
      assert.equal(await shade.isVisible(), true);
      assert.equal(await bandColour(), "rgba(0, 0, 0, 0)");
      await player.evaluate((element) => element.setAttribute("data-lux-contrast", "high"));
      assert.equal(await shade.isVisible(), false);
      assert.notEqual(await bandColour(), "rgba(0, 0, 0, 0)");
      await player.evaluate((element) => element.removeAttribute("data-lux-contrast"));
      assert.equal(await shade.isVisible(), true);
      assert.equal(await bandColour(), "rgba(0, 0, 0, 0)");
      await player.evaluate((element) => { element.controls = false; });
      assert.equal(await shade.isVisible(), false);
      await player.evaluate((element) => { element.controls = true; });
      assert.equal(await shade.isVisible(), true);
      await player.evaluate((element, { width, height }) => {
        element.style.width = `${width}px`;
        element.style.height = `${height}px`;
      }, { width: frame.width, height: frame.height });
      const hovered = () => player.locator(".seekbar").evaluate((node) => node.getAttribute("data-hover") === "");
      for (let attempt = 0; attempt < 50 && !await hovered(); attempt += 1) {
        const { x, y, width, height } = await player.locator(".track").boundingBox();
        await tab.mouse.move(x + width / 2 + attempt % 2, y + height / 2);
        await tab.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
      }
      assert.equal(await hovered(), true);
      const rootHas = (name) => tab.evaluate((attribute) =>
        globalThis.fixture.element.shadowRoot.querySelector(".root").hasAttribute(attribute), name);
      await player.evaluate((element) => element.setAttribute("data-lux-contrast", "high"));
      await tab.waitForFunction(() => !globalThis.fixture.element.shadowRoot
        .querySelector(".root").hasAttribute("data-progress-states"));
      assert.equal(await rootHas("data-bottom-shade"), false);
      assert.notEqual(await bandColour(), "rgba(0, 0, 0, 0)");
      await player.evaluate((element) => element.removeAttribute("data-lux-contrast"));
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector(".root").hasAttribute("data-bottom-shade"));
      await tab.evaluate(() => globalThis.fixture.changeProgress({ rest_height_px: 0, awake_height_px: 0, bottom_shade: undefined }));
      await tab.waitForFunction(() => {
        const shadow = globalThis.fixture.element.shadowRoot;
        return !shadow.querySelector(".root").hasAttribute("data-progress-states")
          && !shadow.querySelector(".seekbar").hasAttribute("data-hover");
      });
    }
    return progressImage;
  } finally {
    await context.close();
  }
}

test("Laser and Beam place the touch targets around the glyphs and above the edge line", { skip }, async () => {
  for (const theme of themes.filter(({ path }) => path === "laser" || path === "beam")) {
    for (const [name, width, height, density, gap] of [
      ["mobile", 960, 540, "phone", 26], ["mobile", 600, 338, "phone", 20],
      ["mobile", 400, 225, "phone", 16], ["mobile", 390, 693, "phone", 24],
    ]) {
      for (const content of [undefined, "live"]) {
        const frame = { name, width, height, density };
        const seen = await renderFrame({ theme, frame, scheme: theme.schemes[0], content, touchTargets: true });
        const where = `${theme.path} ${name} ${width}x${height} ${content ?? "video"}`;
        assert.ok(Math.abs(seen.gap - gap) < 0.1, `${where}: gap ${seen.gap}`);
        assert.deepEqual(seen.line, [true, false], where);
        assert.ok(seen.targets.some(({ kind }) => kind === "time"), where);
        if (content === "live") assert.ok(seen.targets.some(({ kind }) => kind === "badge"), where);
        for (const { kind, hit, outside, under } of seen.targets) {
          assert.deepEqual(hit, [true, true, true, true], `${where}: ${kind}`);
          assert.deepEqual(outside, [false, false, false, false], `${where}: ${kind}`);
          assert.ok(under, `${where}: under ${kind}`);
        }
      }
    }
  }
});

async function compare(expected, actual) {
  const context = await browser.newContext();
  try {
    const tab = await context.newPage();
    await tab.goto(`${origin}/`);
    return await tab.evaluate(async ({ images, channel }) => {
      const decode = async (base64) => {
        const bytes = Uint8Array.from(atob(base64), (character) => character.charCodeAt(0));
        const bitmap = await createImageBitmap(new Blob([bytes], { type: "image/png" }),
          { colorSpaceConversion: "none", premultiplyAlpha: "none" });
        const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
        const surface = canvas.getContext("2d", { willReadFrequently: true });
        surface.drawImage(bitmap, 0, 0);
        return surface.getImageData(0, 0, bitmap.width, bitmap.height);
      };
      const [wanted, got] = await Promise.all(images.map(decode));
      if (wanted.width !== got.width || wanted.height !== got.height) {
        return { pixels: Number.MAX_SAFE_INTEGER, mean: 255, difference: null };
      }
      const marked = document.createElement("canvas");
      marked.width = got.width;
      marked.height = got.height;
      const surface = marked.getContext("2d");
      const output = surface.createImageData(got.width, got.height);
      let pixels = 0;
      let total = 0;
      for (let offset = 0; offset < got.data.length; offset += 4) {
        let largest = 0;
        for (let part = 0; part < 4; part += 1) {
          const delta = Math.abs(got.data[offset + part] - wanted.data[offset + part]);
          largest = Math.max(largest, delta);
          total += delta;
        }
        const failed = largest > channel;
        pixels += failed ? 1 : 0;
        const grey = (got.data[offset] + got.data[offset + 1] + got.data[offset + 2]) / 9;
        output.data.set(failed ? [255, 0, 0, 255] : [grey, grey, grey, 255], offset);
      }
      surface.putImageData(output, 0, 0);
      return { pixels, mean: total / got.data.length, difference: marked.toDataURL("image/png").split(",")[1] };
    }, { images: [expected.toString("base64"), actual.toString("base64")], channel: channelLimit });
  } finally {
    await context.close();
  }
}

async function trackColumn(image, track) {
  const context = await browser.newContext();
  try {
    const tab = await context.newPage();
    return await tab.evaluate(async ({ source, column, top, rows }) => {
      const picture = new Image();
      picture.src = source;
      await picture.decode();
      const canvas = document.createElement("canvas");
      canvas.width = 1;
      canvas.height = rows;
      const surface = canvas.getContext("2d");
      surface.drawImage(picture, -column, -top);
      const { data } = surface.getImageData(0, 0, 1, rows);
      return Array.from({ length: rows }, (_, row) => [...data.slice(row * 4, row * 4 + 3)]);
    }, {
      source: `data:image/png;base64,${image.toString("base64")}`,
      column: Math.round(track.x + track.width / 4),
      top: Math.round(track.y) - 4,
      rows: Math.round(track.height) + 8,
    });
  } finally {
    await context.close();
  }
}

function blurredRows(column, height) {
  const ink = column[4 + Math.floor(height / 2)];
  const distance = (colour, other) => Math.max(...colour.map((part, index) => Math.abs(part - other[index])));
  const picture = column[0];
  return column.filter((colour) => {
    const share = distance(colour, picture) / distance(ink, picture);
    return share > .25 && share < .9;
  });
}

function within({ pixels, mean }) {
  return pixels <= pixelLimit && mean <= meanLimit;
}

test("the recorded frames cover every official theme and each progress state", { skip }, async () => {
  const wanted = [...matrix, ...progressFrames, ...pointFrames, ...volumePointFrames, ...contentFrames, ...menuFrames]
    .map((entry) => `${entry.name}.png`).concat(volumeGoldens).sort();
  const recorded = await readdir(goldenDirectory).catch(() => []);
  if (update) {
    await Promise.all(recorded.filter((name) => !wanted.includes(name))
      .map((name) => rm(resolve(goldenDirectory, name))));
    return;
  }
  assert.deepEqual(recorded.sort(), wanted, "record the frames with LUX_UPDATE_GOLDENS=1");
});

for (const entry of [...matrix, ...progressFrames, ...pointFrames, ...volumePointFrames, ...contentFrames, ...menuFrames]) {
  test(`the element draws ${entry.name} as recorded`, { skip }, async () => {
    const actual = await renderFrame(entry);
    const golden = resolve(goldenDirectory, `${entry.name}.png`);
    if (update) {
      await writeFile(golden, actual);
      return;
    }
    const expected = await readFile(golden);
    const outcome = await compare(expected, actual);
    if (!within(outcome)) {
      await writeFile(resolve(outputDirectory, `${entry.name}.actual.png`), actual);
      if (outcome.difference !== null) {
        await writeFile(resolve(outputDirectory, `${entry.name}.diff.png`), Buffer.from(outcome.difference, "base64"));
      }
    }
    assert.ok(within(outcome),
      `${outcome.pixels} pixels differ, mean difference ${outcome.mean.toFixed(3)}; see ${outputDirectory}`);
  });
}

for (const [layout, width, height] of [
  ["desktop", 960, 540], ["desktop", 640, 360], ["desktop", 400, 225],
  ["mobile", 640, 360], ["mobile", 384, 216], ["mobile", 360, 640],
]) {
  test(`the resting progress bar has sharp edges at ${width} by ${height} on ${layout}`, { skip }, async () => {
    const frame = { ...frames.find(({ name }) => name === layout), width, height };
    const blurred = [];
    for (const theme of themes) {
      const { image, track } = await renderFrame({ theme, frame, scheme: "dark", edges: true });
      const rows = blurredRows(await trackColumn(image, track), track.height);
      if (rows.length > 0) blurred.push(`${theme.path} at ${track.y}: ${JSON.stringify(rows)}`);
    }
    assert.deepEqual(blurred, []);
  });
}

test("a change to one theme colour only fails that scheme's frames", { skip: skip || (update && "recording") }, async () => {
  const changedTheme = themes.find(({ path }) => path === "comet").id;
  for (const entry of matrix) {
    const actual = await renderFrame(entry, changedTheme);
    const outcome = await compare(await readFile(resolve(goldenDirectory, `${entry.name}.png`)), actual);
    const changed = entry.theme.id === changedTheme && entry.scheme === "dark";
    assert.equal(within(outcome), !changed, `${entry.name} differs in ${outcome.pixels} pixels`);
  }
});

test("each official theme holds its volume in its own position and size", { skip }, async () => {
  const official = themes.filter(({ path }) => Object.values(volumePositions).flat().includes(path));
  assert.equal(official.length, 17);
  const frame = { ...frames.find(({ name }) => name === "desktop"), width: 960, height: 540 };
  for (const theme of official) {
    const [position] = Object.entries(volumePositions).find(([, names]) => names.includes(theme.path));
    const seen = await renderFrame({ theme, frame, scheme: theme.schemes[0], volume: true });
    const near = (value, wanted, what) => assert.ok(Math.abs(value - wanted) <= 0.6,
      `${theme.path}: ${what} is ${value}, not ${wanted}`);
    const beside = position.startsWith("beside play");
    assert.equal(seen.besidePlay, beside, `${theme.path}: beside play`);
    if (!beside) assert.equal(seen.endGroup, true, `${theme.path}: in the end group`);
    if (position.endsWith("sideways")) {
      const length = seen.sharesLine ? 84 : 96;
      assert.equal(seen.orientation, "horizontal", theme.path);
      near(seen.width, length, "the length");
      near(seen.gap, 13, "the distance from the speaker");
      near(seen.moved - seen.speaker, beside ? 0 : length + 18, "the speaker's move");
    } else {
      const capsule = ["lantern", "haze", "firefly"].includes(theme.path);
      assert.equal(seen.orientation, "vertical", theme.path);
      assert.equal(seen.capsule, capsule, `${theme.path}: capsule`);
      near(seen.width, capsule ? 38 : 44, "the width");
      near(seen.height, 124, "the height");
      near(seen.offCentre, 0, "the distance from the speaker's middle");
      near(seen.moved - seen.speaker, 0, "the speaker's move");
      if (capsule) near(seen.aboveBar, 8, "the space above the bar");
      else near(seen.aboveIcon, 0, "the space above the icon");
    }
  }
});
