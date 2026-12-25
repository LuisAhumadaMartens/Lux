import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { resolve } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";
import { encodeClip, frameRateShortfalls, playWithFill } from "./ambient-fill-cadence.mjs";
import { decodePng } from "./png-pixels.mjs";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}

const repositoryRoot = fileURLToPath(new URL("../../../", import.meta.url));
const modules = new Set(["/ambient_fill.mjs", "/canvas_presenter.mjs"]);
const fillColour = [0, 0, 255];
const stylesheet = `html,body{margin:0;background:#fff}
#stage{position:relative;width:320px;height:180px;background:rgb(0,0,255)}
#surface{position:absolute;inset:0}
#surface>video,#picture{position:absolute;inset:0;width:100%;height:100%;object-fit:contain}`;
const markup = "<!doctype html><html lang=\"en\"><head><title>ambient</title>" +
  "<link rel=\"stylesheet\" href=\"/page.css\"></head><body><div id=\"stage\"><div id=\"surface\">" +
  "<video muted playsinline hidden></video><canvas id=\"picture\"></canvas></div></div></body></html>";

let browser;
let server;
let origin;
let clip;

before(async () => {
  server = createServer(async (request, response) => {
    const path = request.url.split("?")[0];
    if (modules.has(path)) {
      response.writeHead(200, { "content-type": "text/javascript" })
        .end(await readFile(resolve(repositoryRoot, `web${path}`)));
      return;
    }
    if (path === "/page.css") {
      response.writeHead(200, { "content-type": "text/css" }).end(stylesheet);
      return;
    }
    if (path === "/clip.webm" && clip !== undefined) {
      response.writeHead(200, { "content-type": "video/webm", "content-length": clip.length }).end(clip);
      return;
    }
    response.writeHead(200, { "content-type": "text/html", "content-security-policy": "default-src 'self'" })
      .end(markup);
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
  await new Promise((resolveClose) => server.close(resolveClose));
});

async function withPage(body, viewport = { width: 320, height: 180 }) {
  const page = await browser.newPage({ viewport });
  const errors = [];
  page.on("pageerror", (error) => errors.push(error.message));
  try {
    await page.goto(origin);
    await body(page);
    assert.deepEqual(errors, []);
    assert.deepEqual(await page.evaluate(() => globalThis.violations ?? []), []);
  } finally {
    await page.close();
  }
}

async function start(page, { output, filter = "", filters }) {
  return page.evaluate(async ({ output, filter, filters }) => {
    globalThis.violations = [];
    document.addEventListener("securitypolicyviolation", (event) => globalThis.violations.push(event.violatedDirective));
    const { AmbientFill } = await import("/ambient_fill.mjs");
    const { CanvasPresenter } = await import("/canvas_presenter.mjs");
    const source = document.createElement("canvas");
    source.width = 160;
    source.height = 120;
    const paint = source.getContext("2d");
    const stripes = () => {
      paint.fillStyle = "rgb(255,0,0)";
      paint.fillRect(0, 0, 160, 60);
      paint.fillStyle = "rgb(0,255,0)";
      paint.fillRect(0, 60, 160, 60);
    };
    stripes();
    const surface = document.getElementById("surface");
    const video = surface.querySelector("video");
    const picture = document.getElementById("picture");
    let playing = false;
    const ambient = new AmbientFill({
      surface, video, picture,
      setting: (key) => (key === "ui.video.fill.filter" ? filter : undefined),
      filters: () => filters,
      playing: () => playing,
      droppedFrames: () => 0,
      fit: () => "contain",
    }, { PressureObserver: undefined });
    let draw;
    if (output === "canvas") {
      video.hidden = true;
      const presenter = new CanvasPresenter({
        canvas: picture,
        frameRegistry: { get: () => source },
        onTick() {},
        onRestored() {},
        devicePixelRatio: () => 1,
      });
      if (!presenter.start()) return "no canvas";
      presenter.setFill(0x0000ffff);
      draw = () => presenter.draw(1, 4, 3);
    } else {
      if (typeof source.captureStream !== "function") return "no capture";
      picture.hidden = true;
      video.hidden = false;
      video.srcObject = source.captureStream(30);
      playing = true;
      setInterval(stripes, 30);
      video.play().catch(() => {});
      draw = () => true;
    }
    ambient.setRequested(true);
    draw();
    globalThis.fixture = { ambient, video, draw };
    return "ready";
  }, { output, filter, filters }).then(async (result) => {
    if (result === "ready" && output === "video") {
      await page.waitForFunction(() => globalThis.fixture.video.readyState >= 2);
    }
    return result;
  });
}

async function pixels(page, points) {
  await page.evaluate(() => globalThis.fixture.draw());
  const reported = await page.evaluate(() => globalThis.violations.length);
  const image = decodePng(await page.screenshot({ scale: "css", caret: "initial" }));
  await page.evaluate((length) => { globalThis.violations.length = length; }, reported);
  return points.map(([x, y]) => image.pixel(x, y));
}

async function eventually(page, points, check) {
  const deadline = Date.now() + 10_000;
  for (;;) {
    const samples = await pixels(page, points);
    try {
      check(samples);
      return;
    } catch (error) {
      if (Date.now() > deadline) throw error;
    }
    await page.waitForTimeout(50);
  }
}

function near(actual, expected, tolerance, label) {
  expected.forEach((value, channel) => {
    assert.ok(Math.abs(actual[channel] - value) <= tolerance,
      `${label} channel ${channel}: ${actual} against ${expected}`);
  });
}

const sides = [[8, 30], [312, 30], [8, 150], [312, 150]];

async function assertFill(page, label) {
  await eventually(page, sides, (samples) => {
    samples.forEach((pixel, index) => near(pixel, fillColour, 8, `${label} ${sides[index]}`));
  });
}

async function assertCopy(page, label) {
  await eventually(page, sides, ([topLeft, topRight, bottomLeft, bottomRight]) => {
    near(topLeft, [255, 0, 0], 24, `${label} top left`);
    near(topRight, [255, 0, 0], 24, `${label} top right`);
    near(bottomLeft, [0, 255, 0], 24, `${label} bottom left`);
    near(bottomRight, [0, 255, 0], 24, `${label} bottom right`);
  });
}

for (const output of ["canvas", "video"]) {
  test(`the letterbox of the ${output} output shows a copy of the picture under default-src 'self'`, async (context) => {
    await withPage(async (page) => {
      const started = await start(page, { output });
      if (started === "no capture") {
        context.skip("this browser cannot capture a canvas stream");
        return;
      }
      assert.equal(started, "ready");
      await assertCopy(page, output);
      const [picture] = await pixels(page, [[160, 40]]);
      near(picture, [255, 0, 0], 24, "picture");
      const size = await page.evaluate(() => {
        const { canvas } = globalThis.fixture.ambient;
        return [canvas.width, canvas.height];
      });
      assert.ok(size[0] <= 256 && size[1] <= 256 && size[0] > 0, `${size}`);
    });
  });
}

test("protected media and accessibility preferences show the fill colour, then a fresh copy", async () => {
  await withPage(async (page) => {
    assert.equal(await start(page, { output: "canvas" }), "ready");
    await assertCopy(page, "clear");
    await page.emulateMedia({ reducedMotion: "reduce" });
    await assertFill(page, "reduced motion");
    await page.emulateMedia({ reducedMotion: "no-preference", contrast: "more" });
    await assertFill(page, "more contrast");
    await page.emulateMedia({ contrast: "no-preference" });
    await assertCopy(page, "restored");
    await page.evaluate(() => globalThis.fixture.video.dispatchEvent(new Event("encrypted")));
    await assertFill(page, "protected");
    await page.evaluate(() => globalThis.fixture.video.dispatchEvent(new Event("emptied")));
    await assertCopy(page, "next load");
  });
});

test("a theme blur stack softens the copy", async () => {
  const middle = [[8, 80], [8, 100]];
  await withPage(async (page) => {
    assert.equal(await start(page, { output: "canvas" }), "ready");
    await eventually(page, middle, ([above, below]) => {
      near(above, [255, 0, 0], 40, "sharp above");
      near(below, [0, 255, 0], 40, "sharp below");
    });
  });
  await withPage(async (page) => {
    const filters = { soft: { operations: [{ op: "blur", radius_percent: 20 }] } };
    assert.equal(await start(page, { output: "canvas", filter: "soft", filters }), "ready");
    await eventually(page, middle, ([above, below]) => {
      for (const [label, pixel] of [["above", above], ["below", below]]) {
        assert.ok(pixel[0] > 40 && pixel[1] > 40 && pixel[2] < 24, `${label} ${pixel}`);
      }
      assert.ok(above[0] > below[0] && above[1] < below[1], `${above} ${below}`);
    });
  });
});

const timed = process.env.LUX_AMBIENT_CADENCE === "1"
  ? {} : { skip: "set LUX_AMBIENT_CADENCE=1 to time playback, with ffmpeg installed and nothing else running" };

test("the ambient fill holds 60 frames per second over 1080p60", timed, async (context) => {
  clip = await encodeClip({ width: 1920, height: 1080, rate: 60, seconds: 10 });
  const filters = { soft: { operations: [{ op: "blur", radius_percent: 25 }] } };
  const viewport = { width: 1280, height: 800 };
  let shortfalls = [];
  for (let round = 1; round <= 3; round += 1) {
    const results = {};
    for (const [name, filled] of [["solid", false], ["ambient", true]]) {
      await withPage(async (page) => {
        results[name] = await playWithFill(page, { filled, filter: "soft", filters });
      }, viewport);
      const { animationRate, videoRate, intervalP95Ms, dropped, renderer } = results[name];
      context.diagnostic(`${browserName} on ${renderer}, round ${round} ${name}: ` +
        `${animationRate.toFixed(1)} animation frames/s, ` +
        `${videoRate.toFixed(1)} video frames/s, p95 interval ${intervalP95Ms.toFixed(1)} ms, ${dropped} dropped`);
    }
    shortfalls = frameRateShortfalls(results.solid, results.ambient);
    if (shortfalls.length === 0) return;
  }
  assert.deepEqual(shortfalls, []);
});
