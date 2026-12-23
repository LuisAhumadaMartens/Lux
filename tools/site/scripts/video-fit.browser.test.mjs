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
const margin = 4;
const tolerance = 8;
const quadrants = [
  [255, 0, 0],
  [0, 255, 0],
  [0, 0, 255],
  [255, 255, 0],
];
const pictures = [
  { name: "4:3", width: 160, height: 120, ratio: [4, 3] },
  { name: "21:9", width: 224, height: 96, ratio: [21, 9] },
];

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
      "<!doctype html><html lang=\"en\"><head><title>fit</title>" +
      "<style>html,body{margin:0;background:#000}canvas{display:block}</style></head>" +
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

async function render(page, picture, fit) {
  return page.evaluate(async ({ picture, fit, colours, box }) => {
    const { CanvasPresenter } = await import("/canvas_presenter.mjs");
    const source = document.createElement("canvas");
    source.width = picture.width;
    source.height = picture.height;
    const paint = source.getContext("2d");
    for (let row = 0; row < 2; ++row) {
      for (let column = 0; column < 2; ++column) {
        const [red, green, blue] = colours[(row * 2) + column];
        paint.fillStyle = `rgb(${red},${green},${blue})`;
        paint.fillRect(column * picture.width / 2, row * picture.height / 2,
          picture.width / 2, picture.height / 2);
      }
    }
    const frames = new Map([[1, source]]);
    const presenter = new CanvasPresenter({
      canvas: document.getElementById("stage"),
      frameRegistry: { get: (id) => frames.get(id) },
      onTick() {},
      onRestored() {},
      devicePixelRatio: () => 1,
    });
    if (!presenter.start()) return null;
    presenter.setFit(fit);
    const drawn = presenter.draw(1, picture.ratio[0], picture.ratio[1]);
    const copy = document.createElement("canvas");
    copy.width = box.width;
    copy.height = box.height;
    const reader = copy.getContext("2d");
    reader.drawImage(document.getElementById("stage"), 0, 0);
    const data = reader.getImageData(0, 0, box.width, box.height).data;
    presenter.stop();
    return { drawn, pixels: Array.from(data) };
  }, { picture, fit, colours: quadrants, box: { width: boxWidth, height: boxHeight } });
}

function expectedPlacement(picture, fit) {
  const scaleX = boxWidth / picture.ratio[0];
  const scaleY = boxHeight / picture.ratio[1];
  let widthScale = Math.min(scaleX, scaleY);
  let heightScale = widthScale;
  if (fit === "cover") {
    widthScale = Math.max(scaleX, scaleY);
    heightScale = widthScale;
  } else if (fit === "stretch") {
    widthScale = scaleX;
    heightScale = scaleY;
  }
  const width = picture.ratio[0] * widthScale;
  const height = picture.ratio[1] * heightScale;
  return { left: (boxWidth - width) / 2, top: (boxHeight - height) / 2, width, height };
}

for (const picture of pictures) {
  for (const fit of ["contain", "cover", "stretch"]) {
    test(`a ${picture.name} picture in a 16:9 box looks right with fit ${fit}`, async () => {
      const page = await browser.newPage({ viewport: { width: boxWidth, height: boxHeight } });
      const errors = [];
      page.on("pageerror", (error) => errors.push(error.message));
      try {
        await page.goto(origin);
        const result = await render(page, picture, fit);
        assert.notEqual(result, null, "the presenter could not start");
        assert.equal(result.drawn, true);
        const placed = expectedPlacement(picture, fit);
        let checked = 0;
        for (let y = 2; y < boxHeight; y += 7) {
          for (let x = 2; x < boxWidth; x += 7) {
            const u = (x + 0.5 - placed.left) / placed.width;
            const v = (y + 0.5 - placed.top) / placed.height;
            const nearEdge = [
              x + 0.5 - placed.left,
              x + 0.5 - (placed.left + placed.width),
              y + 0.5 - placed.top,
              y + 0.5 - (placed.top + placed.height),
              (u - 0.5) * placed.width,
              (v - 0.5) * placed.height,
            ].some((distance) => Math.abs(distance) < margin);
            if (nearEdge) continue;
            const inside = u >= 0 && u < 1 && v >= 0 && v < 1;
            const expected = inside ? quadrants[(v >= 0.5 ? 2 : 0) + (u >= 0.5 ? 1 : 0)] : [0, 0, 0];
            const offset = ((y * boxWidth) + x) * 4;
            for (let channel = 0; channel < 3; ++channel) {
              assert.ok(
                Math.abs(result.pixels[offset + channel] - expected[channel]) <= tolerance,
                `pixel ${x},${y} channel ${channel}: ${result.pixels[offset + channel]} against ${expected[channel]}`);
            }
            ++checked;
          }
        }
        assert.ok(checked > 400, `only ${checked} pixels were checked`);
        assert.deepEqual(errors, []);
      } finally {
        await page.close();
      }
    });
  }
}
