import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { resolve } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";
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

async function withPage(body) {
  const page = await browser.newPage({ viewport: { width: 320, height: 180 } });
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

async function start(page, { output, filter = "", filters, effects = [] }) {
  return page.evaluate(async ({ output, filter, filters, effects }) => {
    globalThis.violations = [];
    document.addEventListener("securitypolicyviolation", (event) => globalThis.violations.push(event.violatedDirective));
    const { AmbientFill, VideoEffectRegistry } = await import("/ambient_fill.mjs");
    const registry = new VideoEffectRegistry();
    const checks = effects.map((effect) => registry.register(effect));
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
      effects: () => registry,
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
    const register = (effect) => {
      const check = registry.register(effect);
      ambient.refresh();
      return check;
    };
    globalThis.fixture = { ambient, video, draw, checks, register };
    return "ready";
  }, { output, filter, filters, effects }).then(async (result) => {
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

async function readFixture(name) {
  return JSON.parse(await readFile(resolve(repositoryRoot, `test/fixtures/${name}`), "utf8"));
}

function themeOperations(stack) {
  return stack.map((operation) => {
    if (operation.color === undefined) return operation;
    const [red, green, blue, alpha] = operation.color.map((channel) => channel / 255);
    return { ...operation, color: { space: "srgb", red, green, blue, alpha } };
  });
}

test("the WebGL colour pass matches every shared filter vector", async () => {
  const { tolerance, cases } = await readFixture("video_filter_vectors.json");
  const vectors = cases.map((vector) => ({ ...vector, stack: themeOperations(vector.stack) }));
  await withPage(async (page) => {
    const results = await page.evaluate(async (list) => {
      const { AmbientRenderer, ambientFilterStack } = await import("/ambient_fill.mjs");
      const canvas = document.createElement("canvas");
      const renderer = new AmbientRenderer(canvas);
      const gl = canvas.getContext("webgl2");
      return list.map(({ stack, input, position: [x, y], size: [width, height] }) => {
        const image = new ImageData(width, height);
        for (let offset = 0; offset < image.data.length; offset += 4) image.data.set(input, offset);
        const { operations } = ambientFilterStack("vector", { vector: { operations: stack } });
        const working = { width, height };
        const crop = { x: 0, y: 0, width: 1, height: 1 };
        if (!renderer.sample(0, image, { working, crop, radius: { x: 0, y: 0 }, operations })) return null;
        if (!renderer.composite({ working, under: null, over: 0, overOpacity: 1 })) return null;
        const pixel = new Uint8Array(4);
        gl.readPixels(x, height - 1 - y, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, pixel);
        return [...pixel];
      });
    }, vectors);
    assert.ok(results.length > 0);
    results.forEach((actual, index) => {
      const { name, expected, stack } = vectors[index];
      assert.ok(actual, name);
      const coverage = stack.length === 0 ? 1 : expected[3] / 255;
      near(actual, expected.map((value, channel) => (channel === 3 ? value : value * coverage)), tolerance, name);
    });
  });
});

async function startParity(page, parity, { source, stack }) {
  const { box, picture, fill, solid, halves } = parity;
  const colours = source === "halves" ? halves.rgb : [solid.rgb, solid.rgb];
  const filters = { parity: { operations: themeOperations(stack) }, plain: { operations: [] } };
  await page.evaluate(async ({ box, picture, fill, colours, filters }) => {
    globalThis.violations = [];
    const { AmbientFill } = await import("/ambient_fill.mjs");
    const { CanvasPresenter } = await import("/canvas_presenter.mjs");
    const stage = document.getElementById("stage");
    stage.style.width = `${box[0]}px`;
    stage.style.height = `${box[1]}px`;
    stage.style.background = `rgb(${fill.join(",")})`;
    const source = document.createElement("canvas");
    [source.width, source.height] = picture;
    const paint = source.getContext("2d");
    colours.forEach((colour, side) => {
      paint.fillStyle = `rgb(${colour.join(",")})`;
      paint.fillRect(side * source.width / 2, 0, source.width / 2, source.height);
    });
    const canvas = document.getElementById("picture");
    let filter = "parity";
    const ambient = new AmbientFill({
      surface: document.getElementById("surface"),
      video: Object.assign(document.querySelector("video"), { hidden: true }),
      picture: canvas,
      setting: (key) => (key === "ui.video.fill.filter" ? filter : undefined),
      filters: () => filters,
      playing: () => false,
      droppedFrames: () => 0,
      fit: () => "contain",
    }, { PressureObserver: undefined });
    const presenter = new CanvasPresenter({
      canvas,
      frameRegistry: { get: () => source },
      onTick() {},
      onRestored() {},
      devicePixelRatio: () => 1,
    });
    presenter.start();
    presenter.setFill(((fill[0] << 24) | (fill[1] << 16) | (fill[2] << 8) | 255) >>> 0);
    const draw = () => presenter.draw(1, 8, 3);
    ambient.setRequested(true);
    draw();
    globalThis.fixture = {
      ambient,
      draw,
      restyle: (name) => {
        filter = name;
        ambient.refresh();
      },
    };
  }, { box, picture, fill, colours, filters });
}

function assertPoints(points, tolerance, label) {
  return (samples) => samples.forEach((pixel, index) => {
    const [x, y, ...expected] = points[index];
    near(pixel, expected, tolerance, `${label} at ${x},${y}`);
  });
}

test("the letterbox of every filter operation matches the desktop player", async (context) => {
  const parity = await readFixture("video_filter_parity.json");
  assert.ok(parity.cases.length > 0);
  for (const item of parity.cases) {
    await context.test(item.name, async () => {
      await withPage(async (page) => {
        await startParity(page, parity, item);
        await eventually(page, item.points, assertPoints(item.points, item.tolerance, item.name));
      });
    });
  }
});

test("a new stack filters a paused picture again without a new frame", async () => {
  const parity = await readFixture("video_filter_parity.json");
  const item = parity.cases.find(({ name }) => name === "brightness");
  await withPage(async (page) => {
    await startParity(page, parity, item);
    await eventually(page, item.points, assertPoints(item.points, item.tolerance, "filtered"));
    await page.evaluate(() => globalThis.fixture.restyle("plain"));
    const plain = item.points.map(([x, y]) => [x, y, ...parity.solid.rgb]);
    const deadline = Date.now() + 10_000;
    for (;;) {
      const image = decodePng(await page.screenshot({ scale: "css", caret: "initial" }));
      try {
        assertPoints(plain, item.tolerance, "restyled")(plain.map(([x, y]) => image.pixel(x, y)));
        return;
      } catch (error) {
        if (Date.now() > deadline) throw error;
      }
      await page.waitForTimeout(50);
    }
  });
});

const effectHeader = `#version 300 es
precision highp float;
uniform sampler2D image;
uniform vec4 extent;
uniform vec4 parameters[4];
in vec2 position;
out vec4 colour;
`;
const effectName = "cat.lux.test.effect";
const paint = {
  name: effectName,
  passes: [{ fragment: `${effectHeader}void main() { colour = vec4(parameters[0].x, parameters[0].y, 0.25, 0.0); }` }],
  parameters: [{ name: "red" }, { name: "green", default: 0.5 }],
};
const paintColour = [255, 128, 64];
const effectFallback = [{ op: "brightness", amount: 0.5 }];

function effectFilters(parameters, fallback = effectFallback) {
  return { washed: { effect: { name: effectName, parameters }, operations: fallback } };
}

async function assertPaint(page, label) {
  await eventually(page, sides, (samples) => {
    samples.forEach((pixel, index) => near(pixel, paintColour, 8, `${label} ${sides[index]}`));
  });
}

async function assertFallback(page, label) {
  await eventually(page, sides, ([topLeft, topRight, bottomLeft, bottomRight]) => {
    near(topLeft, [128, 0, 0], 24, `${label} top left`);
    near(topRight, [128, 0, 0], 24, `${label} top right`);
    near(bottomLeft, [0, 128, 0], 24, `${label} bottom left`);
    near(bottomRight, [0, 128, 0], 24, `${label} bottom right`);
  });
}

async function startEffect(page, { parameters = { red: 1 }, effects = [paint], fallback } = {}) {
  const started = await start(page, {
    output: "canvas", filter: "washed", filters: effectFilters(parameters, fallback), effects,
  });
  assert.equal(started, "ready");
  return page.evaluate(() => globalThis.fixture.checks);
}

test("a registered effect draws its opaque pass with the theme's numbers and its own defaults", async () => {
  await withPage(async (page) => {
    assert.deepEqual(await startEffect(page), ["registered"]);
    await assertPaint(page, "registered");
    const [picture] = await pixels(page, [[160, 40]]);
    near(picture, [255, 0, 0], 24, "picture");
  });
});

test("a stack whose effect is not registered draws its fallback", async () => {
  await withPage(async (page) => {
    assert.deepEqual(await startEffect(page, { effects: [] }), []);
    await assertFallback(page, "unregistered");
  });
});

test("an effect that asks for a second pass is refused and its stack draws the fallback", async () => {
  await withPage(async (page) => {
    const twice = { ...paint, passes: [paint.passes[0], paint.passes[0]] };
    assert.deepEqual(await startEffect(page, { effects: [twice] }), ["passes"]);
    await assertFallback(page, "two passes");
  });
});

test("a theme that passes a parameter the effect does not declare gets the fallback", async () => {
  await withPage(async (page) => {
    assert.deepEqual(await startEffect(page, { parameters: { red: 1, hue: 0.5 } }), ["registered"]);
    await assertFallback(page, "undeclared parameter");
  });
});

test("an effect whose pass does not compile draws the fallback", async () => {
  await withPage(async (page) => {
    const broken = { ...paint, passes: [{ fragment: `${effectHeader}void main() { colour = missing; }` }] };
    assert.deepEqual(await startEffect(page, { effects: [broken] }), ["registered"]);
    await assertFallback(page, "broken pass");
  });
});

test("an effect registered after the theme replaces the fallback without a new frame", async () => {
  await withPage(async (page) => {
    assert.deepEqual(await startEffect(page, { effects: [] }), []);
    await assertFallback(page, "before");
    assert.equal(await page.evaluate((effect) => globalThis.fixture.register(effect), paint), "registered");
    assert.equal(await page.evaluate((effect) => globalThis.fixture.register(effect), paint), "duplicate");
    await assertPaint(page, "after");
  });
});

test("the pass reads the picture from its top-left corner, after the effect's own blur only", async () => {
  const middle = [[8, 80], [8, 100]];
  const copy = { name: effectName, passes: [{ fragment: `${effectHeader}void main() { colour = texture(image, position); }` }] };
  await withPage(async (page) => {
    const fallback = [{ op: "blur", radius_percent: 20 }, { op: "brightness", amount: 0.5 }];
    assert.deepEqual(await startEffect(page, { parameters: {}, effects: [copy], fallback }), ["registered"]);
    await assertCopy(page, "copy");
    await eventually(page, middle, ([above, below]) => {
      near(above, [255, 0, 0], 40, "sharp above");
      near(below, [0, 255, 0], 40, "sharp below");
    });
  });
  await withPage(async (page) => {
    const soft = { ...copy, blurPercent: 20 };
    assert.deepEqual(await startEffect(page, { parameters: {}, effects: [soft] }), ["registered"]);
    await eventually(page, middle, ([above, below]) => {
      for (const [label, pixel] of [["above", above], ["below", below]]) {
        assert.ok(pixel[0] > 40 && pixel[1] > 40 && pixel[2] < 24, `${label} ${pixel}`);
      }
      assert.ok(above[0] > below[0] && above[1] < below[1], `${above} ${below}`);
    });
  });
  await withPage(async (page) => {
    const ramp = {
      name: effectName,
      passes: [{ fragment: `${effectHeader}void main() { colour = vec4(position, gl_FragCoord.y / extent.y, 1.0); }` }],
    };
    assert.deepEqual(await startEffect(page, { parameters: {}, effects: [ramp] }), ["registered"]);
    await eventually(page, sides, (samples) => {
      samples.forEach((pixel, index) => {
        const [x, y] = sides[index];
        const down = Math.round(255 * y / 180);
        near(pixel, [Math.round(255 * x / 320), down, down], 8, `ramp ${sides[index]}`);
      });
    });
  });
});

test("the pass receives the working size, the box in backing pixels and sixteen numbers, and stays opaque", async () => {
  await withPage(async (page) => {
    const results = await page.evaluate(async ({ header, name }) => {
      const { AmbientRenderer, VideoEffectRegistry, ambientEffectPlan } = await import("/ambient_fill.mjs");
      const registry = new VideoEffectRegistry();
      const names = Array.from({ length: 16 }, (_, index) => `p${index}`);
      const register = (suffix, body) => registry.register({
        name: `${name}.${suffix}`,
        passes: [{ fragment: `${header}void main() { ${body} }` }],
        parameters: names.map((parameter) => ({ name: parameter })),
      });
      const checks = [
        register("extent", "colour = vec4(extent.xy / 255.0, extent.z / 2550.0, 0.0);"),
        register("box", "colour = vec4(extent.w / 2550.0, 0.0, 0.0, 0.5);"),
        register("first", "colour = vec4(parameters[0].xyz, 0.0);"),
        register("last", "colour = vec4(parameters[3].yzw, 0.0);"),
        register("middle", "colour = vec4(parameters[0].w, parameters[1].x, parameters[2].z, 0.0);"),
      ];
      const canvas = document.createElement("canvas");
      const renderer = new AmbientRenderer(canvas);
      const gl = canvas.getContext("webgl2");
      const working = { width: 64, height: 36 };
      const image = new ImageData(working.width, working.height);
      const parameters = Object.fromEntries(names.map((parameter, index) => [parameter, (index + 1) / 20]));
      const read = (suffix) => {
        const plan = ambientEffectPlan(
          { blur: 0, operations: [], effect: { name: `${name}.${suffix}`, parameters } }, registry);
        const sampled = renderer.sample(0, image, {
          working,
          crop: { x: 0, y: 0, width: 1, height: 1 },
          radius: { x: 0, y: 0 },
          effect: { description: plan.effect, values: plan.values, box: { width: 1280, height: 720 } },
        });
        if (!sampled || !renderer.composite({ working, under: null, over: 0, overOpacity: 1 })) return null;
        const pixel = new Uint8Array(4);
        gl.readPixels(3, 5, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, pixel);
        return [...pixel];
      };
      return { checks, pixels: ["extent", "box", "first", "last", "middle"].map(read) };
    }, { header: effectHeader, name: effectName });
    assert.deepEqual(results.checks, Array.from({ length: 5 }, () => "registered"));
    const scaled = (...values) => [...values.map((value) => Math.round(value * 255)), 255];
    const expected = [
      [64, 36, 128, 255],
      [72, 0, 0, 255],
      scaled(1 / 20, 2 / 20, 3 / 20),
      scaled(14 / 20, 15 / 20, 16 / 20),
      scaled(4 / 20, 5 / 20, 11 / 20),
    ];
    results.pixels.forEach((pixel, index) => {
      assert.ok(pixel, `case ${index}`);
      near(pixel, expected[index], 2, `case ${index}`);
      assert.equal(pixel[3], 255, `case ${index} alpha`);
    });
  });
});

test("an effect is compiled again for a restored context", async () => {
  await withPage(async (page) => {
    assert.deepEqual(await startEffect(page), ["registered"]);
    await assertPaint(page, "before the loss");
    const lost = await page.evaluate(async () => {
      const { canvas } = globalThis.fixture.ambient;
      const extension = canvas.getContext("webgl2").getExtension("WEBGL_lose_context");
      if (!extension) return false;
      const restored = new Promise((resolveRestored) => {
        canvas.addEventListener("webglcontextrestored", resolveRestored, { once: true });
      });
      canvas.addEventListener("webglcontextlost", () => setTimeout(() => extension.restoreContext(), 0), { once: true });
      extension.loseContext();
      await restored;
      return true;
    });
    if (!lost) return;
    await assertPaint(page, "after the restore");
  });
});
