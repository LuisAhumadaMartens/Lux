import assert from "node:assert/strict";
import { decodePng } from "./png-pixels.mjs";

export const progressiveSource = "/progressive.mp4";
export const hlsFmp4Source = "/mse/hls-fmp4.m3u8";

export async function loadFixture(page, settings, source, width, threading, { measurePlayback = false } = {}) {
  return page.evaluate(async ({ values, src, size, threading, measurePlayback }) => {
    const start = performance.now();
    const importModule = globalThis.luxImportFixtureModule ?? ((url) => import(url));
    const { defineLuxPlayer } = await importModule("/web/lux_player_element.mjs");
    const { LuxPlayer } = await importModule("/web/lux.mjs");
    const { loadWasm } = await importModule("/web/wasm-loader.mjs");
    const element = document.querySelector("lux-player");
    element.setAttribute("src", new URL(src, location.href).href);
    element.style.display = "block";
    element.style.width = `${size}px`;
    element.style.maxWidth = "100%";
    defineLuxPlayer();
    const { module, variant } = await loadWasm({
      artifacts: {
        "lux-single.js": "/engine/single/lux_web_bindings.mjs",
        "lux-threaded.js": "/engine/threaded/lux_web_bindings.mjs",
      },
      settings: { threading },
      instantiate: async (url, variant) => {
        const { default: create } = await importModule(url);
        return { module: await create(), variant };
      },
    });
    const outputLogs = [];
    const info = globalThis.console.info.bind(globalThis.console);
    globalThis.console.info = (...args) => {
      if (typeof args[0] === "string" && args[0].startsWith("web_output_selected ")) {
        outputLogs.push(args[0]);
      }
      info(...args);
    };
    const player = LuxPlayer.create(module, { video: element.videoElement });
    for (const [key, value] of Object.entries(values)) {
      player.setSetting(key, value);
    }
    const errors = [];
    const playbackEvents = [];
    globalThis.fixture = { element, player, errors, playbackEvents, outputLogs };
    if (measurePlayback) {
      const initialWasmHeapBytes = module.HEAPU8.byteLength;
      let firstFrameMs = null;
      element.videoElement.requestVideoFrameCallback?.((now) => {
        firstFrameMs = now - start;
      });
      globalThis.fixture.playbackProfile = () => ({
        firstFrameMs,
        initialWasmHeapBytes,
        peakWasmHeapBytes: module.HEAPU8.byteLength,
      });
    }
    element.addEventListener("uierror", (event) => errors.push(String(event.detail.error)));
    for (const type of ["playing", "ended"]) {
      element.addEventListener(type, (event) => playbackEvents.push(event.type), { once: true });
    }
    globalThis.webCodecsStartup?.attach(element, player);
    element.player = player;
    return {
      isolated: crossOriginIsolated,
      selectedThreaded: variant.threaded,
      sharedHeap: typeof SharedArrayBuffer === "function" && module.HEAPU8.buffer instanceof SharedArrayBuffer,
    };
  }, { values: settings, src: source, size: width, threading, measurePlayback });
}

const adaptiveProbe = {
  video: { frameRate: 25, bitrate: 32072 },
  audio: { channels: "2", sampleRate: 48000, bitrate: 47441 },
};

export const h264Clips = [
  {
    format: "H.264/AAC progressive MP4", source: progressiveSource, height: 90, audio: true,
    probe: {
      video: { frameRate: 25, bitrate: 34848 },
      audio: { channels: "1", sampleRate: 44100, bitrate: 65009 },
    },
  },
  {
    format: "H.264/AAC HLS TS", source: "/mse/hls-ts.m3u8", height: 90, audio: true,
    sync: { videoStartsLater: 1920 / 90000, audioEndsLater: 480 / 90000 },
    probe: { ...adaptiveProbe, inputMimeType: "video/mp2t" },
  },
  { format: "H.264/AAC HLS fMP4", source: hlsFmp4Source, height: 90, audio: true, probe: adaptiveProbe },
  {
    format: "H.264/AAC DASH", source: "/mse/dash.mpd", height: 90, audio: true,
    probe: adaptiveProbe, outputReason: "committed",
  },
  {
    format: "H.264/AAC Matroska remuxed to fMP4", source: "/mse/matroska.mkv", height: 90, audio: true,
    sync: { videoStartsLater: 0, audioEndsLater: -0.001 },
    probe: { ...adaptiveProbe, inputMimeType: "video/x-matroska" },
  },
  {
    format: "AAC ADTS remuxed to fMP4", source: "/mse/audio.aac", video: false, audio: true, reported: false,
    probe: { audio: adaptiveProbe.audio, inputMimeType: "audio/aac" },
  },
  {
    format: "MP3 remuxed to fMP4", source: "/mse/audio.mp3", video: false, audio: true, reported: false,
    mseType: 'audio/mp4; codecs="mp4a.6B"',
    probe: { audio: { channels: "2", sampleRate: 48000, bitrate: 64000 }, inputMimeType: "audio/mpeg" },
  },
  {
    format: "AC-3 remuxed to fMP4", source: "/mse/audio.ac3", video: false, audio: true, reported: false,
    mseType: 'audio/mp4; codecs="ac-3"',
    probe: { audio: { channels: "2", sampleRate: 48000, bitrate: 96000 }, inputMimeType: "audio/ac3" },
  },
  {
    format: "E-AC-3 remuxed to fMP4", source: "/mse/audio.eac3", video: false, audio: true, reported: false,
    mseType: 'audio/mp4; codecs="ec-3"',
    probe: { audio: { channels: "2", sampleRate: 48000, bitrate: 96000 }, inputMimeType: "audio/eac3" },
  },
];

export async function readPlaybackProfile(page, source) {
  const profile = await page.evaluate(() => globalThis.fixture.playbackProfile());
  assert.ok(Number.isFinite(profile.firstFrameMs) && profile.firstFrameMs > 0, "Missing first video frame timing");
  assert.ok(Number.isSafeInteger(profile.initialWasmHeapBytes) && profile.initialWasmHeapBytes > 0,
    "Missing initial Wasm linear memory size");
  assert.ok(Number.isSafeInteger(profile.peakWasmHeapBytes) &&
    profile.peakWasmHeapBytes >= profile.initialWasmHeapBytes, "Invalid peak Wasm linear memory size");
  return { source, ...profile };
}

export async function mediaSourceSupports(page, { mseType }) {
  if (mseType === undefined) {
    return true;
  }
  return page.evaluate((type) => (globalThis.MediaSource ?? globalThis.ManagedMediaSource).isTypeSupported(type), mseType);
}

export function observeMsePlayback() {
  const { prototype } = globalThis.MediaSource ?? globalThis.ManagedMediaSource;
  const addSourceBuffer = prototype.addSourceBuffer;
  globalThis.sourceBuffers = [];
  globalThis.mediaSources = [];
  prototype.addSourceBuffer = function (type) {
    const buffer = addSourceBuffer.call(this, type);
    if (!globalThis.mediaSources.includes(this)) {
      globalThis.mediaSources.push(this);
    }
    const appends = { count: 0, bytes: 0, recent: [] };
    const appendBuffer = buffer.appendBuffer;
    buffer.appendBuffer = function (data) {
      appendBuffer.call(this, data);
      const entry = [Math.round(performance.now()), data.byteLength, null];
      appends.count += 1;
      appends.bytes += data.byteLength;
      appends.recent.push(entry);
      if (appends.recent.length > 64) {
        appends.recent.shift();
      }
      this.addEventListener("updateend", () => { entry[2] = Math.round(performance.now()) - entry[0]; }, { once: true });
    };
    globalThis.sourceBuffers.push({ type, buffer, appends });
    return buffer;
  };

  let playClick;
  globalThis.playCalls = [];
  document.addEventListener("click", (event) => {
    if (event.isTrusted && event.composedPath().some((node) => node.dataset?.control === "play_pause")) {
      playClick = event;
    }
  }, { capture: true });
  const play = HTMLMediaElement.prototype.play;
  HTMLMediaElement.prototype.play = function () {
    globalThis.playCalls.push(playClick !== undefined && playClick.eventPhase !== Event.NONE);
    return play.call(this);
  };
}

export function traceMsePlayback() {
  const { element, player } = globalThis.fixture;
  const video = element.videoElement;
  const trace = [];
  globalThis.fixture.mseTrace = trace;
  const start = performance.now();
  globalThis.fixture.mseTraceStart = start;
  let frames = 0;
  const countFrame = () => {
    frames += 1;
    globalThis.requestAnimationFrame?.(countFrame);
  };
  countFrame();
  const read = (inspect) => {
    try {
      return inspect();
    } catch {
      return "?";
    }
  };
  const record = (origin, type) => {
    trace.push(`${Math.round(performance.now() - start)} ${origin} ${type} ` +
      `media=${read(() => video.currentTime.toFixed(3))}/${read(() => video.readyState)} ` +
      `player=${read(() => player.readyState)}/${read(() => (player.paused ? "paused" : "playing"))}`);
    if (trace.length > 300) {
      trace.shift();
    }
  };
  const mediaTypes = [
    "loadstart", "loadedmetadata", "loadeddata", "canplay", "canplaythrough", "play", "playing", "pause", "waiting",
    "stalled", "suspend", "seeking", "seeked", "ratechange", "timeupdate", "durationchange", "progress", "ended",
    "emptied", "error",
  ];
  for (const type of mediaTypes) {
    video.addEventListener(type, () => record("media", type));
  }
  for (const type of [
    "loadedmetadata", "canplay", "play", "playing", "pause", "waiting", "timeupdate", "durationchange", "ended",
    "error",
  ]) {
    player.addEventListener(type, () => record("player", type));
  }
  for (const source of globalThis.mediaSources ?? []) {
    for (const type of ["sourceopen", "sourceended", "sourceclose"]) {
      source.addEventListener(type, () => record("source", type));
    }
  }
  const heartbeat = setInterval(() => record("heartbeat", `frames=${frames}`), 1000);
  heartbeat.unref?.();
  record("trace", "start");
}

export function describeMsePlayback() {
  const { element, player, errors, playbackEvents, mseTrace, mseTraceStart } = globalThis.fixture;
  const video = element.videoElement;
  const ranges = (value) =>
    Array.from({ length: value.length }, (_, index) => [value.start(index), value.end(index)]);
  const read = (inspect) => {
    try {
      return inspect();
    } catch (error) {
      return `unavailable: ${error.message}`;
    }
  };
  return {
    media: read(() => ({
      currentTime: video.currentTime, duration: video.duration, readyState: video.readyState,
      networkState: video.networkState, paused: video.paused, ended: video.ended, seeking: video.seeking,
      playbackRate: video.playbackRate, muted: video.muted, error: video.error?.message ?? null,
      buffered: ranges(video.buffered), played: ranges(video.played),
    })),
    player: read(() => ({
      currentTime: player.currentTime, duration: player.duration, readyState: player.readyState,
      paused: player.paused, ended: player.ended, seeking: player.seeking, error: player.error?.message ?? null,
      buffered: Array.from(player.buffered, ({ start, end }) => [start, end]),
    })),
    phase: read(() => element.shadowRoot.querySelector("[part=root]")?.dataset.phase ?? null),
    visibility: read(() => document.visibilityState),
    sources: (globalThis.mediaSources ?? []).map((source) =>
      read(() => ({ readyState: source.readyState, duration: source.duration }))),
    sourceBuffers: (globalThis.sourceBuffers ?? []).map(({ type, buffer, appends }) =>
      read(() => ({
        type, updating: buffer.updating, buffered: ranges(buffer.buffered),
        appends: appends && {
          ...appends,
          recent: appends.recent.map(([at, bytes, took]) => [at - Math.round(mseTraceStart), bytes, took]),
        },
      }))),
    playbackEvents,
    playCalls: globalThis.playCalls,
    errors,
    trace: mseTrace,
  };
}

export async function assertSourceSync(page, { videoStartsLater, audioEndsLater }) {
  const ranges = await page.evaluate(() => Object.fromEntries(globalThis.sourceBuffers.map(({ type, buffer }) => [
    type.split("/")[0],
    Array.from({ length: buffer.buffered.length }, (_, index) => ({ start: buffer.buffered.start(index), end: buffer.buffered.end(index) })),
  ])));
  const { video, audio } = ranges;
  assert.deepEqual([video.length, audio.length], [1, 1], JSON.stringify(ranges));
  const tolerance = 0.001;
  assert.ok(Math.abs(video[0].start - audio[0].start - videoStartsLater) < tolerance, JSON.stringify(ranges));
  assert.ok(Math.abs(audio[0].end - video[0].end - audioEndsLater) < tolerance, JSON.stringify(ranges));
}

export async function assertOutputPolicy(page, source, probe, context) {
  const decisions = await page.evaluate(async ({ src, metadata }) => {
    const importModule = globalThis.luxImportFixtureModule ?? ((url) => import(url));
    const { CapabilitySession, SelectOutputPath } = await importModule("/web/output_selection.mjs");
    const { element } = globalThis.fixture;
    const streams = globalThis.sourceBuffers.map(({ type: outputMimeType }) => {
      const [kind] = outputMimeType.split("/");
      const codec = /; codecs="([^"]+)"$/.exec(outputMimeType)?.[1];
      if (!codec) {
        throw new Error(`Missing codec in SourceBuffer MIME type: ${outputMimeType}`);
      }
      return {
        id: kind,
        type: kind,
        codec,
        mimeType: metadata.inputMimeType ?? outputMimeType,
        ...(metadata.inputMimeType && { mseMimeType: outputMimeType }),
        ...metadata[kind],
        ...(kind === "video" && {
          width: element.videoElement.videoWidth,
          height: element.videoElement.videoHeight,
        }),
      };
    });
    const decisions = [];
    await SelectOutputPath({ renditions: [{ id: src, streams }] }, new CapabilitySession(), {
      log: ({ event, path, reason }) => decisions.push({ event, path, reason }),
    });
    return decisions;
  }, { src: source, metadata: probe });
  assert.deepEqual(decisions, [{ event: "web_output_selected", path: "mse", reason: "mse_supports_rendition" }]);
  context.diagnostic(JSON.stringify(decisions[0]));
}

export async function assertOutputLog(page, context, path, reason) {
  const messages = await page.evaluate(() => globalThis.fixture.outputLogs);
  assert.deepEqual(messages, [`web_output_selected path=${path} reason=${reason}`]);
  context.diagnostic(messages[0]);
}

export function waitForMseReadiness(timeout) {
  const { element, player } = globalThis.fixture;
  const video = element.videoElement;
  return new Promise((resolve, reject) => {
    const listeners = new AbortController();
    const budget = setTimeout(() => {
      if (!check()) {
        listeners.abort();
        reject(new Error(`Timed out after ${timeout} ms waiting for MSE readiness (readyState=${video.readyState})`));
      }
    }, timeout);
    function check() {
      try {
        if (video.readyState < HTMLMediaElement.HAVE_FUTURE_DATA && !video.error && !player.error) {
          return false;
        }
      } catch (error) {
        clearTimeout(budget);
        listeners.abort();
        reject(error);
        return true;
      }
      clearTimeout(budget);
      listeners.abort();
      resolve();
      return true;
    }
    const options = { signal: listeners.signal };
    video.addEventListener("canplay", check, options);
    video.addEventListener("error", check, options);
    player.addEventListener("error", check, options);
    check();
  });
}

export async function assertMsePlayback(page, { source, height, audio, video = true, sync, probe, outputReason }, context, {
  click, checkPolicy, onBeforeClick,
}) {
  await page.evaluate(traceMsePlayback);
  await page.evaluate(waitForMseReadiness, 15000);
  const beforeClick = await page.evaluate(() => {
    const { element, player } = globalThis.fixture;
    const video = element.videoElement;
    return { muted: video.muted, paused: video.paused, error: video.error?.message ?? player.error?.message ?? null, playCalls: globalThis.playCalls };
  });
  onBeforeClick?.(beforeClick);
  assert.deepEqual(beforeClick, { muted: false, paused: true, error: null, playCalls: [] });
  await click();
  try {
    await page.waitForFunction(() => {
      const { element, player, playbackEvents } = globalThis.fixture;
      return (element.videoElement.ended && player.ended && playbackEvents.includes("ended")) || element.videoElement.error || player.error;
    }, undefined, { timeout: 15000 });
  } catch (error) {
    const state = await page.evaluate(describeMsePlayback).catch((failure) => ({ unavailable: failure.message }));
    throw new Error(`${error.message}\nPlayback state at the timeout: ${JSON.stringify(state)}`, { cause: error });
  }
  const deviceRequiresMse = await page.evaluate(
    () => typeof MediaSource !== "function" && typeof ManagedMediaSource === "function");
  await assertOutputLog(page, context, "mse", outputReason ?? (deviceRequiresMse ? "device_requires_mse" : "preferred"));
  const result = await page.evaluate(() => {
    const { element, player, errors, playbackEvents } = globalThis.fixture;
    const video = element.videoElement;
    const error = video.error?.message ?? player.error?.message ?? null;
    const quality = video.getVideoPlaybackQuality();
    return {
      onMediaSource: video.currentSrc.startsWith("blob:"),
      width: video.videoWidth,
      height: video.videoHeight,
      error,
      playCalledDuringClick: globalThis.playCalls[0],
      playbackEvents,
      multipleFrames: quality.totalVideoFrames - quality.droppedVideoFrames > 1,
      bufferedTracks: (error === null ? globalThis.sourceBuffers : []).map(({ type, buffer }) => ({
        kind: type.split("/")[0],
        reachedEnd: buffer.buffered.length > 0 && buffer.buffered.end(buffer.buffered.length - 1) >= 1.9,
      })).sort((left, right) => left.kind.localeCompare(right.kind)),
      errors,
    };
  });
  const tracks = [...(audio ? ["audio"] : []), ...(video ? ["video"] : [])];
  assert.deepEqual(result, {
    onMediaSource: true,
    width: video ? 160 : 0,
    height: video ? height : 0,
    error: null,
    playCalledDuringClick: true,
    playbackEvents: ["playing", "ended"],
    multipleFrames: video,
    bufferedTracks: tracks.map((kind) => ({ kind, reachedEnd: true })),
    errors: [],
  });
  if (sync) {
    await assertSourceSync(page, sync);
  }
  if (probe && checkPolicy) {
    await assertOutputPolicy(page, source, probe, context);
  }
}

export const rotationCorners = [
  [180, ["yellow", "blue", "green", "red"]],
  [90, ["blue", "red", "yellow", "green"]],
  [270, ["green", "yellow", "red", "blue"]],
];
const rotationColours = { red: [255, 0, 0], green: [0, 255, 0], blue: [0, 0, 255], yellow: [255, 255, 0] };

export async function assertUprightMseFrame(page, angle, expected, screenshot) {
  const mse = await page.evaluate(() => {
    const { element, player } = globalThis.fixture;
    const video = element.videoElement;
    player.pause();
    element.controls = false;
    return video.currentSrc.startsWith("blob:") && video.buffered.length > 0;
  });
  assert.ok(mse, "the video element must be playing a MediaSource");
  const deadline = Date.now() + 10000;
  for (;;) {
    const image = decodePng(await screenshot());
    const quarterTurn = angle !== 180;
    const pictureWidth = Math.min(image.width, image.height * (quarterTurn ? 9 / 16 : 16 / 9));
    const edge = (image.width - pictureWidth) / 2;
    const margin = Math.max(2, Math.round(pictureWidth * 0.05));
    const left = Math.round(edge) + margin;
    const right = image.width - left - 1;
    const top = Math.round(image.height / 4);
    const bottom = image.height - top - 1;
    const samples = [[left, top], [right, top], [left, bottom], [right, bottom]]
      .map(([x, y]) => image.pixel(x, y).slice(0, 3));
    const upright = expected.every((name, index) =>
      rotationColours[name].every((channel, i) => Math.abs(samples[index][i] - channel) < 90));
    const barX = Math.max(0, Math.round(edge) - margin);
    const bars = [image.pixel(barX, top), image.pixel(image.width - 1 - barX, top)];
    const pillarboxed = bars.every((pixel) => pixel.slice(0, 3).every((channel) => channel < 50));
    if (upright && (!quarterTurn || pillarboxed)) break;
    assert.ok(Date.now() < deadline, JSON.stringify({ angle, expected, samples, bars }));
  }
}
