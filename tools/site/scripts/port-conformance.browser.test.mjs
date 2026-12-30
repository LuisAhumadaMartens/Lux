import assert from "node:assert/strict";
import { mkdir, readdir, readFile, rm, writeFile } from "node:fs/promises";
import { createServer } from "node:http";
import { resolve } from "node:path";
import { after, before, test } from "node:test";
import { pathToFileURL } from "node:url";

const enabled = process.env.LUX_TEST_WASM_PORT_CONFORMANCE === "1";
const reportDirectory = process.env.LUX_CONFORMANCE_REPORT_DIR;

const buildDirectory = new URL(
  `${pathToFileURL(resolve(process.env.LUX_WASM_BUILD_DIR || "../../build/wasm-debug"))}/`);

let browser;
let server;
let origin;
const files = new Map();
const fixtures = new Map();

function sendFixture(request, response, fixture) {
  const headers = {
    "accept-ranges": fixture.ranged ? "bytes" : "none",
    "cache-control": "no-store",
    "content-type": "video/mp4"
  };
  const range = fixture.ranged && /^bytes=(\d+)-(\d*)$/.exec(request.headers.range || "");
  if (!range) {
    response.writeHead(fixture.status, { ...headers, "content-length": fixture.body.length }).end(fixture.body);
    return;
  }
  const size = fixture.body.length;
  const first = Number(range[1]);
  const last = Math.min(range[2] === "" ? size - 1 : Number(range[2]), size - 1);
  if (first >= size || last < first) {
    response.writeHead(416, { ...headers, "content-range": `bytes */${size}` }).end();
    return;
  }
  response.writeHead(206, { ...headers, "content-range": `bytes ${first}-${last}/${size}` })
    .end(fixture.body.subarray(first, last + 1));
}

async function setup() {
  if (!enabled) return;

  if (reportDirectory) {
    await Promise.all(paths.map(path => rm(resolve(reportDirectory, `${path}.json`), { force: true })));
  }
  for (const [extension, type] of [["mjs", "text/javascript"], ["wasm", "application/wasm"]]) {
    const name = `web_port_conformance.${extension}`;
    files.set(`/${name}`, { type, data: await readFile(new URL(`test/wasm/${name}`, buildDirectory)) });
  }
  const web = new URL("../../../web/", import.meta.url);
  for (const name of await readdir(web)) {
    if (name.endsWith(".mjs") && !name.endsWith(".test.mjs")) {
      files.set(`/web/${name}`, { type: "text/javascript", data: await readFile(new URL(name, web)) });
    }
  }
  server = createServer((request, response) => {
    const file = files.get(request.url);
    const fixture = fixtures.get(request.url);
    if (file) {
      response.writeHead(200, { "content-type": file.type }).end(file.data);
    } else if (fixture?.unreachable) {
      request.socket.destroy();
    } else if (fixture) {
      sendFixture(request, response, fixture);
    } else if (request.url === "/") {
      response.writeHead(200, { "content-type": "text/html" }).end("<!doctype html>");
    } else {
      response.writeHead(404).end();
    }
  });
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  const playwright = process.env.LUX_PLAYWRIGHT_PATH
    ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
    : await import("playwright");
  browser = await playwright.chromium.launch({
    headless: true,
    args: ["--autoplay-policy=no-user-gesture-required"]
  });
}

after(async () => {
  await browser?.close();
  server?.closeAllConnections();
  await new Promise(resolveClose => server ? server.close(resolveClose) : resolveClose());
});

function watchAudioWorklet() {
  const Original = globalThis.AudioWorkletNode;
  if (!Original) return;
  let nodes = 0;
  let latest;
  globalThis.AudioWorkletNode = class extends Original {
    constructor(context, name, options) {
      super(context, name, options);
      const watched = { context, demands: 0, demand: null, at: 0 };
      nodes += 1;
      latest = watched;
      this.port.addEventListener("message", ({ data }) => {
        if (data?.type !== "demand") return;
        watched.demands += 1;
        watched.demand = data;
        watched.at = performance.now();
      });
    }
  };
  globalThis.describeLuxAudio = () => {
    if (!latest) return "no audio worklet node";
    const { context, demands, demand, at } = latest;
    return JSON.stringify({
      nodes,
      contextState: context.state,
      contextTime: context.currentTime,
      demands,
      lastDemand: demand && {
        ageMs: Math.round(performance.now() - at),
        framesQueued: demand.framesQueued,
        framesWanted: demand.framesWanted,
        underrunFrames: demand.underrunFrames,
        contextTime: demand.contextTime
      }
    });
  };
}

async function run(filter) {
  const page = await browser.newPage();
  try {
    await page.addInitScript(watchAudioWorklet);
    await page.goto(origin);
    await page.mouse.click(1, 1);
    await page.exposeFunction("registerHttpFixture", (status, bytes, unreachable, ranged) => {
      const path = `/conformance-fixtures/${fixtures.size + 1}`;
      fixtures.set(path, { status, body: Buffer.from(bytes), unreachable, ranged });
      return `${origin}${path}`;
    });
    page.on("console", message => {
      if (process.env.LUX_CONFORMANCE_CONSOLE === "1") {
        process.stdout.write(`${message.text()}\n`);
      }
    });
    const crashed = page.waitForEvent("pageerror", { timeout: 0 }).then(error => { throw error; });
    const result = page.evaluate(async testFilter => {
      const { offerMediaOutput } = await import("/web/media_output.mjs");
      const { default: createModule } = await import("/web_port_conformance.mjs");
      const output = [];
      const print = line => {
        output.push(line);
        console.log(line);
      };
      let video;
      let canvas;
      const module = await createModule({
        print,
        printErr: print,
        registerHttpFixture: globalThis.registerHttpFixture,
        offerOutputs: preferredOutputPath => {
          video = document.createElement("video");
          canvas = document.createElement("canvas");
          canvas.width = 640;
          canvas.height = 360;
          document.body.append(video, canvas);
          const options = offerMediaOutput(module, video);
          options.preferredOutputPath = preferredOutputPath;
          module.LuxFrameOutputs.offerCanvas(canvas, video);
        },
        releaseOutputs: () => {
          module.LuxMediaOutputs?.discard();
          module.LuxFrameOutputs?.discardCanvas();
          video?.remove();
          canvas?.remove();
        }
      });
      const status = await module.ccall("RunPortConformance", "number", ["string"], [testFilter], { async: true });
      const json = module.FS.readFile("/conformance.json", { encoding: "utf8" });
      return { status, log: output.join("\n"), json };
    }, filter);
    return await Promise.race([result, crashed]);
  } finally {
    await page.close();
  }
}

const excluded = {
  MediaSource: [],
  WebCodecs: []
};

function filterFor(path, exclusions) {
  const names = exclusions.map(({ name }) => name);
  return names.length ? `Web/*.*/${path}-${names.join(":")}` : `Web/*.*/${path}`;
}

const paths = Object.keys(excluded);
const options = { skip: !enabled, timeout: 900000 };
before(setup);

async function check(filter, expectedPaths, exclusions = []) {
  const { status, log, json } = await run(filter);
  const report = JSON.parse(json);
  const names = report.ports.map(port => port.name);
  assert.ok(names.length > 0, log);
  assert.equal(new Set(names).size, names.length, json);
  assert.ok(names.every(name => expectedPaths.includes(name)), json);
  if (expectedPaths.length === 1) {
    assert.deepEqual(names, expectedPaths, json);
  }
  if (reportDirectory) {
    const directory = resolve(reportDirectory);
    await mkdir(directory, { recursive: true });
    for (const port of report.ports) {
      const result = { ...report, ports: [port], browser: { filter, exclusions } };
      await writeFile(resolve(directory, `${port.name}.json`), JSON.stringify(result, null, 2) + "\n");
    }
  }
  assert.equal(status, 0, log);
  for (const port of report.ports) {
    assert.ok(port.tests.some(entry => entry.result === "passed"), json);
    assert.deepEqual(port.tests.filter(entry => !["passed", "skipped"].includes(entry.result)), []);
  }
}

const customFilter = process.env.LUX_CONFORMANCE_FILTER;
if (customFilter) {
  test("the web port passes the selected Penumbra conformance cases", options, async () => {
    await check(customFilter, paths);
  });
} else {
  for (const path of paths) {
    test(`the web port passes the Penumbra conformance kit on the ${path} path`, options, async context => {
      const exclusions = excluded[path].map(([name, issue]) => ({
        name: `Web/${name}/${path}`,
        issue: `https://github.com/LuisAhumadaMartens/Lux/issues/${issue}`
      }));
      for (const { name, issue } of exclusions) {
        context.diagnostic(`excluded ${name}: ${issue}`);
      }
      await check(filterFor(path, exclusions), [path], exclusions);
    });
  }
}
