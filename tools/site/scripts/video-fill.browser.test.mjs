import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { resolve } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}

const repositoryRoot = fileURLToPath(new URL("../../../", import.meta.url));
const boxWidth = 320;
const boxHeight = 180;
const tolerance = 3;
const picture = { width: 160, height: 120, ratio: [4, 3] };
const fills = [
  { name: "black", rgba: [0, 0, 0, 255] },
  { name: "teal", rgba: [0, 128, 128, 255] },
  { name: "orange", rgba: [255, 64, 0, 255] },
];
const letterbox = [[2, 2], [2, 90], [2, 177], [37, 90], [282, 90], [317, 2], [317, 177]];
const picturePoints = [[100, 45], [220, 45], [100, 135], [220, 135]];

let browser;
let server;
let origin;

before(async () => {
  server = createServer(async (request, response) => {
    if (request.url.split("?")[0] === "/canvas_presenter.mjs") {
      response.writeHead(200, { "content-type": "text/javascript" })
        .end(await readFile(resolve(repositoryRoot, "web/canvas_presenter.mjs")));
      return;
    }
    response.writeHead(200, { "content-type": "text/html" }).end(
      "<!doctype html><html lang=\"en\"><head><title>fill</title>" +
      "<style>html,body{margin:0;background:#fff}canvas{display:block}</style></head>" +
      "<body><canvas id=\"stage\" style=\"width:320px;height:180px\"></canvas></body></html>");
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

async function render(page, rgba, points) {
  return page.evaluate(async ({ picture, rgba, points, box }) => {
    const { CanvasPresenter } = await import("/canvas_presenter.mjs");
    const source = document.createElement("canvas");
    source.width = picture.width;
    source.height = picture.height;
    const paint = source.getContext("2d");
    paint.fillStyle = "rgb(255,255,255)";
    paint.fillRect(0, 0, picture.width, picture.height);
    const frames = new Map([[1, source]]);
    const presenter = new CanvasPresenter({
      canvas: document.getElementById("stage"),
      frameRegistry: { get: (id) => frames.get(id) },
      onTick() {},
      onRestored() {},
      devicePixelRatio: () => 1,
    });
    if (!presenter.start()) return null;
    presenter.setFill(((rgba[0] << 24) | (rgba[1] << 16) | (rgba[2] << 8) | rgba[3]) >>> 0);
    const drawn = presenter.draw(1, picture.ratio[0], picture.ratio[1]);
    const copy = document.createElement("canvas");
    copy.width = box.width;
    copy.height = box.height;
    const reader = copy.getContext("2d");
    reader.drawImage(document.getElementById("stage"), 0, 0);
    const read = (x, y) => Array.from(reader.getImageData(x, y, 1, 1).data);
    const result = { drawn, samples: points.map(([x, y]) => read(x, y)) };
    presenter.stop();
    return result;
  }, { picture, rgba, points, box: { width: boxWidth, height: boxHeight } });
}

for (const fill of fills) {
  test(`the letterbox of a 4:3 picture in a 16:9 box is ${fill.name}`, async () => {
    const page = await browser.newPage({ viewport: { width: boxWidth, height: boxHeight } });
    const errors = [];
    page.on("pageerror", (error) => errors.push(error.message));
    try {
      await page.goto(origin);
      const result = await render(page, fill.rgba, [...letterbox, ...picturePoints]);
      assert.notEqual(result, null, "the presenter could not start");
      assert.equal(result.drawn, true);
      result.samples.slice(0, letterbox.length).forEach((pixel, index) => {
        for (let channel = 0; channel < 3; ++channel) {
          assert.ok(
            Math.abs(pixel[channel] - fill.rgba[channel]) <= tolerance,
            `letterbox ${letterbox[index]} channel ${channel}: ${pixel[channel]} against ${fill.rgba[channel]}`);
        }
      });
      result.samples.slice(letterbox.length).forEach((pixel, index) => {
        assert.deepEqual(pixel.slice(0, 3), [255, 255, 255], `picture ${picturePoints[index]}`);
      });
      assert.deepEqual(errors, []);
    } finally {
      await page.close();
    }
  });
}
