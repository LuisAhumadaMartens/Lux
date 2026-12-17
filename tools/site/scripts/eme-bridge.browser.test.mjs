import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { resolve } from "node:path";
import { after, before, test } from "node:test";
import { pathToFileURL } from "node:url";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}

const keys = new Map([
  ["a7e61c373e219033c21091fa607bf3b8", "279926496a7f5d25da69f2b3b2799a7b"],
  ["00112233445566778899aabbccddeeff", "ffeeddccbbaa99887766554433221100"],
]);

const base64url = (hex) => Buffer.from(hex, "hex").toString("base64url");
const fromBase64url = (text) => Buffer.from(text, "base64url").toString("hex");

let browser;
let pageServer;
let frameServer;
let pageOrigin;
let frameOrigin;
const licences = [];

async function listen(server, host) {
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, host, resolveListen);
  });
  return `http://${host}:${server.address().port}`;
}

async function closeServer(server) {
  if (!server?.listening) return;
  server.closeAllConnections();
  await new Promise((resolveClose, reject) => server.close(error => error ? reject(error) : resolveClose()));
}

async function readBody(request) {
  const chunks = [];
  for await (const chunk of request) chunks.push(chunk);
  return Buffer.concat(chunks).toString("utf8");
}

before(async () => {
  const bridge = await readFile(new URL("../../../web/eme_bridge.mjs", import.meta.url));
  pageServer = createServer(async (request, response) => {
    const url = new URL(request.url, "http://localhost");
    if (url.pathname === "/eme_bridge.mjs") {
      response.writeHead(200, { "content-type": "text/javascript" }).end(bridge);
    } else if (url.pathname === "/licence" && request.method === "POST") {
      const message = JSON.parse(await readBody(request));
      licences.push({ kids: message.kids.map(fromBase64url).sort(), header: request.headers["x-lux-test"] ?? "" });
      const status = Number(url.searchParams.get("status") ?? 200);
      if (status !== 200) {
        response.writeHead(status).end();
        return;
      }
      const body = {
        keys: message.kids.map((kid) => ({ kty: "oct", kid, k: base64url(keys.get(fromBase64url(kid)) ?? "00") })),
        type: "temporary",
      };
      response.writeHead(200, { "content-type": "application/json" }).end(JSON.stringify(body));
    } else {
      response.writeHead(200, { "content-type": "text/html" }).end("<!doctype html>");
    }
  });
  frameServer = createServer((request, response) => {
    response.writeHead(200, { "content-type": "text/html" })
      .end(`<!doctype html><iframe id="player" src="${pageOrigin}/frame"></iframe>`);
  });
  pageOrigin = await listen(pageServer, "127.0.0.1");
  frameOrigin = (await listen(frameServer, "127.0.0.1")).replace("127.0.0.1", "localhost");
  browser = await playwright[browserName].launch({ headless: true });
});

after(async () => {
  await browser?.close();
  await closeServer(pageServer);
  await closeServer(frameServer);
});

async function openPage() {
  const page = await browser.newPage();
  await page.goto(pageOrigin);
  return page;
}

async function clearKeyOffered(page) {
  return page.evaluate(async () => {
    try {
      await navigator.requestMediaKeySystemAccess("org.w3.clearkey", [{
        initDataTypes: ["keyids"],
        videoCapabilities: [{ contentType: "video/webm; codecs=\"vp8\"" }],
      }]);
      return true;
    } catch {
      return false;
    }
  });
}

async function skipWithoutClearKey(t, page) {
  if (await clearKeyOffered(page)) return false;
  assert.equal(browserName, "webkit", `${browserName} must offer ClearKey`);
  t.skip("this WebKit build has no ClearKey CDM");
  return true;
}

const harness = async (path) => {
  const { EmeBridge } = await import("/eme_bridge.mjs");
  const kidToBase64url = (hex) => btoa(String.fromCharCode(...hex.match(/../g).map((pair) => parseInt(pair, 16))))
    .replaceAll("+", "-").replaceAll("/", "_").replaceAll("=", "");
  const state = { statuses: [], errors: [], selections: [] };
  const element = document.createElement("video");
  document.body.append(element);
  const bridge = new EmeBridge({
    element,
    keySystems: [{
      keySystem: "org.w3.clearkey",
      configurations: [{
        label: "clear_key",
        initDataTypes: ["keyids"],
        videoCapabilities: [
          { contentType: "video/webm; codecs=\"vp8\"" },
          { contentType: "video/mp4; codecs=\"avc1.42E01E\"" },
        ],
        sessionTypes: ["temporary"],
      }],
    }],
    initDataSource: "manifest",
    requestLicence: async ({ message }) => {
      const response = await fetch(path, {
        method: "POST",
        headers: { "content-type": "application/json", "x-lux-test": "licence" },
        body: message,
      });
      if (!response.ok) throw new Error(`licence server answered ${response.status}`);
      return response.arrayBuffer();
    },
    onKeyStatuses: (event) => state.statuses.push(event),
    onError: (error) => state.errors.push({ kind: error.kind, code: error.code }),
    onSelection: (selection) => state.selections.push({ ...selection }),
  });
  const keyIds = (...kids) => new TextEncoder().encode(JSON.stringify({ kids: kids.map(kidToBase64url) }));
  globalThis.eme = { bridge, element, state, keyIds };
};

async function setUp(page, path) {
  await page.evaluate(`(${harness.toString()})(${JSON.stringify(path)})`);
}

async function waitForUsable(page, kid) {
  await page.waitForFunction((keyId) => globalThis.eme.state.statuses.some(({ statuses }) =>
    statuses.some((entry) => entry.keyId === keyId && entry.status === "usable")), kid, { timeout: 10000 });
}

const [kidA, kidB] = keys.keys();

test("the ClearKey session lifecycle completes through the bridge", async (t) => {
  const page = await openPage();
  try {
    if (await skipWithoutClearKey(t, page)) return;
    licences.length = 0;
    await setUp(page, "/licence");
    const selection = await page.evaluate(async () => {
      await globalThis.eme.bridge.Attach();
      return { ...globalThis.eme.bridge.selection, attached: globalThis.eme.element.mediaKeys !== null };
    });
    assert.equal(selection.keySystem, "org.w3.clearkey");
    assert.equal(selection.attached, true);
    assert.equal(selection.videoRobustness, "");

    const first = await page.evaluate((kid) =>
      globalThis.eme.bridge.AddManifestInitData("keyids", globalThis.eme.keyIds(kid)), kidA);
    await waitForUsable(page, kidA);
    assert.deepEqual(licences, [{ kids: [kidA], header: "licence" }]);

    const second = await page.evaluate((kid) =>
      globalThis.eme.bridge.AddManifestInitData("keyids", globalThis.eme.keyIds(kid)), kidB);
    await waitForUsable(page, kidB);
    const again = await page.evaluate((kid) =>
      globalThis.eme.bridge.AddManifestInitData("keyids", globalThis.eme.keyIds(kid)), kidA);
    assert.notEqual(first, second);
    assert.equal(again, first);
    assert.equal(licences.length, 2);

    const closed = await page.evaluate(async () => {
      await globalThis.eme.bridge.Close();
      return {
        sessions: globalThis.eme.bridge.sessionCount,
        attached: globalThis.eme.element.mediaKeys !== null,
        errors: globalThis.eme.state.errors,
        selections: globalThis.eme.state.selections.length,
      };
    });
    assert.deepEqual(closed, { sessions: 0, attached: false, errors: [], selections: 1 });
  } finally {
    await page.close();
  }
});

test("a refused licence request is a 5006 licence_request error", async (t) => {
  const page = await openPage();
  try {
    if (await skipWithoutClearKey(t, page)) return;
    await setUp(page, "/licence?status=403");
    await page.evaluate(async (kid) => {
      await globalThis.eme.bridge.Attach();
      await globalThis.eme.bridge.AddManifestInitData("keyids", globalThis.eme.keyIds(kid));
    }, kidA);
    await page.waitForFunction(() => globalThis.eme.state.errors.length > 0, undefined, { timeout: 10000 });
    assert.deepEqual(await page.evaluate(() => globalThis.eme.state.errors), [{ kind: "licence_request", code: 5006 }]);
  } finally {
    await page.close();
  }
});

test("an iframe without encrypted-media fails with a 5002 permissions_policy error", async (t) => {
  if (browserName !== "chromium") {
    t.skip(`${browserName} does not enforce the encrypted-media permissions policy`);
    return;
  }
  const page = await browser.newPage();
  try {
    await page.goto(frameOrigin);
    const frame = await (await page.waitForSelector("#player")).contentFrame();
    await frame.waitForLoadState();
    await frame.evaluate(`(${harness.toString()})("/licence")`);
    const error = await frame.evaluate(async () => {
      try {
        await globalThis.eme.bridge.Attach();
        return null;
      } catch (caught) {
        return { kind: caught.kind, code: caught.code };
      }
    });
    assert.deepEqual(error, { kind: "permissions_policy", code: 5002 });
  } finally {
    await page.close();
  }
});
