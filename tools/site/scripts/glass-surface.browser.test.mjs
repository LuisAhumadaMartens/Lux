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

const repositoryRoot = fileURLToPath(new URL("../../../", import.meta.url));
const modules = new Set(["/ambient_fill.mjs", "/glass_surface.mjs", "/theme_values.mjs"]);
const fixtures = "test/fixtures/video_filter_parity.json";
const parity = JSON.parse(await readFile(resolve(repositoryRoot, fixtures), "utf8"));
const [width, height] = parity.box;
const stylesheet = `html,body{margin:0}
#backdrop{position:absolute;left:0;top:0;display:block}
.region{position:absolute;left:0;top:0;width:${width}px;height:${height}px}`;
const markup = "<!doctype html><html lang=\"en\"><head><title>glass</title>" +
  "<link rel=\"stylesheet\" href=\"/page.css\"></head><body>" +
  `<canvas id="backdrop" width="${width}" height="${height}"></canvas>` +
  "<div class=\"region\" data-region=\"bottom\"></div><video muted></video></body></html>";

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
  browser = await playwright.chromium.launch();
});

after(async () => {
  await browser?.close();
  await new Promise((resolveClose) => server.close(resolveClose));
});

function themeOperations(stack) {
  return stack.map((operation) => {
    if (operation.color === undefined) return operation;
    const [red, green, blue, alpha] = operation.color.map((channel) => channel / 255);
    return { ...operation, color: { space: "srgb", red, green, blue, alpha } };
  });
}

function allowance(item, expected) {
  const noise = item.stack.find(({ op }) => op === "noise")?.amount ?? 0;
  const distance = Math.min(Math.abs(2 * expected / 255 - 1) + 2 * noise, 1);
  return item.tolerance + noise * 255 * distance;
}

async function draw(page, item) {
  const colours = item.source === "halves" ? parity.halves.rgb : [parity.solid.rgb, parity.solid.rgb];
  await page.evaluate(async ({ operations, sides, size: [boxWidth, boxHeight] }) => {
    const { GLASS_STYLE, GlassSurfaces, glassRecipe } = await import("/glass_surface.mjs");
    const sheet = new CSSStyleSheet();
    sheet.replaceSync(GLASS_STYLE);
    document.adoptedStyleSheets = [sheet];
    const painter = document.getElementById("backdrop").getContext("2d");
    sides.forEach(([red, green, blue], side) => {
      painter.fillStyle = `rgb(${red} ${green} ${blue})`;
      painter.fillRect(side * boxWidth / 2, 0, boxWidth / 2, boxHeight);
    });
    const node = document.querySelector(".region");
    const recipe = glassRecipe({ kind: "glass", filter: "parity" }, { parity: { operations } });
    const surfaces = new GlassSurfaces({
      video: document.querySelector("video"), setting: () => undefined, highContrast: () => false,
    });
    surfaces.show([{ node, recipe, fallback: null }]);
    await new Promise((painted) => requestAnimationFrame(() => requestAnimationFrame(painted)));
  }, { operations: themeOperations(item.stack), sides: colours, size: parity.box });
  return decodePng(await page.screenshot({ scale: "css", caret: "initial" }));
}

for (const item of parity.cases) {
  test(`glass draws ${item.name} as the presenters do`, async () => {
    const page = await browser.newPage({ viewport: { width, height }, deviceScaleFactor: 1 });
    try {
      const errors = [];
      page.on("pageerror", (error) => errors.push(error.message));
      await page.addInitScript(() => {
        globalThis.violations = [];
        document.addEventListener("securitypolicyviolation", (event) => {
          globalThis.violations.push(`${event.violatedDirective} ${event.blockedURI}`);
        });
      });
      await page.goto(origin);
      const image = await draw(page, item);
      const revealsBackdrop = item.stack.some(({ op }) => op === "opacity");
      for (const [x, y, ...filtered] of item.points) {
        const wanted = revealsBackdrop ? parity.solid.rgb : filtered;
        const actual = image.pixel(x, y).slice(0, 3);
        wanted.forEach((expected, channel) => {
          assert.ok(Math.abs(actual[channel] - expected) <= allowance(item, expected),
            `${item.name} at ${x},${y}: ${actual} for ${wanted}`);
          const shift = expected - parity.solid.rgb[channel];
          if (item.name === "noise" && Math.abs(shift) > item.tolerance) {
            assert.equal(Math.sign(actual[channel] - parity.solid.rgb[channel]), Math.sign(shift),
              `${item.name} at ${x},${y} moves the wrong way`);
          }
        });
      }
      assert.deepEqual(errors, []);
      assert.deepEqual(await page.evaluate(() => globalThis.violations), []);
    } finally {
      await page.close();
    }
  });
}
