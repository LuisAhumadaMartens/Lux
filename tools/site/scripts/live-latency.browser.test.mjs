import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdir, mkdtemp, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { test } from "node:test";

import { chromium, createFixtureServer, repositoryRoot } from "./mse-browser-fixture.mjs";

const report = join(repositoryRoot, "tools/live_acceptance/dash_latency_report.py");
const observationMs = 25000;
const startupTimeoutMs = 30000;

function runReport(...parameters) {
  const result = spawnSync("python3", [report, ...parameters], { encoding: "utf8" });
  assert.ifError(result.error);
  return result;
}

function fixtureUrl() {
  if (process.env.LUX_LIVE_DASH_URL) {
    return process.env.LUX_LIVE_DASH_URL;
  }
  const printed = runReport("--print-url");
  assert.equal(printed.status, 0, printed.stderr);
  return printed.stdout.trim();
}

async function reportDirectory() {
  if (!process.env.LUX_LIVE_LATENCY_REPORT_DIR) {
    return mkdtemp(join(tmpdir(), "lux-live-latency-"));
  }
  const directory = resolve(process.env.LUX_LIVE_LATENCY_REPORT_DIR);
  await mkdir(directory, { recursive: true });
  return directory;
}

async function startPlayback(url) {
  const { LuxPlayer } = await import("/lux.mjs");
  const { default: createModule } = await import("/lux_web_bindings.mjs");
  const video = document.createElement("video");
  video.muted = true;
  video.playsInline = true;
  document.body.append(video);
  const player = LuxPlayer.create(await createModule(), { video });
  const state = { samples: [], error: null, playing: false, outputPath: null };
  globalThis.liveState = state;
  const started = performance.now();
  const microseconds = (seconds) => Math.round(seconds * 1000000);
  const record = (trigger) => {
    const sample = {
      kind: "live",
      trigger,
      elapsed_ms: Math.round(performance.now() - started),
      paused: player.paused,
      current_time_us: microseconds(player.currentTime),
      at_live_edge: player.isAtLiveEdge,
      ready_state: player.readyState,
      buffered: player.buffered.map(({ start, end }) => [start, end]),
      output_path: state.outputPath,
    };
    if (Number.isFinite(player.liveLatency)) {
      sample.live_latency_us = microseconds(player.liveLatency);
    }
    if (Number.isFinite(player.targetLatency)) {
      sample.target_latency_us = microseconds(player.targetLatency);
    }
    state.samples.push(sample);
  };
  for (const name of ["playing", "timeupdate", "pause", "seeked", "waiting"]) {
    player.addEventListener(name, () => record(name));
  }
  player.addEventListener("playing", () => { state.playing = true; });
  player.addEventListener("outputcommitted", (event) => { state.outputPath = event.detail.path; });
  player.addEventListener("error", (event) => {
    const { code, message } = event.detail.error;
    state.error = `${code}: ${message}`;
  });
  player.setSetting("live.low_latency.enabled", true);
  player.src = url;
  player.load();
  player.play().catch((error) => { state.error ??= String(error); });
}

test("Chromium holds the livesim2 LL-DASH target latency through the WebAssembly engine", {
  skip: process.env.LUX_TEST_LIVE_DASH !== "1",
  timeout: 120000,
}, async (context) => {
  const url = fixtureUrl();
  const directory = await reportDirectory();
  const evidence = join(directory, "evidence.jsonl");
  const { server, origin } = await createFixtureServer();
  const failures = [];
  let browser;
  let state = { samples: [], error: "the page never started playback" };
  try {
    browser = await chromium.launch({ headless: true, args: ["--autoplay-policy=no-user-gesture-required"] });
    const page = await browser.newPage();
    page.on("pageerror", (error) => failures.push(error.message));
    await page.goto(`${origin}/`);
    await page.evaluate(startPlayback, url);
    try {
      await page.waitForFunction(() => globalThis.liveState.playing || globalThis.liveState.error !== null,
        undefined, { timeout: startupTimeoutMs });
      await page.waitForTimeout(observationMs);
    } finally {
      state = await page.evaluate(() => globalThis.liveState);
    }
  } finally {
    await writeFile(evidence, state.samples.map((sample) => `${JSON.stringify(sample)}\n`).join(""));
    await browser?.close();
    server.closeAllConnections();
    await new Promise((resolveClose, reject) => server.close((error) => error ? reject(error) : resolveClose()));
  }
  context.diagnostic(`${state.samples.length} readings in ${evidence}`);
  assert.deepEqual(failures, []);
  assert.equal(state.error, null);
  const judged = runReport(evidence);
  assert.equal(judged.status, 0, judged.stderr);
});
