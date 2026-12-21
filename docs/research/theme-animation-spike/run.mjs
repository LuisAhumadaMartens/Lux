import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const seconds = Number(process.env.LUX_SPIKE_SECONDS ?? "5");
if (seconds <= 0 || !Number.isFinite(seconds * 1000)) {
  throw new Error("LUX_SPIKE_SECONDS must be a positive, finite duration in seconds");
}
const counts = (process.env.LUX_SPIKE_COUNTS ?? "2,12").split(",").map(Number);
if (counts.some((count) => !Number.isSafeInteger(count) || count < 1)) {
  throw new Error("LUX_SPIKE_COUNTS must be a comma-separated list of positive integers");
}

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");

const directory = fileURLToPath(new URL(".", import.meta.url));
const types = { "/page.html": "text/html", "/page.css": "text/css", "/page.mjs": "text/javascript" };
const mediaTypes = { mp4: "video/mp4", webm: "video/webm" };
const mediaDirectory = process.env.LUX_SPIKE_MEDIA_DIR ? resolve(process.env.LUX_SPIKE_MEDIA_DIR) : null;
const mediaByEngine = { chromium: "media.webm", firefox: "media.webm", webkit: "media.mp4" };
const policy = "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; media-src 'self'";
const font = process.env.LUX_SPIKE_FONT ? (await readFile(resolve(process.env.LUX_SPIKE_FONT))).toString("base64") : null;

const server = createServer(async (request, response) => {
  const url = new URL(request.url, "http://127.0.0.1");
  const type = types[url.pathname];
  const mediaType = mediaTypes[url.pathname.split(".").at(-1)];
  if (mediaDirectory !== null && /^\/media\.(mp4|webm)$/.test(url.pathname)) {
    let data;
    try {
      data = await readFile(resolve(mediaDirectory, `.${url.pathname}`));
    } catch (error) {
      response.writeHead(error.code === "ENOENT" ? 404 : 500).end();
      return;
    }
    const range = /^bytes=(\d+)-(\d*)$/.exec(request.headers.range ?? "");
    if (range === null) {
      response.writeHead(200, { "content-type": mediaType, "accept-ranges": "bytes" }).end(data);
      return;
    }
    const first = Number(range[1]);
    const last = range[2] === "" ? data.length - 1 : Math.min(Number(range[2]), data.length - 1);
    if (first > last) {
      response.writeHead(416, { "content-range": `bytes */${data.length}` }).end();
      return;
    }
    response
      .writeHead(206, {
        "content-type": mediaType,
        "accept-ranges": "bytes",
        "content-range": `bytes ${first}-${last}/${data.length}`,
        "content-length": last - first + 1,
      })
      .end(data.subarray(first, last + 1));
    return;
  }
  if (type === undefined) {
    response.writeHead(404).end();
    return;
  }
  const headers = { "content-type": type, "cache-control": "no-store" };
  if (url.pathname === "/page.html" && url.searchParams.get("csp") === "1") {
    headers["content-security-policy"] = policy;
  }
  response.writeHead(200, headers).end(await readFile(resolve(directory, `.${url.pathname}`)));
});
await new Promise((resolveListen) => server.listen(0, "127.0.0.1", resolveListen));
const origin = `http://127.0.0.1:${server.address().port}`;

const engines = (process.env.LUX_SPIKE_ENGINES ?? "chromium,firefox,webkit").split(",");
const results = [];

for (const engine of engines) {
  const launch = { headless: process.env.LUX_SPIKE_HEADED !== "1" };
  if (engine === "chromium") {
    launch.args = ["--autoplay-policy=no-user-gesture-required", "--enable-gpu", "--use-angle=metal"];
  }
  if (engine === "firefox") {
    launch.firefoxUserPrefs = { "media.autoplay.default": 0 };
  }
  let browser;
  try {
    browser = await playwright[engine].launch(launch);
  } catch (error) {
    results.push({ engine, error: String(error).split("\n")[0] });
    continue;
  }
  for (const csp of [false, true]) {
    const context = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 2 });
    const page = await context.newPage();
    await page.goto(`${origin}/page.html?csp=${csp ? "1" : "0"}`);
    await page.waitForFunction(() => globalThis.luxAnimationSpike !== undefined);
    const result = await page.evaluate((options) => globalThis.luxAnimationSpike.run(options), {
      seconds: csp ? 0.3 : seconds,
      counts: csp ? [2] : counts,
      variants: csp ? ["idle"] : await page.evaluate(() => globalThis.luxAnimationSpike.variants),
      media: mediaDirectory === null ? null : `/${mediaByEngine[engine]}`,
      font,
    });
    results.push({ engine, version: browser.version(), csp, ...result });
    await context.close();
  }
  await browser.close();
}

server.close();
process.stdout.write(`${JSON.stringify(results, null, 2)}\n`);
