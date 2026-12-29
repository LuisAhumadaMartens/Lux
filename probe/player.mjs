import { spawn } from "node:child_process";
import { readFileSync } from "node:fs";
import { createServer } from "node:http";
import { dirname, extname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { loadFixture } from "../tools/site/scripts/mse-conformance.mjs";
import { observeStampedPlayback, readStampedPlayback, stampedPlaybackFinished } from "../tools/site/scripts/stamped-playback.mjs";
import { WebDriverPage, WebDriverSession, launchWebDriver } from "../tools/site/scripts/webdriver.mjs";

const repo = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const routes = [
  ["/web/", `${repo}/web`],
  ["/engine/single/", `${repo}/probe`],
  ["/progressive/", `${repo}/test/fixtures/web/progressive`],
  ["/stamped/", `${repo}/test/fixtures/web/stamped`],
];
const types = { ".mjs": "text/javascript", ".wasm": "application/wasm", ".webm": "video/webm", ".mkv": "video/x-matroska",
  ".mp4": "video/mp4", ".css": "text/css", ".svg": "image/svg+xml", ".json": "application/json" };
const html = '<!doctype html><html><head><meta charset="utf-8"><link rel="stylesheet" href="/tokens.css"></head><body><lux-player controls></lux-player></body></html>';
const server = createServer((request, response) => {
  const path = decodeURIComponent(request.url.split("?")[0]);
  if (path === "/") {
    response.writeHead(200, { "content-type": "text/html" }).end(html);
    return;
  }
  let file = path === "/tokens.css" ? `${repo}/antumbra/generated/design-tokens.css` : "";
  for (const [prefix, target] of routes) {
    if (path.startsWith(prefix)) file = resolve(target, path.slice(prefix.length));
  }
  let body;
  try {
    body = readFileSync(file);
  } catch {
    response.writeHead(404).end();
    return;
  }
  const headers = { "content-type": types[extname(file)] ?? "application/octet-stream", "accept-ranges": "bytes" };
  const range = /bytes=(\d+)-(\d*)/.exec(request.headers.range ?? "");
  if (!range) {
    response.writeHead(200, { ...headers, "content-length": body.length }).end(body);
    return;
  }
  const start = Number(range[1]);
  const end = range[2] ? Math.min(Number(range[2]), body.length - 1) : body.length - 1;
  response.writeHead(206, { ...headers, "content-length": end - start + 1,
    "content-range": `bytes ${start}-${end}/${body.length}` }).end(body.subarray(start, end + 1));
});
await new Promise((done) => server.listen(0, "127.0.0.1", done));
const origin = `http://127.0.0.1:${server.address().port}`;
const external = process.env.PROBE_ENDPOINT;
const { driver, endpoint } = external ? { endpoint: external } : await launchWebDriver(async () => ({
  driver: spawn("safaridriver", ["-p", "4799"], { stdio: "inherit" }), endpoint: "http://127.0.0.1:4799",
}), { attempts: 3 });
const session = await WebDriverSession.create(endpoint, { browserName: "safari", timeouts: { script: 60000 } }, { attempts: 3 });
console.log(`safari ${session.browserVersion}`);
const page = new WebDriverPage(session);
const clips = [
  ["/progressive/stamped_av1_opus.webm", { "engine.output_path": "webcodecs" }],
  ["/stamped/stamped_av1.mp4", { "engine.output_path": "webcodecs" }],
  ["/progressive/stamped_vp9_opus.webm", { "engine.output_path": "webcodecs" }],
  ["/progressive/stamped_av1_opus.webm", {}],
  ["/progressive/stamped_vp9_opus.webm", {}],
];
for (const [clip, settings] of clips) {
  const label = `${clip} ${JSON.stringify(settings)}`;
  try {
    await page.goto(`${origin}/`);
    console.log("timing", await page.evaluate(async () => {
      const start = performance.now();
      const answer = await navigator.mediaCapabilities.decodingInfo({ type: "media-source",
        video: { contentType: 'video/mp4; codecs="av01.0.00M.08"', width: 192, height: 128, bitrate: 296216, framerate: 25 } });
      return `av1 decodingInfo supported=${answer.supported} after ${performance.now() - start} ms`;
    }));
    await loadFixture(page, settings, clip, 640, "single");
    await page.evaluate(observeStampedPlayback);
    await page.waitForFunction(() => {
      const { element, player, errors } = globalThis.fixture;
      const button = element.shadowRoot.querySelector("[data-control=play_pause]");
      return player.error !== null || element.videoElement.error !== null || errors.length > 0 ||
        (button && !button.disabled && player.committedOutput !== null);
    }, undefined, { timeout: 15000 });
    await page.clickCentre(["lux-player", "[data-control=play_pause]"]);
    await page.waitForFunction(stampedPlaybackFinished, undefined, { timeout: 15000 });
    console.log("result", label, JSON.stringify(await page.evaluate(readStampedPlayback)));
  } catch (error) {
    console.log("failed", label, error.message.slice(0, 200));
    console.log("state", JSON.stringify(await page.evaluate(readStampedPlayback).catch(String)));
  }
}
await session.end();
driver?.kill();
server.close();
server.closeAllConnections();
