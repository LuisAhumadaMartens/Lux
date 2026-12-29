import { spawn } from "node:child_process";
import { readFileSync } from "node:fs";
import { createServer } from "node:http";
import { WebDriverPage, WebDriverSession, launchWebDriver } from "../tools/site/scripts/webdriver.mjs";

const server = createServer((request, response) => {
  const name = request.url.slice(1) || "page.html";
  let body;
  try {
    body = readFileSync(new URL(name.replace(/[^a-z0-9_.]/g, ""), import.meta.url));
  } catch {
    response.writeHead(404).end();
    return;
  }
  const type = name.endsWith(".mp4") ? "video/mp4" : "text/html";
  const range = /bytes=(\d+)-(\d*)/.exec(request.headers.range ?? "");
  const headers = { "content-type": type, "accept-ranges": "bytes" };
  if (!range) {
    response.writeHead(200, { ...headers, "content-length": body.length }).end(body);
    return;
  }
  const start = Number(range[1]);
  const end = range[2] ? Math.min(Number(range[2]), body.length - 1) : body.length - 1;
  response.writeHead(206, { ...headers, "content-length": end - start + 1,
    "content-range": `bytes ${start}-${end}/${body.length}` }).end(body.subarray(start, end + 1));
});
await new Promise((done) => server.listen(0, "127.0.0.1", done));
const { driver, endpoint } = await launchWebDriver(async () => ({
  driver: spawn("safaridriver", ["-p", "4799"], { stdio: "inherit" }), endpoint: "http://127.0.0.1:4799",
}), { attempts: 3 });
const session = await WebDriverSession.create(endpoint, { browserName: "safari", timeouts: { script: 60000 } }, { attempts: 3 });
console.log(`safari ${session.browserVersion}`);
const page = new WebDriverPage(session);
await page.goto(`http://127.0.0.1:${server.address().port}/`);
const steps = [
  ...["av1", "vp9", "h264", "opus"].map((name) => `support:${name}`),
  ...["av1", "vp9", "h264", "opus"].map((name) => `mse:${name}`),
  ...["av1", "vp9", "h264"].map((name) => `paired:${name}`),
  "native:progressive_av1", "native:h264",
];
for (const step of steps) {
  console.log(step, JSON.stringify(await page.evaluate((value) => globalThis.run(value), step)));
}
await session.end();
driver.kill();
server.close();
