import assert from "node:assert/strict";
import { execFile } from "node:child_process";
import { readFile, readdir } from "node:fs/promises";
import { createServer } from "node:http";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { extname, join, resolve } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";
import { promisify } from "node:util";

import { buildDemo, repositoryRoot, themeCatalogue } from "../demo/build.mjs";
import { checkPreset } from "../demo/check-presets.mjs";
import { contextOptions } from "../demo/profiles.mjs";
import { runSmoke } from "../demo/smoke.mjs";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}
const withWasm = process.env.LUX_TEST_WASM_BINDINGS === "1";
const withGuideThemes = withWasm && process.env.LUX_TEST_GUIDE_THEMES === "1";
const themes = themeCatalogue();
const demoPresets = JSON.parse(await readFile(new URL("../demo/presets.json", import.meta.url), "utf8"));
const presetCount = demoPresets.length;

const types = new Map([
  [".html", "text/html"],
  [".mjs", "text/javascript"],
  [".css", "text/css"],
  [".json", "application/json"],
  [".svg", "image/svg+xml"],
  [".wasm", "application/wasm"],
  [".m3u8", "application/vnd.apple.mpegurl"],
  [".ts", "video/mp2t"],
]);
const fakePlayer = fileURLToPath(new URL("./fake-media-player.mjs", import.meta.url));
const clipFile = fileURLToPath(new URL("../../../test/umbra/demux/fixtures/webm_vp9_opus.webm", import.meta.url));
const captionBody = "WEBVTT\n\n00:00:00.000 --> 00:00:30.000\nSideloaded from the demo page\n";

const fakeMain = `
import { startDemo } from "./demo.mjs";
import { FakeMediaPlayer } from "/fake.mjs";

const stalled = globalThis.location.search.includes("stall");

class DemoPlayer extends FakeMediaPlayer {
  play() {
    if (!stalled) {
      this.currentTime = 1;
    }
    return super.play();
  }

  setSetting(key, value) {
    this.settings[key] = value;
    this.calls.push(["setSetting", key, value]);
  }

  fail(code) {
    this.dispatchEvent(new CustomEvent("error", { detail: { type: "error", error: { code } } }));
  }
}

const fakeAds = globalThis.location.search.includes("fake-ads");
const adPlayers = [];
const presets = await (await fetch("./presets.json")).json();
const themes = await (await fetch("./themes.json")).json();
if (globalThis.location.search.includes("plain")) {
  themes[1] = { ...themes[1], options: [] };
}
const player = new DemoPlayer({
  "ui.controls.auto_hide_ms": 3000,
  "ui.controls.seek_step_ms": 5000,
  "ui.controls.volume_step": 0.05,
  "ui.keyboard_shortcuts.enabled": true,
  "ui.spatial_navigation": "auto",
});
globalThis.fixture = { player, adPlayers, opened: [] };
const createPlayer = () => {
  const ad = new DemoPlayer();
  ad.dispose = () => ad.calls.push(["dispose"]);
  adPlayers.push(ad);
  return ad;
};
globalThis.demo = await startDemo({
  document,
  location: globalThis.location,
  history: globalThis.history,
  storage: globalThis.localStorage,
  presets,
  themes,
  loadEngine: async () => ({ player, label: "single-threaded", createPlayer: fakeAds ? createPlayer : undefined }),
  openLink: (href) => globalThis.fixture.opened.push(href),
});
`;

let browser;
let server;
let origin;
let output;
let mode = "fake";

before(async () => {
  output = mkdtempSync(join(tmpdir(), "lux-demo-browser-"));
  const root = join(output, "demo");
  buildDemo({
    output: root,
    engine: withWasm ? resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web") : null,
  });
  server = createServer(async (request, response) => {
    const path = request.url.split("?")[0];
    if (path === "/media/clip.webm") {
      const body = await readFile(clipFile);
      const range = /^bytes=(\d+)-(\d*)$/.exec(request.headers.range ?? "");
      if (range) {
        const first = Number(range[1]);
        const last = Math.min(range[2] === "" ? body.length - 1 : Number(range[2]), body.length - 1);
        response.writeHead(206, {
          "content-type": "video/webm",
          "accept-ranges": "bytes",
          "content-range": `bytes ${first}-${last}/${body.length}`,
        }).end(body.subarray(first, last + 1));
      } else {
        response.writeHead(200, { "content-type": "video/webm", "accept-ranges": "bytes" }).end(body);
      }
      return;
    }
    if (path === "/media/captions.vtt") {
      response.writeHead(200, { "content-type": "text/vtt" }).end(captionBody);
      return;
    }
    if (path === "/fake.mjs") {
      response.writeHead(200, { "content-type": "text/javascript" }).end(await readFile(fakePlayer));
      return;
    }
    if (path === "/demo/main.mjs" && mode === "fake") {
      response.writeHead(200, { "content-type": "text/javascript" }).end(fakeMain);
      return;
    }
    if (path === "/demo/startup-error/") {
      response.writeHead(200, { "content-type": "text/html" }).end(`
        <script src="/demo/missing-engine.mjs?probe=private" type="module"></script>
        <script src="/demo/disconnected-engine.mjs" type="module"></script>
        <script>throw new Error("Demo startup failed")</script>
      `);
      return;
    }
    if (path === "/demo/disconnected-engine.mjs") {
      request.socket.destroy();
      return;
    }
    const relative = path === "/demo/" ? "/demo/index.html" : path;
    if (relative.startsWith("/demo/") && !relative.includes("..")) {
      try {
        const body = await readFile(join(output, relative));
        response.writeHead(200, { "content-type": types.get(extname(relative)) ?? "application/octet-stream" }).end(body);
        return;
      } catch {
        response.writeHead(404).end();
        return;
      }
    }
    response.writeHead(404).end();
  });
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  browser = await playwright[browserName].launch({ headless: true });
});

after(async () => {
  await browser?.close();
  if (server?.listening) {
    server.closeAllConnections();
    await new Promise((resolveClose) => server.close(resolveClose));
  }
  if (output) {
    rmSync(output, { recursive: true, force: true });
  }
});

async function open(suffix = "", { options = {}, engine = "fake" } = {}) {
  mode = engine;
  const context = await browser.newContext(options);
  const page = await context.newPage();
  const errors = [];
  page.on("pageerror", (error) => errors.push(error.message));
  await page.goto(`${origin}/demo/${suffix}`);
  await page.waitForSelector("html[data-demo=ready]");
  return { context, page, errors };
}

async function withDemo(suffix, config, body) {
  const session = await open(suffix, config);
  try {
    await body(session);
    assert.deepEqual(session.errors, []);
  } finally {
    await session.context.close();
  }
}

const calls = (page) => page.evaluate(() => globalThis.fixture.player.calls);
const location = (page) => page.evaluate(() => globalThis.location.href);

const phones = [["an iPhone", "iphone"], ["an Android phone", "android"]];

test("the page lists every preset with its source and terms", async () => {
  await withDemo("", {}, async ({ page }) => {
    const presets = JSON.parse(await readFile(join(output, "demo/presets.json"), "utf8"));
    const buttons = page.locator("#preset-list button[data-preset]");
    assert.equal(await buttons.count(), presets.length);
    for (const preset of presets) {
      const item = page.locator(`#preset-list li:has(button[data-preset="${preset.id}"])`);
      assert.equal(await item.locator("button").innerText(), preset.title);
      assert.equal(await item.locator("details p").textContent(), preset.terms);
      assert.equal(await item.locator("details a").getAttribute("href"), preset.source);
    }
    assert.equal(await page.locator("html").getAttribute("data-engine"), "ready");
    assert.match(await page.locator("#engine-status").innerText(), /ready \(single-threaded\)/);
  });
});

test("choosing a preset loads and plays it and writes a permalink", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator('button[data-preset="big-buck-bunny-dash"]').click();
    const recorded = await calls(page);
    assert.deepEqual(recorded[0], ["src", "https://dash.akamaized.net/akamai/bbb_30fps/bbb_30fps.mpd"]);
    assert.deepEqual(recorded.at(-1), ["play"]);
    assert.equal(await page.locator("#source-input").inputValue(), "https://dash.akamaized.net/akamai/bbb_30fps/bbb_30fps.mpd");
    assert.equal(await page.locator("#source-kind").innerText(), "dash");
    assert.equal(await page.locator('button[data-preset="big-buck-bunny-dash"]').getAttribute("aria-pressed"), "true");
    assert.equal(await page.locator('button[data-preset="flower-progressive"]').getAttribute("aria-pressed"), "false");
    assert.equal(new URL(await location(page)).search, "?preset=big-buck-bunny-dash");
    assert.equal(await page.locator("#permalink").inputValue(), await location(page));
  });
});

test("submitting an address plays it, and bad addresses explain themselves", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator("#source-input").fill("https://media.example/live/master.m3u8?a=1&b=2");
    await page.locator("#source-input").press("Enter");
    const recorded = await calls(page);
    assert.deepEqual(recorded[0], ["src", "https://media.example/live/master.m3u8?a=1&b=2"]);
    assert.equal(await page.locator("#source-kind").innerText(), "hls");
    assert.deepEqual(readSelectionFrom(await location(page)), { preset: null, src: "https://media.example/live/master.m3u8?a=1&b=2" });

    await page.locator("#source-input").fill("ftp://media.example/a.mp4");
    await page.locator("button[type=submit]").click();
    assert.match(await page.locator("#message").innerText(), /Only http and https/);
    assert.equal(await page.locator("#source-input").getAttribute("aria-invalid"), "true");
    assert.equal((await calls(page)).filter(([name]) => name === "src").length, 1);

    await page.locator("#source-input").fill("");
    await page.locator("button[type=submit]").click();
    assert.match(await page.locator("#message").innerText(), /Enter the address/);
  });
});

function readSelectionFrom(href) {
  const parameters = new URL(href).searchParams;
  return { preset: parameters.get("preset"), src: parameters.get("src") };
}

const subtitleCalls = (page) => calls(page).then((recorded) => recorded.filter(([name]) => name === "addTextTrackFromUrl"));
const trackState = (page) => page.evaluate(() => globalThis.fixture.player.tracks.map((track) => ({ mode: track.mode, disposed: track.disposed })));

test("a subtitle address is sideloaded as a showing track after the stream and kept in the permalink", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator("#source-input").fill("https://media.example/a.mp4");
    await page.locator("#subtitle-input").fill(" https://media.example/subs/English%20SDH.vtt ");
    await page.locator("button[type=submit]").click();
    const recorded = await calls(page);
    assert.deepEqual(recorded.map(([name]) => name), ["src", "addTextTrackFromUrl", "play"]);
    assert.deepEqual(recorded[1], ["addTextTrackFromUrl", "https://media.example/subs/English%20SDH.vtt", 0, "English SDH.vtt", ""]);
    assert.deepEqual(await trackState(page), [{ mode: 2, disposed: false }]);
    const url = new URL(await location(page));
    assert.equal(url.searchParams.get("src"), "https://media.example/a.mp4");
    assert.equal(url.searchParams.get("sub"), "https://media.example/subs/English%20SDH.vtt");
    assert.equal(await page.locator("#permalink").inputValue(), url.href);
  });
});

test("playing without a subtitle address adds no track and drops the old subtitle from the permalink", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator("#source-input").fill("https://media.example/a.mp4");
    await page.locator("#subtitle-input").fill("https://media.example/en.srt");
    await page.locator("button[type=submit]").click();
    assert.equal((await subtitleCalls(page)).length, 1);
    await page.locator("#subtitle-input").fill("");
    await page.locator("button[type=submit]").click();
    assert.equal((await subtitleCalls(page)).length, 1);
    assert.equal(new URL(await location(page)).searchParams.has("sub"), false);
  });
});

test("choosing a preset clears the subtitle address", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator("#source-input").fill("https://media.example/a.mp4");
    await page.locator("#subtitle-input").fill("https://media.example/en.srt");
    await page.locator("button[type=submit]").click();
    await page.locator('button[data-preset="flower-progressive"]').click();
    assert.equal(await page.locator("#subtitle-input").inputValue(), "");
    assert.equal((await subtitleCalls(page)).length, 1);
    assert.equal(new URL(await location(page)).search, "?preset=flower-progressive");
  });
});

test("the subtitles of the previous source never stay", async () => {
  await withDemo("", {}, async ({ page }) => {
    const attached = () => page.evaluate(() => globalThis.fixture.player.tracks.map((track) => track.url));
    const submit = async (source, subtitle) => {
      await page.locator("#source-input").fill(source);
      await page.locator("#subtitle-input").fill(subtitle);
      await page.locator("button[type=submit]").click();
    };
    for (let round = 0; round < 3; round += 1) {
      await submit("https://media.example/a.mp4", "https://media.example/a.vtt");
      assert.deepEqual(await attached(), ["https://media.example/a.vtt"]);
    }
    await submit("https://media.example/b.mp4", "https://media.example/b.vtt");
    assert.deepEqual(await attached(), ["https://media.example/b.vtt"]);
    await page.evaluate(() => { globalThis.fixture.player.tracks.length = 0; });
    await submit("https://media.example/c.mp4", "https://media.example/c.vtt");
    assert.deepEqual(await attached(), ["https://media.example/c.vtt"]);
    await page.locator('button[data-preset="flower-progressive"]').click();
    assert.deepEqual(await attached(), []);
  });
});

test("a bad subtitle address is explained and nothing is loaded", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator("#source-input").fill("https://media.example/a.mp4");
    await page.locator("#subtitle-input").fill("ftp://media.example/en.srt");
    await page.locator("button[type=submit]").click();
    assert.match(await page.locator("#message").innerText(), /Only http and https subtitle addresses/);
    assert.equal(await page.locator("#subtitle-input").getAttribute("aria-invalid"), "true");
    assert.equal(await page.locator("#source-input").getAttribute("aria-invalid"), null);
    assert.deepEqual(await calls(page), []);
  });
});

test("a permalink with a subtitle address reproduces the subtitle without playing", async () => {
  await withDemo("?src=https%3A%2F%2Fmedia.example%2Fa.mp4&sub=https%3A%2F%2Fmedia.example%2Fen.vtt", {}, async ({ page }) => {
    assert.deepEqual((await calls(page)).map(([name]) => name), ["src", "addTextTrackFromUrl"]);
    assert.equal(await page.locator("#subtitle-input").inputValue(), "https://media.example/en.vtt");
    assert.equal(new URL(await page.locator("#permalink").inputValue()).searchParams.get("sub"), "https://media.example/en.vtt");
  });
  await withDemo("?src=https%3A%2F%2Fmedia.example%2Fa.mp4&sub=javascript%3Aalert(1)", {}, async ({ page }) => {
    assert.deepEqual((await calls(page)).map(([name]) => name), ["src"]);
    assert.equal(await page.locator("#subtitle-input").inputValue(), "javascript:alert(1)");
    assert.match(await page.locator("#message").innerText(), /Only http and https subtitle addresses/);
  });
});

test("a failure to add the subtitle track is shown and does not stop the stream", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.evaluate(() => {
      globalThis.fixture.player.addTextTrackFromUrl = () => { throw new Error("no subtitle loader"); };
    });
    await page.locator("#source-input").fill("https://media.example/a.mp4");
    await page.locator("#subtitle-input").fill("https://media.example/en.vtt");
    await page.locator("button[type=submit]").click();
    assert.match(await page.locator("#message").innerText(), /subtitles could not be added: no subtitle loader/);
    assert.deepEqual((await calls(page)).map(([name]) => name), ["src", "play"]);
  });
});

test("a permalink reproduces the stream and the settings", async () => {
  await withDemo("?src=https%3A%2F%2Fmedia.example%2Fa.mpd#set.abr.enabled=false&set.buffer.forward_goal_ms=45000", {}, async ({ page }) => {
    assert.deepEqual((await calls(page)).filter(([name]) => name === "src"), [["src", "https://media.example/a.mpd"]]);
    assert.equal(await page.locator("#source-input").inputValue(), "https://media.example/a.mpd");
    const applied = (await calls(page)).filter(([name]) => name === "setSetting");
    assert.deepEqual(applied.map(([, key, value]) => [key, value]).sort(), [["abr.enabled", false], ["buffer.forward_goal_ms", 45000]]);
    assert.equal(await page.locator('.lux-setting[data-key="abr.enabled"] input[type=checkbox]').isChecked(), false);
    assert.equal(await page.locator('.lux-setting[data-key="buffer.forward_goal_ms"] input[type=number]').inputValue(), "45000");
    const permalink = await page.locator("#permalink").inputValue();
    assert.equal(new URL(permalink).searchParams.get("src"), "https://media.example/a.mpd");
    assert.deepEqual([...new URLSearchParams(new URL(permalink).hash.slice(1))].sort(), [["set.abr.enabled", "false"], ["set.buffer.forward_goal_ms", "45000"]]);
  });
});

const themeSettings = async (page) => (await calls(page))
  .filter(([name, key]) => name === "setSetting" && key.startsWith("ui.theme."))
  .map(([, key, value]) => [key, value]);

test("the theme switcher sets the theme and keeps it in the permalink", async () => {
  await withDemo("", {}, async ({ page }) => {
    const select = page.getByLabel("Theme", { exact: true });
    const names = await select.locator("option").allInnerTexts();
    assert.equal(themes.length, 17);
    assert.equal(themes[0].id, "cat.lux.theme.dawn");
    assert.deepEqual(names, themes.map(({ name }) => name));
    assert.doesNotMatch(names.join("\n"), /\b(?:classic|edge|inline)\b/i);
    assert.equal(await select.inputValue(), "cat.lux.theme.dawn");
    await select.selectOption(themes[1].id);
    await page.waitForFunction((id) => globalThis.location.hash.includes(id), themes[1].id);
    await select.selectOption(themes[0].id);
    await page.waitForFunction(() => !globalThis.location.hash.includes("ui.theme.id"));
    assert.deepEqual(await themeSettings(page), [["ui.theme.id", themes[1].id], ["ui.theme.id", ""]]);
  });
});

test("a permalink with a theme selects it in the switcher", async () => {
  await withDemo(`#set.ui.theme.id=${themes[2].id}`, {}, async ({ page }) => {
    assert.equal(await page.getByLabel("Theme", { exact: true }).inputValue(), themes[2].id);
    assert.deepEqual(await themeSettings(page), [["ui.theme.id", themes[2].id]]);
  });
});

test("theme options and preview settings round-trip and reset without changing the stream", async () => {
  const laser = themes.find(({ id }) => id === "cat.lux.theme.laser");
  let link;
  await withDemo("", { options: contextOptions("iphone") }, async ({ page }) => {
    await page.locator('button[data-preset="av-markers"]').click();
    const select = page.getByLabel("Theme", { exact: true });
    const previous = page.getByRole("button", { name: "Previous theme" });
    const next = page.getByRole("button", { name: "Next theme" });
    await previous.focus();
    await page.keyboard.press("ArrowRight");
    await page.keyboard.press("ArrowRight");
    assert.equal(await next.evaluate((button) => button === document.activeElement), true);
    await page.keyboard.press("Enter");
    assert.equal(await select.inputValue(), themes[1].id);
    await previous.click();
    await previous.click();
    assert.equal(await select.inputValue(), themes.at(-1).id);
    await select.selectOption(laser.id);
    assert.equal(await page.getByLabel("Controls", { exact: true }).inputValue(), "theme");
    assert.equal(await page.getByLabel("Fill", { exact: true }).inputValue(), "theme");
    await page.getByLabel("Controls", { exact: true }).selectOption("always");
    await page.getByLabel("Fill", { exact: true }).selectOption("ambient");
    await select.selectOption(themes[0].id);
    assert.equal(await page.getByLabel("Controls", { exact: true }).inputValue(), "always");
    assert.equal(await page.getByLabel("Fill", { exact: true }).inputValue(), "ambient");
    await select.selectOption(laser.id);
    assert.equal(await page.getByLabel("Controls", { exact: true }).inputValue(), "always");
    assert.equal(await page.getByLabel("Fill", { exact: true }).inputValue(), "ambient");

    const skip = page.getByLabel("Skip seconds");
    await skip.fill("12.5");
    await skip.press("ArrowLeft");
    await skip.press("Shift+ArrowLeft");
    assert.equal(await skip.evaluate((input) => input === document.activeElement), true);
    await skip.press("Tab");
    assert.equal(await page.getByLabel("Allow statistics").isChecked(), true);
    await page.getByLabel("Allow statistics").uncheck();
    await page.getByLabel("Allow error details").check();
    await page.getByLabel("Slide to fullscreen").check();
    await page.getByLabel("Phone fullscreen orientation").selectOption("none");
    await page.waitForFunction(() => globalThis.location.hash.includes("lock_orientation=none"));
    const url = new URL(await page.locator("#permalink").inputValue());
    link = url.search + url.hash;
    assert.equal(url.searchParams.get("preset"), "av-markers");
    const applied = new Map((await calls(page)).filter(([name]) => name === "setSetting")
      .map(([, key, value]) => [key, value]));
    assert.equal(applied.get("ui.controls.seek_step_ms"), 12500);
    assert.equal(applied.get("ui.statistics.enabled"), false);
    assert.equal(applied.get("ui.error.details"), true);
    assert.equal(applied.get("ui.fullscreen.swipe_gesture"), true);
    assert.equal(applied.get("ui.fullscreen.lock_orientation"), "none");
    assert.deepEqual(applied.get("ui.theme.options"), ["controls=always", "fill=ambient"]);

    await page.getByRole("button", { name: "Reset preview settings" }).click();
    await page.waitForFunction(() => globalThis.location.hash === "");
    assert.equal(await select.inputValue(), themes[0].id);
    assert.equal(await skip.inputValue(), "5");
    assert.equal(await page.getByLabel("Allow statistics").isChecked(), true);
    assert.equal(await page.getByLabel("Allow error details").isChecked(), false);
    assert.equal(await page.getByLabel("Slide to fullscreen").isChecked(), false);
    assert.equal(await page.getByLabel("Phone fullscreen orientation").inputValue(), "content");
    assert.equal(await page.evaluate(() => globalThis.fixture.player.currentTime), 1);
    assert.equal((await calls(page)).filter(([name]) => name === "play").length, 1);
    assert.equal((await calls(page)).filter(([name]) => name === "src").length, 1);
    await page.locator('button[data-preset="flower-progressive"]').click();
    assert.deepEqual((await calls(page)).filter(([, key]) => key === "engine.output_path")
      .map(([, , value]) => value), ["mse", "auto"]);
  });
  await withDemo(link, {}, async ({ page }) => {
    assert.equal(await page.getByLabel("Theme", { exact: true }).inputValue(), laser.id);
    assert.equal(await page.getByLabel("Controls", { exact: true }).inputValue(), "always");
    assert.equal(await page.getByLabel("Fill", { exact: true }).inputValue(), "ambient");
    assert.equal(await page.getByLabel("Skip seconds").inputValue(), "12.5");
    assert.equal(await page.getByLabel("Allow statistics").isChecked(), false);
    assert.equal(await page.getByLabel("Allow error details").isChecked(), true);
    assert.equal(await page.getByLabel("Slide to fullscreen").isChecked(), true);
    assert.equal(await page.getByLabel("Phone fullscreen orientation").inputValue(), "none");
  });
});

test("a theme without options shows no option controls", async () => {
  await withDemo("?plain", {}, async ({ page }) => {
    const select = page.getByLabel("Theme", { exact: true });
    assert.equal(await page.locator("#theme-options").isHidden(), false);
    await select.selectOption(themes[1].id);
    await page.waitForFunction((id) => globalThis.location.hash.includes(id), themes[1].id);
    assert.equal(await page.locator("#theme-options").isHidden(), true);
    await select.selectOption(themes[0].id);
    assert.equal(await page.locator("#theme-options").isHidden(), false);
  });
});

test("changing the theme keeps a preset's output path from outliving the preset", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator('button[data-preset="av-markers"]').click();
    await page.getByLabel("Theme", { exact: true }).selectOption(themes[1].id);
    await page.waitForFunction((id) => globalThis.location.hash.includes(id), themes[1].id);
    await page.locator('button[data-preset="flower-progressive"]').click();
    const paths = (await calls(page)).filter(([name, key]) => name === "setSetting" && key === "engine.output_path");
    assert.deepEqual(paths.map(([, , value]) => value), ["mse", "auto"]);
  });
});

const readTheme = (...parts) => JSON.parse(readFileSync(join(repositoryRoot, "themes", ...parts), "utf8"));
const themeRows = Object.fromEntries(readTheme("index.json").themes.map(({ id, path }) => {
  const { layoutDefaults, layouts } = readTheme(path, "theme.json");
  return [id, Object.fromEntries(Object.entries(layouts[layoutDefaults.desktop].regions)
    .map(([region, { rows }]) => [region, rows.length]))];
}));

const drawnRows = (page) => page.evaluate(() => Object.fromEntries(
  [...document.querySelector("lux-player").shadowRoot.querySelectorAll(".region")]
    .map((region) => [region.dataset.region, region.querySelectorAll(":scope > .row").length])));

test("every official theme renders through the switcher while playback carries on", { skip: !withWasm }, async () => {
  await withDemo("", { engine: "real", options: { viewport: { width: 1280, height: 800 } } }, async ({ page }) => {
    await page.locator("#source-input").fill(`${origin}/media/clip.webm`);
    await page.locator("button[type=submit]").click();
    await page.waitForFunction(() => document.querySelector("lux-player").player.currentTime > 0);
    await page.evaluate(() => {
      const element = document.querySelector("lux-player");
      globalThis.disturbances = [];
      element.player.loop = true;
      for (const type of ["emptied", "loadstart", "pause", "error", "seeking"]) {
        element.player.addEventListener(type, () => globalThis.disturbances.push(type));
      }
      element.addEventListener("uierror", (event) => globalThis.disturbances.push(String(event.detail.error)));
      globalThis.keptControl = element.shadowRoot.querySelector('[data-control="play_pause"]');
    });
    await page.locator('[data-control="settings"]').click();
    await page.getByRole("menuitem", { name: "Speed" }).click();
    const speed = page.getByRole("menu", { name: "Speed" }).or(page.getByRole("group", { name: "Speed" }));
    await speed.waitFor();
    const select = page.getByLabel("Theme", { exact: true });
    for (const id of [...themes.slice(1).map((theme) => theme.id), themes[0].id]) {
      await select.selectOption(id);
      await page.waitForFunction(({ expected }) => {
        const regions = [...document.querySelector("lux-player").shadowRoot.querySelectorAll(".region")];
        return JSON.stringify(Object.fromEntries(regions.map((region) => [
          region.dataset.region, region.querySelectorAll(":scope > .row").length,
        ]))) === expected;
      }, { expected: JSON.stringify(themeRows[id]) });
      assert.deepEqual(await drawnRows(page), themeRows[id], id);
      if (id === "cat.lux.theme.laser") {
        await page.getByLabel("Fill", { exact: true }).selectOption("ambient");
        await page.waitForFunction(() => globalThis.location.hash.includes("fill%3Dambient"));
        await page.waitForFunction(() => document.querySelector("lux-player").player
          .getSetting("ui.theme.options").includes("fill=ambient"));
      }
      assert.equal(await speed.isVisible(), true);
      await page.waitForFunction(() => [...document.querySelector("lux-player").shadowRoot.querySelectorAll(".row > .time")]
        .some((node) => /\d:\d\d/.test(node.textContent) && node.getBoundingClientRect().width > 0));
      const before = await page.evaluate(() => document.querySelector("lux-player").player.currentTime);
      await page.waitForFunction((time) => document.querySelector("lux-player").player.currentTime !== time, before);
    }
    assert.deepEqual(await page.evaluate(() => globalThis.disturbances), []);
    assert.equal(await page.evaluate(() => globalThis.keptControl === document.querySelector("lux-player")
      .shadowRoot.querySelector('[data-control="play_pause"]')), true);
  });
});

test("a preset permalink loads the preset without playing it", async () => {
  await withDemo("?preset=flower-progressive", {}, async ({ page }) => {
    const recorded = await calls(page);
    assert.deepEqual(recorded, [["src", "https://interactive-examples.mdn.mozilla.net/media/cc0-videos/flower.mp4"]]);
    assert.equal(await page.locator('button[data-preset="flower-progressive"]').getAttribute("aria-pressed"), "true");
  });
});

test("an A/V marker permalink loads media from the demo's origin", async () => {
  await withDemo("?preset=av-markers", {}, async ({ page }) => {
    assert.deepEqual(await calls(page), [
      ["setSetting", "engine.output_path", "mse"],
      ["src", `${origin}/demo/media/av-markers/index.m3u8`],
    ]);
    await page.locator('button[data-preset="av-markers-switch"]').click();
    assert.deepEqual((await calls(page)).slice(-2), [
      ["src", `${origin}/demo/media/av-markers/switch.m3u8`],
      ["play"],
    ]);
  });
});

test("the MPEG-TS A/V marker preset plays to the end through MSE", {
  skip: !withWasm || !["chromium", "webkit"].includes(browserName),
  timeout: 180000,
}, async () => {
  await promisify(execFile)("python3", [
    join(repositoryRoot, "tools/av_sync/generate_demo.py"),
    join(output, "demo/media/av-markers"),
  ], { timeout: 60000 });
  const preset = demoPresets.find(({ id }) => id === "av-markers-ts");
  assert.ok(preset);
  assert.deepEqual(await checkPreset(preset, { origin }), { id: preset.id, ok: true, problems: [] });
  await withDemo("", { engine: "real" }, async ({ page }) => {
    await page.locator('button[data-preset="av-markers-ts"]').click();
    const playlist = `${origin}/demo/media/av-markers/ts/index.m3u8`;
    assert.equal(await page.locator("lux-player").getAttribute("src"), playlist);
    await page.waitForFunction(() => {
      const { player, videoElement } = document.querySelector("lux-player");
      return player.error || (videoElement.videoWidth > 0 && videoElement.currentTime > 0);
    });
    const playback = await page.locator("lux-player").evaluate((element) => ({
      error: element.player.error?.message ?? null,
      onMediaSource: element.videoElement.currentSrc.startsWith("blob:") && element.canvasElement.hidden,
    }));
    assert.deepEqual(playback, { error: null, onMediaSource: true });
    const endState = () => page.locator("lux-player").evaluate(({ player, videoElement }) => ({
      ended: player.ended,
      error: player.error?.message ?? null,
      time: player.currentTime,
      duration: player.duration,
      videoEnded: videoElement.ended,
      videoTime: videoElement.currentTime,
    }));
    await page.waitForFunction(() => {
      const { player } = document.querySelector("lux-player");
      return player.ended || player.error;
    }, undefined, { timeout: 90000 }).catch(async (error) => {
      throw new Error(`${error.message}\n${JSON.stringify(await endState())}`, { cause: error });
    });
    const end = await endState();
    assert.deepEqual([end.ended, end.videoEnded, end.error], [true, true, null], JSON.stringify(end));
    assert.ok(Math.abs(end.time - 60) < 0.25, JSON.stringify(end));
  });
});

test("an unknown preset and an invalid source in a permalink are reported", async () => {
  await withDemo("?preset=nothing", {}, async ({ page }) => {
    assert.match(await page.locator("#message").innerText(), /no preset called nothing/);
    assert.deepEqual(await calls(page), []);
  });
  await withDemo("?src=javascript%3Aalert(1)", {}, async ({ page }) => {
    assert.match(await page.locator("#message").innerText(), /Only http and https/);
    assert.equal(await page.locator("#source-input").inputValue(), "javascript:alert(1)");
    assert.deepEqual(await calls(page), []);
  });
});

test("changing a setting updates the permalink and keeps the stream", async () => {
  await withDemo("?preset=flower-progressive", {}, async ({ page }) => {
    await page.locator("details:has(#settings) summary").click();
    await page.locator('.lux-setting[data-key="abr.enabled"] input[type=checkbox]').uncheck();
    await page.waitForFunction(() => globalThis.location.hash.includes("set.abr.enabled=false"));
    const url = new URL(await location(page));
    assert.equal(url.searchParams.get("preset"), "flower-progressive");
    assert.equal(url.hash, "#set.abr.enabled=false");
    assert.equal(await page.locator("#permalink").inputValue(), url.href);
  });
});

async function watchClipboard(page) {
  await page.evaluate(() => {
    Object.defineProperty(navigator, "clipboard", {
      configurable: true,
      value: { writeText: (text) => { globalThis.copied = text; return Promise.resolve(); } },
    });
  });
}

async function copiedLines(page) {
  await page.evaluate(() => { globalThis.copied = undefined; });
  await page.locator("#player [part~=stats-copy-button]").click();
  await page.waitForFunction(() => globalThis.copied !== undefined);
  return page.evaluate(() => globalThis.copied.split("\n"));
}

test("the copied statistics hold the page diagnostics that the overlay does not show", async () => {
  await withDemo("", {}, async ({ page }) => {
    await watchClipboard(page);
    await page.evaluate(() => { document.getElementById("player").statsVisible = true; });
    await page.waitForFunction(() => document.getElementById("player").shadowRoot.querySelector("dd") !== null);
    const lines = await copiedLines(page);
    const methods = await page.evaluate(() => [
      `document.fullscreenEnabled: ${document.fullscreenEnabled}`,
      `Element.requestFullscreen: ${typeof Element.prototype.requestFullscreen}`,
      `Element.webkitRequestFullscreen: ${typeof Element.prototype.webkitRequestFullscreen}`,
      `video.webkitEnterFullscreen: ${typeof HTMLVideoElement.prototype.webkitEnterFullscreen}`,
    ]);
    for (const line of ["WASM variant: single-threaded", "Isolation: not isolated", ...methods]) {
      assert.ok(lines.includes(line), line);
    }
    assert.equal(lines.some((line) => line.startsWith("Output path")), false);
    const shown = await page.locator("#player .stats dt").allTextContents();
    assert.deepEqual(shown.filter((label) => /WASM|Isolation|ullscreen/.test(label)), []);
  });
});

test("the last statistics row can be reached on a narrow player", async () => {
  const options = { ...contextOptions("iphone"), viewport: { width: 320, height: 640 } };
  await withDemo("", { options }, async ({ page }) => {
    await page.evaluate(() => { document.getElementById("player").statsVisible = true; });
    const panel = page.locator("#player .stats");
    const label = panel.locator("dt").last();
    assert.match(await panel.evaluate((element) => getComputedStyle(element).overflowY), /^(auto|scroll)$/);
    await label.scrollIntoViewIfNeeded();
    const reachable = await label.evaluate((row) => {
      const panel = row.closest(".stats");
      const bounds = row.getBoundingClientRect();
      const hit = row.getRootNode().elementFromPoint(bounds.x + bounds.width / 2, bounds.y + bounds.height / 2);
      return panel.scrollTop > 0 && hit === row;
    });
    assert.equal(reachable, true);
  });
});

test("the WebCodecs preset forces its output path for its own load and the next stream restores the setting", async () => {
  await withDemo("", {}, async ({ page }) => {
    await page.locator('button[data-preset="webcodecs-vp8-vorbis"]').click();
    const forced = await calls(page);
    assert.deepEqual(forced.slice(0, 2), [
      ["setSetting", "engine.output_path", "webcodecs"],
      ["src", "https://lux.cat/demo/media/vp8-vorbis.webm"],
    ]);
    await page.locator('button[data-preset="flower-progressive"]').click();
    const restored = (await calls(page)).slice(forced.length);
    assert.deepEqual(restored.slice(0, 2), [
      ["setSetting", "engine.output_path", "auto"],
      ["src", "https://interactive-examples.mdn.mozilla.net/media/cc0-videos/flower.mp4"],
    ]);
    assert.equal((await calls(page)).filter(([name]) => name === "setSetting").length, 2);
  });
});

test("the statistics overlay copies the output path from the engine alone", async () => {
  await withDemo("", {}, async ({ page }) => {
    const copied = async () => (await copiedLines(page)).filter((line) => line.startsWith("Output path"));
    await watchClipboard(page);
    await page.evaluate(() => { document.getElementById("player").statsVisible = true; });
    await page.waitForFunction(() => document.getElementById("player").shadowRoot.querySelector("dd") !== null);
    assert.deepEqual(await copied(), []);
    await page.locator('button[data-preset="flower-progressive"]').click();
    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      player.committedOutput = "webcodecs";
      player.committedOutputReason = "only_path_that_plays";
      player.dispatchEvent(new CustomEvent("outputcommitted"));
    });
    assert.deepEqual(await copied(), ["Output path: webcodecs (only_path_that_plays)"]);
  });
});

test("a network failure explains the cross-origin requirement", async () => {
  await withDemo("?preset=flower-progressive", {}, async ({ page }) => {
    assert.equal(await page.locator("#message").isHidden(), true);
    await page.evaluate(() => globalThis.fixture.player.fail(3));
    assert.equal(await page.locator("#message").isHidden(), true);
    await page.evaluate(() => globalThis.fixture.player.fail(2));
    const text = await page.locator("#message").innerText();
    assert.match(text, /Access-Control-Allow-Origin/);
    assert.match(text, /presets/);
    assert.equal(await page.locator("#message").getAttribute("data-tone"), "error");
  });
});

test("arrow keys move between presets", async () => {
  await withDemo("", {}, async ({ page }) => {
    const ids = await page.$$eval("#preset-list button[data-preset]", (nodes) => nodes.map((node) => node.dataset.preset));
    await page.locator(`button[data-preset="${ids[0]}"]`).focus();
    await page.keyboard.press("ArrowDown");
    assert.equal(await page.evaluate(() => document.activeElement.dataset.preset), ids[1]);
    await page.keyboard.press("ArrowUp");
    await page.keyboard.press("ArrowUp");
    assert.equal(await page.evaluate(() => document.activeElement.dataset.preset), ids.at(-1));
  });
});

test("the copy button falls back to selecting the permalink without clipboard access", async () => {
  await withDemo("?preset=flower-progressive", {}, async ({ page }) => {
    await page.evaluate(() => {
      Object.defineProperty(globalThis.navigator, "clipboard", { value: { writeText: () => Promise.reject(new Error("denied")) }, configurable: true });
    });
    await page.locator("#copy-link").click();
    assert.equal(await page.evaluate(() => document.activeElement.id), "permalink");
  });
});

test("without an engine the page says so and still builds permalinks", { skip: withWasm }, async () => {
  await withDemo("?preset=flower-progressive", { engine: "real" }, async ({ page }) => {
    assert.equal(await page.locator("html").getAttribute("data-engine"), "unavailable");
    assert.match(await page.locator("#engine-status").innerText(), /not part of this build/);
    assert.equal(await page.locator("#message").isHidden(), true);
    assert.equal(await page.locator('button[data-preset="flower-progressive"]').getAttribute("aria-pressed"), "true");
    await page.locator('button[data-preset="apple-bipbop-ts"]').click();
    assert.match(await page.locator("#message").innerText(), /not part of this build/);
    assert.equal(new URL(await location(page)).search, "?preset=apple-bipbop-ts");
    assert.equal(await page.locator("#source-kind").innerText(), "none yet");
  });
});

test("with the built engine the page plays through the real bindings", { skip: !withWasm }, async () => {
  await withDemo("", { engine: "real" }, async ({ page }) => {
    assert.equal(await page.locator("html").getAttribute("data-engine"), "ready");
    assert.match(await page.locator("#engine-status").innerText(), /single-threaded/);
  });
});

const guideExamples = join(repositoryRoot, "test/fixtures/theme_animation");
const guideCases = {
  "captions-toggle": { trigger: "TOGGLE_CAPTIONS", selector: '[data-control="captions"] [data-part="underline"]', property: "stroke" },
  "controls-show": { trigger: "SHOW_CONTROLS", selector: '[data-region="bottom"]', property: "opacity" },
  loading: { trigger: "load", selector: '[data-part="arc"]', property: "strokeDasharray" },
  "play-pause": { trigger: "TOGGLE_PLAY", selector: '[data-control="play_pause"] svg path', property: "d" },
  stagger: { trigger: "SHOW_CONTROLS", selector: '[data-control="play_pause"] .icon', property: "transform" },
  volume: { trigger: "TOGGLE_MUTE", selector: '[data-control="mute"] [data-part="near"]', property: "d" },
};

async function guideTheme(example) {
  const start = join(repositoryRoot, "themes/daylight");
  const paths = ["theme.json", "LICENCE"];
  for (const directory of ["icons", "tokens"]) {
    for (const name of await readdir(join(start, directory))) {
      paths.push(`${directory}/${name}`);
    }
  }
  const files = {};
  for (const path of paths) {
    const content = await readFile(join(start, path), "utf8");
    files[path] = path.endsWith(".json") ? JSON.parse(content) : content;
  }
  for (const icon of await readdir(join(guideExamples, "icons"))) {
    const path = `icons/${icon}`;
    files[path] = await readFile(join(guideExamples, path), "utf8");
  }
  const fragment = JSON.parse(await readFile(join(guideExamples, `${example}.json`), "utf8"));
  const id = "cat.lux.test.guide";
  Object.assign(files["theme.json"], { ...fragment, id });
  if (example === "captions-toggle") {
    files["theme.json"].icons.captions_on = files["theme.json"].icons.captions;
  }
  const timing = Object.values(fragment.animations)[0];
  return { id, bundle: JSON.stringify({ bundle: 1, files }), timing };
}

test("every animation guide example plays in the demo", {
  skip: !withGuideThemes,
  timeout: 180000,
}, async (t) => {
  const names = (await readdir(guideExamples)).filter((name) => name.endsWith(".json"))
    .map((name) => name.slice(0, -5)).sort();
  assert.deepEqual(names, Object.keys(guideCases).sort());

  const scenarios = names.map((name) => ({ name, reduced: false }));
  scenarios.push({ name: "controls-show", reduced: true }, { name: "loading", reduced: true });
  for (const { name, reduced } of scenarios) {
    await t.test(reduced ? `${name} with reduced motion` : name, async () => {
      const options = { viewport: { width: 1280, height: 900 }, reducedMotion: reduced ? "reduce" : "no-preference" };
      await withDemo("", { engine: "real", options }, async ({ page }) => {
        const { id, bundle, timing } = await guideTheme(name);
        const report = await page.evaluate(({ id, bundle }) => {
          const element = document.getElementById("player");
          element.player.setSetting("ui.theme.id", id);
          return element.player.registerTheme(new TextEncoder().encode(bundle));
        }, { id, bundle });
        assert.equal(report.registered && report.applied && report.id === id, true, JSON.stringify(report));
        const { trigger } = guideCases[name];
        const drawing = reduced && name === "loading"
          ? { selector: '[part="spinner"] svg', property: "opacity" }
          : guideCases[name];
        const source = `${origin}/media/clip.webm`;
        const effect = { ...drawing, trigger, duration: (reduced ? timing.reduced : timing).duration_ms, source };
        if (trigger === "load") {
          let release;
          const blocked = new Promise((resolve) => { release = resolve; });
          await page.route(source, async (route) => {
            await blocked;
            await route.continue();
          });
          try {
            await checkGuideAnimation(page, effect);
          } finally {
            release();
          }
          await page.waitForFunction(() => document.getElementById("player").shadowRoot
            .querySelector('[part="spinner"]').hidden);
          return;
        }
        if (trigger === "TOGGLE_PLAY" || trigger === "TOGGLE_CAPTIONS") {
          await page.locator("#source-input").fill(source);
          await page.locator("button[type=submit]").click();
          await page.waitForFunction(() => document.getElementById("player").player.currentTime > 0);
        }
        await checkGuideAnimation(page, effect);
      });
    });
  }
});

async function checkGuideAnimation(page, { trigger, selector, property, duration, source }) {
  const samples = await page.evaluate(async ({ trigger, selector, property, duration, source }) => {
    const element = document.getElementById("player");
    const { shadowRoot: root, ui } = element;
    const frame = () => new Promise((resolve) => requestAnimationFrame(resolve));
    if (trigger === "SHOW_CONTROLS") {
      ui.dispatch("HIDE_CONTROLS");
      await frame();
      await frame();
    }
    if (trigger === "TOGGLE_CAPTIONS") {
      element.player.addTextTrack(1, "English", "en");
      await frame();
      await frame();
    }
    const running = () => root.getAnimations().filter(
      (animation) => animation.effect.getTiming().duration === duration && animation.playState === "running");
    for (const animation of running().filter((found) => found.effect.getTiming().iterations !== Infinity)) {
      animation.finish();
    }
    await frame();
    if (trigger === "load") {
      element.src = source;
    } else {
      ui.dispatch(trigger);
    }
    let animations = running();
    for (let count = 0; animations.length === 0 && count < 300; count += 1) {
      await frame();
      animations = running();
    }
    if (animations.length === 0) {
      throw new Error(`No animation started for ${trigger}`);
    }
    const read = async (fraction) => {
      for (const animation of animations) {
        animation.pause();
        animation.currentTime = duration * fraction;
      }
      await frame();
      await frame();
      const node = root.querySelector(selector);
      const style = node && getComputedStyle(node)[property];
      return property === "d" && (style === undefined || style === "none") ? node?.getAttribute("d") : style;
    };
    return { start: await read(0), middle: await read(0.5), end: await read(0.9),
      delays: animations.map((animation) => animation.effect.getTiming().delay) };
  }, { trigger, selector, property, duration, source });
  assert.ok(samples.start && samples.middle && samples.end, JSON.stringify(samples));
  assert.notEqual(samples.middle, samples.start);
  assert.notEqual(samples.middle, samples.end);
  if (property === "transform") {
    assert.ok(samples.delays.includes(0) && samples.delays.includes(24), JSON.stringify(samples.delays));
  }
}

test("the real player closes an open statistics panel when they are not allowed", { skip: !withWasm }, async () => {
  await withDemo("", { engine: "real" }, async ({ page }) => {
    await page.waitForSelector("html[data-engine=ready]");
    await page.locator("#source-input").fill(`${origin}/media/clip.webm`);
    await page.locator("#source-form button[type=submit]").click();
    await page.waitForFunction(() => document.getElementById("player").player.currentTime > 0, null, { timeout: 20000 });
    const panel = page.locator("#player .stats");
    const openPanel = () => page.evaluate(() => { document.getElementById("player").statsVisible = true; });
    await openPanel();
    await panel.waitFor({ state: "visible" });
    await page.getByLabel("Allow statistics").uncheck();
    await panel.waitFor({ state: "hidden" });
    await openPanel();
    await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    assert.equal(await panel.isHidden(), true);
  });
});

test("the real engine shows a subtitle file entered next to the stream", { skip: !withWasm }, async () => {
  mode = "real";
  const context = await browser.newContext();
  const page = await context.newPage();
  const errors = [];
  page.on("pageerror", (error) => errors.push(error.message));
  try {
    await page.goto(`${origin}/demo/`);
    await page.waitForSelector("html[data-engine=ready]");
    await page.locator("#source-input").fill(`${origin}/media/clip.webm`);
    await page.locator("#subtitle-input").fill(`${origin}/media/captions.vtt`);
    await page.locator("button[type=submit]").click();
    await page.waitForFunction(() => {
      const root = document.getElementById("player").shadowRoot;
      return (root.querySelector(".captions")?.textContent ?? "").includes("Sideloaded from the demo page");
    }, null, { timeout: 20000 });
    const appearance = await page.evaluate(() => {
      const root = document.getElementById("player").shadowRoot;
      const cue = root.querySelector("[data-caption-cue]");
      const style = getComputedStyle(cue);
      return {
        color: style.color,
        box: style.backgroundImage,
        background: style.backgroundColor,
        padding: Number.parseFloat(style.paddingTop),
        radius: Number.parseFloat(style.borderTopLeftRadius),
        shadow: cue.style.textShadow,
      };
    });
    assert.deepEqual(appearance, {
      color: "rgb(255, 255, 255)",
      box: "linear-gradient(rgba(0, 0, 0, 0), rgba(0, 0, 0, 0))",
      background: "rgba(0, 0, 0, 0)",
      padding: 0,
      radius: 0,
      shadow: "rgba(0, 0, 0, 0.85) 0em 0em 0.111em, " +
        "rgba(0, 0, 0, 0.75) 0em 0.056em 0.222em, rgba(0, 0, 0, 0.5) 0em 0.111em 0.667em",
    });
    const labels = await page.evaluate(() => document.getElementById("player").player.getTextTracks().map((track) => track.label));
    assert.deepEqual(labels, ["captions.vtt"]);
    const url = new URL(page.url());
    assert.equal(url.searchParams.get("sub"), `${origin}/media/captions.vtt`);
    assert.deepEqual(errors, []);
  } finally {
    await context.close();
  }
});

test("with the built engine Big Buck Bunny over DASH plays for a minute without a page error", { skip: !withWasm, timeout: 240000 }, async () => {
  await withDemo("", { engine: "real" }, async ({ page }) => {
    assert.equal(await page.locator("html").getAttribute("data-engine"), "ready");
    await page.evaluate(() => {
      globalThis.engineFaults = [];
      document.getElementById("player").addEventListener("error", (event) => {
        globalThis.engineFaults.push(event.detail?.error?.message ?? "error");
      });
    });
    await page.locator('button[data-preset="big-buck-bunny-dash"]').click();
    await page.waitForFunction(() => document.getElementById("player").currentTime >= 60, undefined, {
      timeout: 200000,
      polling: 1000,
    });
    assert.deepEqual(await page.evaluate(() => globalThis.engineFaults), []);
    assert.equal(await page.locator("lux-player [part=error]").isVisible(), false);
  });
});

function recordTransfers(page, host) {
  const pending = [];
  page.on("requestfinished", (request) => {
    if (new URL(request.url()).host !== host) {
      return;
    }
    pending.push((async () => {
      const response = await request.response();
      const headers = response ? await response.allHeaders() : {};
      const sizes = await request.sizes().catch(() => null);
      return { timing: request.timing(), bytes: sizes?.responseBodySize ?? 0, timingAllowed: "timing-allow-origin" in headers };
    })().catch(() => null));
  });
  return { settle: async () => (await Promise.all(pending)).filter((entry) => entry !== null) };
}

function median(values) {
  const sorted = values.filter(Number.isFinite).sort((left, right) => left - right);
  return sorted.length === 0 ? NaN : sorted[Math.floor(sorted.length / 2)];
}

function describeTransfers(transfers) {
  const media = transfers.filter(({ bytes, timing }) => bytes >= 16384 && timing.responseStart >= 0 && timing.responseEnd > 0);
  const firstByte = media.map(({ timing }) => timing.responseStart);
  const body = media.map(({ timing }) => timing.responseEnd - timing.responseStart);
  const rate = media.map(({ bytes, timing }) => (bytes * 8) / Math.max(timing.responseEnd - timing.responseStart, 1) / 1000);
  const allowed = media.filter(({ timingAllowed }) => timingAllowed).length;
  return `${media.length} media responses, ${allowed} with Timing-Allow-Origin, median ${Math.round(median(media.map(({ bytes }) => bytes)) / 1024)} KiB, ` +
    `median time to first byte ${Math.round(median(firstByte))} ms, median body ${Math.round(median(body))} ms, median body rate ${median(rate).toFixed(1)} Mbit/s`;
}

for (const preset of ["big-buck-bunny-dash", "tears-of-steel-dash"]) {
  test(`with the built engine ${preset} in a 1280 by 720 element climbs and never presents a lower height`, { skip: !withWasm, timeout: 240000 }, async (t) => {
    await withDemo("", { engine: "real", options: { viewport: { width: 1280, height: 900 } } }, async ({ page }) => {
      assert.equal(await page.locator("html").getAttribute("data-engine"), "ready");
      const presets = JSON.parse(await readFile(join(output, "demo/presets.json"), "utf8"));
      const transfers = recordTransfers(page, new URL(presets.find((entry) => entry.id === preset).url).host);
      await page.evaluate(() => {
        const element = document.getElementById("player");
        element.style.width = "1280px";
        element.style.height = "720px";
        globalThis.heights = [];
        globalThis.heightTimer = setInterval(() => {
          const video = element.videoElement;
          globalThis.heights.push({ time: video.currentTime, height: video.videoHeight });
        }, 1000);
      });
      await page.locator(`button[data-preset="${preset}"]`).click();
      await page.waitForFunction(() => globalThis.heights.at(-1)?.time >= 60, undefined, {
        timeout: 200000,
        polling: 1000,
      });
      const heights = await page.evaluate(() => {
        clearInterval(globalThis.heightTimer);
        return globalThis.heights;
      });
      const link = describeTransfers(await transfers.settle());
      t.diagnostic(link);
      let highest = 0;
      let settledSamples = 0;
      for (const { time, height } of heights) {
        if (time >= 15) {
          settledSamples += 1;
          assert.ok(height >= highest, `the height fell from ${highest} to ${height} at ${time} s (${link}): ${JSON.stringify(heights)}`);
        }
        highest = Math.max(highest, height);
      }
      assert.ok(settledSamples >= 30, `only ${settledSamples} samples after 15 s`);
      assert.ok(
        heights.some((sample) => sample.time <= 30 && sample.height >= 720),
        `no sample reached 720 within 30 s (${link}): ${JSON.stringify(heights)}`,
      );
    });
  });
}

const adState = (page) => page.evaluate(() => {
  const { player, adPlayers, opened } = globalThis.fixture;
  const ad = adPlayers.at(-1);
  return {
    content: { paused: player.paused, muted: player.muted },
    ad: ad === undefined ? null : { src: ad.src, muted: ad.muted, paused: ad.paused, calls: ad.calls.map(([name]) => name) },
    silent: globalThis.document.getElementById("player").adContainer.querySelector("video")?.muted,
    videos: globalThis.document.getElementById("player").adContainer.querySelectorAll("video").length,
    opened,
  };
});

const adEffect = (page, kind) => page.evaluate((wanted) => {
  globalThis.document.getElementById("player").dispatchEvent(new CustomEvent("uieffect", { detail: { kind: wanted } }));
}, kind);

const adAt = (page, seconds) => page.evaluate((time) => {
  const ad = globalThis.fixture.adPlayers.at(-1);
  ad.emit("playing");
  ad.currentTime = time;
}, seconds);

const adEffects = { skip: 4, click: 6, pause: 7, resume: 8 };

test("the sample ad choices are kept in the permalink", async () => {
  await withDemo("?preset=big-buck-bunny-dash", {}, async ({ page }) => {
    assert.equal(await page.locator("#ad-play").isDisabled(), true);
    assert.equal(await page.locator("#ad-muted").isChecked(), true);
    assert.equal(new URL(await location(page)).search, "?preset=big-buck-bunny-dash");
    await page.locator("#ad-muted").uncheck();
    await page.locator("#ad-count").selectOption("2");
    await page.locator("#ad-skip").check();
    await page.locator("#ad-link").check();
    const href = await location(page);
    assert.equal(new URL(href).search, "?preset=big-buck-bunny-dash&ad-muted=0&ad-count=2&ad-skip=1&ad-link=1");
    await page.goto(href);
    await page.waitForSelector("html[data-demo=ready]");
    assert.equal(await page.locator("#ad-muted").isChecked(), false);
    assert.equal(await page.locator("#ad-count").inputValue(), "2");
    assert.equal(await page.locator("#ad-skip").isChecked(), true);
    assert.equal(await page.locator("#ad-link").isChecked(), true);
    await page.locator("#theme-reset").click();
    assert.equal(await page.locator("#ad-muted").isChecked(), true);
    assert.equal(await page.locator("#ad-count").inputValue(), "1");
    assert.equal(new URL(await location(page)).search, "?preset=big-buck-bunny-dash");
  });
});

test("the sample ad follows the player's requests and returns to the video", async () => {
  await withDemo("?fake-ads", {}, async ({ page }) => {
    await page.clock.install();
    await page.locator('button[data-preset="big-buck-bunny-dash"]').click();
    await page.locator("#ad-count").selectOption("2");
    await page.locator("#ad-skip").check();
    await page.locator("#ad-link").check();
    await page.locator("#ad-play").click();
    let state = await adState(page);
    assert.deepEqual(state.content, { paused: true, muted: true });
    assert.equal(state.ad.src, "https://media.lux.cat/samples/chile/master.m3u8");
    assert.equal(state.ad.muted, true);
    assert.equal(state.silent, true);
    assert.equal(state.videos, 1);
    assert.equal(await page.locator("#ad-play").isDisabled(), true);

    await adEffect(page, adEffects.pause);
    assert.equal((await adState(page)).ad.paused, true);
    await adEffect(page, adEffects.resume);
    assert.equal((await adState(page)).ad.paused, false);
    await adEffect(page, adEffects.click);
    state = await adState(page);
    assert.deepEqual(state.opened, ["https://lux.cat/"]);
    assert.equal(state.ad.paused, true);
    await adEffect(page, adEffects.resume);

    await adEffect(page, adEffects.skip);
    assert.equal((await adState(page)).ad.src, "https://media.lux.cat/samples/chile/master.m3u8");
    await adAt(page, 6);
    await page.clock.runFor(400);
    await adEffect(page, adEffects.skip);
    state = await adState(page);
    assert.equal(state.ad.src, "https://media.lux.cat/samples/golden-gate/master.m3u8");
    assert.equal(state.videos, 1);

    await adAt(page, 10);
    await page.clock.runFor(400);
    state = await adState(page);
    assert.deepEqual(state.content, { paused: false, muted: false });
    assert.equal(state.videos, 0);
    assert.equal(state.ad.calls.at(-1), "dispose");
    assert.equal(await page.locator("#ad-play").isDisabled(), false);
  });
});

test("a sample ad that stops arriving is given up and a new stream drops the break", async () => {
  await withDemo("?fake-ads", {}, async ({ page }) => {
    await page.clock.install();
    await page.locator("#ad-play").click();
    assert.equal(new URL(await location(page)).search, `?preset=${demoPresets[0].id}`);
    await page.clock.runFor(21000);
    assert.equal(await page.locator("#message").innerText(), "The sample ad could not be played.");
    let state = await adState(page);
    assert.equal(state.videos, 0);
    assert.deepEqual(state.content, { paused: true, muted: false });

    await page.locator("#ad-play").click();
    await page.evaluate(() => globalThis.fixture.adPlayers.at(-1).fail(4));
    assert.equal((await adState(page)).videos, 0);
    assert.equal(await page.locator("#message").innerText(), "The sample ad could not be played.");

    await page.locator("#ad-play").click();
    assert.equal((await adState(page)).videos, 1);
    assert.equal(await page.locator("#message").isHidden(), true);
    await page.locator('button[data-preset="big-buck-bunny-dash"]').click();
    state = await adState(page);
    assert.equal(state.videos, 0);
    assert.equal(state.content.muted, false);
    assert.equal(state.ad.calls.at(-1), "dispose");
    assert.equal(await page.locator("#ad-play").isDisabled(), false);
  });
});

const adClipDirectory = join(repositoryRoot, "test/fixtures/web/hls_switch");
const adBarTheme = "#set.ui.theme.id=cat.lux.theme.comet";

async function serveMedia(page) {
  await page.route("https://media.lux.cat/**", async (route) => {
    const [, , , ...parts] = new URL(route.request().url()).pathname.split("/");
    const path = join(adClipDirectory, ...parts);
    await route.fulfill({
      headers: { "access-control-allow-origin": "*" },
      contentType: types.get(extname(path)) ?? "video/mp4",
      body: await readFile(path),
    });
  });
}

async function startPlayingClip(page) {
  await serveMedia(page);
  await page.locator("#source-input").fill("https://media.lux.cat/samples/content/master.m3u8");
  await page.locator("button[type=submit]").tap();
  await page.waitForFunction(() => globalThis.document.getElementById("player").player.currentTime > 1);
}

const contentState = (page) => page.evaluate(() => {
  const element = globalThis.document.getElementById("player");
  const ad = element.adContainer.querySelector("video");
  return {
    time: element.player.currentTime,
    paused: element.player.paused,
    muted: element.player.muted,
    ad: ad === null ? null : { muted: ad.muted, time: ad.currentTime },
  };
});

const adPlaying = (page) => page.waitForFunction(
  () => globalThis.document.getElementById("player").adContainer.querySelector("video")?.currentTime > 0.5);

const adGone = (page) => page.locator("lux-player video[data-sample-ad]").waitFor({ state: "detached", timeout: 30000 });

for (const [name, profile] of phones) {
  test(`with the built engine a muted sample ad is unmuted on ${name} and the video comes back`, { skip: !withWasm }, async () => {
    await withDemo(adBarTheme, { engine: "real", options: contextOptions(profile) }, async ({ page }) => {
      await startPlayingClip(page);
      await page.locator("#ad-play").tap();
      await adPlaying(page);
      const before = await contentState(page);
      assert.equal(before.paused, true);
      assert.equal(before.muted, true);
      assert.equal(before.ad.muted, true);
      await page.getByRole("button", { name: "Unmute", exact: true }).tap();
      await page.waitForFunction(() => globalThis.document.getElementById("player")
        .adContainer.querySelector("video").muted === false);
      await adGone(page);
      await page.waitForFunction((time) => globalThis.document.getElementById("player").player.currentTime > time, before.time);
      const after = await contentState(page);
      assert.equal(after.paused, false);
      assert.equal(after.muted, false);
      assert.ok(after.time < before.time + 5, `the video went on from ${before.time}, not ${after.time}`);
    });
  });
}

test("with the built engine a skippable sample ad keeps running through a theme change", { skip: !withWasm }, async () => {
  await withDemo(adBarTheme, { engine: "real", options: contextOptions("desktop") }, async ({ page }) => {
    await serveMedia(page);
    await page.locator("#ad-count").selectOption("2");
    await page.locator("#ad-skip").check();
    await page.locator("#ad-link").check();
    await page.locator("#source-input").fill("https://media.lux.cat/samples/content/master.m3u8");
    await page.locator("button[type=submit]").click();
    await page.waitForFunction(() => globalThis.document.getElementById("player").player.currentTime > 0.5);
    await page.locator("#ad-play").click();
    await adPlaying(page);
    await page.locator('lux-player [data-control="ad_learn_more"]').waitFor({ state: "visible" });
    await page.locator("#theme-next").click();
    assert.equal(await page.locator("#theme-select").inputValue(), "cat.lux.theme.glimmer");
    await page.locator("lux-player [part=root][data-ad]").waitFor({ state: "attached" });
    await page.locator("lux-player").hover();
    const skip = page.getByRole("button", { name: "Skip ad", exact: true }).and(page.locator("button:enabled"));
    await skip.click({ timeout: 20000 });
    await page.waitForFunction(() => {
      const ad = globalThis.document.getElementById("player").adContainer.querySelector("video");
      return ad !== null && ad.currentTime > 0.5 && ad.currentTime < 4;
    });
    await page.locator("lux-player").hover();
    await skip.click({ timeout: 20000 });
    await adGone(page);
    assert.equal((await contentState(page)).muted, false);
  });
});

for (const [name, profile] of phones) {
  test(`the page works on ${name}`, async () => {
    await withDemo("", { options: contextOptions(profile) }, async ({ page }) => {
      assert.equal(await page.evaluate(() => document.documentElement.scrollWidth <= document.documentElement.clientWidth), true);
      const playerWidth = await page.locator("lux-player").evaluate((node) => node.getBoundingClientRect().width);
      assert.ok(playerWidth > 300);
      await page.locator('button[data-preset="apple-bipbop-fmp4"]').tap();
      const recorded = await calls(page);
      assert.deepEqual(recorded[0], ["src", "https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_fmp4/master.m3u8"]);
      assert.deepEqual(recorded.at(-1), ["play"]);
      for (const control of await page.$$("button, input")) {
        if (await control.isVisible()) {
          const box = await control.boundingBox();
          assert.ok(box.height >= 24 || (await control.getAttribute("type")) === "checkbox", "controls are large enough to tap");
        }
      }
    });
  });
}

test("the post-deploy smoke test plays a preset through the ready engine on every profile", async () => {
  mode = "fake";
  for (const profile of ["desktop", "iphone", "android"]) {
    const result = await runSmoke({ url: `${origin}/demo/`, playwright, profile, browserName, timeoutMs: 10000 });
    assert.deepEqual(result, { profile, engine: "ready", presets: presetCount, played: true });
  }
});

test("the smoke test fails when the engine is ready but playback never advances", async () => {
  mode = "fake";
  await assert.rejects(
    runSmoke({ url: `${origin}/demo/?stall=1`, playwright, browserName, timeoutMs: 1500 }),
    /Timeout|timeout/,
  );
});

test("the smoke test reports startup errors when the page never becomes ready", async () => {
  await assert.rejects(
    runSmoke({ url: `${origin}/demo/startup-error/`, playwright, browserName, timeoutMs: 1500 }),
    (error) => {
      assert.match(error.cause.message, /Timeout|timeout/);
      assert.match(error.message, /Page error: Demo startup failed/);
      assert.match(error.message, /Request error: HTTP 404 .*\/demo\/missing-engine\.mjs/);
      assert.match(error.message, /Request error: .*\/demo\/disconnected-engine\.mjs/);
      assert.doesNotMatch(error.message, /probe=private/);
      return true;
    },
  );
});

test("the smoke test reports a missing engine without playing", { skip: withWasm }, async () => {
  mode = "real";
  const result = await runSmoke({ url: `${origin}/demo/`, playwright, browserName, timeoutMs: 10000 });
  assert.deepEqual(result, { profile: "desktop", engine: "unavailable", presets: presetCount, played: false });
});

test("the smoke test can require the engine", { skip: withWasm }, async () => {
  mode = "real";
  await assert.rejects(
    runSmoke({ url: `${origin}/demo/`, playwright, browserName, timeoutMs: 10000, requireEngine: true }),
    /engine is unavailable/,
  );
});

test("the smoke test fails when the page is missing", async () => {
  mode = "real";
  await assert.rejects(
    runSmoke({ url: `${origin}/demo/missing/`, playwright, browserName, timeoutMs: 1500 }),
    /The demo document returned HTTP 404/,
  );
});
