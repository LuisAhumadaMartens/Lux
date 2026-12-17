import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { createServer as createNetServer } from "node:net";
import { basename, extname, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath } from "node:url";

import { boundedText, browserVersion, plainValue, pngFromBase64, writeEvidence } from "./browser-evidence.mjs";
import {
  assertMsePlayback, h264Clips, loadFixture, mediaSourceSupports, observeMsePlayback, progressiveSource,
} from "./mse-conformance.mjs";
import { WebDriverPage, WebDriverSession, pageErrorScript } from "./webdriver.mjs";

const repositoryRoot = resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const bindingsDirectory = resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web");
const traceOutput = process.env.LUX_MSE_TRACE_DIR;
const resultOutput = process.env.LUX_MSE_RESULT_DIR;
const failureDrill = process.env.LUX_MSE_FAILURE_DRILL === "1";
const external = process.env.LUX_SAFARIDRIVER_URL;
const skip = process.env.LUX_TEST_SAFARI !== "1" && "needs Safari automation; set LUX_TEST_SAFARI=1";

const types = new Map([
  [".mjs", "text/javascript"],
  [".css", "text/css"],
  [".svg", "image/svg+xml"],
  [".json", "application/json"],
  [".wasm", "application/wasm"],
  [".m3u8", "application/vnd.apple.mpegurl"],
  [".mp4", "video/mp4"],
  [".m4s", "video/iso.segment"],
  [".mpd", "application/dash+xml"],
  [".ts", "video/mp2t"],
  [".mkv", "video/x-matroska"],
  [".aac", "audio/aac"],
  [".mp3", "audio/mpeg"],
  [".ac3", "audio/ac3"],
  [".eac3", "audio/eac3"],
]);
const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/engine/single/", bindingsDirectory],
  ["/mse/", resolve(repositoryRoot, "test/fixtures/web/mse_conformance")],
  [progressiveSource, resolve(repositoryRoot, "test/umbra/demux/fixtures/progressive_faststart.mp4")],
  ["/tokens.css", resolve(repositoryRoot, "antumbra/generated/design-tokens.css")],
];
const initScripts = [observeMsePlayback, pageErrorScript];
const pageHtml = `<!doctype html><html lang="en"><head><meta name="viewport" content="width=device-width, initial-scale=1"><title>engine</title><link rel="stylesheet" href="/tokens.css"><script>${
  initScripts.map((script) => `(${script.toString()})();`).join("\n")
}</script></head><body><lux-player controls></lux-player></body></html>`;

const results = new Map();
let server;
let origin;
let driver;
let session;
let page;
let endpoint;

function freePort() {
  return new Promise((resolvePort, reject) => {
    const probe = createNetServer();
    probe.once("error", reject);
    probe.listen(0, "127.0.0.1", () => {
      const { port } = probe.address();
      probe.close(() => resolvePort(port));
    });
  });
}

async function startDriver() {
  const port = await freePort();
  driver = spawn("safaridriver", ["-p", String(port)], { stdio: ["ignore", "inherit", "inherit"] });
  const exited = new Promise((_, reject) => {
    driver.once("exit", (code) => reject(new Error(`safaridriver exited with ${code}`)));
    driver.once("error", reject);
  });
  const ready = (async () => {
    for (let attempt = 0; attempt < 100; attempt += 1) {
      try {
        const response = await fetch(`http://127.0.0.1:${port}/status`);
        if (response.ok) {
          return;
        }
      } catch {
        await new Promise((resolveDelay) => setTimeout(resolveDelay, 100));
      }
    }
    throw new Error("safaridriver did not start");
  })();
  await Promise.race([ready, exited]);
  driver.removeAllListeners("exit");
  return `http://127.0.0.1:${port}`;
}

function serve(request, response) {
  const path = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
  if (path === progressiveSource && failureDrill) {
    response.writeHead(404, { "content-type": "text/plain" }).end("MSE failure drill: progressive fixture unavailable");
    return;
  }
  if (path === "/") {
    response.writeHead(200, { "content-type": "text/html" }).end(pageHtml);
    return;
  }
  for (const [prefix, target] of routes) {
    if (path === prefix || (prefix.endsWith("/") && path.startsWith(prefix))) {
      const file = prefix.endsWith("/") ? resolve(target, path.slice(prefix.length)) : target;
      if (prefix.endsWith("/") && !file.startsWith(target + sep)) {
        break;
      }
      sendFile(request, response, file);
      return;
    }
  }
  response.writeHead(404).end();
}

async function sendFile(request, response, file) {
  let body;
  try {
    body = await readFile(file);
  } catch {
    response.writeHead(404).end();
    return;
  }
  const headers = { "content-type": types.get(extname(file)) ?? "application/octet-stream", "accept-ranges": "bytes" };
  const range = /^bytes=(\d+)-(\d*)$/.exec(request.headers.range ?? "");
  if (!range) {
    response.writeHead(200, headers).end(body);
    return;
  }
  const first = Number(range[1]);
  const last = Math.min(range[2] === "" ? body.length - 1 : Number(range[2]), body.length - 1);
  if (first > last) {
    response.writeHead(416, { ...headers, "content-range": `bytes */${body.length}` }).end();
    return;
  }
  response.writeHead(206, { ...headers, "content-range": `bytes ${first}-${last}/${body.length}` }).end(body.subarray(first, last + 1));
}

before(async () => {
  if (skip) {
    return;
  }
  assert.ok(!failureDrill || traceOutput, "The MSE failure drill requires a trace directory");
  server = createServer(serve);
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  endpoint = external ?? await startDriver();
  session = await WebDriverSession.create(endpoint, { browserName: "safari", timeouts: { script: 60000 } });
  await session.setWindowRect({ x: 0, y: 0, width: 900, height: 700 });
  page = new WebDriverPage(session);
  console.log(`safari ${session.browserVersion}`);
});

after(async () => {
  try {
    await session?.end();
  } finally {
    driver?.kill();
    if (server?.listening) {
      await new Promise((resolveClose) => {
        server.close(resolveClose);
        server.closeAllConnections();
      });
    }
  }
  if (skip) {
    return;
  }
  const result = {
    schema: 1,
    browser: "safari",
    version: browserVersion(session?.browserVersion),
    platform: process.platform,
    commit: process.env.GITHUB_SHA ?? null,
    runId: process.env.GITHUB_RUN_ID ?? null,
    runAttempt: process.env.GITHUB_RUN_ATTEMPT ?? null,
    fixtures: h264Clips.filter(({ reported = true }) => reported).map(({ source, format }) => ({ source, format, status: results.get(source) ?? "not-run" })),
  };
  if (resultOutput) {
    await writeEvidence(resultOutput, "safari", "json", `${JSON.stringify(result, null, 2)}\n`);
  }
});

async function keepFailureEvidence(source) {
  if (!traceOutput) {
    return;
  }
  const stem = `safari-${basename(source)}`;
  await writeEvidence(traceOutput, stem, "png", pngFromBase64(await session.screenshot()));
  await writeEvidence(traceOutput, stem, "html", boundedText(await session.source()));
  const errors = await page.pageErrors().catch((error) => [String(error)]);
  const state = await page.evaluate(() => {
    const fixture = globalThis.fixture;
    const video = fixture?.element?.videoElement;
    return {
      playerError: fixture?.player?.error?.message ?? null,
      videoError: video?.error?.message ?? null,
      readyState: video?.readyState ?? null,
      events: fixture?.playbackEvents ?? null,
    };
  }).catch((error) => String(error));
  await writeEvidence(traceOutput, stem, "json", `${JSON.stringify({
    source,
    errors: plainValue(errors),
    state: plainValue(state),
  }, null, 2)}\n`);
}

for (const clip of h264Clips) {
  test(`safari plays ${clip.format} through MSE from a trusted click`, { skip }, async (context) => {
    results.set(clip.source, "failed");
    await page.goto(`${origin}/`);
    if (!(await mediaSourceSupports(page, clip))) {
      results.set(clip.source, "unsupported");
      context.skip(`MediaSource does not support ${clip.mseType}`);
      return;
    }
    try {
      const wasm = await loadFixture(page, {}, clip.source, 640, "single");
      assert.deepEqual(wasm, { isolated: false, selectedThreaded: false, sharedHeap: false });
      await assertMsePlayback(page, clip, context, {
        checkPolicy: true,
        click: () => page.clickCentre(["lux-player", "[data-control=play_pause]"]),
      });
      assert.deepEqual(await page.pageErrors(), []);
    } catch (error) {
      await keepFailureEvidence(clip.source).catch((evidenceError) => console.error(evidenceError));
      throw error;
    }
    results.set(clip.source, "passed");
  });
}
