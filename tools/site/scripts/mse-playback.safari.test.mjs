import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { createServer as createNetServer } from "node:net";
import { basename, extname, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath } from "node:url";

import { checkSafariPreroll, checkSafariScheduledBreaks, safariAdMedia } from "./ad-matrix-safari.mjs";
import { evidence, trustedText, writeJsonEvidence, writePngEvidence } from "./browser-evidence.mjs";
import {
  assertMsePlayback, assertOutputLog, assertUprightMseFrame, describeMsePlayback, h264Clips, hlsFmp4Source, loadFixture,
  mediaSourceSupports, observeMsePlayback, progressiveSource, readPlaybackProfile, rotationCorners, traceMsePlayback,
} from "./mse-conformance.mjs";
import {
  assertStampedPlayback, assertStampedRefusal, observeStampedPlayback, probeStampedPlayback, readStampedPlayback,
  stampedClips, stampedPlaybackFinished,
} from "./stamped-playback.mjs";
import { observeWebCodecsStartup, probeWebCodecs, stampedWebCodecsClips } from "./stamped-webcodecs.mjs";
import { ReplaceableSession, WebDriverPage, WebDriverSession, launchWebDriver, pageErrorScript } from "./webdriver.mjs";

const repositoryRoot = resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const bindingsDirectory = resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web");
const traceOutput = process.env.LUX_MSE_TRACE_DIR;
const resultOutput = process.env.LUX_MSE_RESULT_DIR;
const pageSourceLimit = 64 * 1024;
const failureDrill = process.env.LUX_MSE_FAILURE_DRILL === "1";
const external = process.env.LUX_SAFARIDRIVER_URL;
const releaseBrowser = process.env.LUX_RELEASE_BROWSER;
const releaseBrowsers = new Map([
  ["chrome-previous", "chrome"],
  ["firefox-previous", "firefox"],
  ["firefox-esr", "firefox"],
]);
const firefoxRelease = releaseBrowsers.get(releaseBrowser) === "firefox";
const skip = releaseBrowser === undefined && process.env.LUX_TEST_SAFARI !== "1" && "needs Safari automation; set LUX_TEST_SAFARI=1";
const simulator = process.env.LUX_SAFARI_SIMULATOR;
const simulatorUdid = process.env.LUX_SAFARI_SIMULATOR_UDID;
const simulatorBrowsers = new Map([
  ["iPhone", "safari-iphone-simulator"],
  ["iPad", "safari-ipad-simulator"],
]);
const safariBrowser = simulator === undefined ? "safari" : simulatorBrowsers.get(simulator);
const browser = releaseBrowser ?? safariBrowser;
const platform = simulator ? "ios-simulator" : process.platform;
const playButton = ["lux-player", "[data-control=play_pause]"];
const fullscreenButton = ["lux-player", "[data-control=fullscreen]"];
const fullscreenCaption = "Fullscreen caption";
const fullscreenModes = ["inline", "element", "native-video", "pseudo"];
const startAttempts = 3;
const levelsSource = "/levels/manifest.mpd";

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
  [".webm", "video/webm"],
  [".mkv", "video/x-matroska"],
  [".aac", "audio/aac"],
  [".mp3", "audio/mpeg"],
  [".ac3", "audio/ac3"],
  [".eac3", "audio/eac3"],
]);
const routes = [
  ["/rotation/", resolve(repositoryRoot, "test/fixtures/web/rotation")],
  ["/web/", resolve(repositoryRoot, "web")],
  ["/engine/single/", bindingsDirectory],
  ["/mse/", resolve(repositoryRoot, "test/fixtures/web/mse_conformance")],
  ["/progressive/", resolve(repositoryRoot, "test/fixtures/web/progressive")],
  ["/stamped.mp4", resolve(repositoryRoot, "test/fixtures/web/stamped/stamped_av1.mp4")],
  ["/levels/", resolve(repositoryRoot, "test/fixtures/web/dash_levels")],
  [progressiveSource, resolve(repositoryRoot, "test/umbra/demux/fixtures/progressive_faststart.mp4")],
  ["/tokens.css", resolve(repositoryRoot, "antumbra/generated/design-tokens.css")],
  [safariAdMedia.ad, resolve(repositoryRoot, "test/umbra/demux/fixtures/abr_high_320x180.mp4")],
  [safariAdMedia.shortAd, resolve(repositoryRoot, "test/umbra/demux/fixtures/progressive_faststart.mp4")],
  [safariAdMedia.longContent, resolve(repositoryRoot, "test/fixtures/web/ad_content/h264_aac_20s.mp4")],
];
const initScripts = [observeMsePlayback, pageErrorScript];
const pageHtml = `<!doctype html><html lang="en"><head><meta name="viewport" content="width=device-width, initial-scale=1"><title>engine</title><link rel="stylesheet" href="/tokens.css"><script>${
  initScripts.map((script) => `(${script.toString()})();`).join("\n")
}
globalThis.luxImportFixtureModule = (url) => import(url);
globalThis.luxProbeWebCodecs = ${probeWebCodecs};
</script></head><body><lux-player controls></lux-player></body></html>`;

const results = new Map();
const levelRequests = [];
const stampedResults = new Map();
const mseResultClips = h264Clips.filter(({ reported = true }) => reported);
const reportedStampedClips = releaseBrowser ? stampedWebCodecsClips : stampedClips;
const playbackProfileSchema = evidence.record({
  source: evidence.constant(hlsFmp4Source),
  firstFrameMs: evidence.number,
  initialWasmHeapBytes: evidence.number,
  peakWasmHeapBytes: evidence.number,
});
const resultFields = {
  schema: evidence.constant(1),
  browser: evidence.oneOf(["safari", ...simulatorBrowsers.values(), ...releaseBrowsers.keys()]),
  version: evidence.version,
  platform: evidence.oneOf(["darwin", "linux", "win32", "ios-simulator"]),
  commit: evidence.hexadecimal,
  runId: evidence.digits,
  runAttempt: evidence.digits,
  fixtures: evidence.list(evidence.record({
    source: evidence.oneOf([...mseResultClips, ...reportedStampedClips].map(({ source }) => source)),
    format: evidence.oneOf([...mseResultClips, ...reportedStampedClips].map(({ format }) => format)),
    status: evidence.oneOf(["passed", "failed", "unsupported", "not-run"]),
    outputPath: evidence.oneOf(["mse", "webcodecs"]),
    unsupportedCodecs: evidence.list(evidence.oneOf(reportedStampedClips.flatMap(({ video, audio }) => [video, audio].filter(Boolean)))),
  })),
};
const failureSchema = evidence.record({
  source: evidence.oneOf([...h264Clips, ...reportedStampedClips].map(({ source }) => source).concat(levelsSource)),
  errorCount: evidence.number,
  playerErrorReported: evidence.boolean,
  videoErrorReported: evidence.boolean,
  readyState: evidence.number,
  eventCount: evidence.number,
  pageSourceLength: evidence.number,
  outputPath: evidence.oneOf(["mse", "webcodecs"]),
  currentTime: evidence.number,
  videoHeight: evidence.number,
});
const webCodecsStartupSchema = evidence.record({
  decoded: evidence.number,
  presented: evidence.number,
  lastTimestamp: evidence.number,
  demands: evidence.number,
  animationFrames: evidence.number,
  visibility: evidence.oneOf(["visible", "hidden"]),
  playerTime: evidence.number,
  paused: evidence.boolean,
  ended: evidence.boolean,
  audio: evidence.list(evidence.record({
    state: evidence.oneOf(["suspended", "running", "interrupted", "closed"]),
    currentTime: evidence.number,
  })),
  history: evidence.list(evidence.record({
    event: evidence.oneOf([
      "click", "visibility", "audio created", "audio state", "audio resume", "audio resumed", "audio rejected",
      "first demand", "first decoded", "first presented", "loadedmetadata", "play", "waiting", "playing",
      "pause", "ended", "error",
    ]),
    value: evidence.oneOf([
      "play button", "seek bar", "other", "visible", "hidden", "suspended", "running", "interrupted", "closed",
    ]),
    at: evidence.number,
    audioTime: evidence.number,
  })),
});
let server;
let origin;
let browserVersion;
let playbackProfile;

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
  const driverProgram = releaseBrowser ? process.env.LUX_RELEASE_DRIVER : "safaridriver";
  const args = releaseBrowser === "chrome-previous" ? [`--port=${port}`, "--enable-chrome-logs"]
    : [releaseBrowser ? "--port" : "-p", String(port)];
  return {
    driver: spawn(driverProgram, args, { detached: firefoxRelease, stdio: ["ignore", "inherit", "inherit"] }),
    endpoint: `http://127.0.0.1:${port}`,
  };
}

function reportRetry(step) {
  return (attempt, error) => console.log(`${browser} ${step} attempt ${attempt} of ${startAttempts} failed: ${error.message}`);
}

function stopFirefoxDriver(driver) {
  try {
    process.kill(-driver.pid, "SIGKILL");
  } catch (error) {
    if (error.code !== "ESRCH") {
      throw error;
    }
  }
}

async function openSession() {
  let driver;
  let endpoint = releaseBrowser ? undefined : external;
  if (!endpoint) {
    ({ driver, endpoint } = await launchWebDriver(startDriver, { attempts: startAttempts, onRetry: reportRetry("driver start") }));
  }
  let session;
  try {
    const binary = process.env.LUX_RELEASE_BINARY;
    const browserName = releaseBrowser ? releaseBrowsers.get(releaseBrowser) : "safari";
    const expected = process.env.LUX_RELEASE_VERSION;
    session = await WebDriverSession.create(endpoint, {
      browserName,
      ...(browserName === "chrome" && {
        "goog:chromeOptions": { binary, args: ["--headless", "--disable-background-networking"] },
      }),
      ...(browserName === "firefox" && {
        "moz:firefoxOptions": { binary, args: ["-headless"] },
      }),
      timeouts: { script: 60000 },
      ...(simulator && { platformName: "iOS", "safari:useSimulator": true, "safari:deviceType": simulator }),
      ...(simulatorUdid && { "safari:deviceUDID": simulatorUdid }),
    }, {
      attempts: startAttempts,
      onRetry: reportRetry("session"),
      commandTimeout: firefoxRelease ? 25000 : undefined,
    });
    if (releaseBrowser) {
      assert.equal(session.browserVersion?.replace(/esr$/, ""), expected.replace(/esr$/, ""));
    }
    if (!simulator) {
      await session.setWindowRect({ x: 0, y: 0, width: 900, height: 700 });
    }
  } catch (error) {
    await session?.end({ signal: AbortSignal.timeout(10000) }).catch(() => {});
    if (firefoxRelease && driver) {
      stopFirefoxDriver(driver);
    } else {
      driver?.kill();
    }
    throw error;
  }
  browserVersion = session.browserVersion;
  console.log(`${browser} ${browserVersion}`);
  return { session, driver, stopDriver: firefoxRelease ? () => stopFirefoxDriver(driver) : undefined };
}

function warnSessionLost(attempt, error) {
  const reason = trustedText(String(error.message).replace(/\s+/g, " "), 256);
  console.log(`::warning::${browser} lost its WebDriver session; repeating the clip in a new one: ${reason}`);
}

const browserSession = new ReplaceableSession(openSession, { onLost: warnSessionLost });

async function runBrowserFixture(task) {
  try {
    return await browserSession.run(task);
  } finally {
    if (firefoxRelease) {
      await browserSession.close();
    }
  }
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
  if (/^\/beacon\/(?:preroll|midroll|postroll)\//.test(path)) {
    response.writeHead(204).end();
    return;
  }
  if (path === "/landing") {
    response.writeHead(200, { "content-type": "text/html" }).end("<!doctype html><title>Ad landing</title>");
    return;
  }
  if (path.startsWith("/levels/")) {
    const entry = [Math.round(performance.now()), basename(path), null];
    levelRequests.push(entry);
    response.once("close", () => {
      entry[2] = response.writableFinished ? response.statusCode : "aborted";
    });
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
  if (releaseBrowser) {
    assert.ok(releaseBrowsers.has(releaseBrowser), "Unknown release browser");
    assert.ok(process.env.LUX_RELEASE_DRIVER && process.env.LUX_RELEASE_BINARY && process.env.LUX_RELEASE_VERSION,
      "Set the release driver, binary and expected version");
    assert.ok(!simulator, "Release browser runs cannot use a Safari simulator");
  }
  assert.ok(browser, "LUX_SAFARI_SIMULATOR must be iPhone or iPad");
  assert.ok(simulator || !simulatorUdid, "LUX_SAFARI_SIMULATOR_UDID requires LUX_SAFARI_SIMULATOR");
  assert.ok(!failureDrill || traceOutput, "The MSE failure drill requires a trace directory");
  server = createServer(serve);
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  await browserSession.start();
});

after(async () => {
  try {
    await browserSession.close();
  } finally {
    if (server?.listening) {
      await new Promise((resolveClose) => {
        server.close(resolveClose);
        server.closeAllConnections();
      });
    }
  }
  if (skip || !browser) {
    return;
  }
  const result = {
    schema: 1,
    browser,
    version: browserVersion,
    platform,
    commit: process.env.GITHUB_SHA ?? null,
    runId: process.env.GITHUB_RUN_ID ?? null,
    runAttempt: process.env.GITHUB_RUN_ATTEMPT ?? null,
    fixtures: [
      ...mseResultClips.map(({ source, format }) => ({ source, format, status: results.get(source) ?? "not-run" })),
      ...reportedStampedClips.map(({ source, format }) => ({
        source, format, ...(stampedResults.get(source) ?? { status: "not-run", unsupportedCodecs: [] }),
      })),
    ],
    ...(playbackProfile && { playbackProfile }),
  };
  if (resultOutput) {
    const schema = evidence.record({
      ...resultFields,
      ...(playbackProfile && { playbackProfile: playbackProfileSchema }),
    });
    await writeJsonEvidence(resultOutput, browser, result, schema);
  }
});

async function keepFailureEvidence(page, source) {
  if (!traceOutput) {
    return;
  }
  const stem = `${browser}-${basename(source)}`;
  await writePngEvidence(traceOutput, stem, await page.session.screenshot());
  const pageSource = String(await page.session.source());
  const errors = await page.pageErrors().catch((error) => [String(error)]);
  const state = await page.evaluate(() => {
    const fixture = globalThis.fixture;
    const video = fixture?.element?.videoElement;
    const startup = globalThis.webCodecsStartup?.inspect();
    return {
      playerError: fixture?.player?.error?.message ?? null,
      videoError: video?.error?.message ?? null,
      readyState: video?.readyState ?? null,
      currentTime: video?.currentTime ?? null,
      videoHeight: video?.videoHeight ?? null,
      events: fixture?.playbackEvents ?? null,
      outputPath: fixture?.player?.committedOutput ?? null,
      ...(startup && {
        webCodecsStartup: {
          ...startup,
          playerTime: fixture?.player?.currentTime,
          paused: fixture?.player?.paused,
          ended: fixture?.player?.ended,
        },
      }),
    };
  }).catch((error) => String(error));
  const observed = typeof state === "object" && state !== null ? state : {};
  console.log(`${browser} failure details for ${trustedText(basename(source), 128)}`);
  console.log(trustedText(JSON.stringify({ errors, state }) ?? "", pageSourceLimit));
  console.log(trustedText(pageSource, pageSourceLimit));
  const webCodecsStartup = observed.webCodecsStartup;
  const schema = webCodecsStartup
    ? evidence.record({ ...failureSchema.fields, webCodecsStartup: webCodecsStartupSchema })
    : failureSchema;
  await writeJsonEvidence(traceOutput, stem, {
    source,
    errorCount: Array.isArray(errors) ? errors.length : null,
    playerErrorReported: typeof observed.playerError === "string",
    videoErrorReported: typeof observed.videoError === "string",
    readyState: observed.readyState,
    eventCount: Array.isArray(observed.events) ? observed.events.length : null,
    pageSourceLength: pageSource.length,
    outputPath: observed.outputPath,
    currentTime: observed.currentTime,
    videoHeight: observed.videoHeight,
    webCodecsStartup,
  }, schema);
}

for (const [title, stem, check] of [
  ["skips an IMA pre-roll after detecting a covering overlay", "preroll", checkSafariPreroll],
  ["resumes content after an IMA mid-roll and finishes after a post-roll", "scheduled-breaks", checkSafariScheduledBreaks],
]) {
  test(`desktop Safari ${title}`, {
    skip: skip || Boolean(simulator || releaseBrowser || failureDrill),
  }, async () => {
    await browserSession.run(async (session) => {
      try {
        await check(new WebDriverPage(session), origin);
      } catch (error) {
        if (traceOutput) {
          await session.screenshot().then((png) => writePngEvidence(traceOutput, `safari-ima-${stem}`, png)).catch(console.error);
        }
        throw error;
      }
    });
  });
}

for (const [angle, expected] of rotationCorners) {
  test(`${browser} paints the four corners of a clockwise ${angle} degree MSE clip upright`, { skip: skip || Boolean(releaseBrowser) }, async () => {
    await browserSession.run(async (session) => {
      const page = new WebDriverPage(session);
      await page.goto(`${origin}/`);
      await loadFixture(page, { "ui.size.mode": "fixed" }, `/rotation/clockwise-${angle}-avc.mp4`, 640, "single");
      await page.waitForFunction(() => {
        const button = globalThis.fixture.element.shadowRoot.querySelector("[data-control=play_pause]");
        return button && !button.hidden && !button.disabled;
      });
      if (simulator) await page.pressEnter(playButton);
      else await page.clickCentre(playButton);
      await page.waitForFunction(() => globalThis.fixture.element.videoElement.currentTime > 0.1);
      const region = await page.evaluate(() => {
        const capture = document.createElement("div");
        Object.assign(capture.style, { position: "absolute", inset: "0", pointerEvents: "none" });
        globalThis.fixture.element.videoElement.parentElement.append(capture);
        return capture;
      });
      const id = encodeURIComponent(region["element-6066-11e4-a52e-4f735466cecf"]);
      await assertUprightMseFrame(page, angle, expected, async () =>
        Buffer.from(await session.command("GET", `/element/${id}/screenshot`), "base64"));
      assert.deepEqual(await page.pageErrors(), []);
    });
  });
}

for (const clip of releaseBrowser ? mseResultClips : h264Clips) {
  test(`${browser} plays ${clip.format} through MSE from a trusted click`, { skip }, async (context) => {
    results.set(clip.source, "failed");
    await runBrowserFixture(async (session) => {
      const page = new WebDriverPage(session);
      try {
        await page.goto(`${origin}/`);
        if (!(await mediaSourceSupports(page, clip))) {
          const message = `MediaSource does not support ${clip.mseType}`;
          assert.equal(releaseBrowser, undefined, `${browser} ${browserVersion}: ${message}`);
          results.set(clip.source, "unsupported");
          context.skip(message);
          return;
        }
        const measurePlayback = Boolean(simulator) && clip.source === hlsFmp4Source;
        const wasm = await loadFixture(page, {}, clip.source, 640, "single", { measurePlayback });
        assert.deepEqual(wasm, { isolated: false, selectedThreaded: false, sharedHeap: false });
        await assertMsePlayback(page, clip, context, {
          checkPolicy: true,
          click: () => simulator ? page.pressEnter(playButton) : page.clickCentre(playButton),
        });
        assert.deepEqual(await page.pageErrors(), []);
        results.set(clip.source, "passed");
        if (measurePlayback) {
          playbackProfile = await readPlaybackProfile(page, clip.source);
          context.diagnostic(JSON.stringify(playbackProfile));
        }
      } catch (error) {
        await keepFailureEvidence(page, clip.source).catch((evidenceError) => console.error(evidenceError));
        throw error;
      }
    });
  });
}

if (releaseBrowser) {
  for (const clip of stampedWebCodecsClips) {
    test(`${browser} plays stamped ${clip.format} through WebCodecs`, async (context) => {
      const result = { status: "failed", unsupportedCodecs: [] };
      stampedResults.set(clip.source, result);
      await runBrowserFixture(async (session) => {
        const page = new WebDriverPage(session);
        try {
          await page.goto(`${origin}/`);
          const unsupportedCodecs = await page.evaluate((clip) => globalThis.luxProbeWebCodecs(clip), clip);
          if (unsupportedCodecs.length) {
            Object.assign(result, { status: "unsupported", unsupportedCodecs });
            context.skip(`${browser} ${browserVersion} cannot decode ${unsupportedCodecs.join(", ")} through WebCodecs`);
            return;
          }
          await page.evaluate(observeWebCodecsStartup);
          await loadFixture(page, { "engine.output_path": "webcodecs" }, clip.source, 640, "single");
          await page.waitForFunction(() => {
            const { element, player } = globalThis.fixture;
            const play = element.shadowRoot.querySelector("[data-control=play_pause]");
            if (player.error) throw new Error(player.error.message);
            const rect = play?.getBoundingClientRect();
            return player.duration > 0 && rect?.width > 0 && rect.height > 0 && !play.disabled;
          });
          await page.clickElement(playButton);
          assert.ok(await page.evaluate(() => globalThis.webCodecsStartup.inspect().history.some(
            ({ event, value }) => event === "click" && value === "play button",
          )), "Play must receive the trusted click");
          const ended = await page.waitForFunction(() => {
            const { player, errors } = globalThis.fixture;
            if (player.error || errors.length) throw new Error(player.error?.message ?? errors.join(", "));
            if (!player.ended) return false;
            const { presented, lastTimestamp } = globalThis.webCodecsStartup.inspect();
            return { frameCount: presented, lastTimestamp };
          }, undefined, { timeout: 15000 });
          assert.ok(ended.frameCount > 1 && ended.lastTimestamp >= 1800000, JSON.stringify(ended));
          await assertOutputLog(page, context, "webcodecs", "preferred");
          assert.deepEqual(await page.pageErrors(), []);
          result.status = "passed";
        } catch (error) {
          await keepFailureEvidence(page, clip.source).catch((evidenceError) => console.error(evidenceError));
          throw error;
        }
      });
    });
  }
}

for (const clip of stampedClips) {
  test(`safari plays stamped ${clip.format} to the end with automatic output`, { skip: skip || Boolean(releaseBrowser) }, async (context) => {
    const result = { status: "failed", outputPath: null, unsupportedCodecs: [] };
    stampedResults.set(clip.source, result);
    await browserSession.run(async (session) => {
      const page = new WebDriverPage(session);
      try {
        await page.goto(`${origin}/`);
        const support = await page.evaluate(probeStampedPlayback, clip);
        const mustRefuse = support.decodingDenied;
        if (mustRefuse) {
          context.diagnostic(`${browser} ${browserVersion} ${clip.format}: decodingInfo denies ${clip.video}, ` +
            "requiring LUX-4001 instead of playback");
        } else if (support.supportedPaths.length === 0) {
          assert.ok(support.unsupportedCodecs.length > 0, JSON.stringify(support));
          Object.assign(result, { status: "unsupported", unsupportedCodecs: support.unsupportedCodecs });
          context.skip(`${browser} ${browserVersion} cannot play ${clip.format}: ${support.unsupportedCodecs.join(", ")}`);
          return;
        }
        await loadFixture(page, {}, clip.source, 640, "single");
        await page.evaluate(observeStampedPlayback);
        await page.waitForFunction(() => {
          const { element, player, errors } = globalThis.fixture;
          const video = element.videoElement;
          const button = element.shadowRoot.querySelector("[data-control=play_pause]");
          return player.error !== null || video.error !== null || errors.length > 0 ||
            (button && !button.disabled && player.committedOutput !== null);
        });
        const initial = await page.evaluate(readStampedPlayback);
        if (!mustRefuse) {
          assert.deepEqual([initial.error, initial.errors], [null, []], JSON.stringify(initial));
        }
        if (initial.error === null) {
          await (simulator ? page.pressEnter(playButton) : page.clickCentre(playButton)).catch(async (error) => {
            if (!mustRefuse || (await page.evaluate(readStampedPlayback)).error === null) {
              throw error;
            }
          });
        }
        await page.waitForFunction(stampedPlaybackFinished, undefined, { timeout: 30000 });
        const playback = await page.evaluate(readStampedPlayback);
        if (mustRefuse) {
          assertStampedRefusal(playback);
          assert.deepEqual(await page.pageErrors(), []);
          Object.assign(result, { status: "unsupported", unsupportedCodecs: [clip.video] });
          return;
        }
        result.outputPath = playback.outputPath;
        assertStampedPlayback(playback, support);
        assert.deepEqual(await page.pageErrors(), []);
        result.status = "passed";
        context.diagnostic(`${browser} ${browserVersion} ${clip.format}: ${result.outputPath}`);
      } catch (error) {
        const state = await page.evaluate(readStampedPlayback).catch(() => null);
        result.outputPath = state?.outputPath ?? null;
        await keepFailureEvidence(page, clip.source).catch((evidenceError) => console.error(evidenceError));
        throw error;
      }
    });
  });
}

test("safari keeps playing DASH through a seek that changes the H.264 level", { skip: skip || Boolean(releaseBrowser) }, async () => {
  await browserSession.run(async (session) => {
    const page = new WebDriverPage(session);
    await page.goto(`${origin}/`);
    try {
      levelRequests.length = 0;
      await loadFixture(page, { "buffer.forward_goal_ms": 2000 }, levelsSource, 320, "single");
      await page.evaluate(traceMsePlayback);
      await page.waitForFunction(() => globalThis.fixture.element.videoElement.readyState >= 3,
        undefined, { timeout: 15000 });
      await (simulator ? page.pressEnter(playButton) : page.clickCentre(playButton));
      await page.waitForFunction(() => {
        const video = globalThis.fixture.element.videoElement;
        return video.currentTime > 0.5 && video.videoHeight === 180;
      }, undefined, { timeout: 15000 });
      const sourceBuffers = await page.evaluate(() => {
        globalThis.fixture.element.style.width = "48px";
        return globalThis.sourceBuffers.length;
      });
      await page.waitForFunction(() => globalThis.fixture.player.getStatistics().displayWidth <= 160,
        undefined, { timeout: 15000 });
      await page.evaluate(() => {
        globalThis.fixture.player.currentTime = 8;
      });
      await page.waitForFunction(() => {
        const { element, errors, player } = globalThis.fixture;
        const video = element.videoElement;
        return errors.length > 0 || player.error !== null ||
          (!video.seeking && video.currentTime > 9 && video.videoHeight === 90);
      }, undefined, { timeout: 20000 });
      const result = await page.evaluate(() => {
        const { element, errors, player } = globalThis.fixture;
        return {
          errors,
          playerError: player.error?.message ?? null,
          videoError: element.videoElement.error?.message ?? null,
          videoHeight: element.videoElement.videoHeight,
          sourceBuffers: globalThis.sourceBuffers.length,
        };
      });
      assert.deepEqual(result, { errors: [], playerError: null, videoError: null, videoHeight: 90, sourceBuffers });
      assert.deepEqual(await page.pageErrors(), []);
    } catch (error) {
      const state = await page.evaluate(describeMsePlayback).catch((stateError) => String(stateError));
      console.log(trustedText(JSON.stringify({ state, levelRequests }), pageSourceLimit));
      await keepFailureEvidence(page, levelsSource).catch((evidenceError) => console.error(evidenceError));
      throw error;
    }
  });
});

function fullscreenState(caption) {
  const { element, fullscreenClicks = [], fullscreenErrors = [] } = globalThis.fixture;
  const video = element.videoElement;
  const root = element.shadowRoot.querySelector(".root");
  const frame = element.shadowRoot.querySelector(".frame");
  const dialog = frame.shadowRoot.querySelector("dialog");
  const cue = element.shadowRoot.querySelector("[data-caption-cue]");
  const control = root.querySelector("[data-control=fullscreen]");
  const visible = (node) => Boolean(node?.checkVisibility({
    opacityProperty: true, visibilityProperty: true,
  }) && node.getBoundingClientRect().width > 0 && node.getBoundingClientRect().height > 0);
  const { x, y, width, height } = (dialog.open ? dialog : frame).getBoundingClientRect();
  const style = document.documentElement.style;
  return {
    mode: (document.fullscreenElement ?? document.webkitFullscreenElement) === element ? "element"
      : video.webkitDisplayingFullscreen ? "native-video" : dialog.matches(":modal") ? "pseudo" : "inline",
    presentation: root.dataset.presentation,
    fullscreenClicks: fullscreenClicks.slice(),
    fullscreenErrors: fullscreenErrors.slice(),
    controlVisible: visible(control),
    playVisible: visible(root.querySelector("[data-control=play_pause]")),
    captionVisible: visible(cue) && cue.textContent === caption,
    currentTime: video.currentTime,
    paused: video.paused,
    ended: video.ended,
    muted: video.muted,
    playbackRate: video.playbackRate,
    audioTracks: Array.from(video.audioTracks ?? [], (track) => ({
      id: track.id,
      label: track.label,
      language: track.language,
      enabled: track.enabled,
    })),
    nativeCaptionTracks: Array.from(video.textTracks ?? [], (track) => ({
      label: track.label,
      mode: track.mode,
      cues: Array.from(track.cues ?? [], (entry) => entry.text),
    })),
    rect: { x, y, width, height },
    viewport: { width: innerWidth, height: innerHeight },
    scrollY,
    scrollStyle: ["overflow-x", "overflow-y", "overscroll-behavior-y"].map((property) => ({
      value: style.getPropertyValue(property), priority: style.getPropertyPriority(property),
    })),
  };
}

async function keepFullscreenFailure(page, preference, error) {
  const stem = `${browser}-fullscreen-${preference}`;
  const state = await page.evaluate(fullscreenState, fullscreenCaption).catch(() => null);
  console.log(trustedText(JSON.stringify({ scenario: stem, error: String(error), state }), pageSourceLimit));
  if (!traceOutput) {
    return;
  }
  const dimensions = { width: evidence.number, height: evidence.number };
  const evidenceWrites = await Promise.allSettled([
    writeJsonEvidence(traceOutput, stem, state, evidence.record({
      mode: evidence.oneOf(fullscreenModes),
      presentation: evidence.oneOf(["inline", "fullscreen"]),
      fullscreenClicks: evidence.list(evidence.boolean),
      controlVisible: evidence.boolean,
      playVisible: evidence.boolean,
      captionVisible: evidence.boolean,
      currentTime: evidence.number,
      paused: evidence.boolean,
      ended: evidence.boolean,
      rect: evidence.record({ x: evidence.number, y: evidence.number, ...dimensions }),
      viewport: evidence.record(dimensions),
      scrollY: evidence.number,
    })),
    page.session.screenshot().then((png) => writePngEvidence(traceOutput, stem, png)),
  ]);
  for (const result of evidenceWrites) {
    if (result.status === "rejected") {
      console.error(trustedText(String(result.reason)));
    }
  }
}

async function activate(page, control) {
  await (simulator ? page.pressEnter(control) : page.clickCentre(control));
}

async function captureSimulatorScreenshot(name) {
  const directory = process.env.LUX_SAFARI_FULLSCREEN_SCREENSHOT_DIR;
  if (!simulator || directory === undefined) {
    return;
  }
  const path = resolve(directory, `${simulator.toLowerCase()}-${name}.png`);
  const device = simulatorUdid ?? "booted";
  await new Promise((resolveCapture, rejectCapture) => {
    const capture = spawn("xcrun", ["simctl", "io", device, "screenshot", path], { stdio: "ignore" });
    capture.once("error", rejectCapture);
    capture.once("exit", (code, signal) => {
      if (code === 0) {
        resolveCapture();
      } else {
        rejectCapture(new Error(`simctl screenshot failed (${code ?? signal})`));
      }
    });
  });
}

async function prepareFullscreen(page, preference) {
  await loadFixture(page, { "ui.fullscreen.mode": preference }, hlsFmp4Source, 640, "single");
  await page.waitForFunction(() => globalThis.fixture.element.videoElement.readyState >= 3,
    undefined, { timeout: 15000 });
  const cueAdded = await page.evaluate(({ caption, pseudo }) => {
    const { element, player } = globalThis.fixture;
    const video = element.videoElement;
    if (pseudo) {
      document.body.style.cssText = "margin: 0; padding: 48px 0 1000px";
      document.documentElement.style.cssText = "overflow-x: clip !important; overflow-y: scroll; overscroll-behavior-y: contain";
      scrollTo(0, 32);
    }
    const track = player.addTextTrack(1, "English captions", "en");
    let cueAdded;
    try {
      cueAdded = track.addCue({ startTime: 0, endTime: video.duration, runs: [{ text: caption }] }) !== null;
      track.mode = 2;
    } finally {
      track.dispose();
    }
    const pauseOnPlayback = () => {
      if (video.currentTime >= 0.1) {
        video.removeEventListener("timeupdate", pauseOnPlayback);
        player.pause();
      }
    };
    video.addEventListener("timeupdate", pauseOnPlayback);
    video.muted = false;
    const clicks = globalThis.fixture.fullscreenClicks = [];
    const errors = globalThis.fixture.fullscreenErrors = [];
    element.shadowRoot.addEventListener("click", (event) => {
      if (event.target.closest?.("[data-control=fullscreen]")) {
        clicks.push(event.isTrusted);
      }
    }, { capture: true });
    element.addEventListener("uierror", (event) => errors.push(String(event.detail.error)));
    for (const type of ["fullscreenerror", "webkitfullscreenerror"]) {
      document.addEventListener(type, (event) => errors.push(event.type), { capture: true });
    }
    video.addEventListener("webkitfullscreenerror", (event) => errors.push(event.type), { capture: true });
    const requestFullscreen = element.requestFullscreen.bind(element);
    element.requestFullscreen = (...args) => requestFullscreen(...args).catch((error) => {
      errors.push(String(error));
      throw error;
    });
    const enterNative = video.webkitEnterFullscreen;
    if (typeof enterNative === "function") {
      video.webkitEnterFullscreen = function (...args) {
        try {
          return enterNative.apply(this, args);
        } catch (error) {
          errors.push(String(error));
          throw error;
        }
      };
    }
    return cueAdded;
  }, { caption: fullscreenCaption, pseudo: preference === "pseudo" });
  assert.equal(cueAdded, true, "The fullscreen caption must cover the VOD clip");
  await activate(page, playButton);
  await page.waitForFunction(() => {
    const video = globalThis.fixture.element.videoElement;
    return video.currentTime >= 0.1 && video.paused && !video.ended;
  }, undefined, { timeout: 15000 });
  await page.evaluate(() => { globalThis.fixture.element.videoElement.playbackRate = 1.5; });
}

for (const preference of simulator === "iPhone" ? ["auto", "pseudo"] : ["auto"]) {
  test(`${browser} uses ${preference} fullscreen`, { skip }, async (context) => {
    let closeBrowserSession = false;
    await runBrowserFixture(async (session) => {
      const page = new WebDriverPage(session);
      await page.goto(`${origin}/`);
      try {
        await prepareFullscreen(page, preference);
        const expected = preference === "pseudo" ? "pseudo" : await page.evaluate((isPhone) => {
          const video = globalThis.fixture.element.videoElement;
          const supportsElement = (document.fullscreenEnabled && typeof Element.prototype.requestFullscreen === "function")
            || (document.webkitFullscreenEnabled && typeof Element.prototype.webkitRequestFullscreen === "function");
          const supportsNative = !video.hidden && typeof video.webkitEnterFullscreen === "function"
            && video.webkitSupportsFullscreen !== false;
          if (isPhone && supportsNative) {
            return "native-video";
          }
          if (supportsElement) {
            return "element";
          }
          return "pseudo";
        }, simulator === "iPhone");
        if (expected === "element") {
          await page.waitForFunction((caption) => {
            const cue = globalThis.fixture.element.shadowRoot.querySelector("[data-caption-cue]");
            return cue?.textContent === caption && cue.checkVisibility({ opacityProperty: true, visibilityProperty: true });
          }, fullscreenCaption, { timeout: 5000 });
        }
        const inline = await page.evaluate(fullscreenState, fullscreenCaption);
        assert.equal(inline.mode, "inline");
        assert.equal(inline.controlVisible, true, "Safari exposes no visible fullscreen control");
        if (expected === "element") {
          assert.equal(inline.captionVisible, true, "Safari exposes no visible inline caption");
        }
        if (preference === "pseudo") {
          assert.equal(inline.scrollY, 32, "The inline page must be scrolled before fullscreen");
        }
        if (preference === "auto") {
          await captureSimulatorScreenshot("before");
        }
        await activate(page, fullscreenButton);
        await page.waitForFunction(() => {
          const { element, fullscreenErrors } = globalThis.fixture;
          return fullscreenErrors.length > 0
            || element.shadowRoot.querySelector(".root").dataset.presentation === "fullscreen";
        }, undefined, { timeout: 5000 });
        const entered = await page.evaluate(fullscreenState, fullscreenCaption);
        assert.deepEqual(entered.fullscreenErrors, [], "Safari refused fullscreen");
        assert.equal(entered.mode, expected, "Safari entered an unexpected fullscreen surface");
        assert.equal(entered.presentation, "fullscreen");
        assert.deepEqual(entered.fullscreenClicks, [true], "Fullscreen entry needs a trusted activation");
        if (preference === "auto") {
          await captureSimulatorScreenshot("after");
        }
        if (expected === "element") {
          assert.equal(entered.controlVisible, true);
          assert.equal(entered.playVisible, true);
          assert.equal(entered.captionVisible, true);
        } else if (expected === "native-video") {
          assert.equal(entered.paused, inline.paused);
          assert.equal(entered.muted, inline.muted);
          assert.equal(entered.playbackRate, inline.playbackRate);
          assert.deepEqual(entered.audioTracks, inline.audioTracks);
          assert.ok(entered.nativeCaptionTracks.some(({ label, mode, cues }) =>
            label === "Captions" && mode === "showing" && cues.includes(fullscreenCaption)),
          "Native video must have the active caption cue");
        } else if (expected === "pseudo") {
          assert.deepEqual(entered.rect, { x: 0, y: 0, ...entered.viewport });
          assert.equal(entered.controlVisible, true);
          assert.equal(entered.scrollStyle[1].value, "hidden");
        }
        assert.deepEqual(await page.pageErrors(), []);
        if (expected === "native-video") {
          context.diagnostic(`${browser} ${browserVersion}: native video fullscreen entered with captions`);
          closeBrowserSession = true;
          return;
        }
        await activate(page, fullscreenButton);
        await page.waitForFunction(() => {
          const { element, fullscreenErrors } = globalThis.fixture;
          return fullscreenErrors.length > 0
            || element.shadowRoot.querySelector(".root").dataset.presentation === "inline";
        }, undefined, { timeout: 5000 });
        const exited = await page.evaluate(fullscreenState, fullscreenCaption);
        assert.deepEqual(exited.fullscreenErrors, [], "Safari refused to leave fullscreen");
        assert.equal(exited.mode, "inline");
        assert.equal(exited.presentation, "inline");
        assert.equal(exited.controlVisible, true);
        assert.deepEqual(exited.fullscreenClicks, [true, true]);
        if (expected === "pseudo") {
          assert.deepEqual(exited.rect, inline.rect);
          assert.deepEqual(exited.scrollStyle, inline.scrollStyle);
          assert.equal(exited.scrollY, inline.scrollY);
        }
        assert.deepEqual(await page.pageErrors(), []);
        context.diagnostic(`${browser} ${browserVersion}: ${entered.mode} fullscreen restored to inline`);
      } catch (error) {
        await keepFullscreenFailure(page, preference, error);
        throw error;
      }
    });
    if (closeBrowserSession) {
      await browserSession.close();
    }
  });
}

test("iPhone auto fullscreen works before the first ManagedMediaSource play", {
  skip: skip || (simulator !== "iPhone" && "iPhone Safari simulator"),
}, async (context) => {
  let closeBrowserSession = false;
  await runBrowserFixture(async (session) => {
    const page = new WebDriverPage(session);
    await page.goto(`${origin}/`);
    try {
      await loadFixture(page, { "engine.mse.managed_media_source": "always" }, hlsFmp4Source, 640, "single");
      const initial = await page.evaluate(() => {
        const { element } = globalThis.fixture;
        const video = element.videoElement;
        video.muted = true;
        globalThis.fixture.fullscreenClicks = [];
        globalThis.fixture.fullscreenErrors = [];
        globalThis.fixture.nativeEntryCalls = [];
        const enterNativeFullscreen = video.webkitEnterFullscreen.bind(video);
        video.webkitEnterFullscreen = function () {
          globalThis.fixture.nativeEntryCalls.push({
            trusted: globalThis.fixture.fullscreenClicks.at(-1) === true,
            readyState: this.readyState,
          });
          return enterNativeFullscreen();
        };
        element.shadowRoot.addEventListener("click", (event) => {
          if (event.target.closest?.("[data-control=fullscreen]")) {
            globalThis.fixture.fullscreenClicks.push(event.isTrusted);
          }
        }, { capture: true });
        video.addEventListener("webkitfullscreenerror", () => globalThis.fixture.fullscreenErrors.push("webkitfullscreenerror"));
        return {
          readyState: video.readyState,
          paused: video.paused,
          currentTime: video.currentTime,
          muted: video.muted,
          webkitSupportsFullscreen: video.webkitSupportsFullscreen,
          videoSource: video.currentSrc,
          mediaSourceObject: video.srcObject?.constructor?.name ?? null,
          managedMediaSourceAvailable: typeof ManagedMediaSource === "function",
          fullscreenMode: element.fullscreenMode,
        };
      });
      if (!initial.managedMediaSourceAvailable) {
        context.skip("ManagedMediaSource is unavailable in this Safari");
      }
      assert.equal(initial.paused, true);
      assert.equal(initial.muted, true);
      assert.equal(initial.fullscreenMode, "native-video");
      context.diagnostic(`${browser} ${browserVersion}: before-play state ${JSON.stringify(initial)}`);

      await activate(page, fullscreenButton);
      await page.waitForFunction(() => {
        const { element, fullscreenErrors } = globalThis.fixture;
        return fullscreenErrors.length > 0
          || element.shadowRoot.querySelector(".root").dataset.presentation === "fullscreen";
      }, undefined, { timeout: 10000 });
      const entered = await page.evaluate(fullscreenState, fullscreenCaption);
      const nativeEntryCalls = await page.evaluate(() => globalThis.fixture.nativeEntryCalls.slice());
      assert.deepEqual(entered.fullscreenErrors, []);
      assert.equal(entered.mode, "native-video");
      assert.equal(entered.presentation, "fullscreen");
      assert.equal(entered.muted, true);
      assert.deepEqual(entered.fullscreenClicks, [true]);
      assert.equal(nativeEntryCalls.length, 1);
      assert.equal(nativeEntryCalls[0].trusted, true);
      assert.deepEqual(await page.pageErrors(), []);
      closeBrowserSession = true;
      context.diagnostic(`${browser} ${browserVersion}: native video fullscreen entered before playback`);
    } catch (error) {
      await keepFullscreenFailure(page, "before-play", error);
      throw error;
    }
  });
  if (closeBrowserSession) {
    await browserSession.close();
  }
});
