import assert from "node:assert/strict";
import { execFile, spawnSync } from "node:child_process";
import { mkdir, mkdtemp, readFile, rm, stat, writeFile } from "node:fs/promises";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { basename, extname, join, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";
import { promisify } from "node:util";

import { readApiConformanceCases } from "../../../test/wasm/api-conformance-cases.mjs";
import { contextOptions as demoContextOptions } from "../demo/profiles.mjs";
import {
  assertMsePlayback, assertOutputLog, assertUprightMseFrame, h264Clips, hlsFmp4Source, loadFixture, mediaSourceSupports, observeMsePlayback,
  progressiveSource, readPlaybackProfile, rotationCorners,
} from "./mse-conformance.mjs";
import {
  assertStampedPlayback, assertStampedRefusal, observeStampedPlayback, probeStampedPlayback, readStampedPlayback,
  stampedClips, stampedPlaybackFinished,
} from "./stamped-playback.mjs";

import { observeWebCodecsStartup, stampedWebCodecsClips, unsupportedWebCodecs } from "./stamped-webcodecs.mjs";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");

const repositoryRoot = resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const vp8VorbisFixture = resolve(repositoryRoot, "test/umbra/demux/fixtures/webm_vp8_vorbis.webm");
const bindingsDirectory = resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web");
const threadedBindingsDirectory = resolve(repositoryRoot,
  process.env.LUX_WASM_THREADED_BINDINGS_DIR ?? "build/wasm-threaded/web");
const selectedBrowser = process.env.LUX_BROWSER;
const browserName = selectedBrowser ?? "chromium";
const desktopBrowsers = new Map([
  ["chromium", { engine: "chromium" }],
  ["chrome", { engine: "chromium", channel: "chrome" }],
  ["msedge", { engine: "chromium", channel: "msedge" }],
  ["firefox", { engine: "firefox" }],
  ["webkit", { engine: "webkit" }],
]);
const android = browserName === "android-chrome";
const traceOutput = process.env.LUX_MSE_TRACE_DIR;
const resultOutput = selectedBrowser && process.env.LUX_MSE_RESULT_DIR;
const parityOutput = selectedBrowser && process.env.LUX_MSE_PARITY_RESULT_DIR;
const failureDrill = process.env.LUX_MSE_FAILURE_DRILL === "1";
const threadedFailureDrill = process.env.LUX_MSE_THREADED_FAILURE_DRILL === "1";
const parity = process.env.LUX_MSE_WASM_PARITY === "1" && !failureDrill;
const defaultMode = { name: "unisolated-auto", isolated: false, threading: "auto", threaded: false };
const parityModes = [
  { name: "isolated-single", isolated: true, threading: "single", threaded: false },
  { name: "isolated-auto", isolated: true, threading: "auto", threaded: true },
  { name: "unisolated-threaded", isolated: false, threading: "threaded", threaded: false },
];
const audioWasmParity = process.env.LUX_AUDIO_WASM_PARITY === "1";
const audioWasmModes = audioWasmParity
  ? [defaultMode, parityModes.find(({ threaded }) => threaded)] : [defaultMode];
const audioModeSuffix = (mode) => audioWasmParity ? ` (${mode.name})` : "";
const isolationHeaders = {
  "cross-origin-opener-policy": "same-origin",
  "cross-origin-embedder-policy": "require-corp",
};
const skip = process.env.LUX_TEST_WASM_BINDINGS !== "1" && "needs the wasm-release module; set LUX_TEST_WASM_BINDINGS=1";
const skipChromium = skip || (browserName !== "chromium" && "Chromium player element test");
const skipDesktop = skip || (android && "Desktop player element test");

const types = new Map([
  [".mjs", "text/javascript"],
  [".css", "text/css"],
  [".svg", "image/svg+xml"],
  [".json", "application/json"],
  [".wasm", "application/wasm"],
  [".m3u8", "application/vnd.apple.mpegurl"],
  [".mp4", "video/mp4"],
  [".mov", "video/quicktime"],
  [".m4s", "video/iso.segment"],
  [".mpd", "application/dash+xml"],
  [".ts", "video/mp2t"],
  [".webm", "video/webm"],
  [".mkv", "video/x-matroska"],
  [".aac", "audio/aac"],
  [".mp3", "audio/mpeg"],
  [".ac3", "audio/ac3"],
  [".eac3", "audio/eac3"],
  [".vtt", "text/vtt"],
  [".ttml", "application/ttml+xml"],
]);
const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/engine/single/", bindingsDirectory],
  ["/engine/threaded/", threadedBindingsDirectory],
  ["/hls/", resolve(repositoryRoot, "test/fixtures/web/hls_menu")],
  ["/hls-controls/", resolve(repositoryRoot, "test/fixtures/web/hls_controls")],
  ["/switch/", resolve(repositoryRoot, "test/fixtures/web/hls_switch")],
  ["/viewport/", resolve(repositoryRoot, "test/fixtures/web/hls_two_heights")],
  ["/mse/", resolve(repositoryRoot, "test/fixtures/web/mse_conformance")],
  ["/rotation/", resolve(repositoryRoot, "test/fixtures/web/rotation")],
  ["/seek-stamped/", resolve(repositoryRoot, "test/fixtures/web/dash_seek")],
  ["/progressive/", resolve(repositoryRoot, "test/fixtures/web/progressive")],
  ["/av1.mp4", resolve(repositoryRoot, "test/fixtures/decode/av1_main.mp4")],
  [progressiveSource, resolve(repositoryRoot, "test/umbra/demux/fixtures/progressive_faststart.mp4")],
  ["/vp8-vorbis.webm", vp8VorbisFixture],
  ["/hero/", resolve(repositoryRoot, "tools/site/demo/media/hero")],
  ["/stamped.mp4", resolve(repositoryRoot, "test/fixtures/web/stamped/stamped_av1.mp4")],
  ["/av-sync.webm", resolve(repositoryRoot, "test/fixtures/web/av_sync/flash_beep_vp9_vorbis.webm")],
  ["/captions.vtt", resolve(repositoryRoot, "test/antumbra/desktop_ui/captions/sidecar.vtt")],
  ["/image_cue.ttml", resolve(repositoryRoot, "test/fixtures/web/captions/image_cue.ttml")],
  ["/tokens.css", resolve(repositoryRoot, "antumbra/generated/design-tokens.css")],
];

const skipApiConformance = skip || (process.env.LUX_TEST_WEB_API_CONFORMANCE !== "1" &&
  "needs the test-only API conformance module; set LUX_TEST_WEB_API_CONFORMANCE=1");
if (!skipApiConformance) {
  routes.push(
    ["/test/wasm/api-conformance.mjs", resolve(repositoryRoot, "test/wasm/api-conformance.mjs")],
    ["/engine/conformance/lux_web_conformance_bindings.mjs",
      resolve(repositoryRoot, "build/wasm-release/test/wasm/lux_web_conformance_bindings.mjs")],
    ["/engine/conformance/lux_web_conformance_bindings.wasm",
      resolve(repositoryRoot, "build/wasm-release/test/wasm/lux_web_conformance_bindings.wasm")],
  );
}

let browser;
let androidDevice;
let androidContext;
let reversePort;
let server;
let origin;
let browserVersion = null;
let threadedFixtureRequestRejected = false;
let threadedFixtureNotFound = false;
const playbackResults = new Map();
const stampedResults = new Map();
let playbackProfile;
const run = promisify(execFile);

before(async () => {
  if (skip) {
    return;
  }
  assert.ok(android || desktopBrowsers.has(browserName), `Unsupported browser: ${browserName}`);
  assert.ok(!failureDrill || (selectedBrowser && traceOutput),
    "The MSE failure drill requires an explicit browser and trace directory");
  assert.ok(!(failureDrill && threadedFailureDrill), "Select only one MSE failure drill");
  assert.ok(!parity || selectedBrowser, "Wasm parity requires an explicit browser");
  assert.ok(!threadedFailureDrill || (parity && traceOutput),
    "The threaded failure drill requires Wasm parity and a trace directory");
  server = createServer(async (request, response) => {
    const url = new URL(request.url, "http://localhost");
    const path = decodeURIComponent(url.pathname);
    const rejectThreadedFixture = threadedFailureDrill && url.searchParams.get("wasm") === "threaded";
    if (path === progressiveSource && (failureDrill || rejectThreadedFixture)) {
      threadedFixtureRequestRejected ||= rejectThreadedFixture;
      response.writeHead(404, { "content-type": "text/plain" }).end("MSE failure drill: progressive fixture unavailable");
      return;
    }
    for (const [prefix, target] of routes) {
      if (path === prefix || (prefix.endsWith("/") && path.startsWith(prefix))) {
        const file = prefix.endsWith("/") ? resolve(target, path.slice(prefix.length)) : target;
        if (prefix.endsWith("/") && !file.startsWith(target + sep)) {
          break;
        }
        try {
          const body = await readFile(file);
          const headers = { "content-type": types.get(extname(file)) ?? "application/octet-stream", "accept-ranges": "bytes" };
          if (prefix === "/engine/threaded/") {
            Object.assign(headers, isolationHeaders);
          }
          const range = /^bytes=(\d+)-(\d*)$/.exec(request.headers.range ?? "");
          if (range) {
            const first = Number(range[1]);
            const last = Math.min(range[2] === "" ? body.length - 1 : Number(range[2]), body.length - 1);
            if (first > last) {
              response.writeHead(416, { ...headers, "content-range": `bytes */${body.length}` }).end();
              return;
            }
            response.writeHead(206, { ...headers, "content-range": `bytes ${first}-${last}/${body.length}` }).end(body.subarray(first, last + 1));
          } else {
            response.writeHead(200, headers).end(body);
          }
          return;
        } catch {
          break;
        }
      }
    }
    if (path === "/" || path === "/isolated") {
      const headers = path === "/isolated" ? isolationHeaders : {};
      response.writeHead(200, { "content-type": "text/html", ...headers }).end(
        "<!doctype html><html lang=\"en\"><head><meta name=\"viewport\" content=\"width=device-width, initial-scale=1, viewport-fit=cover\"><title>engine</title><link rel=\"stylesheet\" href=\"/tokens.css\"></head><body><lux-player controls></lux-player></body></html>");
      return;
    }
    response.writeHead(404).end();
  });
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  if (android) {
    const devices = await playwright._android.devices();
    if (devices.length !== 1) {
      await Promise.all(devices.map((device) => device.close()));
      assert.fail(`Expected exactly one Android device on ADB, found ${devices.length}`);
    }
    [androidDevice] = devices;
    const port = `tcp:${server.address().port}`;
    await run("adb", ["-s", androidDevice.serial(), "reverse", "--no-rebind", port, port]);
    reversePort = port;
    androidContext = await androidDevice.launchBrowser({ pkg: "com.android.chrome", viewport: null, hasTouch: true });
    if (resultOutput || parityOutput) {
      const { stdout } = await run("adb", [
        "-s", androidDevice.serial(), "shell", "dumpsys", "package", "com.android.chrome",
      ]);
      const match = /^\s*versionName=(\S+)\s*$/m.exec(stdout);
      assert.ok(match, "Android Chrome package version is missing");
      browserVersion = match[1];
    }
  } else {
    const { engine, channel } = desktopBrowsers.get(browserName);
    browser = await playwright[engine].launch({ channel });
    browserVersion = browser.version();
    console.log(`${browserName} ${browserVersion}`);
  }
});

after(async () => {
  try {
    await androidContext?.close();
    await browser?.close();
  } finally {
    try {
      if (reversePort) {
        await run("adb", ["-s", androidDevice.serial(), "reverse", "--remove", reversePort]);
      }
    } finally {
      await Promise.all([
        androidDevice?.close(),
        server?.listening && new Promise((resolveClose) => {
          server.close(resolveClose);
          server.closeAllConnections();
        }),
      ]);
    }
  }
});

test(`${browserName} replays the shared API traces through LuxPlayer`, { skip: skipApiConformance }, async (context) => {
  const session = androidContext ?? await browser.newContext();
  let page;
  try {
    const traces = await readApiConformanceCases();
    page = await session.newPage();
    await page.goto(origin);
    const replay = await page.evaluateHandle(async () => {
      const { default: createModule } = await import("/engine/conformance/lux_web_conformance_bindings.mjs");
      const { replayApiConformance } = await import("/test/wasm/api-conformance.mjs");
      const module = await createModule();
      return ({ name, source }) => replayApiConformance(module, name, source);
    });
    try {
      for (const trace of traces) {
        await context.test(trace.name, () => replay.evaluate((runTrace, input) => runTrace(input), trace));
      }
    } finally {
      await replay.dispose();
    }
  } finally {
    if (android) {
      await page?.close();
    } else {
      await session.close();
    }
  }
});

async function openEngine(settings, source, initScript, {
  width = 640, preparePage, contextOptions, tracePath, mode = defaultMode, measurePlayback = false,
} = {}) {
  const context = androidContext ?? await browser.newContext({ viewport: { width: 900, height: 600 }, ...contextOptions });
  let page;
  let tracing = false;
  const close = async (failed = false) => {
    try {
      if (tracing) {
        await context.tracing.stop(failed ? { path: tracePath } : undefined);
      }
    } finally {
      if (android) {
        await page?.close();
      } else {
        await context.close();
      }
    }
  };
  try {
    if (tracePath) {
      await context.tracing.start({ screenshots: true, snapshots: true });
      tracing = true;
    }
    page = await context.newPage();
    const failures = [];
    page.on("pageerror", (error) => failures.push(error.message));
    await preparePage?.(page);
    if (initScript) {
      await page.addInitScript(initScript);
    }
    await page.goto(mode.isolated ? `${origin}/isolated` : `${origin}/`);
    const wasm = await loadFixture(page, settings, source, width, mode.threading, { measurePlayback });
    assert.deepEqual(wasm, { isolated: mode.isolated, selectedThreaded: mode.threaded, sharedHeap: mode.threaded });
    return { context, page, failures, close };
  } catch (error) {
    await close(true).catch((traceError) => console.error(traceError));
    throw error;
  }
}

const fixture = async (page, inspect, argument) => {
  const handle = await page.evaluateHandle(() => globalThis.fixture);
  try {
    return await handle.evaluate(inspect, argument);
  } finally {
    await handle.dispose();
  }
};

const mseClips = selectedBrowser ? h264Clips : [{ format: "AV1 progressive MP4", source: "/av1.mp4", height: 96, audio: false }];

const modes = parity ? [defaultMode, ...parityModes] : [defaultMode];
for (const mode of modes) {
  const results = new Map();
  playbackResults.set(mode.name, results);
  for (const clip of mseClips) {
    const label = mode === defaultMode ? browserName : `${browserName} (${mode.name})`;
    test(`${label} plays ${clip.format} through MSE from a trusted click`, { skip }, async (context) => {
      results.set(clip.source, "failed");
      await playMseFromClick(clip, context, mode, (status) => results.set(clip.source, status));
    });
  }
}

after(async () => {
  if (skip || (!android && !desktopBrowsers.has(browserName))) {
    return;
  }
  const result = {
    schema: 1,
    browser: browserName,
    version: browserVersion,
    platform: android ? "android" : process.platform,
    commit: process.env.GITHUB_SHA ?? null,
    runId: process.env.GITHUB_RUN_ID ?? null,
    runAttempt: process.env.GITHUB_RUN_ATTEMPT ?? null,
  };
  const fixtureResults = (mode) => mseClips.filter(({ reported = true }) => reported).map(({ source, format }) => ({
    source,
    format,
    status: playbackResults.get(mode.name).get(source) ?? "not-run",
  }));
  if (resultOutput && !threadedFailureDrill) {
    await writeResult(resultOutput, {
      ...result,
      fixtures: [...fixtureResults(defaultMode), ...stampedResults.values()],
      ...(playbackProfile && { playbackProfile }),
    });
  }
  if (parity && parityOutput) {
    await writeResult(parityOutput, {
      ...result,
      modes: modes.map((mode) => ({ ...mode, fixtures: fixtureResults(mode) })),
    });
  }
  if (threadedFailureDrill) {
    assert.ok(threadedFixtureRequestRejected, "The threaded progressive MP4 did not receive the seeded HTTP 404");
    assert.ok(threadedFixtureNotFound, "The player did not report LUX-1006 for the threaded progressive MP4");
    for (const mode of modes) {
      const expected = mseClips.filter(({ reported = true }) => reported).map(({ source }) => ({
        source,
        status: mode.threaded && source === progressiveSource ? "failed" : "passed",
      }));
      const actual = fixtureResults(mode).map(({ source, status }) => ({ source, status }));
      assert.deepEqual(actual, expected, `${mode.name}: unexpected threaded failure drill results`);
    }
    const threadedMode = modes.find((mode) => mode.threaded);
    const trace = await stat(playbackTracePath(threadedMode, progressiveSource));
    assert.ok(trace.size > 0, "The threaded progressive MP4 trace is empty");
  }
});

async function writeResult(directory, result) {
  await mkdir(directory, { recursive: true });
  await writeFile(resolve(directory, `${browserName}.json`), `${JSON.stringify(result, null, 2)}\n`);
}

function playbackTracePath(mode, source) {
  const label = mode === defaultMode ? browserName : `${browserName}-${mode.name}`;
  return resolve(traceOutput, `${label}-${basename(source)}.zip`);
}

function denyAv1Decoding(decoder) {
  const capabilities = navigator.mediaCapabilities;
  const decodingInfo = capabilities.decodingInfo.bind(capabilities);
  capabilities.decodingInfo = (configuration) => configuration.video?.contentType.includes("av01.")
    ? Promise.resolve({ supported: false, smooth: false, powerEfficient: false })
    : decodingInfo(configuration);
  globalThis.VideoDecoder = class extends EventTarget {
    static isConfigSupported(config) {
      return Promise.resolve({ supported: decoder !== "declines", config });
    }

    decodeQueueSize = 0;

    constructor({ error }) {
      super();
      this.error = error;
    }

    configure() {}

    decode() {
      queueMicrotask(() => this.error(new DOMException("no decoder", "EncodingError")));
    }

    flush() {
      return new Promise(() => {});
    }

    reset() {}

    close() {}
  };
}

for (const decoder of ["declines", "fails"]) {
  test(`Chromium ends the stamped AV1 clip with LUX-4001 when decodingInfo denies it and WebCodecs ${decoder}`,
    { skip: skipChromium }, async () => {
      const clip = stampedClips.find(({ video }) => video.startsWith("av01."));
      const { page, failures, close } = await openEngine({}, clip.source, undefined, {
        preparePage: (target) => target.addInitScript(denyAv1Decoding, decoder),
      });
      try {
        const support = await page.evaluate(probeStampedPlayback, clip);
        assert.equal(support.decodingDenied, true, JSON.stringify(support));
        await page.waitForFunction(stampedPlaybackFinished, undefined, { timeout: 30000 });
        assertStampedRefusal(await page.evaluate(readStampedPlayback));
        assert.deepEqual(failures, []);
      } finally {
        await close();
      }
    });
}

for (const clip of stampedClips) {
  test(`${browserName} plays stamped ${clip.format} through automatic output selection`, {
    skip: skip || !android || failureDrill || threadedFailureDrill,
  }, async (context) => {
    const { source, format } = clip;
    const result = { source, format, status: "failed", outputPath: null, unsupportedCodecs: [] };
    stampedResults.set(source, result);
    let tracePath;
    if (traceOutput) {
      await mkdir(traceOutput, { recursive: true });
      tracePath = playbackTracePath(defaultMode, source);
    }
    const { page, failures, close } = await openEngine({}, source, undefined, { tracePath });
    try {
      const support = await page.evaluate(probeStampedPlayback, clip);
      if (support.supportedPaths.length === 0) {
        assert.ok(support.unsupportedCodecs.length > 0, JSON.stringify(support));
        result.status = "unsupported";
        result.unsupportedCodecs = support.unsupportedCodecs;
        context.skip(`${browserName} ${browserVersion ?? "unknown"} cannot play ${format}: ${result.unsupportedCodecs.join(", ")}`);
        return;
      }
      await page.evaluate(observeStampedPlayback);
      await page.getByRole("button", { name: "Play", exact: true }).tap({ timeout: 15000 });
      await page.waitForFunction(stampedPlaybackFinished, undefined, { timeout: 30000 });
      const state = await page.evaluate(readStampedPlayback);
      result.outputPath = state.outputPath;
      assertStampedPlayback(state, support);
      assert.deepEqual(failures, []);
      result.status = "passed";
      context.diagnostic(`${browserName} ${browserVersion ?? "unknown"}: ${result.outputPath}`);
    } catch (error) {
      const state = await page.evaluate(readStampedPlayback).catch((failure) => ({ unavailable: failure.message }));
      result.outputPath = state.outputPath ?? null;
      throw new Error(`${error.message}\n${JSON.stringify({ state, failures })}`, { cause: error });
    } finally {
      await close(result.status === "failed").catch((error) => {
        if (result.status !== "failed") {
          throw error;
        }
        console.error(error);
      });
    }
  });
}

async function playMseFromClick(clip, context, mode, report) {
  const { source } = clip;
  let tracePath;
  if (traceOutput) {
    await mkdir(traceOutput, { recursive: true });
    tracePath = playbackTracePath(mode, source);
  }
  const injectFailure = threadedFailureDrill && mode.threaded && source === progressiveSource;
  const fixtureSource = injectFailure ? `${source}?wasm=threaded` : source;
  const measurePlayback = android && mode === defaultMode && source === hlsFmp4Source;
  const { page, failures, close } = await openEngine({}, fixtureSource, observeMsePlayback,
    { tracePath, mode, measurePlayback });
  let passed = false;
  try {
    if (!(await mediaSourceSupports(page, clip))) {
      passed = true;
      report("unsupported");
      context.skip(`MediaSource does not support ${clip.mseType}`);
      return;
    }
    await assertMsePlayback(page, clip, context, {
      checkPolicy: !android,
      onBeforeClick: (beforeClick) => {
        if (injectFailure) {
          threadedFixtureNotFound = beforeClick.error?.startsWith("LUX-1006:") === true;
        }
      },
      click: async () => {
        const play = page.getByRole("button", { name: "Play", exact: true });
        if (android) {
          await play.tap({ timeout: 15000 });
        } else {
          await play.click({ timeout: 15000 });
        }
      },
    });
    assert.deepEqual(failures, []);
    passed = true;
    report("passed");
    if (measurePlayback) {
      playbackProfile = await readPlaybackProfile(page, source);
      context.diagnostic(JSON.stringify(playbackProfile));
    }
  } finally {
    await close(!passed).catch((error) => {
      if (passed) {
        throw error;
      }
      console.error(error);
    });
  }
}

async function ready(page) {
  await page.waitForFunction(() => {
    const button = globalThis.fixture.element.shadowRoot.querySelector("[data-control=settings]");
    return button !== null && !button.hidden && !button.disabled;
  }, undefined, { timeout: 30000 });
}

async function openSettings(page) {
  await page.locator("lux-player [data-control=settings]").click();
  await page.getByRole("menu").waitFor();
}

test(`${browserName} draws an IMSC image cue in its region of the video picture`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      player.setSetting("text.layout.avoid_controls", false);
      const track = player.addTextTrackFromUrl(new URL("/image_cue.ttml", location.href).href, 1, "English images", "en");
      try {
        track.mode = 2;
      } finally {
        track.dispose();
      }
    });
    const image = page.locator("lux-player canvas[data-caption-bitmap]");
    await image.waitFor();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.videoWidth > 0);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot
      .querySelector("canvas[data-caption-bitmap]").style.visibility === "inherit");
    const painted = await image.evaluate((canvas) => {
      const video = globalThis.fixture.element.videoElement;
      const box = video.getBoundingClientRect();
      const scale = Math.min(box.width / video.videoWidth, box.height / video.videoHeight);
      const picture = {
        width: video.videoWidth * scale,
        height: video.videoHeight * scale,
        left: box.left + (box.width - video.videoWidth * scale) / 2,
        top: box.top + (box.height - video.videoHeight * scale) / 2,
      };
      const rect = canvas.getBoundingClientRect();
      const context = canvas.getContext("2d");
      return {
        size: [canvas.width, canvas.height],
        pixels: [[0, 0], [7, 1]].map(([x, y]) => [...context.getImageData(x, y, 1, 1).data]),
        rect: { left: rect.left, top: rect.top, width: rect.width, height: rect.height },
        picture,
      };
    });
    assert.deepEqual(painted.size, [8, 2]);
    assert.deepEqual(painted.pixels, [[255, 0, 0, 255], [0, 0, 255, 255]]);
    const { picture, rect } = painted;
    const region = {
      left: picture.left + picture.width * 0.25,
      top: picture.top + picture.height * 0.5,
      width: picture.width * 0.5,
      height: picture.height * 0.2,
    };
    const width = Math.min(region.width, region.height * 4);
    const expected = {
      left: region.left + (region.width - width) / 2,
      top: region.top + (region.height - width / 4) / 2,
      width,
      height: width / 4,
    };
    for (const side of ["left", "top", "width", "height"]) {
      assert.ok(Math.abs(rect[side] - expected[side]) <= 1.5,
        `${side}: ${rect[side]} against ${expected[side]}`);
    }
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} paints the controls and captions in element fullscreen`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      const track = player.addTextTrackFromUrl(new URL("/captions.vtt", location.href).href, 1, "English captions", "en");
      try {
        track.mode = 2;
      } finally {
        track.dispose();
      }
    });
    await startPlayback(page, 0.1);
    await page.getByRole("button", { name: "Pause", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused);

    const fullscreen = "[data-control=fullscreen]";
    const cue = "[data-caption-cue]";
    await page.locator(`lux-player ${fullscreen}`).click();
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      return document.fullscreenElement === element
        && element.shadowRoot.querySelector(".root").dataset.presentation === "fullscreen";
    });
    assert.equal(await page.locator(`lux-player ${cue}`).textContent(), "WebVTT sidecar caption");
    for (const selector of [fullscreen, cue]) {
      const overlay = page.locator(`lux-player ${selector}`);
      const options = { animations: "disabled", timeout: 5000 };
      const visible = await overlay.screenshot(options);
      const transparent = await overlay.screenshot({ ...options, style: `${selector} { opacity: 0 !important; }` });
      assert.ok(!visible.equals(transparent), `${selector} must change the fullscreen screenshot`);
    }
    await page.locator(`lux-player ${fullscreen}`).click();
    await page.waitForFunction(() => document.fullscreenElement === null);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} completes a Mac picture slide without fullscreen activation`, { skip: skipDesktop }, async (test) => {
  const { page, failures, close } = await openEngine({
    "ui.fullscreen.swipe_gesture": true,
    "ui.fullscreen.mode": "auto",
  }, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    await fixture(page, ({ element }) => {
      const shadow = element.shadowRoot;
      const root = shadow.querySelector(".root");
      const surface = shadow.querySelector(".surface");
      const picture = shadow.querySelector(".picture");
      const frame = () => new Promise((done) => requestAnimationFrame(done));
      let denied = 0;
      document.addEventListener("fullscreenerror", () => { denied += 1; }, true);
      document.addEventListener("webkitfullscreenerror", () => { denied += 1; }, true);
      globalThis.pictureSlide = async (sign) => {
        await new Promise((done) => setTimeout(done, 5500));
        const activation = navigator.userActivation?.isActive ?? null;
        const wheel = (deltaY, momentum) => {
          const bounds = surface.getBoundingClientRect();
          const event = new WheelEvent("wheel", { bubbles: true, composed: true, cancelable: true,
            deltaY, clientX: bounds.left + bounds.width / 2, clientY: bounds.top + bounds.height / 3 });
          if (globalThis.pictureSlideMomentum) Object.defineProperty(event, "momentum", { value: momentum });
          surface.dispatchEvent(event);
          return event.defaultPrevented;
        };
        const consumed = [];
        const offsets = [];
        for (const dy of [9, 9, 18, 24, 20]) {
          consumed.push(wheel(sign * dy, false));
          await frame();
          offsets.push(picture.getBoundingClientRect().top - surface.getBoundingClientRect().top);
        }
        if (globalThis.pictureSlideMomentum) consumed.push(wheel(sign * 42, true));
        const expect = sign > 0 ? "fullscreen" : "inline";
        const end = performance.now() + 2500;
        while (root.dataset.presentation !== expect && performance.now() < end) await frame();
        return { activation, consumed, offsets, denied, presentation: root.dataset.presentation,
          mode: root.dataset.presentation === "fullscreen" ? element.fullscreenMode : null,
          native: document.fullscreenElement === element || document.webkitFullscreenElement === element,
          pseudo: shadow.querySelector(".frame").shadowRoot.querySelector("dialog").open };
      };
    });
    await page.evaluate((known) => { globalThis.pictureSlideMomentum = known; }, browserName === "chromium");
    await page.mouse.move(2, 2);
    const entered = await page.evaluate(() => globalThis.pictureSlide(1));
    assert.equal(entered.activation, false);
    assert.equal(entered.presentation, "fullscreen");
    assert.equal(entered.mode, entered.native ? "element" : "pseudo");
    assert.notEqual(entered.native, entered.pseudo);
    assert.ok(entered.consumed.every(Boolean));
    assert.ok(entered.offsets[0] > -1);
    assert.ok(entered.offsets[2] < -6);
    assert.ok(entered.offsets[4] < entered.offsets[2]);
    test.diagnostic(`Fullscreen from wheel only: ${entered.mode}, native rejections: ${entered.denied}`);
    const left = await page.evaluate(() => globalThis.pictureSlide(-1));
    assert.equal(left.activation, false);
    assert.equal(left.presentation, "inline");
    assert.ok(left.consumed.every(Boolean));
    assert.ok(left.offsets[2] > 6);
    assert.equal(left.native, false);
    assert.equal(left.pseudo, false);
    const enteredAgain = await page.evaluate(() => globalThis.pictureSlide(1));
    assert.equal(enteredAgain.presentation, "fullscreen");
    await page.keyboard.press("Escape");
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.presentation === "inline");
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} keeps playback and the host overlay active through pseudo-fullscreen`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({ "ui.fullscreen.mode": "pseudo" }, "/switch/master.m3u8");
  try {
    await ready(page);
    await startPlayback(page, 0.1);
    await fixture(page, ({ element }) => {
      const video = element.videoElement;
      const overlay = document.createElement("button");
      overlay.slot = "overlay";
      overlay.textContent = "Host overlay";
      element.append(overlay);
      const probe = globalThis.fullscreenProbe = { video, slot: overlay.assignedSlot, overlay, clicks: 0, emptied: 0, removed: 0 };
      new MutationObserver((records) => {
        for (const { removedNodes } of records) {
          if ([...removedNodes].some((node) => node.contains(video))) probe.removed += 1;
        }
      }).observe(element.shadowRoot, { childList: true, subtree: true });
      overlay.addEventListener("click", () => { probe.clicks += 1; });
      video.addEventListener("emptied", () => { probe.emptied += 1; });
    });
    for (const [presentation, clicks] of [["fullscreen", 1], ["inline", 2]]) {
      await page.locator("lux-player [data-control=fullscreen]").click();
      await page.waitForFunction((mode) => globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.presentation === mode,
        presentation);
      const time = await fixture(page, ({ element }) => element.videoElement.currentTime);
      await page.getByRole("button", { name: "Host overlay" }).click();
      await page.waitForFunction((time) => globalThis.fullscreenProbe.video.currentTime > time, time);
      assert.deepEqual(await fixture(page, ({ element }) => {
        const { video, overlay, slot, clicks, emptied, removed } = globalThis.fullscreenProbe;
        return {
          sameVideo: element.videoElement === video && video.isConnected,
          assigned: slot !== null && overlay.assignedSlot === slot,
          playing: !video.paused && !video.ended,
          clicks, emptied, removed,
        };
      }), { sameVideo: true, assigned: true, playing: true, clicks, emptied: 0, removed: 0 });
    }
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("iPhone WebKit pseudo-fullscreen respects safe areas and restores the host page", {
  skip: skip || (browserName !== "webkit" && "WebKit iPhone emulation"),
}, async () => {
  const profile = demoContextOptions("iphone");
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8", () => {
    for (const property of ["fullscreenEnabled", "webkitFullscreenEnabled"]) {
      Object.defineProperty(document, property, { value: false });
    }
    Object.defineProperty(HTMLVideoElement.prototype, "webkitEnterFullscreen", { value: undefined });
  }, { width: 320, contextOptions: profile });
  try {
    await ready(page);
    const insets = { top: 47, right: 13, bottom: 34, left: 21 };
    await page.evaluate((insets) => {
      const { element } = globalThis.fixture;
      for (const shadow of [element.shadowRoot, element.shadowRoot.querySelector(".frame").shadowRoot]) {
        for (const sheet of shadow.adoptedStyleSheets) {
          sheet.replaceSync([...sheet.cssRules].map((rule) => rule.cssText).join("\n")
            .replace(/env\(safe-area-inset-(top|right|bottom|left)\)/g, (_, side) => `${insets[side]}px`));
        }
      }
      document.body.style.cssText = "margin: 0; padding: 400px 0 1000px";
      document.documentElement.style.cssText =
        "overflow-x: clip !important; overflow-y: scroll; overscroll-behavior-y: contain !important";
      window.scrollTo(0, 280);
    }, insets);
    await page.waitForFunction(() => window.scrollY === 280);
    const dialog = page.locator("lux-player .frame dialog");
    const root = page.locator("lux-player .root");
    const fullscreen = page.locator("lux-player [data-control=fullscreen]");
    const scrollStyles = () => page.evaluate(() => {
      const { style } = document.documentElement;
      return ["overflow-x", "overflow-y", "overscroll-behavior-x", "overscroll-behavior-y"].map((property) =>
        [style.getPropertyValue(property), style.getPropertyPriority(property)]);
    });
    const inlineBox = await root.boundingBox();
    const inlineStyles = await scrollStyles();
    const { width, height } = profile.viewport;

    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "pseudo");
    await fullscreen.tap();
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.presentation === "fullscreen");
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root")
      .getAnimations().every(({ playState }) => playState === "finished" || playState === "idle"));
    assert.equal(await dialog.evaluate((node) => node.matches(":modal")), true);
    assert.deepEqual(await dialog.boundingBox(), { x: 0, y: 0, width, height });
    const safeBox = {
      x: insets.left, y: insets.top,
      width: width - insets.left - insets.right, height: height - insets.top - insets.bottom,
    };
    assert.deepEqual(await root.boundingBox(), safeBox);
    const button = await fullscreen.boundingBox();
    assert.ok(button.x >= safeBox.x && button.x + button.width <= safeBox.x + safeBox.width);
    assert.ok(button.y >= safeBox.y && button.y + button.height <= safeBox.y + safeBox.height);
    assert.deepEqual(await page.evaluate(() => {
      const style = getComputedStyle(document.documentElement);
      return [style.overflow, style.overscrollBehavior];
    }), ["hidden", "none"]);

    await fullscreen.tap();
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.presentation === "inline");
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root")
      .getAnimations().every(({ playState }) => playState === "finished" || playState === "idle"));
    assert.equal(await dialog.evaluate((node) => node.open), false);
    assert.equal(await page.evaluate(() => window.scrollY), 280);
    assert.deepEqual(await root.boundingBox(), inlineBox);
    assert.deepEqual(await scrollStyles(), inlineStyles);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("Chromium enters picture-in-picture by TV remote and restores inline controls", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({ "ui.spatial_navigation": "on" }, "/switch/master.m3u8");
  try {
    await ready(page);
    await startPlayback(page, 0.1);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.currentSrc.startsWith("blob:")), true);

    const root = page.locator("lux-player .root");
    const button = page.getByRole("button", { name: "Picture in picture", exact: true });
    await root.focus();
    const focusedButton = button.and(page.locator(":focus"));
    for (let step = 0; step < 8 && await focusedButton.count() === 0; step += 1) {
      await page.keyboard.press("ArrowRight");
      await page.evaluate(() => new Promise((resolveFrame) => requestAnimationFrame(resolveFrame)));
    }
    await focusedButton.waitFor({ timeout: 3000 });
    await page.keyboard.press("Enter");
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      return element.shadowRoot.pictureInPictureElement === element.videoElement
        && element.shadowRoot.querySelector(".root").dataset.presentation === "picture_in_picture";
    });
    assert.equal(await root.getAttribute("data-pip-suspended"), "");
    assert.equal(await root.getAttribute("data-controls"), "hidden");
    const pipTime = await fixture(page, ({ element }) => element.videoElement.currentTime);
    await page.waitForFunction((time) => globalThis.fixture.element.videoElement.currentTime > time, pipTime);

    await page.evaluate(() => document.exitPictureInPicture());
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      const root = element.shadowRoot.querySelector(".root");
      return element.shadowRoot.pictureInPictureElement === null && root.dataset.presentation === "inline"
        && !root.hasAttribute("data-pip-suspended");
    });
    await page.locator("lux-player video").hover();
    await button.waitFor({ state: "visible" });
    assert.equal(await button.getAttribute("aria-pressed"), "false");
    assert.deepEqual(await fixture(page, ({ element, player }) => [element.videoElement.paused, element.videoElement.ended, element.videoElement.error, player.error, ...globalThis.fixture.errors]),
      [false, false, null, null]);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("Chromium mirrors an active WebVTT cue only during native picture-in-picture", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      const track = player.addTextTrackFromUrl(new URL("/captions.vtt", location.href).href, 1, "English captions", "en");
      try {
        track.mode = 2;
      } finally {
        track.dispose();
      }
    });
    await startPlayback(page, 0.1);
    await page.getByRole("button", { name: "Pause", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused);
    const cueTime = 0.5;
    await page.evaluate((time) => { globalThis.fixture.player.currentTime = time; }, cueTime);
    await page.waitForFunction((time) => {
      const video = globalThis.fixture.element.videoElement;
      return !video.seeking && Math.abs(video.currentTime - time) < 0.1;
    }, cueTime);

    const caption = "WebVTT sidecar caption";
    const overlay = page.locator("lux-player [data-caption-cue]");
    await overlay.waitFor({ state: "visible" });
    assert.deepEqual(await overlay.allTextContents(), [caption]);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.textTracks.length), 0);

    await page.getByRole("button", { name: "Picture in picture", exact: true }).click();
    await page.waitForFunction((caption) => {
      const { element } = globalThis.fixture;
      const video = element.videoElement;
      const [track] = video.textTracks;
      return element.shadowRoot.pictureInPictureElement === video && video.textTracks.length === 1
        && track.mode === "showing" && track.activeCues?.length === 1 && track.activeCues[0].text === caption;
    }, caption);
    await overlay.waitFor({ state: "hidden" });

    await page.evaluate(() => document.exitPictureInPicture());
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      const tracks = element.videoElement.textTracks;
      return element.shadowRoot.pictureInPictureElement === null && tracks.length === 1 && tracks[0].mode === "disabled";
    });
    await overlay.waitFor({ state: "visible" });
    assert.deepEqual(await overlay.allTextContents(), [caption]);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("Chromium enters picture-in-picture by touch in a compact phone player", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({ "ui.theme.options": ["controls=always"] }, "/switch/master.m3u8", undefined, {
    width: 360,
    contextOptions: { ...demoContextOptions("android"), reducedMotion: "reduce" },
  });
  try {
    await page.evaluate(() => { document.documentElement.dataset.luxDensity = "phone"; });
    await ready(page);
    const root = page.locator("lux-player [part=root]");
    assert.equal(await root.getAttribute("data-layout"), "mobile");
    const play = page.getByRole("button", { name: "Play", exact: true });
    const pause = page.getByRole("button", { name: "Pause", exact: true });
    await play.tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.1);

    const settings = page.getByRole("button", { name: "Settings", exact: true });
    const button = page.getByRole("menuitemcheckbox", { name: "Picture in picture", exact: true });
    assert.equal(await page.getByRole("button", { name: "Picture in picture", exact: true }).count(), 0);
    await settings.tap();
    await button.waitFor();
    const ringed = () => fixture(page, ({ element }) => element.shadowRoot.querySelectorAll(".menu :focus-visible").length);
    assert.equal(await ringed(), 0);
    await page.keyboard.press("ArrowDown");
    assert.equal(await ringed(), 1);
    await button.scrollIntoViewIfNeeded();
    const bounds = await root.boundingBox();
    const target = await button.boundingBox();
    const menuBounds = await page.getByRole("menu").boundingBox();
    assert.ok(target.width >= menuBounds.width - 1 && target.height >= 42, JSON.stringify({ target, menuBounds }));
    assert.ok(target.x >= bounds.x && target.x + target.width <= bounds.x + bounds.width &&
      target.y >= bounds.y && target.y + target.height <= bounds.y + bounds.height,
    JSON.stringify({ target, bounds }));
    await button.tap();
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      return element.shadowRoot.pictureInPictureElement === element.videoElement
        && element.shadowRoot.querySelector("[part=root]").dataset.presentation === "picture_in_picture";
    });
    await pause.waitFor({ state: "hidden" });
    const pipTime = await fixture(page, ({ element }) => element.videoElement.currentTime);
    await page.waitForFunction((time) => globalThis.fixture.element.videoElement.currentTime > time, pipTime);

    await page.evaluate(() => document.exitPictureInPicture());
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      return element.shadowRoot.pictureInPictureElement === null
        && element.shadowRoot.querySelector("[part=root]").dataset.presentation === "inline";
    });
    assert.equal(await root.getAttribute("data-pip-suspended"), null);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.paused || element.videoElement.ended), false);
    assert.equal(await button.getAttribute("aria-checked"), "false");
    await page.locator("lux-player .menu-close").tap();
    await pause.tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused);
    assert.deepEqual(await fixture(page, ({ element, player }) => [element.videoElement.error, player.error, ...globalThis.fixture.errors]),
      [null, null]);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("Chromium routes the automatic Media Session action through the player", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({ "ui.pip.auto_enter": true }, "/mse/hls-fmp4.m3u8", () => {
    const session = navigator.mediaSession;
    const setActionHandler = session.setActionHandler.bind(session);
    session.setActionHandler = (action, handler) => {
      setActionHandler(action, handler);
      if (action === "enterpictureinpicture") {
        globalThis.pipAction = handler;
      }
    };
  });
  try {
    await ready(page);
    await page.waitForFunction(() => typeof globalThis.pipAction === "function");
    await page.evaluate(async () => {
      const { LuxUiEffect, LuxUiPresentation } = await import("/web/lux_ui.mjs");
      const button = document.createElement("button");
      button.textContent = "Deliver Media Session action";
      button.addEventListener("click", () => globalThis.pipAction({
        action: "enterpictureinpicture", enterPictureInPictureReason: "contentoccluded",
      }));
      document.body.append(button);
      globalThis.pipRequests = 0;
      globalThis.fixture.element.addEventListener("uieffect", ({ detail }) => {
        if (detail.kind === LuxUiEffect.REQUEST_PRESENTATION
          && detail.presentation === LuxUiPresentation.PICTURE_IN_PICTURE) {
          globalThis.pipRequests += 1;
        }
      });
    });
    const action = page.getByRole("button", { name: "Deliver Media Session action" });
    await action.click();
    assert.equal(await page.evaluate(() => globalThis.pipRequests), 0);
    await startPlayback(page, 0.1);
    await action.click();
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      return element.shadowRoot.pictureInPictureElement === element.videoElement
        && element.shadowRoot.querySelector(".root").hasAttribute("data-pip-suspended");
    });
    assert.equal(await page.evaluate(() => globalThis.pipRequests), 1);
    await page.evaluate(() => document.exitPictureInPicture());
    await page.waitForFunction(() => !globalThis.fixture.element.shadowRoot.querySelector(".root").hasAttribute("data-pip-suspended"));
    await fixture(page, ({ element }) => { element.remove(); });
    assert.equal(await page.evaluate(() => globalThis.pipAction), null);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("WebKit clears and restores its native automatic picture-in-picture opt-in", {
  skip: skip || (browserName !== "webkit" && "WebKit automatic picture-in-picture attribute"),
}, async (t) => {
  const { page, failures, close } = await openEngine({ "ui.pip.auto_enter": true }, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    const exposesAutoPip = await fixture(page, ({ element }) => "autoPictureInPicture" in element.videoElement);
    const canEnterPip = await fixture(page, ({ element }) => document.pictureInPictureEnabled === true && typeof element.videoElement.requestPictureInPicture === "function");
    if (!exposesAutoPip || !canEnterPip) {
      t.skip("This WebKit host does not expose the automatic PiP opt-in");
      return;
    }
    const nativeOptIn = () => fixture(page,
      ({ element }) => [element.videoElement.autoPictureInPicture, element.videoElement.hasAttribute("autopictureinpicture")]);
    assert.deepEqual(await nativeOptIn(), [true, true]);
    await fixture(page, ({ element }) => { element.remove(); });
    assert.deepEqual(await nativeOptIn(), [false, false]);
    await fixture(page, ({ element }) => { document.body.append(element); });
    assert.deepEqual(await nativeOptIn(), [true, true]);
    await fixture(page, ({ element }) => { element.detachPlayer(); });
    assert.deepEqual(await nativeOptIn(), [false, false]);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("the settings menu lists audio and quality, and a choice changes the track on the player", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({}, "/hls/master.m3u8");
  try {
    await ready(page);
    assert.deepEqual(await fixture(page, ({ element }) => element.ui !== null && globalThis.fixture.errors), []);
    await openSettings(page);
    assert.deepEqual(await page.getByRole("menuitem").locator(":scope > .menu-label").allTextContents(), ["Quality", "Audio", "Speed"]);
    assert.equal(await page.locator("lux-player [data-control=settings]").getAttribute("aria-expanded"), "true");

    await page.getByRole("menuitem", { name: "Audio" }).click();
    await page.getByRole("menuitemradio").first().waitFor();
    const audio = await page.getByRole("menuitemradio").allTextContents();
    assert.equal(audio.length, 2, JSON.stringify(audio));
    assert.equal(await page.getByRole("menuitemradio").nth(0).getAttribute("aria-checked"), "true");
    assert.equal(await page.getByRole("menuitemradio").nth(1).getAttribute("aria-checked"), "false");
    await page.getByRole("menuitemradio").nth(1).click();
    await page.getByRole("menuitemradio", { checked: true }).and(page.getByRole("menuitemradio").nth(1)).waitFor();
    await closeSubmenu(page);

    await openSettings(page);
    await page.getByRole("menuitem", { name: "Audio" }).click();
    await page.getByRole("menuitemradio").first().waitFor();
    assert.equal(await page.getByRole("menuitemradio").nth(0).getAttribute("aria-checked"), "false");
    assert.equal(await page.getByRole("menuitemradio").nth(1).getAttribute("aria-checked"), "true");
    await page.keyboard.press("Escape");
    await page.keyboard.press("Escape");

    await openSettings(page);
    await page.getByRole("menuitem", { name: "Quality" }).click();
    await page.getByRole("menuitemradio").first().waitFor();
    const quality = await page.getByRole("menuitemradio").locator(":scope > .menu-label").allTextContents();
    assert.ok(quality.length >= 3, JSON.stringify(quality));
    assert.equal(quality[0], "Auto");
    assert.equal(await page.getByRole("menuitemradio").nth(0).getAttribute("aria-checked"), "true");
    await page.getByRole("menuitemradio").nth(quality.length - 1).click();
    await page.getByRole("menuitemradio", { checked: true })
      .and(page.getByRole("menuitemradio").nth(quality.length - 1)).waitFor();
    await closeSubmenu(page);
    await openSettings(page);
    await page.getByRole("menuitem", { name: "Quality" }).click();
    await page.getByRole("menuitemradio").first().waitFor();
    assert.equal(await page.getByRole("menuitemradio").nth(0).getAttribute("aria-checked"), "false");
    assert.equal(await page.getByRole("menuitemradio").nth(quality.length - 1).getAttribute("aria-checked"), "true");
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

for (const [theme, style] of [["dawn", "panel"], ["comet", "list"], ["lantern", "sheet"], ["beam", "drawer"]]) {
  test(`app panels inherit the ${style} style and deliver choices without invoking settings`, { skip: skipDesktop }, async () => {
    const { context, page, failures } = await openEngine({ "ui.theme.id": `cat.lux.theme.${theme}` }, "/hls/master.m3u8", undefined, {
      contextOptions: { reducedMotion: "reduce" },
    });
    try {
      await ready(page);
      assert.equal(await fixture(page, ({ element }) => {
        const description = {
          id: "chapters", kind: "page", label: "Chapters",
          body: "Select a chapter", percentage: 100,
          children: [{
            id: "extras", kind: "page", label: "Extras",
            body: "Choose how to continue", percentage: 87,
            children: [
              { id: "repeat", kind: "toggle", label: "Repeat" },
              { id: "previous", kind: "choice", label: "Previous answer", answer: "wrong", disabled: true },
              { id: "submit", kind: "action", label: "Submit" },
              { id: "control:statistics", kind: "choice", label: "Credits" },
            ],
          }],
        };
        globalThis.fixture.panel = description;
        globalThis.fixture.choices = [];
        element.addEventListener("uieffect", ({ detail }) => {
          if (detail.panelChoice !== undefined) {
            globalThis.fixture.choices.push(detail.panelChoice);
            if (detail.panelChoice.itemId === "repeat") {
              description.children[0].children[0].selected = true;
              element.showPanel(description);
            }
          }
        });
        return element.showPanel(description);
      }), true);
      const menu = page.locator(`lux-player .menu[data-plugin][data-menu-style="${style}"]`);
      await menu.locator(".menu-panel-summary").getByText("Select a chapter").waitFor();
      await menu.locator(".menu-panel-summary").getByText("100%").waitFor();
      await menu.getByRole("menuitem", { name: "Extras", exact: true }).click();
      await menu.locator(".menu-panel-summary").getByText("Choose how to continue").waitFor();
      await menu.locator(".menu-panel-summary").getByText("87%").waitFor();
      const repeat = menu.getByRole("menuitemcheckbox", { name: "Repeat", exact: true });
      await repeat.click();
      await menu.getByRole("menuitemcheckbox", { name: "Repeat", exact: true, checked: true }).waitFor();
      const disabled = menu.getByRole("menuitemradio", { name: "Previous answer, Incorrect" });
      await disabled.waitFor();
      assert.equal(await disabled.getAttribute("aria-disabled"), "true");
      assert.equal(await disabled.locator(".menu-answer").textContent(), "Incorrect");
      await disabled.click({ force: true });
      assert.equal((await fixture(page, () => globalThis.fixture.choices)).length, 1);
      await menu.getByRole("menuitem", { name: "Submit", exact: true }).click();
      await menu.waitFor({ state: "hidden" });
      assert.deepEqual(await fixture(page, () => globalThis.fixture.choices), [
        { panelId: "chapters", itemId: "repeat" },
        { panelId: "chapters", itemId: "submit" },
      ]);
      assert.equal(await fixture(page, ({ element, panel }) => element.showPanel(panel)), true);
      await menu.getByRole("menuitem", { name: "Extras", exact: true }).click();
      await menu.getByRole("menuitemradio", { name: "Credits", exact: true }).click();
      await menu.waitFor({ state: "hidden" });
      assert.deepEqual(await fixture(page, () => globalThis.fixture.choices), [
        { panelId: "chapters", itemId: "repeat" },
        { panelId: "chapters", itemId: "submit" },
        { panelId: "chapters", itemId: "control:statistics" },
      ]);
      assert.equal(await fixture(page, ({ element, panel }) => element.showPanel(panel)), true);
      await menu.waitFor();
      assert.equal(await fixture(page, ({ element, panel }) => {
        element.reportAdEvent({ type: "adbreakstart" });
        return element.showPanel(panel);
      }), false);
      await menu.waitFor({ state: "hidden" });
      assert.deepEqual(failures, []);
    } finally {
      await context.close();
    }
  });

}

test("the Up next card counts down, takes focus, cancels and plays the next video", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({}, "/hls/master.m3u8", undefined, { width: 720 });
  let passed = false;
  try {
    await ready(page);
    await fixture(page, ({ element }) => {
      element.dataset.playNext = "0";
      element.addEventListener("playnext", (event) => {
        event.preventDefault();
        element.dataset.playNext = String(Number(element.dataset.playNext) + 1);
      });
      element.nextVideo = { title: "Next film", duration: 754 };
    });
    const card = page.locator("lux-player [part=up-next]");
    const playNow = page.getByRole("button", { name: "Play now", exact: true });
    const cancel = page.getByRole("button", { name: "Cancel", exact: true });
    const offers = () => page.locator("lux-player").evaluate((element) => Number(element.dataset.playNext));
    const finish = () => fixture(page, async ({ element, player }) => {
      await player.play();
      element.currentTime = element.duration - 0.2;
    });
    assert.equal(await card.isVisible(), false);

    await page.getByRole("button", { name: "Play", exact: true }).focus();
    await finish();
    await card.waitFor();
    assert.match(await card.textContent(), /Up next in [78]Next film12:34/);
    assert.equal(await page.locator("lux-player").evaluate((element) => element.shadowRoot.activeElement?.dataset.control), "up_next_play");
    if (process.env.LUX_UP_NEXT_SHOTS) {
      for (const width of [720, 560, 400, 300, 220]) {
        await page.locator("lux-player").evaluate((element, value) => { element.style.width = `${value}px`; }, width);
        await page.waitForTimeout(100);
        await page.locator("lux-player").screenshot({ path: `${process.env.LUX_UP_NEXT_SHOTS}/up-next-${width}.png` });
      }
      await page.locator("lux-player").evaluate((element) => { element.style.width = "720px"; });
    }
    await cancel.click();
    await cancel.waitFor({ state: "hidden" });
    assert.match(await card.textContent(), /^Up nextNext film/);
    assert.equal(await page.locator("lux-player").evaluate((element) => element.shadowRoot.activeElement?.dataset.control), "play_pause");
    assert.equal(await offers(), 0);

    await playNow.click();
    await card.waitFor({ state: "hidden" });
    assert.equal(await offers(), 1);

    await fixture(page, ({ element }) => {
      element.currentTime = 0;
      element.nextVideo = { title: "Another film" };
    });
    await finish();
    await card.waitFor();
    await page.waitForFunction(() => globalThis.fixture.element.dataset.playNext === "2", undefined, { timeout: 15000 });
    await card.waitFor({ state: "hidden" });
    assert.deepEqual(failures, []);
    passed = true;
  } finally {
    await close(!passed);
  }
});

test("the settings panel opens and closes with a short press and gives way to the statistics code after a hold", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.dawn" }, "/hls/master.m3u8");
  try {
    await ready(page);
    const settings = page.locator("lux-player [data-control=settings]");
    const menu = page.locator("lux-player [data-menu-style=panel]");
    const code = page.locator("lux-player [part=statistics-code]");
    await settings.click();
    await menu.waitFor();
    await settings.click();
    await menu.waitFor({ state: "hidden" });
    await settings.click();
    await menu.waitFor();
    const box = await settings.boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.down();
    await code.waitFor({ timeout: 10000 });
    assert.equal(await menu.isHidden(), true);
    await page.mouse.up();
    assert.equal(await code.isVisible(), true);
    assert.equal(await menu.isHidden(), true);
    await page.keyboard.press("Escape");
    await code.waitFor({ state: "hidden" });
    assert.equal(await menu.isHidden(), true);
    await settings.click();
    await menu.waitFor();
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a list theme shows its categories beside their choices and closes in one step", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.comet" }, "/hls/master.m3u8");
  try {
    await ready(page);
    const settings = page.locator("lux-player [data-control=settings]");
    const menu = page.locator("lux-player [data-menu-style=list]");
    const categories = menu.getByRole("menu", { name: "Settings", exact: true });
    const choices = (name) => menu.getByRole("menu", { name, exact: true });
    const category = (name) => categories.getByRole("menuitem", { name, exact: true });
    const focused = (name) => menu.locator("[role^=menuitem]:focus").getByText(name, { exact: true }).waitFor();
    await settings.click();
    await choices("Quality").waitFor();
    assert.equal(await category("Quality").getAttribute("aria-expanded"), "true");
    await focused("Quality");
    await page.locator("lux-player [data-control=settings]").waitFor({ state: "hidden" });
    const columns = () => fixture(page, async ({ element }) => {
      const menu = element.shadowRoot.querySelector(".menu");
      await Promise.all(menu.getAnimations({ subtree: true }).map((animation) => animation.finished.catch(() => null)));
      const category = menu.querySelector("ul:not(.menu-options) [role=menuitem]").getBoundingClientRect();
      return [...menu.querySelectorAll('.menu-options:not(.menu-past) [role^="menuitem"]')].map((row) => {
        const box = row.getBoundingClientRect();
        return [Math.round(box.width), Math.round(box.left - category.right)];
      });
    });
    assert.deepEqual([...new Set((await columns()).map(String))], ["200,14"]);
    await page.keyboard.press("ArrowRight");
    await choices("Quality").locator("[aria-checked=true]:focus").waitFor();
    await page.keyboard.press("ArrowLeft");
    await focused("Quality");
    const rows = () => fixture(page, ({ element }) => {
      const list = element.shadowRoot.querySelector(".menu-scroll > ul:not(.menu-options)");
      return [...list.children].map((row) => {
        const box = row.getBoundingClientRect();
        const text = document.createRange();
        text.selectNodeContents(row);
        const word = text.getBoundingClientRect();
        const style = getComputedStyle(row);
        const pressed = element.shadowRoot.elementFromPoint(box.left - 30, box.top + box.height / 2);
        return {
          start: word.left - box.left, end: box.right - word.right, right: box.right, width: box.width,
          ring: row.matches(":focus-visible") ? [style.outlineWidth, style.outlineOffset, style.borderRadius] : null,
          reaches: pressed?.closest("[role^=menuitem]") === row,
        };
      });
    });
    const even = (measured) => {
      for (const row of measured) {
        assert.ok(Math.abs(row.start - 10) < .6 && Math.abs(row.end - 10) < .6, JSON.stringify(row));
        assert.ok(Math.abs(row.right - measured[0].right) < .1);
        assert.equal(row.reaches, true);
      }
      assert.ok(new Set(measured.map(({ width }) => Math.round(width))).size > 1);
    };
    const measured = await rows();
    even(measured);
    assert.deepEqual(measured.filter(({ ring }) => ring !== null).map(({ ring }) => ring), [["2px", "-2px", "11px"]]);

    await category("Speed").click();
    await choices("Speed").waitFor();
    assert.equal(await category("Speed").getAttribute("aria-expanded"), "true");
    await choices("Speed").getByRole("menuitemradio", { name: "1.5×", exact: true }).click();
    await choices("Speed").locator("[aria-checked=true]", { hasText: "1.5×" }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 1.5);

    await page.emulateMedia({ reducedMotion: "no-preference" });
    const turn = await fixture(page, async ({ element }) => {
      const shadow = element.shadowRoot;
      const box = () => {
        const { left, width } = shadow.querySelector('.menu-options:not(.menu-past) [role^="menuitem"]').getBoundingClientRect();
        return [left, width];
      };
      [...shadow.querySelectorAll(".menu-scroll > ul:first-of-type > li, .menu-scroll > ul:first-of-type > button")]
        .find((row) => row.textContent.includes("Quality")).click();
      const frames = [];
      let turned = false;
      const end = performance.now() + 400;
      while (performance.now() < end) {
        await new Promise((resolve) => requestAnimationFrame(resolve));
        turned ||= shadow.querySelector(".menu-past") !== null;
        frames.push(box().map(Math.round).join());
      }
      return { turned, frames: [...new Set(frames)].length };
    });
    assert.deepEqual(turn, { turned: true, frames: 1 });
    await page.emulateMedia({ reducedMotion: "reduce" });
    await choices("Quality").waitFor();
    await category("Speed").click();
    await choices("Speed").waitFor();
    await page.keyboard.press("ArrowRight");
    await focused("1.5×");
    await page.keyboard.press("ArrowDown");
    await focused("2×");
    await page.keyboard.press("Enter");
    await choices("Speed").locator("[aria-checked=true]", { hasText: "2×" }).waitFor();
    await page.keyboard.press("ArrowLeft");
    await focused("Speed");
    await page.keyboard.press("ArrowUp");
    await focused("Audio");
    assert.equal(await category("Speed").getAttribute("aria-expanded"), "true");
    await page.keyboard.press("Enter");
    await categories.locator("[aria-expanded=false]").getByText("Speed", { exact: true }).waitFor();
    await page.keyboard.press("ArrowRight");
    await page.keyboard.press("Escape");
    await menu.waitFor({ state: "hidden" });
    await settings.waitFor();

    await fixture(page, ({ element }) => { element.style.width = "300px"; });
    await page.locator("lux-player [data-width-narrow]").waitFor();
    await settings.click();
    await category("Mute").click();
    await category("Unmute").waitFor();
    assert.equal(await fixture(page, ({ player }) => player.muted), true);
    await menu.getByRole("button", { name: "Close", exact: true }).click();
    await menu.waitFor({ state: "hidden" });

    const near = page.locator("lux-player .root[data-progress-near]");
    await page.mouse.move(890, 590);
    assert.equal(await near.count(), 0);
    await fixture(page, ({ element }) => { element.style.height = "540px"; });
    await page.locator("lux-player .root[data-upright]").waitFor();
    await near.waitFor();
    await settings.click();
    await choices("Quality").waitFor();
    assert.deepEqual([...new Set((await columns()).map(String))], ["140,0"]);
    assert.deepEqual(await fixture(page, ({ element }) => {
      const shadow = element.shadowRoot;
      const rows = [...shadow.querySelectorAll('.menu-options:not(.menu-past) [role^="menuitem"]')];
      return rows.filter((row) => {
        const box = row.getBoundingClientRect();
        const inside = box.bottom < element.getBoundingClientRect().bottom;
        return inside && !row.contains(shadow.elementFromPoint(box.left + 1, box.top + box.height / 2));
      }).map((row) => row.textContent);
    }), []);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a sheet theme shows every section at once and opens a page for a long list of tracks", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.lantern" }, "/hls/master.m3u8");
  try {
    await ready(page);
    await fixture(page, ({ player }) => {
      player.addTextTrack(1, "English captions", "en");
      player.addTextTrack(1, "French captions", "fr");
    });
    const settings = page.locator("lux-player [data-control=settings]");
    const menu = page.locator("lux-player [data-menu-style=sheet]");
    const section = (name) => menu.getByRole("group", { name, exact: true });
    const radio = (group, name) => section(group).getByRole("menuitemradio", { name, exact: true });
    const focused = (group, name) => section(group).locator("[role^=menuitem]:focus").getByText(name, { exact: true }).waitFor();
    await settings.click();
    for (const name of [/^Quality/, "Audio", "Subtitles", "Speed"]) {
      await menu.getByRole("group", { name, exact: typeof name === "string" }).waitFor();
    }
    await focused("Quality", "Auto");
    await page.keyboard.press("ArrowDown");
    await focused("Audio", "English");
    await page.keyboard.press("ArrowRight");
    await focused("Audio", "Espanol");
    await page.keyboard.press("Enter");
    await section("Audio").locator("[aria-checked=true]", { hasText: "Espanol" }).waitFor();

    await radio("Speed", "1.5×").click();
    await section("Speed").locator("[aria-checked=true]", { hasText: "1.5×" }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 1.5);
    await radio("Audio", "English").click();
    await section("Audio").locator("[aria-checked=true]", { hasText: "English" }).waitFor();

    await menu.getByRole("menuitem", { name: "Subtitles, Off", exact: true }).click();
    await menu.getByRole("menuitemradio", { name: "French captions", exact: true }).click();
    await menu.locator("[aria-checked=true]", { hasText: "French captions" }).waitFor();
    await page.keyboard.press("Escape");
    await section("Speed").waitFor();
    await menu.getByRole("menuitem", { name: "Subtitles, French captions", exact: true }).waitFor();
    await page.keyboard.press("Escape");
    await menu.waitFor({ state: "hidden" });
    await settings.waitFor();
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a drawer theme stands on the whole right edge with its own close button", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.beam" }, "/hls/master.m3u8");
  try {
    await ready(page);
    const settings = page.locator("lux-player [data-control=settings]");
    const menu = page.locator("lux-player [data-menu-style=drawer]");
    const quality = menu.getByRole("group", { name: "Quality", exact: true });
    const focused = () => quality.locator("[role=menuitemradio]:focus");
    await settings.click();
    await focused().getByText("Auto", { exact: true }).waitFor();
    await page.keyboard.press("ArrowDown");
    await focused().getByText("180p", { exact: true }).waitFor();
    await page.keyboard.press("Enter");
    await quality.locator("[aria-checked=true]", { hasText: "180p" }).waitFor();
    await page.waitForFunction(() => {
      const root = globalThis.fixture.element.shadowRoot;
      const panel = root.querySelector("[data-menu-style=drawer]");
      return panel.getAnimations().length === 0;
    });
    const [drawer, player] = await Promise.all([menu.boundingBox(), page.locator("lux-player").boundingBox()]);
    assert.deepEqual([Math.round(drawer.width), Math.round(drawer.height), Math.round(drawer.x + drawer.width)],
      [304, Math.round(player.height), Math.round(player.x + player.width)]);
    await menu.getByRole("button", { name: "Close", exact: true }).click();
    await menu.waitFor({ state: "hidden" });
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

for (const [style, theme] of [
  ["panel", "dawn"], ["list", "comet"], ["sheet", "lantern"], ["drawer", "beam"],
]) {
  test(`the ${style} settings scroll without a rounded clip over the video`, { skip: skipChromium }, async () => {
    const { page, failures, close } = await openEngine({ "ui.theme.id": `cat.lux.theme.${theme}` }, "/hls/master.m3u8", undefined, {
      width: 400, contextOptions: { reducedMotion: "reduce" },
    });
    try {
      await ready(page);
      await page.addStyleTag({ content: `
        lux-player { height: 225px; border-radius: 18px; overflow: clip; }
        lux-player::part(menu) { border-radius: 18px; }
      ` });
      await fixture(page, ({ player }) => {
        for (let track = 1; track <= 16; track += 1) {
          player.addTextTrack(1, `Caption track ${String(track).padStart(2, "0")}`, "en");
        }
      });
      const { width, height } = await page.locator("lux-player").boundingBox();
      assert.deepEqual([width, height], [400, 225]);
      const menu = page.locator("lux-player [part=menu]");
      await page.locator("lux-player [data-control=settings]").click();
      await menu.waitFor();
      assert.equal(await menu.getAttribute("data-menu-style"), style);
      assert.equal(await menu.evaluate((node) => getComputedStyle(node).borderTopLeftRadius), "18px");
      const roundedClips = () => fixture(page, ({ element }) => {
        const video = element.videoElement;
        const picture = video.getBoundingClientRect();
        return [...element.shadowRoot.querySelectorAll("*")].filter((node) => {
          if (node.contains(video) || !node.checkVisibility({ visibilityProperty: true, opacityProperty: true })) return false;
          const box = node.getBoundingClientRect();
          if (Math.min(picture.right, box.right) <= Math.max(picture.left, box.left)
              || Math.min(picture.bottom, box.bottom) <= Math.max(picture.top, box.top)) return false;
          const css = getComputedStyle(node);
          return (css.overflowX !== "visible" || css.overflowY !== "visible")
            && [css.borderTopLeftRadius, css.borderTopRightRadius, css.borderBottomLeftRadius, css.borderBottomRightRadius]
              .some((radius) => radius.split(" ").some((length) => Number.parseFloat(length) > 0));
        }).map((node) => node.getAttribute("class") ?? node.localName);
      });
      assert.deepEqual(await roundedClips(), []);
      await menu.getByRole("menuitem", { name: /^Subtitles\b/ }).click();
      const last = menu.getByRole("menuitemradio", { name: "Caption track 16", exact: true });
      await last.waitFor();
      assert.deepEqual(await roundedClips(), []);
      const scroller = menu.locator(style === "list" ? ".menu-options" : ".menu-scroll");
      const scroll = await scroller.evaluate((node) => ({
        distance: node.scrollHeight - node.clientHeight, mask: getComputedStyle(node).maskImage,
      }));
      assert.ok(scroll.distance > 0);
      assert.notEqual(scroll.mask, "none");
      const viewport = await scroller.boundingBox();
      assert.ok((await last.boundingBox()).y >= viewport.y + viewport.height);
      await page.mouse.move(viewport.x + viewport.width / 2, viewport.y + viewport.height / 2);
      await page.mouse.wheel(0, scroll.distance + 20);
      await page.waitForFunction(([node, row]) => {
        const viewport = node.getBoundingClientRect();
        const box = row.getBoundingClientRect();
        return node.scrollTop > 0 && box.top >= viewport.top && box.bottom <= viewport.bottom
          && getComputedStyle(node).maskImage === "none";
      }, [await scroller.elementHandle(), await last.elementHandle()]);
      assert.deepEqual(failures, []);
    } finally {
      await close();
    }
  });
}

test("the settings panel lists the speeds of the theme and names what the mute row does", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.dawn" }, "/hls/master.m3u8");
  try {
    await ready(page);
    const settings = page.locator("lux-player [data-control=settings]");
    const menu = page.locator("lux-player [data-menu-style=panel]");
    const speeds = async () => {
      await settings.click();
      await menu.getByRole("menuitem", { name: /^Speed/ }).click();
      await menu.getByRole("menuitemradio").first().waitFor();
      const labels = await menu.getByRole("menuitemradio").allTextContents();
      const chosen = await menu.locator("[aria-checked=true]").textContent();
      await page.keyboard.press("Escape");
      await page.keyboard.press("Escape");
      await menu.waitFor({ state: "hidden" });
      return { labels, chosen };
    };
    assert.deepEqual(await speeds(), { labels: ["0.5×", "1×", "1.25×", "1.5×", "2×"], chosen: "1×" });
    await fixture(page, ({ player }) => { player.playbackRate = 0.75; });
    assert.deepEqual(await speeds(), { labels: ["0.5×", "0.75×", "1×", "1.25×", "1.5×", "2×"], chosen: "0.75×" });

    await settings.click();
    await menu.getByRole("menuitem", { name: /^Speed/ }).click();
    await menu.getByRole("menuitemradio", { name: "2×", exact: true }).click();
    await menu.locator("[aria-checked=true]", { hasText: "2×" }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 2);
    assert.equal(await menu.getByRole("menuitemradio").count(), 5);
    await page.keyboard.press("Escape");
    await page.keyboard.press("Escape");
    await menu.waitFor({ state: "hidden" });

    await fixture(page, ({ element }) => { element.style.width = "300px"; });
    await page.locator("lux-player [data-width-narrow]").waitFor();
    await settings.click();
    const row = (name) => menu.getByRole("menuitem", { name, exact: true });
    await row("Mute").click();
    await row("Unmute").waitFor();
    assert.equal(await row("Unmute").getAttribute("aria-checked"), null);
    assert.equal(await fixture(page, ({ player }) => player.muted), true);
    await row("Unmute").click();
    await row("Mute").waitFor();
    assert.equal(await fixture(page, ({ player }) => player.muted), false);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("captions slide beside the open settings and back", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.dawn" }, "/hls/master.m3u8");
  try {
    await ready(page);
    await page.setViewportSize({ width: 1000, height: 700 });
    await fixture(page, ({ element, player }) => {
      element.style.width = "960px";
      element.style.height = "540px";
      const url = new URL("/captions.vtt", location.href).href;
      globalThis.fixture.captions = player.addTextTrackFromUrl(url, 1, "English captions", "en");
      globalThis.fixture.captions.mode = 2;
    });
    await page.locator("lux-player [data-caption-cue]").waitFor();
    const middle = (wanted) => page.waitForFunction((x) => {
      const { element } = globalThis.fixture;
      const cue = element.shadowRoot.querySelector("[data-caption-cue]");
      const { left, width } = cue.getBoundingClientRect();
      return Math.abs(left + width / 2 - element.getBoundingClientRect().left - x) < 1;
    }, wanted);
    await middle(480);
    const settings = page.locator("lux-player [data-control=settings]");
    const menu = page.locator("lux-player [data-menu-style=panel]");
    await settings.click();
    await menu.waitFor();
    await middle(330);
    await page.keyboard.press("Escape");
    await menu.waitFor({ state: "hidden" });
    await middle(480);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("an upright player keeps the time and moves the sound to the settings, which hide the controls", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.theme.id": "cat.lux.theme.dawn" }, "/hls/master.m3u8");
  try {
    await ready(page);
    const control = (name) => page.locator(`lux-player .controls [data-control=${name}]`);
    const time = page.locator("lux-player [part=time]");
    const menu = page.locator("lux-player [data-menu-style=panel]");
    const upright = page.locator("lux-player [data-upright]");
    const resize = async (width, height) => {
      await page.setViewportSize({ width: 900, height: height + 100 });
      await fixture(page, ({ element }, [across, down]) => {
        element.style.width = `${across}px`;
        element.style.height = `${down}px`;
      }, [width, height]);
    };
    for (const [width, height] of [[330, 587], [700, 900]]) {
      await resize(width, height);
      await upright.waitFor();
      assert.match(await time.innerText(), /^0:00\s*\/\s*0:/, String(width));
      await page.waitForFunction((knob) => new DOMMatrixReadOnly(getComputedStyle(knob).transform).a === 1,
        await page.locator("lux-player .seek-knob").elementHandle());
      assert.equal(await control("mute").isVisible(), false);
      assert.equal(await control("volume").isVisible(), false);
      await control("settings").click();
      await menu.waitFor();
      assert.equal(await menu.getByRole("menuitem", { name: "Mute", exact: true }).isVisible(), true);
      for (const name of ["play_pause", "settings", "fullscreen"]) {
        await control(name).waitFor({ state: "hidden" });
      }
      await page.keyboard.press("Escape");
      await menu.waitFor({ state: "hidden" });
      await control("settings").waitFor();
    }
    await resize(700, 400);
    await control("mute").waitFor();
    assert.equal(await upright.count(), 0);
    await control("settings").click();
    await menu.waitFor();
    assert.equal(await menu.getByRole("menuitem", { name: "Mute", exact: true }).count(), 0);
    assert.equal(await control("play_pause").isVisible(), true);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a click and the shared keys play, pause and seek through the machine, and the seek bar follows", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({}, "/hls/master.m3u8");
  try {
    await ready(page);
    await page.getByRole("button", { name: "Play" }).click();
    await page.getByRole("button", { name: "Pause" }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.paused), false);
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.3, undefined, { timeout: 30000 });
    const width = () => page.locator("lux-player [part=seekbar-played]").evaluate((node) => Number.parseFloat(node.style.width));
    await page.waitForFunction(() => Number.parseFloat(globalThis.fixture.element.shadowRoot.querySelector("[part=seekbar-played]").style.width) > 0, undefined, { timeout: 30000 });
    assert.ok((await width()) > 0);
    assert.match(await page.locator("lux-player [part=time]").textContent(), /^0:0\d\/0:0[12]$/);

    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("k");
    await page.getByRole("button", { name: "Play" }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.paused), true);
    const held = await width();
    await page.evaluate(() => new Promise((resolveFrames) => requestAnimationFrame(() => requestAnimationFrame(resolveFrames))));
    assert.equal(await width(), held);
    await page.keyboard.press("Space");
    await page.getByRole("button", { name: "Pause" }).waitFor();
    await page.keyboard.press("m");
    await page.waitForFunction(() => globalThis.fixture.player.muted === true);
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.muted === true);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[data-control=mute]").getAttribute("aria-pressed") === "true");
    await page.keyboard.press("m");
    await page.waitForFunction(() => globalThis.fixture.player.muted === false);
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.muted === false);

    await page.locator("lux-player [part=root]").focus();
    for (let step = 0; step < 20; ++step) {
      await page.keyboard.press("ArrowDown");
    }
    await page.waitForFunction(() => globalThis.fixture.player.volume === 0);
    const mute = page.locator("lux-player [data-control=mute]");
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[data-control=mute]").getAttribute("aria-expanded") === "true");
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[data-control=mute]").getAttribute("aria-expanded") === "false");
    assert.equal(await mute.getAttribute("aria-pressed"), "true");
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("m");
    await page.waitForFunction(() => globalThis.fixture.player.volume === 0.5);
    assert.equal(await fixture(page, ({ player }) => player.muted), false);

    const box = await page.locator("lux-player [part=seekbar]").boundingBox();
    await page.mouse.click(box.x + box.width * 0.9, box.y + box.height / 2);
    await page.waitForFunction(() => globalThis.fixture.player.currentTime > 1.5, undefined, { timeout: 30000 });
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test(`${browserName} shows only the frames at the pointer while the seek bar is dragged`, { skip: skipDesktop }, async (context) => {
  const { page, failures, close } = await openEngine({ "buffer.back_goal_ms": 60000 }, "/seek-stamped/manifest.mpd");
  let passed = false;
  try {
    if (!(await mediaSourceSupports(page, { mseType: 'video/mp4; codecs="avc1.64000c"' }))) {
      passed = true;
      context.skip("MediaSource does not support H.264");
      return;
    }
    await page.waitForFunction(() => globalThis.fixture.player.duration > 11, undefined, { timeout: 30000 });
    await page.getByRole("button", { name: "Play" }).click();
    await page.waitForFunction(() => {
      const { buffered, currentTime } = globalThis.fixture.element.videoElement;
      return currentTime > 0.4 && buffered.length === 1 && buffered.start(0) < 0.1 && buffered.end(0) > 11.9;
    }, undefined, { timeout: 30000 });
    await page.evaluate(async () => {
      const { createCanvasStampReader } = await import("/web/evidence.mjs");
      const video = globalThis.fixture.element.videoElement;
      const read = createCanvasStampReader();
      const shown = [];
      const sample = () => {
        const stamp = read(video);
        if (stamp !== null && shown.at(-1) !== (stamp & 0xffffff)) shown.push(stamp & 0xffffff);
      };
      const loop = () => {
        sample();
        requestAnimationFrame(loop);
      };
      requestAnimationFrame(loop);
      globalThis.fixture.drag = {
        collect: () => {
          sample();
          return shown;
        },
      };
    });
    const box = await page.locator("lux-player [part=seekbar]").boundingBox();
    const y = box.y + box.height / 2;
    const at = (seconds) => box.x + box.width * seconds / 12;
    const landed = async (seconds) => {
      const handle = await page.waitForFunction((target) => {
        const { element, player, drag } = globalThis.fixture;
        const video = element.videoElement;
        if (player.seeking || video.seeking || Math.abs(video.currentTime - target) > 0.025) return false;
        const frame = Math.floor(video.currentTime * 25 + 0.001);
        return drag.collect().at(-1) === frame && { frame, time: video.currentTime };
      }, seconds, { timeout: 30000 });
      return handle.jsonValue();
    };
    await page.mouse.move(at(1), y);
    await page.mouse.down();
    const from = await page.evaluate(() => globalThis.fixture.drag.collect().length);
    const requested = [];
    for (const seconds of [3.62, 3.9, 4.02, 5.98, 6.02, 9.5, 4.62, 2.1, 10.42]) {
      await page.mouse.move(at(seconds), y);
      requested.push((await landed(seconds)).frame);
    }
    const held = await page.evaluate(async () => {
      const { element, drag } = globalThis.fixture;
      const before = { count: drag.collect().length, time: element.videoElement.currentTime };
      await new Promise((resolveDelay) => setTimeout(resolveDelay, 400));
      return { before, after: { count: drag.collect().length, time: element.videoElement.currentTime } };
    });
    assert.deepEqual(held.after, held.before, "playback ran on during the drag");
    assert.equal(await fixture(page, ({ player }) => player.paused), false);
    const during = await page.evaluate((start) => globalThis.fixture.drag.collect().slice(start), from);
    const first = during.findIndex((frame) => frame === requested[0]);
    assert.ok(first >= 0, JSON.stringify({ during, requested }));
    const unrequested = during.slice(first).filter((frame) => !requested.includes(frame));
    assert.deepEqual(unrequested, [], JSON.stringify({ during, requested }));

    const release = await page.evaluate(() => globalThis.fixture.drag.collect().length);
    await page.mouse.up();
    await page.waitForFunction((frame) => globalThis.fixture.element.videoElement.currentTime > (frame + 10) / 25,
      requested.at(-1), { timeout: 30000 });
    const after = await page.evaluate((start) => globalThis.fixture.drag.collect().slice(start), release);
    assert.ok(after.every((frame) => frame >= requested.at(-1)), JSON.stringify({ after, requested }));
    assert.deepEqual(failures, []);
    passed = true;
  } finally {
    await close(!passed);
  }
});

test("keyboard and remote wake hidden controls with their previous focus", { skip: skipDesktop }, async () => {
  for (const tv of [false, true]) {
    const settings = tv ? { "ui.spatial_navigation": "on" } : {};
    const { page, failures, close } = await openEngine(settings, "/hls/master.m3u8", null, {
      contextOptions: { reducedMotion: "reduce" },
    });
    try {
      await ready(page);
      for (const key of ["Enter", "ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight", "Space"]) {
        await page.locator("lux-player [data-control=play_pause]").focus();
        await fixture(page, ({ element }) => element.ui.dispatch("HIDE_CONTROLS"));
        await page.waitForFunction(() => {
          const shadow = globalThis.fixture.element.shadowRoot;
          return shadow.querySelector(".root").dataset.controls === "hidden";
        });
        assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.id), "root", `${tv} ${key}`);
        const before = await fixture(page, ({ element }) =>
          [...element.shadowRoot.querySelectorAll('[aria-live]')].map((node) => node.textContent));
        const paused = await fixture(page, ({ player }) => player.paused);
        const toggles = !tv && key === "Space";
        await page.keyboard.press(key);
        if (!tv && key.startsWith("Arrow")) {
          await fixture(page, ({ element }) => element.ui.dispatch("SHOW_CONTROLS"));
        }
        await page.waitForFunction(() => {
          const shadow = globalThis.fixture.element.shadowRoot;
          return shadow.querySelector(".root").dataset.controls === "visible"
            && shadow.activeElement?.getAttribute("data-control") === "play_pause";
        });
        if (toggles) {
          await page.waitForFunction((was) => globalThis.fixture.player.paused !== was, paused);
          continue;
        }
        if (tv || key === "Enter") {
          assert.deepEqual(await fixture(page, ({ element }) =>
            [...element.shadowRoot.querySelectorAll('[aria-live]')].map((node) => node.textContent)), before);
        }
        assert.equal(await fixture(page, ({ player }) => player.paused), paused);
      }
      assert.deepEqual(failures, []);
    } finally {
      await close();
    }
  }
});

test("a finger scroll wakes hidden controls and keeps the released playhead", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({}, "/hls/master.m3u8");
  try {
    await page.emulateMedia({ reducedMotion: "reduce" });
    await ready(page);
    await page.locator("lux-player .root[data-controls=visible] [data-control=seek_bar]:enabled").waitFor();
    await page.mouse.move(1, 1);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    const trackBox = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    await fixture(page, ({ element }) => element.ui.dispatch("HIDE_CONTROLS"));
    await page.waitForFunction(() => {
      const shadow = globalThis.fixture.element.shadowRoot;
      return shadow.querySelector("[part=root]").getAttribute("data-controls") === "hidden"
        && getComputedStyle(shadow.querySelector("[part=controls]")).visibility === "hidden";
    });
    const positions = await fixture(page, async ({ element }, { x, y, width, height }) => {
      const shadow = element.shadowRoot;
      const root = shadow.querySelector("[part=root]");
      const bar = shadow.querySelector("[part=seekbar]");
      const played = shadow.querySelector("[part=seekbar-played]");
      const wheel = (deltaX, momentum) => {
        const event = new WheelEvent("wheel", {
          bubbles: true, cancelable: true, composed: true, deltaX,
          clientX: x + width * 0.25, clientY: y + height / 2,
        });
        Object.defineProperty(event, "momentum", { value: momentum });
        shadow.elementFromPoint(event.clientX, event.clientY)?.dispatchEvent(event);
        return event.defaultPrevented;
      };
      const contact = wheel(0, false);
      const first = parseFloat(played.style.width);
      await new Promise((resolve) => requestAnimationFrame(resolve));
      const woke = root.getAttribute("data-controls") === "visible";
      const moved = wheel(-width * 0.4, false);
      const before = parseFloat(played.style.width);
      const lift = wheel(-width * 0.2, true);
      return { contact, first, woke, moved, lift, before, after: parseFloat(played.style.width), active: bar.hasAttribute("data-finger-scrub") };
    }, trackBox);
    assert.deepEqual([positions.contact, positions.moved, positions.lift], [true, true, true]);
    assert.equal(positions.woke, true);
    assert.ok(Math.abs(positions.first - 25) < 0.1);
    assert.ok(Math.abs(positions.before - 65) < 0.1);
    assert.equal(positions.after, positions.before);
    assert.equal(positions.active, false);
    await page.waitForFunction(() => {
      const { player } = globalThis.fixture;
      return Math.abs(player.currentTime - player.duration * 0.65) < 0.1;
    });
    const settled = await page.locator("lux-player [part=seekbar-played]").evaluate((node) => parseFloat(node.style.width));
    assert.ok(Math.abs(settled - positions.before) < 2, `Released at ${positions.before}%, settled at ${settled}%`);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} offers Play after the source changes during playback`, { skip: skipDesktop }, async (context) => {
  const clip = h264Clips.find(({ source }) => source === hlsFmp4Source);
  const { page, failures, close } = await openEngine({}, clip.source);
  let passed = false;
  try {
    if (!(await mediaSourceSupports(page, clip))) {
      passed = true;
      context.skip(`MediaSource does not support ${clip.mseType}`);
      return;
    }
    await ready(page);
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.getByRole("button", { name: "Pause", exact: true }).waitFor();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.3, undefined, { timeout: 30000 });

    await fixture(page, ({ element, player }, source) => {
      player.addEventListener("loadedmetadata", () => { element.dataset.reloaded = "true"; }, { once: true });
      element.setAttribute("src", new URL(`${source}?second`, location.href).href);
    }, hlsFmp4Source);
    await page.waitForFunction(() => globalThis.fixture.element.dataset.reloaded === "true", undefined, { timeout: 30000 });
    assert.equal(await fixture(page, ({ player }) => player.paused), true);
    await page.getByRole("button", { name: "Play", exact: true }).waitFor();
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=root]").dataset.phase === "paused");

    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.getByRole("button", { name: "Pause", exact: true }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.paused), false);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=root]").dataset.phase === "playing");
    assert.deepEqual(failures, []);
    passed = true;
  } finally {
    await close(!passed);
  }
});

test("the shared menu selects captions and speed, and c restores the selected track", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({}, "/hls/master.m3u8");
  try {
    await ready(page);
    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      player.addTextTrack(1, "English captions", "en").dispose();
      const url = new URL("/captions.vtt", location.href).href;
      globalThis.fixture.captions = player.addTextTrackFromUrl(url, 1, "French captions", "fr");
    });

    assert.equal(await page.getByRole("button", { name: "Captions" }).count(), 0);
    assert.equal(await page.getByRole("button", { name: "Speed" }).count(), 0);
    const settings = page.locator("lux-player [data-control=settings]");
    await openSettings(page);
    await page.getByRole("menuitem", { name: "Subtitles Off", exact: true }).click();
    const off = page.getByRole("menuitemradio", { name: "Off" });
    await off.waitFor();
    assert.equal(await off.getAttribute("aria-checked"), "true");
    await page.getByRole("menuitemradio", { name: "French captions" }).click();
    await page.getByRole("menuitemradio", { name: "French captions", checked: true }).waitFor();
    await closeSubmenu(page);
    await page.waitForFunction(() => globalThis.fixture.captions.mode === 2);
    const cue = page.locator("lux-player [data-caption-cue]");
    await cue.waitFor({ state: "attached", timeout: 5000 });
    assert.equal(await cue.textContent(), "WebVTT sidecar caption");

    await settings.focus();
    await page.keyboard.press("c");
    await page.waitForFunction(() => globalThis.fixture.captions.mode === 0);
    await cue.waitFor({ state: "detached", timeout: 5000 });
    await page.keyboard.press("Shift+C");
    await page.waitForFunction(() => globalThis.fixture.captions.mode === 2);
    await cue.waitFor({ state: "attached", timeout: 5000 });

    await openSettings(page);
    await page.getByRole("menuitem", { name: "Speed" }).click();
    const normal = page.getByRole("menuitemradio", { name: "1×", exact: true });
    await normal.waitFor();
    assert.equal(await normal.getAttribute("aria-checked"), "true");
    await page.getByRole("menuitemradio", { name: "1.5×" }).press("Space");
    await page.getByRole("menuitemradio", { name: "1.5×", checked: true }).waitFor();
    await closeSubmenu(page);
    await page.waitForFunction(() => globalThis.fixture.player.playbackRate === 1.5);
    await page.evaluate(() => globalThis.fixture.captions.dispose());
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test(`${browserName} operates the settings menu with keyboard shortcuts disabled`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({
    "ui.keyboard_shortcuts.enabled": false,
    "ui.spatial_navigation": "off",
  }, "/hls/master.m3u8");
  try {
    page.setDefaultTimeout(5000);
    await ready(page);
    const settings = page.getByRole("button", { name: "Settings" });
    const waitForFocus = (control) => control.and(page.locator(":focus")).waitFor({ timeout: 3000 });
    const rootMenu = page.getByRole("menu", { name: "Settings" });
    await openSettings(page);
    await rootMenu.getByRole("menuitem", { name: "Quality" }).waitFor();
    await page.keyboard.press("Escape");
    await rootMenu.waitFor({ state: "detached" });
    await settings.focus();
    await page.keyboard.press("Enter");
    const speed = rootMenu.getByRole("menuitem", { name: "Speed" });
    await speed.waitFor();
    await page.keyboard.press("ArrowUp");
    await waitForFocus(speed);
    await page.keyboard.press("ArrowRight");
    const speedMenu = page.getByRole("menu", { name: "Speed" });
    const slowest = speedMenu.getByRole("menuitemradio", { name: "0.5×", exact: true });
    await slowest.waitFor({ timeout: 3000 });
    await waitForFocus(slowest);
    await page.keyboard.press("ArrowDown");
    await waitForFocus(speedMenu.getByRole("menuitemradio", { name: "1×", exact: true }));
    await page.keyboard.press("ArrowDown");
    const faster = speedMenu.getByRole("menuitemradio", { name: "1.25×", exact: true });
    await waitForFocus(faster);
    await page.keyboard.press("Space");
    await speedMenu.getByRole("menuitemradio", { name: "1.25×", exact: true, checked: true }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 1.25);
    await closeSubmenu(page);
    await waitForFocus(settings);

    await page.keyboard.press("Enter");
    await rootMenu.waitFor();
    await page.keyboard.press("ArrowUp");
    await waitForFocus(speed);
    await page.keyboard.press("Enter");
    await speedMenu.waitFor();
    await page.keyboard.press("Escape");
    await rootMenu.waitFor();
    await waitForFocus(speed);
    await page.keyboard.press("Escape");
    await rootMenu.waitFor({ state: "detached" });
    await waitForFocus(settings);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} dismisses settings menus when tabbing to another control`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({
    "ui.keyboard_shortcuts.enabled": false,
    "ui.pip.enabled": false,
    "ui.spatial_navigation": "off",
  }, "/hls/master.m3u8");
  try {
    await ready(page);
    await page.evaluate(() => {
      const { element } = globalThis.fixture;
      for (const position of ["before", "after"]) {
        const input = document.createElement("input");
        input.id = `${position}-player`;
        element[position](input);
      }
    });
    const settings = page.getByRole("button", { name: "Settings" });
    const menu = page.getByRole("menu");
    const panel = page.locator("lux-player [part=menu]");
    const focus = page.locator(":focus");
    const expectFocused = (control) => control.and(focus).waitFor({ timeout: 3000 });
    const settleFocus = () => page.evaluate(() =>
      new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    const focusTarget = () => page.evaluate(() => {
      const active = globalThis.fixture.element.shadowRoot.activeElement ?? document.activeElement;
      return active.dataset.control ?? active.dataset.chrome ?? active.getAttribute("part") ?? active.getAttribute("id") ?? active.localName;
    });
    const nativeDestination = async (key) => {
      await settings.focus();
      await settleFocus();
      await page.keyboard.press(key);
      await settleFocus();
      const target = await focusTarget();
      assert.ok(target && target !== "settings", `${key} did not move focus from Settings`);
      return target;
    };
    const openSettings = async () => {
      await settings.focus();
      await page.keyboard.press("Enter");
      await expectFocused(menu.getByRole("menuitem").first());
    };

    await settings.click();
    await menu.getByRole("menuitem", { name: "Quality" }).waitFor();
    await page.keyboard.press("Escape");
    await menu.waitFor({ state: "detached" });
    const next = await nativeDestination("Tab");
    const previous = await nativeDestination("Shift+Tab");
    await openSettings();
    await page.keyboard.press("Tab");
    await panel.waitFor({ state: "hidden", timeout: 3000 });
    await settleFocus();
    assert.equal(await focusTarget(), next);
    assert.equal(await settings.getAttribute("aria-expanded"), "false");

    await openSettings();
    await page.keyboard.press("ArrowUp");
    await expectFocused(menu.getByRole("menuitem", { name: "Speed" }));
    await page.keyboard.press("Enter");
    await expectFocused(menu.getByRole("menuitemradio", { name: "0.5×", exact: true }));
    await page.keyboard.press("Shift+Tab");
    await panel.waitFor({ state: "hidden", timeout: 3000 });
    await settleFocus();
    assert.equal(await focusTarget(), previous);
    assert.equal(await settings.getAttribute("aria-expanded"), "false");

    await openSettings();
    await settings.evaluate((button) => {
      button.getRootNode().activeElement.dispatchEvent(new KeyboardEvent("keydown", {
        key: "Tab", bubbles: true, composed: true,
      }));
      button.click();
    });
    await expectFocused(menu.getByRole("menuitem").first());
    assert.equal(await settings.getAttribute("aria-expanded"), "true");
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} attaches TV controls during a host resize notification`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({ "ui.spatial_navigation": "on" }, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    await fixture(page, async ({ element, player }) => {
      element.detachPlayer();
      await new Promise((resolve) => {
        const observer = new ResizeObserver(() => {
          observer.disconnect();
          element.player = player;
          requestAnimationFrame(() => requestAnimationFrame(resolve));
        });
        observer.observe(element);
      });
    });
    await ready(page);
    assert.equal(await page.locator("lux-player [part=root]").getAttribute("data-layout"), "tv");
    assert.deepEqual(await fixture(page, ({ errors }) => errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} changes RTL bar direction live and follows its physical focus edges`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({ "ui.spatial_navigation": "on", "ui.pip.enabled": false }, "/hls/master.m3u8", undefined, {
    contextOptions: { locale: "ar-EG" },
  });
  try {
    await ready(page);
    const control = (name) => page.locator(`lux-player [data-control=${name}]`);
    const focused = (name) => control(name).and(page.locator(":focus")).waitFor({ timeout: 3000 });
    const expectDirection = async (dir) => {
      await page.locator(`lux-player [part=controls][dir=${dir}]`).waitFor();
      const modes = await fixture(page, ({ element }) => element.ui.section("modes"));
      assert.equal(modes.rtl, true);
      assert.equal(modes.control_bar_rtl, dir === "rtl");
      const settings = await control("settings").boundingBox();
      const fullscreen = await control("fullscreen").boundingBox();
      assert.equal(settings.x > fullscreen.x, dir === "rtl");
      assert.equal(await control("mute").isVisible(), false);
    };
    await expectDirection("rtl");
    await control("settings").focus();
    await page.keyboard.press("ArrowLeft");
    await focused("fullscreen");
    await fixture(page, ({ player }) => { player.setSetting("ui.controls.rtl_layout", "menus-only"); });
    await expectDirection("ltr");
    await focused("fullscreen");
    await page.keyboard.press("ArrowLeft");
    await focused("settings");
    await page.keyboard.press("ArrowLeft");
    await fixture(page, ({ player }) => { player.setSetting("ui.controls.rtl_layout", "mirror"); });
    await expectDirection("rtl");
    await control("settings").focus();
    await focused("settings");
    await page.keyboard.press("ArrowLeft");
    await focused("fullscreen");
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test("on the tv layout the shared playback controls are reachable with arrows and Enter alone", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.spatial_navigation": "on" }, "/hls/master.m3u8");
  try {
    await ready(page);
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector(".root").getAttribute("data-layout")), "tv");
    const active = () => page.evaluate(() => globalThis.fixture.element.shadowRoot.activeElement?.getAttribute("data-control") ?? null);
    await page.locator("lux-player [part=root]").focus();
    const reached = new Set();
    const walk = async (key) => {
      await page.keyboard.press(key);
      await page.evaluate(() => new Promise((resolveFrame) => requestAnimationFrame(() => resolveFrame())));
      const name = await active();
      if (name !== null) {
        reached.add(name);
      }
      return name;
    };
    await walk("ArrowRight");
    for (let step = 0; step < 6; step += 1) {
      await walk("ArrowRight");
    }
    for (let step = 0; step < 3; step += 1) {
      await walk("ArrowUp");
      await walk("ArrowDown");
      await walk("ArrowLeft");
    }
    for (const name of ["play_pause", "settings", "fullscreen", "seek_bar"]) {
      assert.ok(reached.has(name), `${name} was not reached: ${[...reached].join(", ")}`);
    }
    assert.equal(reached.has("mute"), false);
    assert.equal(reached.has("volume"), false);
    for (let step = 0; step < 8 && (await active()) !== "play_pause"; step += 1) {
      await page.keyboard.press("ArrowLeft");
    }
    assert.equal(await active(), "play_pause");
    await page.keyboard.press("Enter");
    await page.getByRole("button", { name: "Pause" }).waitFor();
    assert.equal(await fixture(page, ({ player }) => player.paused), false);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test(`${browserName} operates the TV toolbar by remote with picture-in-picture disabled`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({
    "ui.keyboard_shortcuts.enabled": false,
    "ui.spatial_navigation": "on",
    "ui.pip.enabled": false,
    "ui.controls.seek_step_ms": 500,
  }, "/mse/hls-fmp4.m3u8");
  try {
    page.setDefaultTimeout(10000);
    await ready(page);
    const root = page.locator("lux-player [part=root]");
    const play = page.getByRole("button", { name: "Play", exact: true });
    const mute = page.locator("lux-player [data-control=mute]");
    const focus = page.locator(":focus");
    const settings = page.getByRole("button", { name: "Settings" });
    const fullscreen = page.locator("lux-player [data-control=fullscreen]");
    const seek = page.locator("lux-player [data-control=seek_bar]");
    const waitForFocus = (control) => control.and(focus).waitFor({ timeout: 3000 });
    const arrow = async (key, control) => {
      await page.keyboard.press(key);
      await waitForFocus(control);
    };

    await seek.and(page.locator(":enabled")).waitFor({ timeout: 10000 });
    assert.equal(await root.getAttribute("data-layout"), "tv");
    await root.focus();
    await arrow("ArrowRight", play);
    const pause = page.getByRole("button", { name: "Pause", exact: true });
    await page.keyboard.press("Enter");
    await waitForFocus(pause);
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.1);
    await page.keyboard.press("Enter");
    await waitForFocus(play);
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused);
    await arrow("ArrowRight", settings);

    assert.equal(await mute.isVisible(), false);
    assert.equal(await page.getByRole("slider", { name: "Volume" }).count(), 0);
    await arrow("ArrowUp", seek);
    await page.evaluate(() => {
      const { element } = globalThis.fixture;
      const video = element.videoElement;
      const start = video.currentTime;
      video.addEventListener("seeked", () => {
        globalThis.fixture.remoteSeek = { start, end: video.currentTime, duration: video.duration };
      }, { once: true });
    });
    await arrow("ArrowRight", seek);
    await page.waitForFunction(() => globalThis.fixture.remoteSeek !== undefined);
    const { start, end, duration } = await fixture(page, () => globalThis.fixture.remoteSeek);
    assert.ok(end > start + 0.2 && end < duration - 0.1,
      `The remote seek must advance within the clip: ${start} to ${end} of ${duration} s`);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.paused), true);
    await arrow("ArrowDown", play);
    for (const control of [settings, fullscreen]) {
      await arrow("ArrowRight", control);
    }
    await page.keyboard.press("Enter");
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      return document.fullscreenElement === element
        && element.shadowRoot.querySelector(".root").dataset.presentation === "fullscreen";
    });
    await waitForFocus(fullscreen);
    await page.keyboard.press("Enter");
    await page.waitForFunction(() => document.fullscreenElement === null
      && globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.presentation === "inline");
    await waitForFocus(fullscreen);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

function disableFullscreen() {
  Object.defineProperty(document, "fullscreenEnabled", { value: false });
  Object.defineProperty(document, "webkitFullscreenEnabled", { value: false });
  Object.defineProperty(HTMLVideoElement.prototype, "webkitEnterFullscreen", { value: undefined });
}

for (const shortcuts of [true, false]) {
  test(`${browserName} skips unavailable fullscreen in TV navigation with shortcuts ${shortcuts ? "on" : "off"}`, {
    skip: skipDesktop,
  }, async () => {
    const { page, failures, close } = await openEngine({
      "ui.keyboard_shortcuts.enabled": shortcuts,
      "ui.spatial_navigation": "on",
      "ui.pip.enabled": false,
    }, "/mse/hls-fmp4.m3u8", disableFullscreen);
    try {
      await ready(page);
      assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), null);
      assert.equal(await fixture(page, ({ element }) =>
        element.ui.section("controls").items.find(({ name }) => name === "fullscreen")?.visible), false);
      const root = page.locator("lux-player [part=root]");
      const play = page.getByRole("button", { name: "Play", exact: true });
      const settings = page.getByRole("button", { name: "Settings" });
      const focus = page.locator(":focus");
      const arrow = async (key, control) => {
        await page.keyboard.press(key);
        await control.and(focus).waitFor({ timeout: 3000 });
      };
      await page.locator("lux-player [data-control=fullscreen]").waitFor({ state: "hidden" });
      await root.focus();
      const mute = page.getByRole("button", { name: "Mute", exact: true });
      await arrow("ArrowRight", play);
      await arrow("ArrowRight", settings);
      await arrow("ArrowRight", settings);
      await arrow("ArrowRight", settings);
      assert.equal(await mute.isVisible(), false);
      await page.evaluate(() => new Promise((frame) => requestAnimationFrame(frame)));
      assert.equal(await fixture(page, ({ element }) => element.ui.section("focus").target), "settings");
      await arrow("ArrowLeft", play);
      assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
      assert.deepEqual(failures, []);
    } finally {
      await close();
    }
  });
}

test(`${browserName} starts TV focus past reordered unavailable fullscreen`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({
    "ui.spatial_navigation": "on",
    "ui.keyboard_shortcuts.enabled": false,
    "ui.pip.enabled": false,
    "ui.controls.order": ["fullscreen", "settings"],
    "ui.controls.hidden": ["seek_bar", "play_pause", "mute", "volume"],
  }, "/mse/hls-fmp4.m3u8", disableFullscreen);
  try {
    await ready(page);
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("ArrowRight");
    await page.getByRole("button", { name: "Settings" }).and(page.locator(":focus")).waitFor({ timeout: 3000 });
    assert.equal(await fixture(page, ({ element }) => element.ui.section("focus").target), "settings");
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} keeps the theme order of listed controls and moves keyboard focus past unavailable fullscreen`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({
    "ui.spatial_navigation": "off",
    "ui.controls.order": ["fullscreen", "settings"],
  }, "/mse/hls-fmp4.m3u8", disableFullscreen);
  try {
    await ready(page);
    const volume = page.locator("lux-player [data-control=volume]");
    const settings = page.getByRole("button", { name: "Settings" });
    const focus = page.locator(":focus");
    await volume.focus();
    await page.waitForFunction(() => {
      const focusSection = globalThis.fixture.element.ui.section("focus");
      const edge = (name) => focusSection.edges.find(({ id }) => id === name);
      return focusSection.target === "volume" && edge("volume")?.right === "settings" && edge("settings")?.left === "volume";
    });

    await page.keyboard.press("ArrowLeft");
    await page.waitForFunction(() => Math.abs(globalThis.fixture.player.volume - 0.95) < 0.001);
    await volume.and(focus).waitFor({ timeout: 3000 });

    await fixture(page, ({ player }) => { player.setSetting("ui.controls.hidden", ["play_pause", "mute", "volume"]); });
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      const { target } = element.ui.section("focus");
      return ["seek_bar", "settings"].includes(target) && element.shadowRoot.activeElement?.dataset.control === target;
    });
    const seek = page.getByRole("slider", { name: "Seek" });
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(() => {
      requestAnimationFrame(done);
    }))));
    await seek.focus();
    await page.waitForFunction(() => {
      const focusSection = globalThis.fixture.element.ui.section("focus");
      return focusSection.target === "seek_bar"
        && focusSection.edges.some(({ id, down }) => id === "seek_bar" && down === "settings");
    });
    await page.keyboard.press("ArrowDown");
    await settings.and(focus).waitFor({ timeout: 3000 });
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} updates the fullscreen control when its mode setting changes`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8", disableFullscreen);
  try {
    await ready(page);
    const fullscreen = page.locator("lux-player [data-control=fullscreen]");
    await fullscreen.waitFor({ state: "hidden" });
    await fixture(page, ({ player }) => { player.setAppSetting("ui.fullscreen.mode", "pseudo"); });
    await fullscreen.waitFor({ state: "visible" });
    await fixture(page, ({ player }) => { player.setSetting("ui.fullscreen.mode", "element"); });
    await fullscreen.waitFor({ state: "hidden" });
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), null);
    await fixture(page, ({ player }) => { player.resetUserSetting("ui.fullscreen.mode"); });
    await fullscreen.waitFor({ state: "visible" });
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "pseudo");
    await fixture(page, ({ player }) => { player.setAppSetting("ui.fullscreen.mode", "element"); });
    await fullscreen.waitFor({ state: "hidden" });
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} updates fullscreen availability when the primary pointer changes`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8", disableFullscreen, {
    contextOptions: { viewport: { width: 500, height: 800 }, screen: { width: 500, height: 800 } },
    preparePage: (page) => page.addInitScript(() => {
      const matchMedia = window.matchMedia.bind(window);
      const pointer = new EventTarget();
      pointer.matches = false;
      window.matchMedia = (query) => query === "(pointer: coarse)" ? pointer : matchMedia(query);
      globalThis.setCoarsePointer = (matches) => {
        pointer.matches = matches;
        pointer.dispatchEvent(new Event("change"));
      };
    }),
  });
  try {
    await ready(page);
    const fullscreen = page.locator("lux-player [data-control=fullscreen]");
    await fullscreen.waitFor({ state: "hidden" });
    await page.evaluate(() => globalThis.setCoarsePointer(true));
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "pseudo");
    await fullscreen.waitFor({ state: "visible", timeout: 5000 });
    await page.evaluate(() => globalThis.setCoarsePointer(false));
    await fullscreen.waitFor({ state: "hidden", timeout: 5000 });
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} grows a TV player only when its wrapped controls exceed the aspect ratio`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({ "ui.spatial_navigation": "on" },
    "/hls/master.m3u8", undefined, { width: 500 });
  try {
    await page.evaluate(() => { document.documentElement.dataset.luxDensity = "tv"; });
    await ready(page);
    for (const width of [500, 360]) {
      await fixture(page, ({ element }, pixels) => { element.style.width = `${pixels}px`; }, width);
      await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
      const sizes = await fixture(page, ({ element }) => {
        const root = element.shadowRoot.querySelector("[part=root]");
        const host = element.getBoundingClientRect();
        const controls = [...root.querySelectorAll("[part=controls] :is(button, input, [part=time])")]
          .map((control) => control.getBoundingClientRect())
          .filter((bounds) => bounds.width > 0 && bounds.height > 0);
        return {
          layout: root.dataset.layout,
          sized: root.hasAttribute("data-sized"),
          host: host.height,
          root: root.getBoundingClientRect().height,
          ratio: host.width * 9 / 16,
          hostBottom: host.bottom,
          controlsBottom: Math.max(...controls.map((bounds) => bounds.bottom)),
        };
      });
      const context = `${width}px: ${JSON.stringify(sizes)}`;
      assert.deepEqual([sizes.layout, sizes.sized], ["tv", true], context);
      if (width === 500) {
        assert.ok(sizes.host > sizes.ratio, `The host leaves no room for the wrapped controls at ${context}`);
      } else {
        assert.equal(sizes.host, sizes.ratio, `The host grows even though its controls fit at ${context}`);
      }
      assert.equal(sizes.host, sizes.root, context);
      assert.ok(sizes.controlsBottom <= sizes.hostBottom, `The host clips its controls at ${context}`);
    }
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} keeps TV remote focus visible in a compact settings menu`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({
    "ui.keyboard_shortcuts.enabled": false,
    "ui.spatial_navigation": "on",
  }, "/hls/master.m3u8", undefined, { width: 500 });
  try {
    await page.evaluate(() => { document.documentElement.dataset.luxDensity = "tv"; });
    await ready(page);
    const root = page.locator("lux-player [part=root]");
    const clippedControls = () => root.evaluate((playerRoot) => {
      const playerBounds = playerRoot.getBoundingClientRect();
      const controls = [...playerRoot.querySelectorAll("[part=controls] :is(button, input, [part=time]), .minimal-chrome button")];
      return controls.filter((control) => {
        const bounds = control.getBoundingClientRect();
        return bounds.width > 0 && bounds.height > 0 && (
          bounds.left < playerBounds.left || bounds.right > playerBounds.right ||
          bounds.top < playerBounds.top || bounds.bottom > playerBounds.bottom
        );
      }).map((control) => ({
        name: control.getAttribute("aria-label") ?? control.getAttribute("part"),
        control: control.getBoundingClientRect().toJSON(),
        player: playerBounds.toJSON(),
      }));
    });
    assert.deepEqual(await clippedControls(), [], "The TV toolbar clips visible controls at 500px");
    const settings = page.getByRole("button", { name: "Settings" });
    const focus = page.locator(":focus");
    const waitForFocus = (control) => control.and(focus).waitFor({ timeout: 3000 });
    const panel = page.locator("lux-player [part=menu]");
    const rootMenu = page.getByRole("menu", { name: "Settings" });
    const speed = rootMenu.getByRole("menuitem", { name: "Speed" });
    const speedMenu = page.getByRole("menu", { name: "Speed" });
    const slowest = speedMenu.getByRole("menuitemradio", { name: "0.5×", exact: true });
    const fastest = speedMenu.getByRole("menuitemradio", { name: "2×", exact: true });
    const assertVisibleInPlayer = async (control) => {
      await waitForFocus(control);
      const bounds = await control.boundingBox();
      const menuBounds = await panel.boundingBox();
      const playerBounds = await root.boundingBox();
      assert.ok(menuBounds.y >= playerBounds.y && menuBounds.y + menuBounds.height <= playerBounds.y + playerBounds.height,
        `Settings menu extends outside the player: ${JSON.stringify({ menuBounds, playerBounds })}`);
      assert.ok(bounds.y >= menuBounds.y && bounds.y + bounds.height <= menuBounds.y + menuBounds.height,
        `Focused settings item is clipped: ${JSON.stringify({ bounds, menuBounds })}`);
    };

    await root.focus();
    for (let step = 0; step < 8 && await settings.and(focus).count() === 0; step += 1) {
      await page.keyboard.press("ArrowRight");
      await page.evaluate(() => new Promise((resolveFrame) => requestAnimationFrame(resolveFrame)));
    }
    await waitForFocus(settings);
    await page.keyboard.press("Enter");
    await waitForFocus(rootMenu.getByRole("menuitem").first());
    await page.keyboard.press("ArrowUp");
    await waitForFocus(rootMenu.getByRole("menuitemcheckbox", { name: "Picture in picture" }));
    await page.keyboard.press("ArrowUp");
    await waitForFocus(speed);
    await page.keyboard.press("Enter");
    await assertVisibleInPlayer(slowest);
    await page.keyboard.press("ArrowUp");
    await assertVisibleInPlayer(fastest);
    await page.keyboard.press("ArrowDown");
    await assertVisibleInPlayer(slowest);
    await page.keyboard.press("ArrowLeft");
    await waitForFocus(speed);
    await page.keyboard.press("ArrowRight");
    await waitForFocus(slowest);
    await page.locator("lux-player").evaluate((node) => { node.style.width = "140px"; });
    await page.locator("lux-player [part=root][data-width-minimal]").waitFor();
    assert.deepEqual(await clippedControls(), [], "The TV toolbar clips visible controls at 140px");
    const menuBounds = await panel.boundingBox();
    const playerBounds = await root.boundingBox();
    assert.ok(menuBounds.x >= playerBounds.x && menuBounds.x + menuBounds.width <= playerBounds.x + playerBounds.width,
      `Settings menu extends across the player edge: ${JSON.stringify({ menuBounds, playerBounds })}`);
    await page.keyboard.press("ArrowUp");
    await waitForFocus(fastest);
    await page.keyboard.press("Enter");
    await speedMenu.getByRole("menuitemradio", { name: "2×", exact: true, checked: true }).waitFor();
    await page.keyboard.press("ArrowLeft");
    await waitForFocus(speed);
    await page.keyboard.press("ArrowLeft");
    await panel.waitFor({ state: "hidden", timeout: 3000 });
    await waitForFocus(page.getByRole("button", { name: /^(Play|Full screen)$/ }));
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 2);
    assert.deepEqual(await root.evaluate((node) => [node.scrollLeft, node.scrollTop]), [0, 0]);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} resizes across every width tier without a page error`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({ "ui.spatial_navigation": "on" }, "/hls/master.m3u8",
    undefined, { width: 500 });
  try {
    await page.evaluate(() => { document.documentElement.dataset.luxDensity = "tv"; });
    await ready(page);
    const player = page.locator("lux-player");
    const narrow = () => player.locator("[part=root]").evaluate((node) => node.hasAttribute("data-width-narrow"));
    const sweep = async () => {
      for (const width of [700, 520, 440, 380, 330, 290, 250, 210, 170, 140, 100, 180, 320, 700, 140, 500]) {
        await player.evaluate((node, value) => new Promise((resolveFrames) => {
          node.style.width = `${value}px`;
          requestAnimationFrame(() => requestAnimationFrame(() => requestAnimationFrame(resolveFrames)));
        }), width);
        assert.equal(await narrow(), width < 340, `The width tier did not follow ${width}px`);
      }
    };
    await sweep();
    await page.getByRole("button", { name: "Settings" }).click();
    await page.getByRole("menu", { name: "Settings" }).waitFor({ timeout: 3000 });
    await sweep();
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

for (const input of ["TV remote", "phone touch"]) {
  const remote = input === "TV remote";
  test(`${browserName} selects Audio and Quality by ${input} in a compact player`, {
    skip: remote ? skipDesktop
      : skip || (!["chromium", "webkit"].includes(browserName) && "Chromium and WebKit phone emulation"),
  }, async () => {
    const { page, failures, close } = await openEngine({
      "ui.keyboard_shortcuts.enabled": false,
      "ui.spatial_navigation": remote ? "on" : "off",
    }, "/hls-controls/master.m3u8", undefined, {
      width: 240,
      contextOptions: remote ? {}
        : { ...demoContextOptions(browserName === "webkit" ? "iphone" : "android"), reducedMotion: "reduce" },
      mode: parity ? parityModes.find(({ threaded }) => threaded) : defaultMode,
    });
    try {
      page.setDefaultTimeout(10000);
      await page.evaluate((density) => {
        document.documentElement.dataset.luxDensity = density;
      }, remote ? "tv" : "phone");
      await ready(page);
      const root = page.locator("lux-player [part=root]");
      assert.equal(await root.getAttribute("data-layout"), remote ? "tv" : "mobile");
      const settings = page.getByRole("button", { name: "Settings", exact: true });
      const settingsMenu = page.getByRole("menu", { name: "Settings", exact: true });
      const focus = page.locator(":focus");
      const press = (key) => page.keyboard.press(key);
      const waitForFocus = (control) => control.and(focus).waitFor({ timeout: 3000 });

      if (remote) {
        await root.focus();
        for (let step = 0; step < 8 && await settings.and(focus).count() === 0; step += 1) {
          await press("ArrowRight");
          await page.evaluate(() => new Promise((resolveFrame) => requestAnimationFrame(resolveFrame)));
        }
        await waitForFocus(settings);
      }

      const openMenu = async (name) => {
        const item = settingsMenu.getByRole("menuitem", { name });
        if (remote) {
          await waitForFocus(settings);
          await press("Enter");
          await waitForFocus(settingsMenu.getByRole("menuitem", { name: "Quality" }));
          if (name === "Audio") {
            await press("ArrowDown");
          }
          await waitForFocus(item);
          await press("Enter");
        } else {
          await settings.tap();
          await item.tap();
        }
        return page.getByRole("menu", { name, exact: true });
      };

      const closeMenu = async () => {
        if (remote) {
          await press("ArrowLeft");
          await settingsMenu.waitFor();
          await press("ArrowLeft");
          await waitForFocus(settings);
        } else {
          await page.locator("lux-player .menu-close").tap();
        }
        await settingsMenu.waitFor({ state: "detached" });
      };

      for (const [group, previous, next] of [
        ["Audio", "English", "Espanol"],
        ["Quality", /^Auto/, "180p"],
      ]) {
        const menu = await openMenu(group);
        const option = (name) => menu.getByRole("menuitemradio", { name, exact: true });
        const checked = (name) => menu.getByRole("menuitemradio", { name, exact: true, checked: true });
        await checked(previous).waitFor();
        assert.equal(await option(next).getAttribute("aria-checked"), "false");
        if (remote) {
          await waitForFocus(option(previous));
          await press("ArrowDown");
          await waitForFocus(option(next));
          await press("Enter");
        } else {
          await option(next).tap();
        }
        await checked(next).waitFor();
        await closeMenu();

        await openMenu(group);
        await checked(next).waitFor();
        assert.equal(await option(previous).getAttribute("aria-checked"), "false");
        await closeMenu();
      }
      assert.deepEqual(await root.evaluate((node) => [node.scrollLeft, node.scrollTop]), [0, 0]);
      assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
      assert.deepEqual(failures, []);
    } finally {
      await close();
    }
  });
}

test("phone touch targets stay inside the player and operate the playback controls", { skip: skipChromium }, async () => {
  const { context, page, failures, close } = await openEngine({}, "/switch/master.m3u8", undefined, {
    contextOptions: { viewport: { width: 360, height: 800 }, isMobile: true, hasTouch: true, reducedMotion: "reduce" },
  });
  try {
    page.setDefaultTimeout(10000);
    await page.evaluate(() => { document.documentElement.dataset.luxDensity = "phone"; });
    await ready(page);
    const root = page.locator("lux-player [part=root]");
    assert.equal(await root.getAttribute("data-layout"), "mobile");
    const rootBox = await root.boundingBox();
    const controlsBox = await page.locator("lux-player [part=controls]").boundingBox();
    assert.ok(controlsBox.y > rootBox.y, JSON.stringify({ controlsBox, rootBox }));
    const fullscreen = page.getByRole("button", { name: "Full screen" });
    const settings = page.getByRole("button", { name: "Settings" });
    const mute = page.getByRole("button", { name: "Mute" });
    const play = page.getByRole("button", { name: "Play", exact: true });
    const seek = page.locator("lux-player [part=seekbar]");
    const touchSize = 44;
    for (const control of [play, seek, mute, settings, fullscreen]) {
      const box = await control.boundingBox();
      assert.ok(box && box.width >= touchSize && box.height >= touchSize, `Undersized touch target: ${JSON.stringify(box)}`);
      assert.ok(box.x >= rootBox.x && box.x + box.width <= rootBox.x + rootBox.width &&
        box.y >= rootBox.y && box.y + box.height <= rootBox.y + rootBox.height,
        `Touch target outside the player: ${JSON.stringify(box)}`);
    }

    await play.tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.1);
    await page.getByRole("button", { name: "Pause", exact: true }).tap();
    await play.waitFor();
    assert.equal(await fixture(page, ({ player }) => player.paused), true);
    const surface = page.locator("lux-player [part=surface]");
    const surfacePoint = { x: 12, y: (controlsBox.y - rootBox.y) / 2 };
    await surface.tap({ position: surfacePoint });
    await play.waitFor({ state: "hidden" });
    await surface.tap({ position: surfacePoint });
    await play.waitFor();
    assert.equal(await fixture(page, ({ player }) => player.paused), true);

    const seekBox = await seek.boundingBox();
    await seek.tap({ position: { x: Math.floor(seekBox.width * 0.75), y: seekBox.height / 2 } });
    await page.waitForFunction(() => {
      const { element, player } = globalThis.fixture;
      return Math.abs(element.videoElement.currentTime / player.duration - 0.75) < 0.04;
    });
    await mute.tap();
    await page.waitForFunction(() => globalThis.fixture.player.muted);
    assert.equal(await mute.getAttribute("aria-expanded"), null);
    assert.equal(await page.getByRole("slider", { name: "Volume" }).count(), 0);
    await mute.tap();
    await page.waitForFunction(() => !globalThis.fixture.player.muted);
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await page.locator("lux-player [part=stats]").waitFor();
    await page.locator("lux-player [part~=stats-close-button]").tap();
    await page.locator("lux-player [part=stats]").waitFor({ state: "hidden" });

    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      globalThis.fixture.captions = player.addTextTrack(1, "English captions", "en");
    });
    const menu = page.getByRole("menu");
    const openGroup = async (name) => {
      await settings.tap();
      await menu.getByRole("menuitem", { name }).tap();
      await page.getByRole("menu", { name, exact: true }).waitFor();
    };
    for (const name of ["Audio", "Quality"]) {
      await openGroup(name);
      const choice = menu.getByRole("menuitemradio").last();
      assert.equal(await choice.getAttribute("aria-checked"), "false");
      await choice.tap();
      await page.locator("lux-player .menu-close").tap();
      await page.locator("lux-player [part=menu]").waitFor({ state: "hidden" });
      await openGroup(name);
      assert.equal(await choice.getAttribute("aria-checked"), "true");
      await page.getByRole("button", { name, exact: true }).tap();
      await page.locator("lux-player .menu-close").tap();
      await page.locator("lux-player [part=menu]").waitFor({ state: "hidden" });
    }
    await openGroup("Subtitles");
    await menu.getByRole("menuitemradio", { name: "English captions" }).tap();
    assert.equal(await fixture(page, () => globalThis.fixture.captions.mode), 2);
    await page.locator("lux-player .menu-close").tap();
    await page.locator("lux-player [part=menu]").waitFor({ state: "hidden" });
    await openGroup("Speed");
    const menuPanel = page.locator("lux-player [part=menu]");
    const panelBox = await menuPanel.boundingBox();
    for (const edge of ["x", "y", "width"]) {
      assert.ok(Math.abs(panelBox[edge] - rootBox[edge]) <= 1, JSON.stringify({ panelBox, rootBox }));
    }
    assert.equal(rootBox.height - panelBox.height, 20, JSON.stringify({ panelBox, rootBox }));
    const fastest = menu.getByRole("menuitemradio", { name: "2×", exact: true });
    const initialBox = await fastest.boundingBox();
    const panelBottom = panelBox.y + panelBox.height;
    assert.ok(initialBox.y >= panelBottom);
    const scroller = menuPanel.locator(".menu-scroll");
    const distance = await scroller.evaluate((node) => node.scrollHeight - node.clientHeight);
    await scroller.evaluate((node) => {
      globalThis.fixture.menuScrolls = 0;
      node.addEventListener("scroll", () => { globalThis.fixture.menuScrolls += 1; });
    });
    const cdp = await context.newCDPSession(page);
    const touch = (type, y) => cdp.send("Input.dispatchTouchEvent", {
      type, touchPoints: type === "touchEnd" ? [] : [{ id: 1, x: Math.floor(panelBox.x + panelBox.width / 2), y: Math.round(y) }],
    });
    const startY = panelBottom - 24;
    const endY = Math.max(panelBox.y + 8, startY - distance - 48);
    try {
      for (let swipe = 0; swipe < 3; swipe += 1) {
        await touch("touchStart", startY);
        for (let step = 1; step <= 12; step += 1) {
          await touch("touchMove", startY + (endY - startY) * step / 12);
          await page.evaluate(() => new Promise((resolveFrame) => requestAnimationFrame(resolveFrame)));
        }
        await touch("touchEnd");
      }
    } finally {
      await cdp.detach();
    }
    const handles = [await scroller.elementHandle(), await fastest.elementHandle()];
    await page.waitForFunction(([panel, item]) => {
      const panelRect = panel.getBoundingClientRect();
      const itemRect = item.getBoundingClientRect();
      const middle = itemRect.top + itemRect.height / 2;
      return middle > panelRect.top && middle < panelRect.bottom;
    }, handles)
      .catch(async (error) => {
        const state = await scroller.evaluate((node) => ({
          scrollTop: node.scrollTop,
          scrolls: globalThis.fixture.menuScrolls,
          pageY: window.scrollY,
          visualTop: globalThis.visualViewport?.offsetTop,
          scale: globalThis.visualViewport?.scale,
        }));
        throw new Error(`The menu did not scroll: ${JSON.stringify({ distance, ...state, initialBox, panelBox })}`,
          { cause: error });
      });
    const choiceBox = await fastest.boundingBox();
    const tapY = choiceBox.y + choiceBox.height / 2;
    assert.ok(tapY > panelBox.y && tapY < panelBottom, JSON.stringify({ choiceBox, panelBox }));
    await page.touchscreen.tap(choiceBox.x + choiceBox.width / 2, tapY);
    await page.waitForFunction(() => globalThis.fixture.player.playbackRate === 2);
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 2);
    await page.locator("lux-player .menu-close").tap();
    await menuPanel.waitFor({ state: "hidden" });

    await openGroup("Speed");
    await page.keyboard.press("ArrowUp");
    await page.waitForFunction(() => {
      const { shadowRoot } = globalThis.fixture.element;
      const item = shadowRoot.activeElement;
      if (!item?.matches('[role="menuitemradio"][data-highlighted]') || item.textContent !== "2×") {
        return false;
      }
      const panel = shadowRoot.querySelector("[part=menu]").getBoundingClientRect();
      const bounds = item.getBoundingClientRect();
      return bounds.top >= panel.top && bounds.bottom <= panel.bottom;
    });
    await page.keyboard.press("Enter");
    await page.locator("lux-player .menu-close").tap();
    await menuPanel.waitFor({ state: "hidden" });
    assert.deepEqual(await root.evaluate((node) => [node.scrollLeft, node.scrollTop]), [0, 0]);
    await fullscreen.tap();
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} keeps compact inline phone controls reachable by touch`, {
  skip: skip || (!["chromium", "webkit"].includes(browserName) && "Chromium and WebKit phone emulation"),
}, async () => {
  const { page, failures, close } = await openEngine({}, "/mse/hls-fmp4.m3u8", undefined, {
    width: 340,
    contextOptions: { ...demoContextOptions(browserName === "webkit" ? "iphone" : "android"), reducedMotion: "reduce" },
  });
  try {
    await page.evaluate(() => { document.documentElement.dataset.luxDensity = "phone"; });
    await ready(page);
    const root = page.locator("lux-player [part=root]");
    assert.equal(await root.getAttribute("data-layout"), "mobile");
    const rootBox = await root.boundingBox();
    const controls = root.locator("[part=controls]");
    const controlsBox = await controls.boundingBox();
    const touchSize = 44;
    const targets = await controls.locator("button:visible, input:not([data-volume-popup]):visible, [part=seekbar]:visible").all();
    for (const target of targets) {
      const box = await target.boundingBox();
      const label = await target.getAttribute("aria-label") ?? await target.getAttribute("part");
      assert.ok(box.width >= touchSize && box.height >= touchSize, `${label} is too small: ${JSON.stringify(box)}`);
      assert.ok(box.x >= rootBox.x && box.x + box.width <= rootBox.x + rootBox.width &&
        box.y >= rootBox.y && box.y + box.height <= rootBox.y + rootBox.height,
      `${label} is clipped: ${JSON.stringify({ box, rootBox })}`);
    }
    assert.ok(controlsBox.y - rootBox.y >= touchSize, "The toolbar must leave a touch target on the video surface");

    await page.evaluate(() => {
      const { player } = globalThis.fixture;
      const url = new URL("/captions.vtt", location.href).href;
      globalThis.fixture.captions = player.addTextTrackFromUrl(url, 1, "English captions", "en");
    });
    const settings = page.getByRole("button", { name: "Settings" });
    const menu = page.getByRole("menu");
    const menuPanel = page.locator("lux-player [part=menu]");
    await settings.tap();
    await menu.getByRole("menuitem", { name: "Subtitles" }).tap();
    await menu.getByRole("menuitemradio", { name: "English captions" }).tap();
    await page.waitForFunction(() => globalThis.fixture.captions.mode === 2);
    await page.waitForFunction(() => {
      const item = [...globalThis.fixture.element.shadowRoot.querySelectorAll('[role="menuitemradio"]')]
        .find((candidate) => candidate.textContent.trim() === "English captions");
      return item?.getAttribute("aria-checked") === "true";
    });
    assert.equal(await menu.getByRole("menuitemradio", { name: "English captions" }).getAttribute("aria-checked"), "true");
    await page.locator("lux-player .menu-close").tap();
    await menuPanel.waitFor({ state: "hidden" });
    await page.getByRole("button", { name: "Play", exact: true }).tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.5);
    const cue = root.locator("[data-caption-cue]");
    await cue.waitFor({ state: "visible" });
    assert.equal(await cue.textContent(), "WebVTT sidecar caption");
    await page.getByRole("button", { name: "Pause", exact: true }).tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused);

    await settings.tap();
    await menu.getByRole("menuitem", { name: "Subtitles" }).tap();
    assert.equal(await menu.getByRole("menuitemradio", { name: "English captions" }).getAttribute("aria-checked"), "true");
    await menu.getByRole("menuitemradio", { name: "Off", exact: true }).tap();
    await page.waitForFunction(() => globalThis.fixture.captions.mode === 0);
    await cue.waitFor({ state: "detached" });
    await page.locator("lux-player .menu-close").tap();
    await menuPanel.waitFor({ state: "hidden" });

    const play = page.getByRole("button", { name: "Play", exact: true });
    await play.tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.1);
    await page.getByRole("button", { name: "Pause", exact: true }).tap();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused);
    const seek = root.locator("[part=seekbar]");
    await seek.tap();
    await page.waitForFunction(() => {
      const { element, player } = globalThis.fixture;
      return Math.abs(element.videoElement.currentTime / player.duration - 0.5) < 0.04;
    });
    assert.notEqual(await root.getAttribute("data-controls"), "hidden");

    const mute = page.getByRole("button", { name: "Mute" });
    await mute.tap();
    await page.waitForFunction(() => globalThis.fixture.player.muted);
    assert.equal(await mute.getAttribute("aria-expanded"), null);
    assert.equal(await page.getByRole("slider", { name: "Volume" }).count(), 0);
    await mute.tap();
    await page.waitForFunction(() => !globalThis.fixture.player.muted);
    const panel = root.locator("[part=stats]");
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await panel.waitFor();
    await panel.getByRole("button", { name: "Close statistics" }).tap();
    await panel.waitFor({ state: "hidden" });

    await settings.tap();
    await menu.getByRole("menuitem", { name: "Speed" }).tap();
    await menu.getByRole("menuitemradio", { name: "1.5×", exact: true }).tap();
    await page.waitForFunction(() => globalThis.fixture.player.playbackRate === 1.5);
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 1.5);
    await page.locator("lux-player .menu-close").tap();
    await page.locator("lux-player [part=menu]").waitFor({ state: "hidden" });

    const surface = root.locator("[part=surface]");
    const position = { x: touchSize / 2, y: touchSize / 2 };
    await surface.tap({ position });
    await play.waitFor({ state: "hidden" });
    await surface.tap({ position });
    await play.waitFor();
    assert.equal(await fixture(page, ({ element }) => element.videoElement.paused), true);
    assert.deepEqual(await root.evaluate((node) => [node.scrollLeft, node.scrollTop]), [0, 0]);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

const captureCopies = (page) => page.evaluate(() => {
  Object.defineProperty(navigator, "clipboard", {
    configurable: true,
    value: { writeText: (text) => { globalThis.copied = text; return Promise.resolve(); } },
  });
  globalThis.copiedRows = () => {
    globalThis.fixture.element.shadowRoot.querySelector("[part~=stats-copy-button]").click();
    return (globalThis.copied ?? "").split("\n").filter((line) => line.includes(": "))
      .map((line) => [line.slice(0, line.indexOf(": ")), line.slice(line.indexOf(": ") + 2)]);
  };
});

test("the statistics overlay follows the engine's output path and reason", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({}, "/hls/master.m3u8");
  let passed = false;
  try {
    await captureCopies(page);
    await captureCopies(page);
    const showsOutputPath = (expected) => page.waitForFunction((wanted) =>
      (globalThis.copiedRows().find(([label]) => label === "Output path")?.[1] ?? null) === wanted,
    expected, { timeout: 30000 });
    const load = (source) => fixture(page, ({ element }, next) => {
      element.setAttribute("src", new URL(next, location.href).href);
    }, source);

    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await showsOutputPath("mse (preferred)");
    await load("/vp8-vorbis.webm");
    await showsOutputPath("webcodecs (only_path_that_plays)");
    await load("/av1.mp4");
    await showsOutputPath("mse (preferred)");
    await fixture(page, ({ player }) => { player.src = ""; });
    await showsOutputPath(null);
    assert.deepEqual(await fixture(page, ({ player }) => [player.committedOutput, player.committedOutputReason]),
      [null, null]);
    assert.deepEqual(failures, []);
    passed = true;
  } finally {
    await close(!passed);
  }
});

test("the statistics overlay shows the decoding probes of the selected renditions", { skip: skipChromium }, async () => {
  const { page, failures, close } = await openEngine({}, "/hls/master.m3u8");
  let passed = false;
  try {
    const answer = /^(supported, (not )?smooth, (not )?power efficient|not supported)$/;
    await captureCopies(page);
    const rows = () => page.evaluate(() => globalThis.copiedRows().filter(([label]) => label.endsWith("decoding")));
    const showsRows = (labels) => page.waitForFunction((wanted) => JSON.stringify(globalThis.copiedRows()
      .map(([label]) => label).filter((label) => label.endsWith("decoding"))) === JSON.stringify(wanted),
    labels, { timeout: 30000 });
    const load = (source) => fixture(page, ({ element }, next) => {
      element.setAttribute("src", new URL(next, location.href).href);
    }, source);
    const selected = () => fixture(page, ({ player }) => ({
      path: player.committedOutput,
      video: player.videoTracks.find((track) => track.selected) ?? null,
      audio: player.audioTracks.find((track) => track.enabled) ?? null,
      probes: player.decodingProbes,
    }));

    assert.equal(await page.evaluate(() => typeof navigator.mediaCapabilities?.decodingInfo), "function");
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await showsRows(["Video decoding", "Audio decoding"]);
    const adaptive = await selected();
    assert.equal(adaptive.path, "mse");
    assert.deepEqual(adaptive.probes.map(({ type }) => type), ["video", "audio"]);
    assert.equal(adaptive.probes[0].contentType, `video/mp4; codecs="${adaptive.video.codec}"`);
    assert.equal(adaptive.probes[0].supported, true);
    assert.equal(adaptive.probes[1].supported, true);
    for (const [, text] of await rows()) {
      assert.match(text, answer);
    }
    assert.match((await rows())[0][1], /^supported, /);

    await load("/av1.mp4");
    await showsRows(["Video decoding"]);
    const progressive = await selected();
    assert.equal(progressive.path, "mse");
    assert.match(progressive.probes[0].contentType, /^video\/mp4; codecs="av01\./);
    assert.equal(progressive.probes[0].supported, true);

    await fixture(page, ({ player }) => { player.src = ""; });
    await showsRows([]);
    assert.deepEqual(await fixture(page, ({ player }) => player.decodingProbes), []);
    assert.deepEqual(failures, []);
    passed = true;
  } finally {
    await close(!passed);
  }
});

test("a decode failure shows the error panel with the catalogue string", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({}, "/vp8-vorbis.webm", () => {
    globalThis.VideoDecoder = undefined;
    globalThis.AudioDecoder = undefined;
  });
  try {
    const panel = page.locator("lux-player [part=error]");
    await panel.waitFor({ state: "visible", timeout: 30000 });
    assert.match(await panel.getByRole("button", { name: /LUX-\d{4}, copy/ }).textContent(), /^LUX-\d{4}$/);
    assert.equal(await page.locator("lux-player [part=spinner]").isVisible(), false);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("Retry restarts playback after a manifest request times out", { skip: skipChromium }, async () => {
  const source = "/hls/master.m3u8";
  const blocked = Promise.withResolvers();
  let firstRequest = true;
  const { context, page, failures } = await openEngine({
    "network.retry.max_attempts": 0,
    "network.http.connect_timeout_ms": 1000,
    "network.http.read_timeout_ms": 1000,
  }, source, undefined, {
    preparePage: (prepared) => prepared.route(`**${source}`, async (route) => {
      if (firstRequest) {
        firstRequest = false;
        await blocked.promise;
        await route.abort().catch(() => {});
      } else {
        await route.continue();
      }
    }),
  });
  try {
    const panel = page.locator("lux-player [part=error]");
    await panel.waitFor({ timeout: 10000 });
    assert.match(await panel.textContent(), /LUX-1001/);
    const retry = panel.getByRole("button", { name: "Try again" });
    await retry.click();
    await panel.waitFor({ state: "hidden" });
    await page.waitForFunction(() => globalThis.fixture.player.currentTime > 0.3, undefined, { timeout: 10000 });
    assert.deepEqual(failures, []);
  } finally {
    blocked.resolve();
    await context.close();
  }
});

test("a stall shorter than the spinner delay shows no spinner", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "ui.spinner.delay_ms": 0 }, "/hls/master.m3u8");
  try {
    await ready(page);
    const seen = await page.evaluate(() => new Promise((resolveSeen) => {
      const { element, player } = globalThis.fixture;
      const root = element.shadowRoot.querySelector(".root");
      const spinner = element.shadowRoot.querySelector("[part=spinner]");
      let loadingAt = null;
      let spinnerAfterMs = null;
      const observer = new MutationObserver(() => {
        const phase = root.getAttribute("data-phase");
        if (phase === "loading") {
          loadingAt ??= performance.now();
        }
        if (loadingAt !== null && !spinner.hidden) {
          spinnerAfterMs ??= performance.now() - loadingAt;
        }
        if ((loadingAt !== null && phase === "paused") || phase === "error") {
          observer.disconnect();
          resolveSeen({ phase, spinnerAfterMs });
        }
      });
      observer.observe(element.shadowRoot, { attributes: true, subtree: true });
      player.load();
    }));
    assert.equal(seen.phase, "paused", JSON.stringify(seen));
    assert.ok(seen.spinnerAfterMs === null || seen.spinnerAfterMs >= 400, JSON.stringify(seen));
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

async function closeSubmenu(page) {
  await page.keyboard.press("Escape");
  await page.getByRole("menu", { name: "Settings", exact: true }).waitFor();
  await page.keyboard.press("Escape");
  await page.getByRole("menu").waitFor({ state: "detached" });
}

async function settingChoice(page, group, label) {
  await openSettings(page);
  await page.getByRole("menuitem", { name: group }).click();
  const choice = page.getByRole("menuitemradio", { name: label, exact: true });
  await choice.waitFor();
  return choice;
}

async function chooseSetting(page, group, label) {
  await (await settingChoice(page, group, label)).click();
  await page.getByRole("menuitemradio", { name: label, exact: true, checked: true }).waitFor();
  await closeSubmenu(page);
}

function observeTimeline(recordFrames) {
  const video = globalThis.fixture.element.videoElement;
  const timeline = { waiting: 0, regressions: [], widths: [], choices: [], last: 0, frames: recordFrames ? [] : undefined };
  globalThis.timeline = timeline;
  video.addEventListener("waiting", () => {
    timeline.waiting += 1;
  });
  document.addEventListener("click", (event) => {
    if (event.composedPath().some((node) => node.getAttribute?.("role") === "menuitemradio")) {
      timeline.choices.push(video.currentTime);
    }
  }, { capture: true });
  const sample = () => {
    const time = video.currentTime;
    if (time + 0.001 < timeline.last) {
      timeline.regressions.push({ from: timeline.last, to: time });
    }
    timeline.last = time;
    requestAnimationFrame(sample);
  };
  let previousFrame;
  const sampleFrame = (now, { mediaTime, width, presentedFrames, presentationTime, expectedDisplayTime }) => {
    video.requestVideoFrameCallback(sampleFrame);
    const frame = { at: mediaTime, presentedFrames, droppedFrames: video.getVideoPlaybackQuality().droppedVideoFrames };
    timeline.frames?.push({ ...frame, width, now, presentationTime, expectedDisplayTime });
    if (timeline.widths.at(-1)?.width !== width) {
      timeline.widths.push({ ...frame, width, previousFrame });
    }
    previousFrame = frame;
  };
  sample();
  video.requestVideoFrameCallback(sampleFrame);
}

function measureTone() {
  const video = globalThis.fixture.element.videoElement;
  const context = new AudioContext();
  const analyser = context.createAnalyser();
  analyser.fftSize = 8192;
  context.createMediaElementSource(video).connect(analyser);
  analyser.connect(context.destination);
  const bins = new Float32Array(analyser.frequencyBinCount);
  const heard = [];
  globalThis.tone = {
    heard,
    resume: () => context.resume(),
    peak() {
      analyser.getFloatFrequencyData(bins);
      let best = 0;
      for (let index = 1; index < bins.length; index += 1) {
        if (bins[index] > bins[best]) {
          best = index;
        }
      }
      return bins[best] > -70 ? Math.round((best * context.sampleRate) / analyser.fftSize) : 0;
    },
  };
  const listen = () => {
    const frequency = globalThis.tone.peak();
    if (frequency !== 0 && Math.abs(frequency - (heard.at(-1)?.frequency ?? 0)) > 25) {
      heard.push({ at: video.currentTime, frequency });
    }
    requestAnimationFrame(listen);
  };
  listen();
}

async function startPlayback(page, until) {
  await page.getByRole("button", { name: "Play", exact: true }).click();
  await page.waitForFunction((time) => globalThis.fixture.element.videoElement.currentTime > time, until, { timeout: 30000 });
}

async function settled(page, seconds) {
  await page.waitForFunction((time) => globalThis.fixture.element.videoElement.currentTime > time, await fixture(page, ({ element }, offset) => element.videoElement.currentTime + offset, seconds), { timeout: 30000 });
  return page.evaluate(() => {
    const { element, player, errors } = globalThis.fixture;
    const { frames, ...timeline } = globalThis.timeline;
    return { ...timeline, paused: element.videoElement.paused, ended: element.videoElement.ended, error: element.videoElement.error?.message ?? player.error?.message ?? null, errors };
  });
}

function assertUninterrupted(result) {
  assert.deepEqual({ waiting: result.waiting, regressions: result.regressions, paused: result.paused, ended: result.ended, error: result.error, errors: result.errors },
    { waiting: 0, regressions: [], paused: false, ended: false, error: null, errors: [] }, JSON.stringify(result));
}

test("a quality choice while playing reaches the picture within three seconds of media time", { skip: skipChromium }, async (t) => {
  const { context, page, failures } = await openEngine({ "abr.enabled": false }, "/switch/master.m3u8");
  let failed = false;
  try {
    await ready(page);
    await startPlayback(page, 0.25);
    await page.evaluate(observeTimeline, Boolean(traceOutput));
    assert.equal(await fixture(page, ({ element }) => element.videoElement.videoWidth), 160);
    const choice = await settingChoice(page, "Quality", "180p");
    const choiceAt = 3.25;
    await page.waitForFunction((time) => globalThis.fixture.element.videoElement.currentTime >= time,
      choiceAt, { timeout: 30000 });
    await choice.click();
    await page.getByRole("menuitemradio", { name: "180p", exact: true, checked: true }).waitFor();
    await closeSubmenu(page);
    const choices = await page.evaluate(() => globalThis.timeline.choices);
    assert.equal(choices.length, 1, JSON.stringify(choices));
    const [choiceTime] = choices;
    assert.ok(choiceTime >= choiceAt && choiceTime < 3.75, `quality click missed its fixture window at ${choiceTime} s`);
    await page.waitForFunction(() => globalThis.timeline.widths.at(-1)?.width === 320, undefined, { timeout: 30000 });
    const result = await settled(page, 1);
    assert.deepEqual(result.widths.map(({ width }) => width), [160, 320], JSON.stringify(result.widths));
    const statistics = await fixture(page, ({ player }) => ({ switches: Number(player.getStatistics().renditionSwitchCount), bitrate: Number(player.getStatistics().averagePlaybackBitrateKbps) }));
    assert.ok(statistics.switches >= 1, JSON.stringify(statistics));
    assert.ok(statistics.bitrate > 0, JSON.stringify(statistics));
    const transition = result.widths[1];
    t.diagnostic(`quality switch at ${choiceTime} s: ${JSON.stringify(transition)}`);
    const switchTime = transition.at;
    const elapsed = switchTime - choiceTime;
    assert.ok(elapsed > 0 && elapsed <= 3, `the picture changed ${elapsed} s after the choice (${choiceTime} s to frame at ${switchTime} s)`);
    assertUninterrupted(result);
    assert.deepEqual(failures, []);
  } catch (error) {
    failed = true;
    if (traceOutput) {
      const timeline = await page.evaluate(() => globalThis.timeline ?? null).catch((diagnosticError) => {
        t.diagnostic(`could not read the quality-switch timeline: ${diagnosticError.message}`);
        return null;
      });
      try {
        await mkdir(traceOutput, { recursive: true });
        await writeFile(resolve(traceOutput, `${browserName}-quality-switch.json`),
          `${JSON.stringify({ error: error.message, timeline, failures }, null, 2)}\n`);
      } catch (diagnosticError) {
        t.diagnostic(`could not save the quality-switch timeline: ${diagnosticError.message}`);
      }
    }
    throw error;
  } finally {
    await context.close().catch((cleanupError) => {
      if (!failed) throw cleanupError;
      t.diagnostic(`could not close the quality-switch context: ${cleanupError.message}`);
    });
  }
});

test("an audio language choice while playing is heard within two seconds and the video keeps playing", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({ "abr.enabled": false }, "/switch/master.m3u8");
  try {
    await ready(page);
    await startPlayback(page, 1);
    await page.evaluate(measureTone);
    await page.evaluate(() => globalThis.tone.resume());
    await page.waitForFunction(() => Math.abs(globalThis.tone.peak() - 440) < 25, undefined, { timeout: 30000 });
    await page.evaluate(observeTimeline);
    await chooseSetting(page, "Audio", "Espanol");
    await page.waitForFunction(() => globalThis.tone.heard.some(({ frequency }) => Math.abs(frequency - 660) < 25), undefined, { timeout: 30000 });
    const result = await settled(page, 1);
    const heard = await page.evaluate(() => globalThis.tone.heard);
    const spanish = heard.find(({ frequency }) => Math.abs(frequency - 660) < 25);
    assert.equal(result.choices.length, 1, JSON.stringify(result));
    const elapsed = spanish.at - result.choices[0];
    assert.ok(elapsed > 0 && elapsed <= 2, `the new language was heard ${elapsed} s of media time after the choice: ${JSON.stringify(heard)}`);
    assert.ok(Math.abs((await page.evaluate(() => globalThis.tone.peak())) - 660) < 25);
    assert.deepEqual(result.widths.map(({ width }) => width), [160], JSON.stringify(result.widths));
    assertUninterrupted(result);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a small element copies its size and the cap it puts on the quality from the statistics panel", { skip: skipChromium }, async () => {
  const { context, page, failures } = await openEngine({}, "/viewport/master.m3u8", undefined, { width: 300 });
  try {
    await ready(page);
    await captureCopies(page);
    await startPlayback(page, 2.5);
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await page.waitForFunction(() => globalThis.copiedRows().some(([label]) => label === "Capped at"), undefined,
      { timeout: 30000 });
    const stats = new Map(await page.evaluate(() => globalThis.copiedRows()));
    assert.match(stats.get("Display"), /^300×\d+$/);
    assert.equal(stats.get("Capped at"), "180p (display)");
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.videoWidth === 320);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("automatic quality stays within the display box and rises when the element is enlarged", { skip: skipChromium }, async () => {
  const requests = [];
  const resize = Promise.withResolvers();
  const preparePage = async (page) => {
    await page.route("**/viewport/video_*/seg_*.m4s", async (route) => {
      const path = new URL(route.request().url()).pathname;
      const [, rendition, index] = /^\/viewport\/video_(low|high)\/seg_(\d+)\.m4s$/.exec(path);
      const segment = Number(index);
      requests.push({ rendition, segment });
      if (segment === 3) {
        await resize.promise;
      }
      await route.continue();
    });
  };
  const { context, page, failures } = await openEngine({
    "abr.default_bandwidth_bps": 200000,
    "abr.switch_buffer_ms": 2500,
  }, "/viewport/master.m3u8", undefined, { width: 320, preparePage });
  try {
    await ready(page);
    await page.evaluate(observeTimeline);
    await startPlayback(page, 2.1);
    await page.waitForFunction(() => globalThis.timeline.widths.at(-1)?.width === 320);
    assert.ok(requests.some(({ rendition, segment }) => rendition === "low" && segment >= 2), JSON.stringify(requests));
    assert.ok(requests.every(({ rendition, segment }) => rendition === "low" || segment === 0), JSON.stringify(requests));
    assert.equal(await fixture(page, ({ element }) => element.videoElement.videoHeight), 180);
    assert.deepEqual(await fixture(page, ({ element }) => [element.videoElement.clientWidth, element.videoElement.clientHeight]), [320, 180]);
    const { renditionCapHeight, renditionCapReason } = await fixture(page, ({ player }) => player.getStatistics());
    assert.equal(renditionCapHeight, 180);
    assert.equal(renditionCapReason, "display");

    await page.locator("lux-player").evaluate((element) => { element.style.width = "640px"; });
    await page.waitForFunction(() => globalThis.fixture.player.getStatistics().displayWidth === 640);
    resize.resolve();
    await page.waitForFunction(() => globalThis.timeline.widths.at(-1)?.width === 640, undefined, { timeout: 15000 });
    assert.deepEqual(await page.evaluate(() => globalThis.timeline.widths.map(({ width }) => width)), [320, 640]);
    assert.ok(requests.some(({ rendition, segment }) => rendition === "high" && segment > 0), JSON.stringify(requests));
    assert.equal(await fixture(page, ({ element }) => element.videoElement.videoHeight), 360);
    assert.deepEqual(await fixture(page, ({ element, player }) => [player.error, element.videoElement.error, ...globalThis.fixture.errors]), [null, null]);
    assert.deepEqual(failures, []);
  } finally {
    resize.resolve();
    await context.close();
  }
});

const rotationCases = browserName === "webkit" ? [...rotationCorners, [...rotationCorners[0], true]] : rotationCorners;
for (const [angle, expected, managed] of rotationCases) {
  const output = managed ? "ManagedMediaSource" : "MSE";
  test(`${browserName} paints the four corners of a clockwise ${angle} degree ${output} clip upright`, {
    skip: skipDesktop, timeout: 60000,
  }, async () => {
    const init = managed ? () => {
      delete globalThis.MediaSource;
      delete globalThis.WebKitMediaSource;
    } : undefined;
    const { page, failures, close } = await openEngine({ "ui.size.mode": "fixed" }, `/rotation/clockwise-${angle}.mp4`, init);
    try {
      await startPlayback(page, 0.1);
      const host = page.locator("lux-player");
      const screenshot = () => host.screenshot({ scale: "css", caret: "initial" });
      await assertUprightMseFrame(page, angle, expected, screenshot);
      const turns = await fixture(page, async ({ element, player }) => {
        const video = element.videoElement;
        const seen = [video.dataset.luxMseRotation ?? null];
        video.addEventListener("lux-mse-rotation", () => seen.push(video.dataset.luxMseRotation ?? null));
        await new Promise((resolve) => {
          player.addEventListener("seeked", resolve, { once: true });
          player.currentTime = 2;
        });
        return seen;
      });
      assert.deepEqual(turns, [browserName === "webkit" ? String(angle) : null]);
      await assertUprightMseFrame(page, angle, expected, screenshot);
      assert.deepEqual(failures, []);
    } finally {
      await close();
    }
  });
}

test(`${browserName} sizes the element from the picture in dynamic mode`, { skip: skipDesktop }, async () => {
  const { context, page, failures } = await openEngine({
    "ui.size.mode": "dynamic",
    "ui.size.aspect_ratio": "1:1",
    "ui.size.dynamic.max_aspect_ratio": "4:3",
  }, "/mse/hls-fmp4.m3u8");
  try {
    await ready(page);
    await startPlayback(page, 1);
    await page.waitForFunction(() => getComputedStyle(globalThis.fixture.element).aspectRatio === "4 / 3");
    await page.waitForFunction(() => Math.round(globalThis.fixture.element.getBoundingClientRect().height) === 480);
    assert.deepEqual(await fixture(page, ({ element }) => [element.videoElement.videoWidth * 3 > element.videoElement.videoHeight * 4,
      Math.round(element.videoElement.getBoundingClientRect().height)]), [true, 480]);
    assert.deepEqual(await fixture(page, ({ player }) => [player.error, ...globalThis.fixture.errors]), [null]);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("Chrome on Android locks landscape and keeps the controls visible in element fullscreen", {
  skip: skip || (!android && "Android Chrome player element test"),
}, async () => {
  const { page, failures, close } = await openEngine({
    "ui.fullscreen.lock_orientation": "landscape",
    "ui.theme.options": ["controls=always"],
  }, "/switch/master.m3u8");
  try {
    await ready(page);
    assert.match(await page.evaluate(() => screen.orientation.type), /^portrait/);
    await page.getByRole("button", { name: "Play", exact: true }).tap({ timeout: 15000 });
    await page.waitForFunction(() => globalThis.fixture.playbackEvents.includes("playing"), undefined, { timeout: 15000 });

    const fullscreen = page.locator("lux-player [data-control=fullscreen]");
    await fullscreen.tap({ timeout: 15000 });
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element &&
      screen.orientation.type.startsWith("landscape"), undefined, { timeout: 15000 });
    const playPause = page.locator('lux-player .root[data-controls="visible"] [data-control=play_pause]');
    await playPause.tap({ timeout: 15000 });
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.paused, undefined, { timeout: 15000 });

    await fullscreen.tap({ timeout: 15000 });
    await page.waitForFunction(() => document.fullscreenElement === null &&
      screen.orientation.type.startsWith("portrait"), undefined, { timeout: 15000 });
    assert.deepEqual(await fixture(page, ({ element, player }) => [player.error, element.videoElement.error, ...globalThis.fixture.errors]), [null, null]);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

const webCodecsSettings = { "engine.output_path": "webcodecs" };
const openFrameBound = 12;
const maximumSkippedFrames = 3;
const minimumTickRate = 50;

function tapDrawnFrames() {
  globalThis.workletNodes = 0;
  const AudioWorkletNodeConstructor = globalThis.AudioWorkletNode;
  globalThis.AudioWorkletNode = class extends AudioWorkletNodeConstructor {
    constructor(...args) {
      super(...args);
      globalThis.workletNodes += 1;
    }
  };
  globalThis.decoderTrace = [];
  globalThis.decoderOutputs = 0;
  const trace = (entry) => {
    if (globalThis.decoderTrace.length < 40) {
      globalThis.decoderTrace.push({ at: Math.round(performance.now()), ...entry });
    }
  };
  const VideoDecoderConstructor = globalThis.VideoDecoder;
  if (typeof VideoDecoderConstructor === "function") {
    const isConfigSupported = VideoDecoderConstructor.isConfigSupported.bind(VideoDecoderConstructor);
    VideoDecoderConstructor.isConfigSupported = async (config) => {
      const result = await isConfigSupported(config);
      trace({ probe: config.codec, acceleration: config.hardwareAcceleration, supported: result.supported });
      return result;
    };
    globalThis.VideoDecoder = class extends VideoDecoderConstructor {
      #outputs = 0;
      constructor(init) {
        super({
          output: (frame) => {
            this.#outputs += 1;
            globalThis.decoderOutputs += 1;
            if (this.#outputs <= 3) {
              trace({ output: this.#outputs, timestamp: frame.timestamp });
            }
            init.output(frame);
          },
          error: (error) => {
            trace({ decoderError: error.message });
            init.error(error);
          },
        });
      }

      configure(config) {
        trace({ configure: config.codec, acceleration: config.hardwareAcceleration });
        super.configure(config);
      }
    };
  }
  const texImage2D = WebGL2RenderingContext.prototype.texImage2D;
  globalThis.drawnFrames = 0;
  globalThis.frameTap = null;
  WebGL2RenderingContext.prototype.texImage2D = function (...args) {
    const result = texImage2D.apply(this, args);
    const source = args.at(-1);
    if (source instanceof VideoFrame) {
      globalThis.drawnFrames += 1;
      globalThis.frameTap?.(source);
    }
    return result;
  };
}

function trackOpenFrames() {
  const outputs = globalThis.fixture.player.module.LuxFrameOutputs;
  globalThis.openFrames = () => {
    let open = 0;
    for (let id = 1; id <= 16; id += 1) {
      open += outputs.openFrames(id);
    }
    return open;
  };
  globalThis.openFramesMaximum = 0;
  globalThis.animationFrames = 0;
  const sample = () => {
    globalThis.animationFrames += 1;
    globalThis.openFramesMaximum = Math.max(globalThis.openFramesMaximum, globalThis.openFrames());
    requestAnimationFrame(sample);
  };
  sample();
}

async function openWebCodecs(source, { evidence = false } = {}) {
  const opened = await openEngine(webCodecsSettings, source, tapDrawnFrames);
  await opened.page.evaluate(trackOpenFrames);
  await opened.page.evaluate(async (record) => {
    if (record) {
      const { createEvidenceRecorder } = await import("/web/evidence.mjs");
      globalThis.recorder = createEvidenceRecorder(globalThis.fixture.player, { readStamp: () => null });
      globalThis.frameTap = (frame) => globalThis.recorder.recordDrawnFrame(frame);
    }
  }, evidence);
  return opened;
}

const webCodecsDiagnostics = (page) => page.evaluate(() => {
  const { player, errors } = globalThis.fixture;
  return {
    userAgent: navigator.userAgent,
    cores: navigator.hardwareConcurrency,
    drawn: globalThis.drawnFrames,
    time: player.currentTime,
    paused: player.paused,
    ended: player.ended,
    error: player.error?.message ?? null,
    errors,
    playButton: globalThis.fixture.element.shadowRoot.querySelector("[data-control=play_pause]")?.disabled ?? null,
    decoderOutputs: globalThis.decoderOutputs,
    animationFrames: globalThis.animationFrames ?? null,
    decoderTrace: globalThis.decoderTrace,
  };
});

async function annotateWithDiagnostics(page, error) {
  const diagnostics = await webCodecsDiagnostics(page).catch((reason) => ({ unavailable: String(reason) }));
  return new Error(`${error.message}\n${JSON.stringify(diagnostics)}`, { cause: error });
}

const webCodecsState = (page) => page.evaluate(() => {
  const { element, player, errors } = globalThis.fixture;
  const canvas = element.canvasElement;
  return {
    canvasShown: !canvas.hidden,
    videoHidden: element.videoElement.hidden,
    drawn: globalThis.drawnFrames,
    worklets: globalThis.workletNodes,
    open: globalThis.openFrames(),
    openMaximum: globalThis.openFramesMaximum,
    time: player.currentTime,
    duration: player.duration,
    ended: player.ended,
    paused: player.paused,
    error: player.error?.message ?? null,
    errors,
  };
});

async function judgeEvidence(lines, expectation) {
  const directory = await mkdtemp(join(tmpdir(), "lux-webcodecs-evidence-"));
  try {
    const log = join(directory, "run.jsonl");
    const expected = join(directory, "run.expect.json");
    await writeFile(log, `${lines.join("\n")}\n`);
    await writeFile(expected, JSON.stringify(expectation));
    const checked = spawnSync("python3", [
      join(repositoryRoot, "tools/evidence/check.py"), "--log", log, "--expect", expected,
    ], { encoding: "utf8" });
    assert.ifError(checked.error);
    assert.equal(checked.status, 0, `${checked.stdout}${checked.stderr}`);
    return checked.stdout;
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
}

test(`${browserName} plays the homepage hero WebM to the end and replays on the WebCodecs path`, {
  skip: skipDesktop,
}, async (t) => {
  const { context, page, failures } = await openWebCodecs("/hero/hero.webm");
  try {
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 })
      .catch(async (error) => {
        throw await annotateWithDiagnostics(page, error);
      });
    const state = await webCodecsState(page);
    assert.equal(state.canvasShown, true, JSON.stringify(state));
    assert.ok(state.drawn >= 10, JSON.stringify(state));
    assert.ok(state.worklets >= 1, JSON.stringify(state));
    await assertOutputLog(page, t, "webcodecs", "preferred");
    assert.deepEqual([state.error, state.errors], [null, []]);
    assert.deepEqual(failures, []);
    await page.locator('button[data-control="replay_centre"][aria-label="Replay"]').press("Enter");
    await page.waitForFunction(() => {
      const { player } = globalThis.fixture;
      return !player.ended && !player.paused && player.currentTime > 0 && player.currentTime < player.duration / 2;
    });
  } finally {
    await context.close();
  }
});

test(`${browserName} plays the homepage hero HLS when only ManagedMediaSource exists`, {
  skip: skip || (browserName !== "webkit" && "ManagedMediaSource without MediaSource is a WebKit case"),
}, async (t) => {
  const { context, page, failures } = await openEngine({}, "/hero/index.m3u8", () => {
    delete globalThis.MediaSource;
    delete globalThis.WebKitMediaSource;
  });
  try {
    assert.deepEqual(await page.evaluate(() => [typeof globalThis.MediaSource, typeof globalThis.ManagedMediaSource]),
      ["undefined", "function"]);
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
    const video = await fixture(page, ({ element, player, errors }) => ({
      width: element.videoElement.videoWidth,
      height: element.videoElement.videoHeight,
      time: player.currentTime,
      error: player.error?.message ?? null,
      errors,
    }));
    assert.deepEqual([video.width, video.height], [160, 90], JSON.stringify(video));
    assert.ok(Math.abs(video.time - 2) < 0.2, JSON.stringify(video));
    await assertOutputLog(page, t, "mse", "device_requires_mse");
    assert.deepEqual([video.error, video.errors], [null, []]);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a VP8 and Vorbis WebM file plays to the end on the WebCodecs path and holds the open-frame bound", {
  skip: skipChromium,
}, async (t) => {
  const { context, page, failures } = await openWebCodecs("/vp8-vorbis.webm");
  try {
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
    const state = await webCodecsState(page);
    assert.equal(state.canvasShown, true, JSON.stringify(state));
    assert.equal(state.videoHidden, true);
    assert.ok(state.worklets >= 1, JSON.stringify(state));
    assert.ok(state.drawn >= 10, JSON.stringify(state));
    assert.ok(state.openMaximum <= openFrameBound, JSON.stringify(state));
    assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
    await assertOutputLog(page, t, "webcodecs", "preferred");
    assert.deepEqual([state.error, state.errors], [null, []]);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test(`${browserName} automatically selects WebCodecs for VP8 and Vorbis WebM and plays to the end`, {
  skip: skipDesktop,
}, async (t) => {
  const bytes = await readFile(vp8VorbisFixture);
  const codecPrivateHeader = Buffer.from([0x63, 0xa2, 0x4d, 0xe9]);
  const codecPrivateElement = bytes.indexOf(codecPrivateHeader);
  assert.notEqual(codecPrivateElement, -1, "fixture CodecPrivate element");
  const codecPrivateStart = codecPrivateElement + codecPrivateHeader.length;
  const codecPrivateSize = 3561;
  const description = bytes.subarray(codecPrivateStart, codecPrivateStart + codecPrivateSize);
  assert.equal(description.length, codecPrivateSize);
  assert.equal(description.toString("ascii", 3, 10), "\x01vorbis");

  const { page, failures, close } = await openEngine({}, "/vp8-vorbis.webm", tapDrawnFrames);
  try {
    const unsupported = await unsupportedWebCodecs(page, {
      video: "vp8", codedWidth: 160, codedHeight: 90,
      audio: "vorbis", sampleRate: 44100, numberOfChannels: 1,
      audioDescription: Array.from(description),
    });
    if (unsupported.length) {
      assert.notEqual(browserName, "chromium", "Chromium must decode VP8 and Vorbis through WebCodecs");
      t.skip("WebCodecs cannot decode VP8 or Vorbis");
      return;
    }
    await page.evaluate(trackOpenFrames);
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
    const state = await webCodecsState(page);
    assert.equal(state.canvasShown, true);
    assert.equal(state.videoHidden, true);
    assert.ok(state.drawn >= 10, JSON.stringify(state));
    assert.ok(state.worklets >= 1, JSON.stringify(state));
    assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
    await assertOutputLog(page, t, "webcodecs", "only_path_that_plays");
    assert.deepEqual([state.error, state.errors], [null, []]);
    assert.deepEqual(failures, []);
  } catch (error) {
    throw await annotateWithDiagnostics(page, error);
  } finally {
    await close();
  }
});

test("an MP3 file plays to the end on the WebCodecs path", { skip: skipChromium }, async (t) => {
  const { context, page, failures } = await openWebCodecs("/mse/audio.mp3");
  try {
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
    const state = await webCodecsState(page);
    assert.equal(state.drawn, 0);
    assert.ok(state.worklets >= 1, JSON.stringify(state));
    assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
    await assertOutputLog(page, t, "webcodecs", "preferred");
    assert.deepEqual([state.error, state.errors], [null, []]);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

function tapAudioOutput() {
  globalThis.audioDemands = [];
  globalThis.audioAnalysers = [];
  globalThis.audioTransports = [];
  globalThis.audioContextOptions = [];
  const AudioContextConstructor = globalThis.AudioContext;
  globalThis.AudioContext = class extends AudioContextConstructor {
    constructor(options) {
      super(options);
      globalThis.audioContextOptions.push({ ...options });
    }
  };
  const AudioWorkletNodeConstructor = globalThis.AudioWorkletNode;
  globalThis.AudioWorkletNode = class extends AudioWorkletNodeConstructor {
    constructor(context, name, options) {
      super(context, name, options);
      if (name !== "lux-audio-output") {
        return;
      }
      const transport = {
        shared: typeof SharedArrayBuffer === "function"
          && options.processorOptions.sharedBuffer instanceof SharedArrayBuffer,
        pcmMessages: 0,
      };
      globalThis.audioTransports.push(transport);
      const postMessage = this.port.postMessage.bind(this.port);
      this.port.postMessage = (message, ...transfer) => {
        if (message?.type === "samples") {
          transport.pcmMessages += 1;
        }
        return postMessage(message, ...transfer);
      };
      this.port.addEventListener("message", ({ data }) => {
        if (data?.type === "demand") {
          globalThis.audioDemands.push({
            epoch: data.epoch,
            underrunFrames: data.underrunFrames,
            deliveryDelayMs: Math.max(0, context.currentTime - data.contextTime) * 1000,
            queueTargetMs: (data.framesWanted + data.framesQueued) * 1000 / context.sampleRate,
            queuedMs: data.framesQueued * 1000 / context.sampleRate,
            time: globalThis.fixture?.player.currentTime ?? 0,
          });
        }
      });
    }

    connect(...args) {
      const analyser = this.context.createAnalyser();
      analyser.fftSize = 8192;
      analyser.smoothingTimeConstant = 0;
      super.connect(analyser);
      globalThis.audioAnalysers.push(analyser);
      return super.connect(...args);
    }
  };
  globalThis.dominantFrequency = () => {
    const analyser = globalThis.audioAnalysers.at(-1);
    if (!analyser) {
      return null;
    }
    const bins = new Float32Array(analyser.frequencyBinCount);
    analyser.getFloatFrequencyData(bins);
    let loudest = 1;
    for (let bin = 2; bin < bins.length; bin += 1) {
      if (bins[bin] > bins[loudest]) {
        loudest = bin;
      }
    }
    return { frequency: loudest * analyser.context.sampleRate / analyser.fftSize, level: bins[loudest] };
  };
}

async function openWebCodecsAudio(source, mode, settings = {}) {
  const opened = await openEngine({ ...webCodecsSettings, ...settings }, source, tapDrawnFrames, {
    preparePage: (page) => page.addInitScript(tapAudioOutput),
    mode,
  });
  await opened.page.evaluate(trackOpenFrames);
  return opened;
}

test(`${browserName} plays MOV PCM through Web Audio and skips unsupported ALAC`, {
  skip: skipDesktop,
}, async (t) => {
  const { page, failures, close } = await openEngine({}, "/mse/lossless-audio.mov", tapDrawnFrames, {
    preparePage: async (page) => {
      await page.addInitScript(tapAudioOutput);
      await page.addInitScript(() => { globalThis.AudioDecoder = undefined; });
    },
  });
  try {
    const unsupported = await unsupportedWebCodecs(page, {
      video: "avc1.4d400b", codedWidth: 160, codedHeight: 90,
    });
    if (unsupported.length) {
      assert.notEqual(browserName, "chromium", "Chromium must decode the MOV video");
      t.skip("WebCodecs cannot decode H.264 Main");
      return;
    }
    const capabilities = await fixture(page, ({ player }) => ({
      pcm: player.canPlayType('audio/mp4; codecs="pcm-s16"'),
      alac: player.canPlayType('audio/mp4; codecs="alac"'),
    }));
    assert.notEqual(capabilities.pcm, "");
    assert.equal(capabilities.alac, "");
    await page.evaluate(trackOpenFrames);
    await page.getByRole("button", { name: "Play", exact: true }).click();
    const output = await page.waitForFunction(() => {
      const measured = globalThis.dominantFrequency();
      if (measured?.level > -60 && Math.abs(measured.frequency - 440) < 15) {
        return { tone: measured };
      }
      return globalThis.fixture.player.ended ? { tone: null } : false;
    }, undefined, { timeout: 10000 });
    const { tone } = await output.jsonValue();
    await output.dispose();
    assert.ok(tone, "No 440 Hz PCM tone reached the audio output");
    t.diagnostic(JSON.stringify(tone));
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
    const state = await webCodecsState(page);
    assert.equal(state.canvasShown, true, JSON.stringify(state));
    assert.ok(state.drawn >= 5, JSON.stringify(state));
    assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
    assert.deepEqual(await fixture(page, ({ player }) => player.audioTracks.map(({ enabled }) => enabled)), [true]);
    await assertOutputLog(page, t, "webcodecs", "only_path_that_plays");
    assert.deepEqual([state.error, state.errors], [null, []]);
    assert.deepEqual(failures, []);
  } catch (error) {
    throw await annotateWithDiagnostics(page, error);
  } finally {
    await close();
  }
});

const audioQueueWhilePlaying = (page) => page.evaluate(() => {
  const { player } = globalThis.fixture;
  const margin = 0.25;
  const playing = globalThis.audioDemands.filter(
    ({ time }) => time >= margin && time <= player.duration - margin);
  const delays = playing.map(({ deliveryDelayMs }) => deliveryDelayMs).sort((a, b) => a - b);
  return {
    demands: playing.length,
    epochs: [...new Set(playing.map(({ epoch }) => epoch))],
    underrunFrames: playing.length === 0 ? null : playing.at(-1).underrunFrames - playing[0].underrunFrames,
    deliveryDelayMs: delays.length === 0 ? null : {
      p95: delays[Math.ceil(delays.length * 0.95) - 1],
      max: delays.at(-1),
    },
    queueTargetsMs: [...new Set(playing.map(({ queueTargetMs }) => queueTargetMs))],
    queuedAtDemandMs: playing.length === 0 ? null : {
      min: Math.min(...playing.map(({ queuedMs }) => queuedMs)),
      max: Math.max(...playing.map(({ queuedMs }) => queuedMs)),
    },
    transports: globalThis.audioTransports,
    latencyHints: globalThis.audioContextOptions.map(({ latencyHint }) => latencyHint),
  };
});

const audioFixtures = [
  { codec: "AAC", source: "/mse/audio-aac.mp4" },
  { codec: "Opus", source: "/mse/audio-opus.webm" },
];
for (const { codec, source, mode } of audioWasmModes.flatMap((mode) => audioFixtures.map((clip) => ({ ...clip, mode })))) {
  test(`the ${codec} conformance stream plays to the end on the WebCodecs path without an audio underrun${audioModeSuffix(mode)}`, {
    skip: skipChromium,
  }, async (t) => {
    const { context, page, failures } = await openWebCodecsAudio(source, mode);
    try {
      await page.getByRole("button", { name: "Play", exact: true }).click();
      await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
      const state = await webCodecsState(page);
      await assertOutputLog(page, t, "webcodecs", "preferred");
      assert.ok(state.worklets >= 1, JSON.stringify(state));
      assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
      const queue = await audioQueueWhilePlaying(page);
      const summary = JSON.stringify(queue);
      t.diagnostic(summary);
      assert.ok(queue.demands >= 5, summary);
      assert.equal(queue.epochs.length, 1, summary);
      assert.equal(queue.underrunFrames, 0, summary);
      assert.equal(queue.transports.length, 1, summary);
      assert.equal(queue.transports[0].shared, mode.threaded, summary);
      assert.equal(queue.transports[0].pcmMessages === 0, mode.threaded, summary);
      assert.deepEqual(queue.latencyHints, ["playback"], summary);
      assert.deepEqual(queue.queueTargetsMs, [200], summary);
      assert.deepEqual([state.error, state.errors], [null, []]);
      assert.deepEqual(failures, []);
    } finally {
      await context.close();
    }
  });
}

for (const mode of audioWasmModes) {
  test(`the audio output settings reach the AudioContext and the worklet on the WebCodecs path${audioModeSuffix(mode)}`, {
    skip: skipChromium,
  }, async (t) => {
    const { context, page, failures } = await openWebCodecsAudio("/mse/audio-opus.webm", mode, {
      "audio.output.latency_hint": "interactive",
      "audio.output.queue_ms": 400,
    });
    try {
      await page.getByRole("button", { name: "Play", exact: true }).click();
      await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
      const state = await webCodecsState(page);
      const queue = await audioQueueWhilePlaying(page);
      const summary = JSON.stringify(queue);
      t.diagnostic(summary);
      assert.deepEqual(queue.latencyHints, ["interactive"], summary);
      assert.deepEqual(queue.queueTargetsMs, [400], summary);
      assert.ok(queue.demands >= 2, summary);
      assert.equal(queue.underrunFrames, 0, summary);
      assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
      assert.deepEqual([state.error, state.errors], [null, []]);
      assert.deepEqual(failures, []);
    } finally {
      await context.close();
    }
  });
}

async function checkWebCodecsPitch(t, mode) {
  const { context, page, failures } = await openWebCodecsAudio("/mse/audio-opus.webm", mode);
  try {
    await page.getByRole("button", { name: "Play", exact: true }).click();
    const measured = [];
    for (const rate of [1, 0.5, 2]) {
      const reading = await page.evaluate(async (playbackRate) => {
        const { player } = globalThis.fixture;
        const wait = (milliseconds) => new Promise((resolve) => { setTimeout(resolve, milliseconds); });
        player.playbackRate = playbackRate;
        const deadline = performance.now() + 3000;
        let speed = 0;
        while (performance.now() < deadline && Math.abs(speed - playbackRate) > 0.2 * playbackRate) {
          const before = player.currentTime;
          const started = performance.now();
          await wait(200);
          speed = (player.currentTime - before) * 1000 / (performance.now() - started);
        }
        await wait(250);
        const from = player.currentTime;
        const windowStarted = performance.now();
        await wait(250);
        const to = player.currentTime;
        const windowSpeed = (to - from) * 1000 / (performance.now() - windowStarted);
        return { rate: playbackRate, speed, from, to, windowSpeed, ...globalThis.dominantFrequency() };
      }, rate);
      measured.push(reading);
    }
    const pitchTolerance = 0.15;
    t.diagnostic(JSON.stringify(measured));
    for (const reading of measured) {
      assert.ok(reading.to > reading.from, JSON.stringify(measured));
      assert.ok(Number.isFinite(reading.level) && reading.level > -60, JSON.stringify(measured));
      assert.ok(Math.abs(reading.frequency - 440) <= 440 * pitchTolerance, JSON.stringify(measured));
    }
    assert.ok(measured[2].windowSpeed > 3 * measured[1].windowSpeed, JSON.stringify(measured));
    assert.equal(await fixture(page, ({ player }) => player.preservesPitch), true);
    assert.equal(await fixture(page, ({ player }) => player.error), null);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
}

for (const mode of audioWasmModes) {
  test(`a 440 Hz Opus tone keeps its pitch on the WebCodecs path at 0.5x, 1x and 2x${audioModeSuffix(mode)}`, {
    skip: skipChromium,
  }, (t) => checkWebCodecsPitch(t, mode));
}

function withholdActivationUntilPointerDown() {
  let active = false;
  addEventListener("pointerdown", (event) => {
    active ||= event.isTrusted;
  }, { capture: true });
  Object.defineProperty(Navigator.prototype, "userActivation", {
    configurable: true,
    get: () => ({ hasBeenActive: active, isActive: active }),
  });
}

function refuseElementPlayUntilPointerDown() {
  let active = false;
  addEventListener("pointerdown", (event) => {
    active ||= event.isTrusted;
  }, { capture: true });
  const play = HTMLMediaElement.prototype.play;
  HTMLMediaElement.prototype.play = function (...args) {
    return active
      ? play.apply(this, args)
      : Promise.reject(new DOMException("play() needs a user gesture", "NotAllowedError"));
  };
}

const playWithoutGesture = (page) => page.evaluate(async () => {
  const { element, player } = globalThis.fixture;
  const events = [];
  for (const type of ["play", "pause"]) {
    element.addEventListener(type, () => events.push(type));
  }
  const outcome = await player.play().then(() => "resolved", (error) => error.name);
  await new Promise((resolve) => { setTimeout(resolve, 300); });
  return {
    outcome, events, paused: player.paused, time: player.currentTime, error: player.error?.message ?? null,
  };
});

test("an audible play() without a user gesture rejects with NotAllowedError on the WebCodecs path and plays after a click", {
  skip: skipChromium,
}, async (t) => {
  const { context, page, failures } = await openEngine(webCodecsSettings, "/vp8-vorbis.webm", tapDrawnFrames, {
    preparePage: (prepared) => prepared.addInitScript(withholdActivationUntilPointerDown),
  });
  try {
    await page.evaluate(trackOpenFrames);
    for (let attempt = 0; attempt < 2; attempt += 1) {
      const refused = await playWithoutGesture(page);
      assert.deepEqual(refused, {
        outcome: "NotAllowedError", events: ["play", "pause"], paused: true, time: 0, error: null,
      }, `attempt ${attempt}`);
    }
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 30000 });
    const state = await webCodecsState(page);
    assert.ok(state.worklets >= 1, JSON.stringify(state));
    assert.ok(state.drawn >= 10, JSON.stringify(state));
    assert.ok(Math.abs(state.time - state.duration) < 0.1, JSON.stringify(state));
    await assertOutputLog(page, t, "webcodecs", "preferred");
    assert.deepEqual([state.error, state.errors], [null, []]);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

test("a play() that the media element refuses rejects with NotAllowedError on the MSE path and plays after a click", {
  skip: skipChromium,
}, async () => {
  const { context, page, failures } = await openEngine({}, "/av1.mp4", refuseElementPlayUntilPointerDown);
  try {
    for (let attempt = 0; attempt < 2; attempt += 1) {
      const refused = await playWithoutGesture(page);
      assert.deepEqual(refused, {
        outcome: "NotAllowedError", events: ["play", "pause"], paused: true, time: 0, error: null,
      }, `attempt ${attempt}`);
    }
    await page.getByRole("button", { name: "Play", exact: true }).click();
    await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.3, undefined, { timeout: 30000 });
    assert.equal(await fixture(page, ({ player }) => player.paused), false);
    assert.equal(await fixture(page, ({ player }) => player.error), null);
    assert.deepEqual(await fixture(page, () => globalThis.fixture.errors), []);
    assert.deepEqual(failures, []);
  } finally {
    await context.close();
  }
});

function requireGesturePerElement() {
  const unlocked = new WeakSet();
  let gesture;
  for (const type of ["click", "keydown"]) {
    addEventListener(type, (event) => {
      if (event.isTrusted) {
        gesture = event;
      }
    }, { capture: true });
  }
  const play = HTMLMediaElement.prototype.play;
  HTMLMediaElement.prototype.play = function (...args) {
    if (gesture !== undefined && gesture.eventPhase !== Event.NONE) {
      unlocked.add(this);
    }
    return unlocked.has(this)
      ? play.apply(this, args)
      : Promise.reject(new DOMException("play() needs a user gesture", "NotAllowedError"));
  };
}

for (const [input, activate] of [
  ["click", (page) => page.getByRole("button", { name: "Play", exact: true }).click()],
  ["key press", (page) => page.locator("lux-player [part=root]").press("k")],
]) {
  test(`${browserName} plays after a ${input} that arrives before the media, where each element needs its own gesture`, {
    skip: skipDesktop,
  }, async () => {
    const [{ source }] = mseClips;
    const held = Promise.withResolvers();
    const { context, page, failures } = await openEngine({}, source, requireGesturePerElement, {
      preparePage: (prepared) => prepared.route(`**${source}`, async (route) => {
        await held.promise;
        await route.continue();
      }),
    });
    try {
      await waitForPlayButton(page);
      assert.equal(await fixture(page, ({ element }) => element.videoElement.readyState), 0);
      await activate(page);
      assert.equal(await fixture(page, ({ player }) => player.paused), false);
      held.resolve();
      await page.waitForFunction(() => {
        const { element, player, errors } = globalThis.fixture;
        return element.videoElement.currentTime > 0.3 || player.paused || player.error !== null || errors.length > 0;
      }, undefined, { timeout: 30000 });
      const state = await fixture(page, ({ element, player, errors }) => ({
        advanced: element.videoElement.currentTime > 0.3,
        paused: player.paused,
        error: player.error?.message ?? null,
        errors,
      }));
      assert.deepEqual(state, { advanced: true, paused: false, error: null, errors: [] });
      assert.deepEqual(failures, []);
    } finally {
      held.resolve();
      await context.close();
    }
  });
}

const waitForPlayButton = (page) => page.waitForFunction(
  () => globalThis.fixture.element.shadowRoot.querySelector("[data-control=play_pause]")?.disabled === false,
  undefined,
  { timeout: 20000 },
);

const untilInPage = `(predicate, label, timeout = 20000) => new Promise((resolve, reject) => {
  const started = performance.now();
  const poll = () => {
    if (predicate()) resolve();
    else if (performance.now() - started > timeout) reject(new Error("timed out waiting for " + label));
    else setTimeout(poll, 20);
  };
  poll();
})`;

const chromiumBrowsers = ["chromium", "chrome", "msedge"];
const brandedChromiumBrowsers = ["chrome", "msedge"];
if ([...chromiumBrowsers, "firefox"].includes(browserName)) {
  const clip = stampedWebCodecsClips.find(({ source }) => source === "/progressive/stamped_vp9_opus.webm");
  for (const hold of [
    "source", "audio resume", "audio clock", "worklet module", "worklet demand", "decoded frame", "animation frame",
  ]) {
    test(`${browserName} starts WebCodecs after releasing the delayed ${hold}`, { skip }, async (context) => {
      const releaseSource = Promise.withResolvers();
      const { page, failures, close } = await openEngine(webCodecsSettings, clip.source, undefined, {
        preparePage: async (prepared) => {
          await prepared.addInitScript(observeWebCodecsStartup, hold);
          if (hold === "source") {
            await prepared.route(`**${clip.source}`, async (route) => {
              await releaseSource.promise;
              await route.continue();
            });
          }
        },
      });
      try {
        assert.deepEqual(await unsupportedWebCodecs(page, clip), []);
        await waitForPlayButton(page);
        await page.locator("lux-player [data-control=play_pause]").click();
        await page.waitForFunction((hold) => {
          const { player } = globalThis.fixture;
          const startup = globalThis.webCodecsStartup.inspect();
          const requested = startup.history.some(({ event }) => event === "play");
          if (!requested || player.ended) return false;
          if (hold === "source") return player.committedOutput === null;
          if (hold === "audio clock") {
            return startup.demands > 0 && startup.audio.some(({ state, currentTime }) => state === "running" && currentTime === 0);
          }
          if (!startup.held) return false;
          if (hold === "audio resume" || hold === "worklet module") {
            return startup.history.some(({ event }) => event === "audio resume")
              && startup.audio.some(({ state, currentTime }) => state === "running" && currentTime > 0);
          }
          if (hold === "worklet demand") return startup.demands > 0;
          if (hold === "decoded frame") return startup.decoded > 0 && startup.presented === 0;
          return startup.visibility === "hidden" && startup.presented === startup.presentedAtHide;
        }, hold, { timeout: 15000, polling: 20 });
        releaseSource.resolve();
        await page.evaluate(() => globalThis.webCodecsStartup.release());
        await page.waitForFunction(() => globalThis.fixture.player.ended, undefined, { timeout: 15000, polling: 20 });
        const startup = await page.evaluate(() => globalThis.webCodecsStartup.inspect());
        assert.ok(startup.history.some(({ event }) => event === "playing"), JSON.stringify(startup));
        assert.ok(startup.presented > 1 && startup.lastTimestamp >= 1800000, JSON.stringify(startup));
        assert.deepEqual(failures, []);
      } catch (error) {
        const startup = await page.evaluate(() => globalThis.webCodecsStartup.inspect()).catch(() => null);
        context.diagnostic(JSON.stringify(startup));
        throw error;
      } finally {
        releaseSource.resolve();
        await close();
      }
    });
  }
}

for (const clip of stampedWebCodecsClips) {
test(`${browserName} plays a stamped ${clip.format} clip on the WebCodecs path through two seeks`, {
  skip: skipDesktop,
}, async (t) => {
  const { context, page, failures } = await openWebCodecs(clip.source, { evidence: true });
  try {
    const unsupported = await unsupportedWebCodecs(page, clip);
    if (unsupported.length) {
      const requiredOn = clip.video === "avc1.64000b" ? brandedChromiumBrowsers : chromiumBrowsers;
      assert.ok(!requiredOn.includes(browserName), `${browserName} must decode ${clip.format}: ${unsupported.join(", ")}`);
      t.skip(`${browserName} does not decode ${unsupported.join(", ")} through WebCodecs`);
      return;
    }
    await waitForPlayButton(page);
    const run = await page.evaluate(async (untilSource) => {
      const until = (0, eval)(untilSource);
      const { element, player } = globalThis.fixture;
      const seen = new Set();
      for (const name of ["seeked", "ended"]) {
        player.addEventListener(name, () => seen.add(name));
      }
      const open = [];
      const ticksAtStart = globalThis.animationFrames;
      const startedAt = performance.now();
      const phase = async (label, predicate) => {
        await until(predicate, label);
        open.push({ label, open: globalThis.openFrames() });
      };
      element.shadowRoot.querySelector("[data-control=play_pause]").click();
      await phase("playback", () => player.currentTime > 0.5);
      player.currentTime = 0.21;
      await phase("seek back", () => seen.has("seeked"));
      await phase("playback after the seek back", () => player.currentTime > 0.4);
      seen.delete("seeked");
      player.currentTime = 1.03;
      await phase("seek forward", () => seen.has("seeked"));
      await phase("end", () => seen.has("ended"));
      await new Promise((resolve) => setTimeout(resolve, 100));
      const lines = globalThis.recorder.lines();
      globalThis.recorder.stop();
      return {
        lines, open, openMaximum: globalThis.openFramesMaximum,
        tickRate: (globalThis.animationFrames - ticksAtStart) * 1000 / (performance.now() - startedAt),
      };
    }, untilInPage);
    assert.deepEqual(failures, []);
    assert.ok(run.openMaximum <= openFrameBound, JSON.stringify({ maximum: run.openMaximum, phases: run.open }));
    const output = await judgeEvidence(run.lines, {
      schema: 1,
      require: ["C0", "C3", "C4", "C5", "C12"],
      ends: true,
      video: {
        frame_rate: [25, 1],
        frames: 50,
        key_frame_interval: 25,
        streams: { 3: { first_pts_us: 0, rendition: 0 } },
      },
    });
    assert.match(output, /C3 passed/);
    const records = run.lines.slice(1).map((line) => JSON.parse(line));
    assert.deepEqual(records.filter(({ kind }) => kind === "seek").map(({ ticket }) => ticket), [2, 3]);
    const frames = records.filter(({ kind, stream }) => kind === "video_presented" && stream === 3);
    const detail = JSON.stringify({ tickRate: run.tickRate, frames: frames.map(({ ticket, frame }) => [ticket, frame]) });
    const unconstrainedDisplay = run.tickRate >= minimumTickRate;
    const frameFloor = unconstrainedDisplay ? 30 : Math.min(15, Math.floor(run.tickRate / 2));
    assert.ok(frames.length > frameFloor, detail);
    assert.ok(frames.at(-1).frame >= 45, detail);
    let skipped = 0;
    for (const [index, record] of frames.entries()) {
      const previous = frames[index - 1];
      if (previous !== undefined && previous.ticket === record.ticket) {
        assert.ok(record.frame > previous.frame, JSON.stringify([previous, record]));
        skipped += record.frame - previous.frame - 1;
      }
    }
    assert.ok(!unconstrainedDisplay || skipped <= maximumSkippedFrames, detail);
  } catch (error) {
    throw await annotateWithDiagnostics(page, error);
  } finally {
    await context.close();
  }
});
}

const liveSwitches = [
  { id: "cat.lux.theme.comet", after: 0.4, rows: { bottom: 1 } },
  { id: "cat.lux.theme.laser", after: 0.9, rows: { bottom: 1, edge: 1 } },
  { id: "cat.lux.theme.daylight", after: 1.4, rows: { bottom: 2 } },
];

test("switching themes during WebCodecs playback keeps every frame coming and leaves the pipeline alone", {
  skip: skipChromium,
}, async (t) => {
  const strict = process.env.LUX_THEME_SWITCH_STRICT === "1";
  const { context, page, failures } = await openWebCodecs("/stamped.mp4");
  try {
    await waitForPlayButton(page);
    await page.waitForFunction(() => globalThis.drawnFrames >= 1);
    await page.evaluate(async () => {
      const { createEvidenceRecorder } = await import("/web/evidence.mjs");
      const { element, player } = globalThis.fixture;
      const recorder = createEvidenceRecorder(player, { readStamp: () => null });
      globalThis.recorder = recorder;
      globalThis.recorded = null;
      globalThis.repaints = 0;
      globalThis.frameTap = (frame) => {
        if (frame.timestamp === globalThis.recorded) {
          globalThis.repaints += 1;
        } else {
          globalThis.recorded = frame.timestamp;
          recorder.recordDrawnFrame(frame);
        }
      };
      element.setAttribute("src", new URL("/stamped.mp4?switching", location.href).href);
    });
    await page.waitForFunction(() => globalThis.recorded === 0);
    await waitForPlayButton(page);
    const run = await page.evaluate(async (switches) => {
      const { element, player, errors } = globalThis.fixture;
      const until = (reached, label) => new Promise((resolve, reject) => {
        const startedAt = performance.now();
        const poll = () => {
          if (reached()) {
            resolve();
          } else if (performance.now() - startedAt > 20000) {
            reject(new Error(`timed out waiting for ${label}`));
          } else {
            requestAnimationFrame(poll);
          }
        };
        poll();
      });
      const drawnRows = () => JSON.stringify(Object.fromEntries([...element.shadowRoot.querySelectorAll(".region")]
        .map((region) => [region.dataset.region, region.querySelectorAll(":scope > .row").length])));
      const events = [];
      for (const type of ["emptied", "loadstart", "waiting", "stalled", "pause", "seeking", "ratechange", "error"]) {
        player.addEventListener(type, () => events.push(type));
      }
      const ui = player.ui;
      const ticksAtStart = globalThis.animationFrames;
      const startedAt = performance.now();
      element.shadowRoot.querySelector("[data-control=play_pause]").click();
      await until(() => !player.paused, "playback");
      events.length = 0;
      const switched = [];
      for (const { id, after, rows } of switches) {
        await until(() => player.currentTime >= after, `${after} seconds`);
        player.setSetting("ui.theme.id", id);
        await until(() => drawnRows() === JSON.stringify(rows), id);
        switched.push({ id, ended: player.ended });
      }
      const during = [...events];
      await until(() => player.ended, "the end");
      await new Promise((resolve) => setTimeout(resolve, 100));
      const lines = globalThis.recorder.lines();
      globalThis.recorder.stop();
      return {
        lines, during, switched, errors, repaints: globalThis.repaints, sameUi: player.ui === ui,
        dropped: Number(player.getStatistics().droppedFrames),
        tickRate: (globalThis.animationFrames - ticksAtStart) * 1000 / (performance.now() - startedAt),
      };
    }, liveSwitches);
    assert.deepEqual(failures, []);
    assert.deepEqual(run.errors, []);
    assert.deepEqual(run.during, []);
    assert.deepEqual(run.switched, liveSwitches.map(({ id }) => ({ id, ended: false })));
    assert.equal(run.sameUi, true);
    assert.ok(run.repaints <= liveSwitches.length, `${run.repaints} repaints of the frame on screen`);
    const output = await judgeEvidence(run.lines, {
      schema: 1,
      require: strict ? ["C0", "C1", "C2", "C12"] : ["C0", "C12"],
      ends: true,
      video: {
        frame_rate: [25, 1],
        frames: 50,
        key_frame_interval: 25,
        streams: { 3: { first_pts_us: 0, rendition: 0 } },
      },
    });
    t.diagnostic(output);
    const records = run.lines.slice(1).map((line) => JSON.parse(line));
    assert.deepEqual(records.filter(({ kind }) => kind === "seek"), []);
    const frames = records.filter(({ kind, stream }) => kind === "video_presented" && stream === 3)
      .map(({ frame }) => frame);
    const detail = JSON.stringify({ tickRate: run.tickRate, dropped: run.dropped, frames });
    assert.ok(frames.every((frame, index) => index === 0 || frame > frames[index - 1]), detail);
    assert.ok(frames.at(-1) >= 45, detail);
    const skipped = 50 - frames.length;
    if (strict) {
      assert.deepEqual({ skipped, dropped: run.dropped }, { skipped: 0, dropped: 0 }, detail);
    } else if (run.tickRate >= minimumTickRate) {
      assert.ok(skipped <= maximumSkippedFrames, detail);
    }
    t.diagnostic(`${frames.length} of 50 frames drawn, ${run.dropped} dropped, ${run.repaints} repainted, `
      + `${run.tickRate.toFixed(1)} Hz`);
  } catch (error) {
    throw await annotateWithDiagnostics(page, error);
  } finally {
    await context.close();
  }
});

test("a lost and restored WebGL context resumes drawing on the WebCodecs path without a reload", {
  skip: skipChromium,
}, async () => {
  const { context, page, failures } = await openWebCodecs("/stamped.mp4");
  try {
    await waitForPlayButton(page);
    const result = await page.evaluate(async (untilSource) => {
      const until = (0, eval)(untilSource);
      const { element, player } = globalThis.fixture;
      globalThis.marker = "no reload";
      const canvas = element.canvasElement;
      const gl = canvas.getContext("webgl2");
      const loss = gl.getExtension("WEBGL_lose_context");
      const events = [];
      canvas.addEventListener("webglcontextlost", () => events.push("lost"));
      canvas.addEventListener("webglcontextrestored", () => events.push("restored"));
      element.shadowRoot.querySelector("[data-control=play_pause]").click();
      await until(() => globalThis.drawnFrames >= 3 && player.currentTime > 0.1, "frames before the loss");
      loss.loseContext();
      await until(() => events.includes("lost"), "the loss event");
      const lostAt = player.currentTime;
      const drawnAtLoss = globalThis.drawnFrames;
      await new Promise((resolve) => setTimeout(resolve, 120));
      const drawnWhileLost = globalThis.drawnFrames;
      loss.restoreContext();
      await until(() => events.includes("restored"), "the restore event");
      const drawnAtRestore = globalThis.drawnFrames;
      await until(() => globalThis.drawnFrames >= drawnAtRestore + 5 || player.ended, "frames after the restore");
      return {
        events, lostAt, drawnAtLoss, drawnWhileLost, drawnAtRestore, drawnAfter: globalThis.drawnFrames,
        endedTime: player.currentTime, error: player.error?.message ?? null,
        marker: globalThis.marker, errors: globalThis.fixture.errors,
        openMaximum: globalThis.openFramesMaximum,
      };
    }, untilInPage);
    assert.deepEqual(result.events, ["lost", "restored"]);
    assert.equal(result.drawnWhileLost, result.drawnAtLoss, JSON.stringify(result));
    assert.ok(result.drawnAfter >= result.drawnAtRestore + 5, JSON.stringify(result));
    assert.ok(result.endedTime > result.lostAt, JSON.stringify(result));
    assert.ok(result.openMaximum <= openFrameBound, JSON.stringify(result));
    assert.deepEqual([result.error, result.errors, result.marker], [null, [], "no reload"]);
    assert.deepEqual(failures, []);
  } catch (error) {
    throw await annotateWithDiagnostics(page, error);
  } finally {
    await context.close();
  }
});

function tapSyncCapture() {
  const meterSource = `registerProcessor("lux-sync-meter", class extends AudioWorkletProcessor {
    constructor() {
      super();
      this.windows = [];
      this.port.onmessage = () => {
        this.port.postMessage({ windows: this.windows, flushed: true });
        this.windows = [];
      };
    }

    process(inputs) {
      const channel = inputs[0]?.[0];
      if (channel !== undefined && channel.length > 0) {
        let sum = 0;
        for (const sample of channel) {
          sum += sample * sample;
        }
        this.windows.push({ sample_position: currentFrame, level: Math.min(Math.sqrt(sum / channel.length), 1) });
        if (this.windows.length === 16) {
          this.port.postMessage({ windows: this.windows });
          this.windows = [];
        }
      }
      return true;
    }
  });`;
  const meterUrl = URL.createObjectURL(new Blob([meterSource], { type: "text/javascript" }));
  const capture = { active: false, frames: [], windows: [], demands: [], context: null, meter: null, flushed: false, error: null };
  globalThis.syncCapture = capture;
  const AudioWorkletNodeConstructor = globalThis.AudioWorkletNode;
  globalThis.AudioWorkletNode = class extends AudioWorkletNodeConstructor {
    constructor(context, ...rest) {
      super(context, ...rest);
      if (capture.context !== null) {
        return;
      }
      capture.context = context;
      this.port.addEventListener("message", ({ data }) => {
        if (capture.active && data?.type === "demand") {
          capture.demands.push({
            underrunFrames: data.underrunFrames,
            deliveryMs: Math.max(0, context.currentTime - data.contextTime) * 1000,
          });
        }
      });
      context.audioWorklet.addModule(meterUrl).then(() => {
        const meter = new AudioWorkletNodeConstructor(context, "lux-sync-meter", {
          numberOfInputs: 1,
          numberOfOutputs: 0,
        });
        meter.port.onmessage = ({ data }) => {
          capture.windows.push(...data.windows);
          if (data.flushed) capture.flushed = true;
        };
        this.connect(meter);
        capture.meter = meter;
      }, (error) => {
        capture.error = String(error);
      });
    }
  };
  const probe = new OffscreenCanvas(16, 9);
  const probeContext = probe.getContext("2d", { willReadFrequently: true });
  const texImage2D = WebGL2RenderingContext.prototype.texImage2D;
  WebGL2RenderingContext.prototype.texImage2D = function (...args) {
    const result = texImage2D.apply(this, args);
    const source = args.at(-1);
    if (capture.active && source instanceof VideoFrame) {
      const presentMs = performance.now();
      probeContext.drawImage(source, 0, 0, probe.width, probe.height);
      const { data } = probeContext.getImageData(0, 0, probe.width, probe.height);
      let sum = 0;
      for (let index = 0; index < data.length; index += 4) {
        sum += 0.2126 * data[index] + 0.7152 * data[index + 1] + 0.0722 * data[index + 2];
      }
      capture.frames.push({
        media_time_ms: source.timestamp / 1000,
        present_ms: presentMs,
        luma: Math.min(sum / (255 * probe.width * probe.height), 1),
      });
    }
    return result;
  };
}

const syncMarkers = 11;
const maximumClockSpreadMs = 5;
const audioSyncReports = new Map();

async function checkWebCodecsSync(t, mode) {
  const { context, page, failures } = await openEngine(webCodecsSettings, "/av-sync.webm", tapSyncCapture, { mode });
  try {
    await waitForPlayButton(page);
    const run = await page.evaluate(async () => {
      const until = (predicate, label, timeout = 20000) => new Promise((resolve, reject) => {
        const deadline = performance.now() + timeout;
        const check = () => {
          if (predicate()) {
            resolve();
          } else if (performance.now() >= deadline) {
            reject(new Error(`Timed out waiting for ${label}`));
          } else {
            requestAnimationFrame(check);
          }
        };
        check();
      });
      const { element, player } = globalThis.fixture;
      const capture = globalThis.syncCapture;
      const offsets = [];
      const clockSamples = [];
      let ticks = 0;
      let sampling = true;
      const startedAt = performance.now();
      const sample = () => {
        ticks += 1;
        if (capture.active && capture.context !== null) {
          const { contextTime, performanceTime } = capture.context.getOutputTimestamp();
          if (performanceTime > 0) {
            offsets.push(performanceTime - contextTime * 1000);
            const before = performance.now();
            const position = player.currentTime;
            const rendered = capture.context.currentTime;
            if (performance.now() - before < 1) {
              clockSamples.push([before, position, rendered, contextTime + (before - performanceTime) / 1000]);
            }
          }
        }
        if (sampling) {
          requestAnimationFrame(sample);
        }
      };
      requestAnimationFrame(sample);
      element.shadowRoot.querySelector("[data-control=play_pause]").click();
      await until(() => player.currentTime >= 0.5, "half a second of playback");
      const firstAudioFrame = Math.round(capture.context.currentTime * capture.context.sampleRate);
      capture.active = true;
      await until(() => player.currentTime >= 11.5 || player.ended, "the last marker", 30000);
      capture.active = false;
      sampling = false;
      const tickRate = ticks * 1000 / (performance.now() - startedAt);
      const endAudioFrame = Math.round(capture.context.currentTime * capture.context.sampleRate);
      if (capture.meter !== null) {
        capture.meter.port.postMessage("flush");
        await until(() => capture.flushed, "the last audio measurement batch");
      }
      offsets.sort((left, right) => left - right);
      const presented = capture.frames;
      const videoRate = presented.length > 1
        ? (presented.at(-1).media_time_ms - presented[0].media_time_ms) / (presented.at(-1).present_ms - presented[0].present_ms)
        : null;
      const rate = (index) => clockSamples.length > 1
        ? (clockSamples.at(-1)[index] - clockSamples[0][index]) * 1000 / (clockSamples.at(-1)[0] - clockSamples[0][0])
        : null;
      const ahead = clockSamples.map(([, position, , heard]) => (position - heard) * 1000);
      const enginePhase = clockSamples.map(([wallTime, position]) => position * 1000 - wallTime);
      const spread = (values) => values.length > 1 ? Math.max(...values) - Math.min(...values) : null;
      return {
        frames: capture.frames,
        windows: capture.windows.filter(({ sample_position: frame }) => frame >= firstAudioFrame && frame < endAudioFrame),
        series: clockSamples.map(([w], i) => [Math.round(w), Math.round(ahead[i])]).filter((_, i) => i % 30 === 0),
        clockSpread: spread(ahead),
        enginePhaseSpread: spread(enginePhase),
        clockRate: rate(1),
        contextRate: rate(2),
        underrunFrames: capture.demands.length > 1
          ? capture.demands.at(-1).underrunFrames - capture.demands[0].underrunFrames : null,
        maximumDemandDeliveryMs: capture.demands.length > 0
          ? Math.max(...capture.demands.map(({ deliveryMs }) => deliveryMs)) : null,
        videoRate,
        outputLatency: capture.context?.outputLatency ?? null,
        baseLatency: capture.context?.baseLatency ?? null,
        sampleRate: capture.context?.sampleRate ?? null,
        offset: offsets[Math.floor(offsets.length / 2)] ?? null,
        offsetSpread: offsets.length > 0 ? offsets.at(-1) - offsets[0] : null,
        tickRate,
        error: capture.error ?? player.error?.message ?? null,
      };
    });
    const onsets = (values, bright) => values.filter((value, index) => bright(value) && (index === 0 || !bright(values[index - 1])));
    const windows = [];
    for (const window of run.windows) {
      if (windows.length === 0 || window.sample_position !== windows.at(-1).sample_position) {
        windows.push(window);
      }
    }
    const audioOnsets = onsets(windows, (window) => window.level > 0.25).map((window) => window.sample_position * 1000 / run.sampleRate);
    const videoOnsets = onsets(run.frames, (frame) => frame.luma > 0.8).map((frame) => frame.present_ms);
    const spacing = (times) => times.slice(1).map((time, index) => Math.round(time - times[index]));
    const reversed = run.windows.flatMap((window, index) => index > 0 && window.sample_position <= run.windows[index - 1].sample_position
      ? [[index, run.windows[index - 1].sample_position, window.sample_position]] : []);
    const summary = JSON.stringify({
      series: run.series, clockSpread: run.clockSpread, clockRate: run.clockRate, contextRate: run.contextRate,
      audioSpacing: spacing(audioOnsets), videoSpacing: spacing(videoOnsets),
      reversedWindows: reversed.length, firstReversed: reversed.slice(0, 4),
      frames: run.frames.length, windows: run.windows.length, sampleRate: run.sampleRate,
      offset: run.offset, offsetSpread: run.offsetSpread, tickRate: run.tickRate, error: run.error,
      videoRate: run.videoRate, outputLatency: run.outputLatency, baseLatency: run.baseLatency,
      enginePhaseSpread: run.enginePhaseSpread,
      underrunFrames: run.underrunFrames, maximumDemandDeliveryMs: run.maximumDemandDeliveryMs,
    });
    assert.equal(run.error, null, summary);
    assert.deepEqual(failures, []);
    assert.ok(run.frames.length > 0 && run.windows.length > 0 && run.offset !== null, summary);
    if (run.tickRate < minimumTickRate) {
      assert.equal(audioWasmParity, false, `Audio parity needs at least ${minimumTickRate} Hz. ${summary}`);
      t.diagnostic(summary);
      t.skip(`analyser not enforced: the display refreshes at ${run.tickRate.toFixed(1)} Hz, below ${minimumTickRate} Hz, `
        + "where late flash frames are dropped by design");
      return;
    }
    const directory = await mkdtemp(join(tmpdir(), "lux-webcodecs-av-sync-"));
    try {
      const capture = join(directory, "capture.json");
      const output = process.env.LUX_AV_SYNC_REPORT;
      const report = (!audioWasmParity && output) || join(directory, "report.json");
      await writeFile(capture, JSON.stringify({
        schema: 1,
        metadata: {
          route: "headless Chromium AudioContext output",
          display: "WebGL upload of each VideoFrame on the WebCodecs path",
          startup_capture_ms: run.frames[0].present_ms,
          animation_frame_rate: run.tickRate,
          output_timestamp_spread_ms: run.offsetSpread,
        },
        calibration: { offset_ms: 0, uncertainty_ms: 128 * 1000 / run.sampleRate },
        frames: run.frames,
        audio: {
          sample_rate_hz: run.sampleRate,
          first_sample_position: 0,
          first_sample_capture_ms: run.offset,
          windows,
        },
      }));
      const analysed = spawnSync("python3", [
        join(repositoryRoot, "tools/av_sync/av_sync.py"), "analyse", capture, "--json", report,
        "--enforce", "--require-steady-state", "--expected-markers", String(syncMarkers),
      ], { encoding: "utf8" });
      assert.ifError(analysed.error);
      t.diagnostic(`${summary} ${analysed.stdout.trim()}`);
      assert.equal(analysed.status, 0, `${summary}\n${analysed.stdout}${analysed.stderr}`);
      assert.ok(run.clockSpread !== null && run.clockSpread <= maximumClockSpreadMs, summary);
      if (audioWasmParity && output) {
        audioSyncReports.set(mode.name, JSON.parse(await readFile(report, "utf8")));
        if (audioSyncReports.size === audioWasmModes.length) {
          await writeFile(output, JSON.stringify({ modes: Object.fromEntries(audioSyncReports) }));
        }
      }
    } finally {
      await rm(directory, { recursive: true, force: true });
    }
  } catch (error) {
    throw await annotateWithDiagnostics(page, error);
  } finally {
    await context.close();
  }
}

for (const mode of audioWasmModes) {
  test(`a flash and beep clip on the WebCodecs path passes the A/V sync analyser within the D-02 bounds${audioModeSuffix(mode)}`, {
    skip: skipChromium,
  }, (t) => checkWebCodecsSync(t, mode));
}

test(`${browserName} fades the buttons out together with the controls`, { skip: skipDesktop }, async () => {
  const { page, failures, close } = await openEngine({ "ui.theme.id": "cat.lux.theme.dawn" }, "/hls/master.m3u8", undefined, {
    contextOptions: { reducedMotion: "no-preference" },
  });
  try {
    await ready(page);
    const box = await page.locator("lux-player").boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + 20);
    await fixture(page, async ({ element, player }) => {
      element.videoElement.muted = true;
      element.videoElement.loop = true;
      await player.play();
    });
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.controls === "visible");
    const leaving = fixture(page, ({ element }) => new Promise((done) => {
      const root = element.shadowRoot.querySelector(".root");
      const row = element.shadowRoot.querySelector('.region[data-region="bottom"]');
      const shown = () => [...row.querySelectorAll("button, .time")].filter((node) => node.getClientRects().length > 0).length;
      const before = shown();
      const frames = [];
      const look = () => {
        if (root.dataset.controls === "hidden" && getComputedStyle(row).visibility === "visible") {
          frames.push({ shown: shown(), opacity: Number(getComputedStyle(row).opacity) });
        } else if (frames.length > 0) {
          done({ before, frames });
          return;
        }
        requestAnimationFrame(look);
      };
      look();
    }));
    await page.mouse.move(box.x + box.width + 40, box.y + 20);
    const { before, frames } = await leaving;
    assert.ok(before > 2, `${before} controls before leaving`);
    assert.ok(frames.every(({ shown }) => shown === before), JSON.stringify({ before, frames }));
    assert.ok(frames.some(({ opacity }) => opacity > 0 && opacity < 1), JSON.stringify(frames));
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} shows the destination frame after a paused backward seek to unbuffered DASH media`, {
  skip: skipDesktop,
}, async (context) => {
  const { page, failures, close } = await openEngine({}, "/seek-stamped/manifest.mpd");
  try {
    if (!(await mediaSourceSupports(page, { mseType: 'video/mp4; codecs="avc1.64000c"' }))) {
      context.skip("MediaSource does not support H.264");
      return;
    }
    await page.waitForFunction(() => {
      const { element, player } = globalThis.fixture;
      const video = element.videoElement;
      return player.duration === 12 && video.readyState >= 2 && !video.seeking;
    });
    const seeks = [[3.62, 90], [2.1, 52], [5.98, 149], [9.5, 237], [7.3, 182]];
    const shown = await fixture(page, async ({ element, player }, targets) => {
      const { createCanvasStampReader } = await import("/web/evidence.mjs");
      const read = createCanvasStampReader();
      const video = element.videoElement;
      const readFrame = () => {
        const stamp = read(video);
        return stamp === null ? null : stamp & 0xffffff;
      };
      const results = [];
      let events = [];
      for (const name of ["seeking", "seeked"]) {
        video.addEventListener(name, () => events.push(name));
      }
      for (const [target] of targets) {
        events = [];
        const frames = [];
        const previous = readFrame();
        const buffered = Array.from({ length: video.buffered.length }, (_, index) =>
          video.buffered.start(index) <= target && target < video.buffered.end(index)).includes(true);
        player.currentTime = target;
        const deadline = performance.now() + 1800;
        do {
          await new Promise(requestAnimationFrame);
          const frame = readFrame();
          if (frame !== null && frame !== frames.at(-1) && (frames.length > 0 || frame !== previous)) {
            frames.push(frame);
          }
        } while (performance.now() < deadline);
        const { buffered: ranges } = video;
        const bufferedEnd = ranges.length ? ranges.end(ranges.length - 1) : 0;
        results.push({ frames, events, buffered, bufferedEnd, time: video.currentTime, paused: video.paused });
      }
      return results;
    }, seeks);
    assert.equal(shown.at(-1).buffered, false);
    assert.ok(shown.at(-1).bufferedEnd > 8, JSON.stringify(shown));
    for (const [index, [target, frame]] of seeks.entries()) {
      const { events, frames, time, paused } = shown[index];
      assert.deepEqual(events, ["seeking", "seeked"], JSON.stringify(shown));
      assert.equal(frames.at(-1), frame, JSON.stringify(shown));
      if (index === seeks.length - 1) assert.deepEqual(frames, [frame], JSON.stringify(shown));
      assert.ok(Math.abs(time - target) < 0.001, JSON.stringify(shown));
      assert.equal(paused, true);
    }
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});

test(`${browserName} shows the destination frame after dragging back to unbuffered DASH media`, {
  skip: skipDesktop,
}, async (context) => {
  const { page, failures, close } = await openEngine({}, "/seek-stamped/manifest.mpd");
  try {
    if (!(await mediaSourceSupports(page, { mseType: 'video/mp4; codecs="avc1.64000c"' }))) {
      context.skip("MediaSource does not support H.264");
      return;
    }
    await page.waitForFunction(() => globalThis.fixture.player.duration === 12);
    await fixture(page, ({ player }) => player.pause());
    await page.waitForFunction(() => globalThis.fixture.player.paused);
    for (const target of [3.62, 2.1, 5.98, 9.5]) {
      await fixture(page, ({ player }, time) => { player.currentTime = time; }, target);
      await page.waitForFunction((time) => {
        const { element, player } = globalThis.fixture;
        const video = element.videoElement;
        if (player.seeking || video.seeking || Math.abs(player.currentTime - time) >= 0.02) return false;
        const segmentEnd = (Math.floor(time / 2) + 1) * 2;
        const ranges = video.buffered;
        for (let index = 0; index < ranges.length; index += 1) {
          const end = ranges.end(index);
          if (ranges.start(index) <= time && time < end && end >= segmentEnd - 0.04) return true;
        }
        return false;
      }, target);
    }
    await page.waitForFunction(() => {
      const { element } = globalThis.fixture;
      const ranges = element.videoElement.buffered;
      for (let index = 0; index < ranges.length; index += 1) {
        if (ranges.start(index) <= 7.3 && ranges.end(index) >= 7.3) {
          return false;
        }
      }
      return true;
    });

    const track = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    assert.ok(track);
    const y = track.y + track.height / 2;
    await page.mouse.move(track.x + (track.width * 9.5) / 12, y);
    await page.mouse.down();
    await page.mouse.move(track.x + (track.width * 7.3) / 12, y, { steps: 8 });
    await page.mouse.up();
    await page.waitForFunction(() => {
      const { player } = globalThis.fixture;
      return !player.seeking && Math.abs(player.currentTime - 7.3) < 0.05;
    });

    const shown = await fixture(page, async ({ element, player }) => {
      const { createCanvasStampReader } = await import("/web/evidence.mjs");
      const read = createCanvasStampReader();
      const video = element.videoElement;
      const deadline = performance.now() + 10000;
      let held = null;
      let stamp = null;
      while (performance.now() < deadline) {
        await new Promise(requestAnimationFrame);
        const picture = read(video);
        const current = picture === null ? null : picture & 0xffffff;
        if (video.seeking || Math.abs(player.currentTime - 7.3) >= 0.05 || current !== 182) {
          held = null;
        } else {
          held ??= performance.now();
        }
        if (held !== null && performance.now() - held >= 1000) {
          stamp = current;
          break;
        }
      }
      return { stamp, time: player.currentTime, paused: player.paused };
    });
    assert.equal(shown.stamp, 182);
    assert.ok(Math.abs(shown.time - 7.3) < 0.05);
    assert.equal(shown.paused, true);
    assert.deepEqual(failures, []);
  } finally {
    await close();
  }
});
