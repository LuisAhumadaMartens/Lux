import { spawnSync } from "node:child_process";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { createServer } from "node:http";
import { cpus, tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

export const HELD_FRAME_RATE = 57;
export const FRAME_RATE_MARGIN = 3;
export const DROPPED_FRAME_MARGIN = 3;

export async function encodeClip({ width, height, rate, seconds }) {
  const directory = await mkdtemp(join(tmpdir(), "lux-ambient-"));
  const output = join(directory, "clip.webm");
  try {
    const encoded = spawnSync("ffmpeg", [
      "-nostdin", "-hide_banner", "-loglevel", "error", "-y",
      "-f", "lavfi", "-i", `testsrc2=size=${width}x${height}:rate=${rate}:duration=${seconds}`,
      "-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "8", "-row-mt", "1",
      "-b:v", "6M", "-g", String(rate), "-pix_fmt", "yuv420p", output,
    ], { encoding: "utf8" });
    if (encoded.status !== 0) {
      throw new Error(`ffmpeg could not encode the clip: ${encoded.error?.message ?? encoded.stderr}`);
    }
    return await readFile(output);
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
}

export function frameRateShortfalls(solid, filled, { requireGlass = false } = {}) {
  const shortfalls = [];
  for (const rate of ["animationRate", "videoRate"]) {
    const needed = Math.min(HELD_FRAME_RATE, solid[rate] - FRAME_RATE_MARGIN);
    if (!(filled[rate] >= needed)) {
      shortfalls.push(`${rate} ${filled[rate].toFixed(1)} below ${needed.toFixed(1)}`);
    }
  }
  if (filled.dropped > solid.dropped + DROPPED_FRAME_MARGIN) {
    shortfalls.push(`dropped ${filled.dropped} against ${solid.dropped}`);
  }
  if (!filled.shown) shortfalls.push("the ambient copy was not shown");
  if (requireGlass && !filled.glassShown) shortfalls.push("the glass backdrop was not drawn");
  return shortfalls;
}

async function playInPage({ filled, filter, filters, glass, warmupMs, measureMs, timed }) {
  const { AmbientFill, AmbientRenderer } = await import("/ambient_fill.mjs");
  const delay = (ms) => new Promise((done) => setTimeout(done, ms));
  const stage = document.getElementById("stage");
  stage.style.width = "100vw";
  stage.style.height = "100vh";
  const surface = document.getElementById("surface");
  const video = surface.querySelector("video");
  const picture = document.getElementById("picture");
  picture.hidden = true;
  video.hidden = false;
  video.loop = true;
  video.src = "/clip.webm";
  await video.play();

  let frame = 0;
  let measuring = false;
  const work = [];
  const environment = { PressureObserver: undefined };
  if (timed) {
    environment.createRenderer = (canvas, restored) => {
      const renderer = new AmbientRenderer(canvas, restored);
      const gl = canvas.getContext("webgl2");
      const timer = gl?.getExtension("EXT_disjoint_timer_query_webgl2");
      const measure = (run) => {
        if (!measuring || !timer) return run();
        const query = gl.createQuery();
        const started = performance.now();
        gl.beginQuery(timer.TIME_ELAPSED_EXT, query);
        const result = run();
        gl.endQuery(timer.TIME_ELAPSED_EXT);
        work.push({ frame, query, gl, timer, processorMs: performance.now() - started });
        return result;
      };
      return {
        get supported() { return renderer.supported; },
        get available() { return renderer.available; },
        sample: (...values) => measure(() => renderer.sample(...values)),
        composite: (...values) => measure(() => renderer.composite(...values)),
        dispose: () => renderer.dispose(),
      };
    };
  }
  const ambient = new AmbientFill({
    surface, video, picture,
    setting: (key) => (key === "ui.video.fill.filter" ? filter : undefined),
    filters: () => filters,
    playing: () => !video.paused,
    droppedFrames: () => 0,
    fit: () => "contain",
  }, environment);
  ambient.setRequested(filled);
  let glassSurfaces;
  const dock = document.getElementById("dock");
  if (dock !== null) {
    const { GlassSurfaces, glassRecipe } = await import("/glass_surface.mjs");
    glassSurfaces = new GlassSurfaces({
      video,
      setting: (key) => key === "ui.surface.glass.enabled" ? glass : undefined,
      highContrast: () => false,
    });
    dock.hidden = false;
    glassSurfaces.show([{
      node: dock,
      fallback: "rgb(24 24 24)",
      recipe: glassRecipe({ kind: "glass", filter }, filters),
    }]);
  }
  const glassDrawn = () => {
    const layer = dock?.querySelector(".glass");
    if (!glassSurfaces?.drawn || !layer) return false;
    const style = getComputedStyle(layer);
    const backdrop = style.getPropertyValue("backdrop-filter") || style.getPropertyValue("-webkit-backdrop-filter");
    return backdrop.includes("blur(");
  };
  await delay(warmupMs);
  const ambientAtStart = ambient.shown;
  const glassAtStart = glassDrawn();

  let presentedFirst = null;
  let presentedLast = null;
  let presentedFirstAt = 0;
  let presentedLastAt = 0;
  const onVideoFrame = (now, metadata) => {
    if (presentedFirst === null) {
      presentedFirst = metadata.presentedFrames;
      presentedFirstAt = now;
    }
    presentedLast = metadata.presentedFrames;
    presentedLastAt = now;
    if (measuring) video.requestVideoFrameCallback(onVideoFrame);
  };
  const droppedBefore = video.getVideoPlaybackQuality().droppedVideoFrames;
  const intervals = [];
  measuring = true;
  video.requestVideoFrameCallback(onVideoFrame);
  const started = performance.now();
  await new Promise((done) => {
    let previous = null;
    const tick = (now) => {
      frame += 1;
      if (previous !== null) intervals.push(now - previous);
      previous = now;
      if (performance.now() - started < measureMs) requestAnimationFrame(tick);
      else done();
    };
    requestAnimationFrame(tick);
  });
  measuring = false;
  const dropped = video.getVideoPlaybackQuality().droppedVideoFrames - droppedBefore;
  const shown = ambientAtStart && ambient.shown;
  const glassShown = glassAtStart && glassDrawn();

  const perFrame = new Map();
  for (let attempt = 0; attempt < 100 && work.length > 0; attempt += 1) {
    const pending = work[work.length - 1];
    if (pending.gl.getQueryParameter(pending.query, pending.gl.QUERY_RESULT_AVAILABLE)) break;
    await delay(20);
  }
  let disjoint = false;
  for (const { frame: index, query, gl, timer, processorMs } of work) {
    disjoint ||= gl.getParameter(timer.GPU_DISJOINT_EXT);
    if (!gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE)) continue;
    const total = perFrame.get(index) ?? { gpuMs: 0, processorMs: 0 };
    total.gpuMs += gl.getQueryParameter(query, gl.QUERY_RESULT) / 1e6;
    total.processorMs += processorMs;
    perFrame.set(index, total);
  }
  const percentile = (values, share) => {
    const sorted = [...values].sort((left, right) => left - right);
    return sorted.length === 0 ? 0 : sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * share))];
  };
  const spread = (name) => {
    const values = [...perFrame.values()].map((total) => total[name]);
    while (values.length < intervals.length) values.push(0);
    return { median: percentile(values, 0.5), p95: percentile(values, 0.95) };
  };
  ambient.dispose();
  glassSurfaces?.suspend();
  const probe = document.createElement("canvas").getContext("webgl2");
  const names = probe?.getExtension("WEBGL_debug_renderer_info");
  const videoSeconds = (presentedLastAt - presentedFirstAt) / 1000;
  const animationSeconds = intervals.reduce((sum, value) => sum + value, 0) / 1000;
  return {
    renderer: names ? probe.getParameter(names.UNMASKED_RENDERER_WEBGL) : "unknown",
    animationRate: animationSeconds > 0 ? intervals.length / animationSeconds : 0,
    videoRate: videoSeconds > 0 ? (presentedLast - presentedFirst) / videoSeconds : 0,
    intervalP95Ms: percentile(intervals, 0.95),
    dropped,
    shown,
    glassShown,
    measuredFrames: perFrame.size,
    disjoint,
    gpu: spread("gpuMs"),
    processor: spread("processorMs"),
  };
}

export function playWithFill(page, options) {
  return page.evaluate(playInPage, {
    filled: false, filter: "", filters: {}, glass: false, warmupMs: 2000, measureMs: 5000, timed: false, ...options,
  });
}

async function measureGraphicsTime() {
  const playwright = process.env.LUX_PLAYWRIGHT_PATH
    ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
    : await import("playwright");
  const clip = await encodeClip({ width: 1920, height: 800, rate: 60, seconds: 14 });
  const module = await readFile(fileURLToPath(new URL("../../../web/ambient_fill.mjs", import.meta.url)));
  const stylesheet = "html,body{margin:0;background:#000}#stage{position:relative}#surface{position:absolute;inset:0}" +
    "#surface>video,#picture{position:absolute;inset:0;width:100%;height:100%;object-fit:contain}";
  const markup = "<!doctype html><html lang=\"en\"><head><title>ambient</title>" +
    "<link rel=\"stylesheet\" href=\"/page.css\"></head><body><div id=\"stage\"><div id=\"surface\">" +
    "<video muted playsinline hidden></video><canvas id=\"picture\"></canvas></div></div></body></html>";
  const files = new Map([
    ["/ambient_fill.mjs", ["text/javascript", module]],
    ["/page.css", ["text/css", stylesheet]],
    ["/clip.webm", ["video/webm", clip]],
    ["/", ["text/html", markup]],
  ]);
  const server = createServer((request, response) => {
    const file = files.get(request.url.split("?")[0]);
    if (file === undefined) {
      response.writeHead(404).end();
      return;
    }
    response.writeHead(200, {
      "content-type": file[0], "content-length": Buffer.byteLength(file[1]),
      "content-security-policy": "default-src 'self'",
    }).end(file[1]);
  });
  await new Promise((done, fail) => {
    server.once("error", fail);
    server.listen(0, "127.0.0.1", done);
  });
  const browser = await playwright.chromium.launch({
    headless: true,
    args: ["--use-angle=metal", "--enable-gpu", "--enable-webgl-developer-extensions"],
  });
  try {
    const rows = [];
    for (const [width, height] of [[1920, 1080], [3840, 2160]]) {
      for (const [name, filter, filters] of [
        ["no filter", "", {}],
        ["25% blur", "soft", { soft: { operations: [{ op: "blur", radius_percent: 25 }] } }],
      ]) {
        const page = await browser.newPage({ viewport: { width, height } });
        await page.goto(`http://127.0.0.1:${server.address().port}/`);
        const result = await playWithFill(page, {
          filled: true, filter, filters, timed: true, measureMs: 10_000,
        });
        await page.close();
        rows.push({ box: `${width}x${height}`, filter: name, ...result });
      }
    }
    console.log(JSON.stringify({ browser: browser.version(), processors: cpus().length, rows }, null, 2));
  } finally {
    await browser.close();
    server.close();
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  await measureGraphicsTime();
}
