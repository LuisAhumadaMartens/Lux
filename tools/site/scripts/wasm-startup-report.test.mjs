import assert from "node:assert/strict";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { test } from "node:test";
import { pairedSummary, playbackHeapResults, run, summarise } from "./wasm-startup-report.mjs";

test("summarises samples without changing their order", () => {
  const samples = [4, 1, 3, 2, 5];
  assert.deepEqual(summarise(samples), { median: 3, min: 1, max: 5 });
  assert.deepEqual(samples, [4, 1, 3, 2, 5]);
  assert.deepEqual(summarise([4, 2]), { median: 3, min: 2, max: 4 });
});

test("rejects empty or invalid timing samples", () => {
  for (const samples of [[], [-1], [NaN], [Infinity]]) {
    assert.throws(() => summarise(samples), /non-negative finite/);
  }
});

test("summarises signed differences within each measurement pair", () => {
  assert.deepEqual(pairedSummary([1, 100, 101], [11, 1, 102]), { median: 1, min: -99, max: 10 });
  assert.throws(() => pairedSummary([1], [1, 2]), /equal lengths/);
  assert.throws(() => pairedSummary([], []), /non-negative finite/);
});

test("checks both heap peaks for each profile and both builds", async () => {
  const budgets = JSON.parse(await readFile(new URL("./wasm-startup-report-budgets.json", import.meta.url), "utf8"));
  const profiles = Object.fromEntries(["desktop", "mobile", "tv"].map((profile) => [
    profile, { results: Object.fromEntries(["wasm-release", "wasm-threaded"].map((variant) => {
      const initialWasmHeapBytes = budgets.wasmHeapBudgets[variant];
      const initialJsHeapBytes = 1_000_000;
      const wasmPeaks = Array(5).fill(initialWasmHeapBytes);
      const jsPeaks = Array(5).fill(budgets.jsHeapBudgets[variant]);
      if (profile === "mobile" && variant === "wasm-threaded") {
        wasmPeaks[4] += 64 * 2 ** 10;
      }
      if (profile === "tv" && variant === "wasm-release") {
        jsPeaks[4]++;
      }
      return [variant, {
        samples: wasmPeaks.map((peakWasmHeapBytes, index) => ({
          initialWasmHeapBytes, peakWasmHeapBytes, initialJsHeapBytes, peakJsHeapBytes: jsPeaks[index],
        })),
        peakWasmHeapBytes: summarise(wasmPeaks),
        peakJsHeapBytes: summarise(jsPeaks),
      }];
    })) },
  ]));
  const { wasmHeapBudgets, jsHeapBudgets } = playbackHeapResults(profiles);
  assert.equal(wasmHeapBudgets.length, 6);
  assert.equal(jsHeapBudgets.length, 6);
  const wasmLimit = budgets.wasmHeapBudgets["wasm-threaded"];
  const jsLimit = budgets.jsHeapBudgets["wasm-release"];
  assert.deepEqual(wasmHeapBudgets.filter(({ passed }) => !passed), [
    { profile: "mobile", variant: "wasm-threaded", initialBytes: wasmLimit,
      peakBytes: wasmLimit + 64 * 2 ** 10, limitBytes: wasmLimit, passed: false },
  ]);
  assert.deepEqual(jsHeapBudgets.filter(({ passed }) => !passed), [
    { profile: "tv", variant: "wasm-release", initialBytes: 1_000_000,
      peakBytes: jsLimit + 1, limitBytes: jsLimit, passed: false },
  ]);
});

const reportDir = process.env.LUX_WASM_STARTUP_REPORT_DIR;

test("reports real streaming instantiation and HLS playback for both bundles", {
  skip: !reportDir && process.env.LUX_TEST_WASM_STARTUP !== "1",
}, async (t) => {
  let output = reportDir;
  if (!output) {
    output = await mkdtemp(join(tmpdir(), "lux-wasm-startup-"));
    t.after(() => rm(output, { recursive: true, force: true }));
    const root = resolve(fileURLToPath(new URL("../../..", import.meta.url)), "build");
    await run(root, output);
  }
  const report = JSON.parse(await readFile(join(output, "startup.json"), "utf8"));
  assert.match(report.browser, /^Chromium /);
  assert.equal(report.samplesPerVariant, 5);
  for (const variant of ["wasm-release", "wasm-threaded"]) {
    const result = report.results[variant];
    assert.equal(result.samples.length, 5);
    for (const sample of result.samples) {
      assert.ok(sample.streamingMs >= 0);
      assert.ok(sample.moduleMs >= sample.streamingMs);
    }
    assert.deepEqual(result.moduleMs, summarise(result.samples.map((sample) => sample.moduleMs)));
    assert.deepEqual(result.streamingMs, summarise(result.samples.map((sample) => sample.streamingMs)));
  }
  const { playback } = report;
  assert.equal(playback.fixture, "/hls/master.m3u8");
  assert.equal(playback.heapSampleIntervalMs, 100);
  assert.deepEqual(Object.keys(playback.profiles), ["desktop", "mobile", "tv"]);
  for (const [name, rate] of [["desktop", 1], ["mobile", 4], ["tv", 6]]) {
    const profile = playback.profiles[name];
    assert.equal(profile.cpuThrottleRate, rate);
    for (const variant of ["wasm-release", "wasm-threaded"]) {
      const result = profile.results[variant];
      assert.equal(result.samples.length, 5);
      for (const sample of result.samples) {
        assert.ok(sample.firstFrameMs > 0);
        assert.ok(sample.initialWasmHeapBytes > 0);
        assert.ok(sample.peakWasmHeapBytes >= sample.initialWasmHeapBytes);
        assert.ok(sample.initialJsHeapBytes > 0);
        assert.ok(sample.peakJsHeapBytes >= sample.initialJsHeapBytes);
      }
      for (const metric of ["firstFrameMs", "peakWasmHeapBytes", "peakJsHeapBytes"]) {
        assert.deepEqual(result[metric], summarise(result.samples.map((sample) => sample[metric])));
      }
    }
  }
  for (const [key, checks] of Object.entries(playbackHeapResults(playback.profiles))) {
    assert.deepEqual(playback[key], checks);
    assert.equal(checks.length, 6);
    assert.ok(checks.every(({ passed }) => passed));
  }
  if (process.env.LUX_WASM_STARTUP_EXPECT_BASE === "1") {
    assert.equal(report.baseline?.comparison, "pull-request-base");
  }
  if (process.env.LUX_WASM_STARTUP_EXPECT_CONTROL === "1") {
    assert.equal(report.baseline?.comparison, "identical-build");
  }
  if (report.baseline) {
    assert.ok(["identical-build", "pull-request-base"].includes(report.baseline.comparison));
    assert.match(report.baseline.testedRevision, /^[0-9a-f]{40}$/);
    assert.match(report.baseline.baseRevision, /^[0-9a-f]{40}$/);
    if (report.baseline.comparison === "identical-build") {
      assert.equal(report.baseline.testedRevision, report.baseline.baseRevision);
    }
    for (const variant of ["wasm-release", "wasm-threaded"]) {
      const checkDeltas = (base, head, deltas, metrics) => {
        assert.equal(base.samples.length, 5);
        for (const metric of metrics) {
          const differences = head.samples.map((sample, i) => sample[metric] - base.samples[i][metric]);
          differences.sort((a, b) => a - b);
          assert.deepEqual(deltas[metric], {
            median: differences[2], min: differences[0], max: differences[4],
          });
        }
      };
      checkDeltas(report.baseline.results[variant], report.results[variant],
        report.pairedDeltas.results[variant], ["moduleMs", "streamingMs"]);
      for (const [name, profile] of Object.entries(playback.profiles)) {
        checkDeltas(report.baseline.playbackProfiles[name].results[variant], profile.results[variant],
          report.pairedDeltas.playbackProfiles[name][variant],
          ["firstFrameMs", "peakWasmHeapBytes", "peakJsHeapBytes"]);
      }
    }
  }
  const markdown = await readFile(join(output, "startup.md"), "utf8");
  assert.match(markdown, /## HLS playback/);
  assert.match(markdown, /## HLS fixture WASM linear memory budget/);
  assert.match(markdown, /## HLS fixture JavaScript heap budget/);
  assert.equal(markdown.includes("## Paired change against the pull request base"),
    report.baseline?.comparison === "pull-request-base");
  assert.equal(markdown.includes("## Paired identical-build timing control"),
    report.baseline?.comparison === "identical-build");
  assert.equal(markdown.split("\n").filter((line) => /^\| (desktop|mobile|tv) \(/.test(line)).length, 6);
});
