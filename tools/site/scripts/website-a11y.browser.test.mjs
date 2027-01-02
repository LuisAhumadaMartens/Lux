import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { createRequire } from "node:module";
import { extname, join, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { pathToFileURL } from "node:url";

import { guidePath, guides } from "../src/website/guides.mjs";
import { languages } from "../src/website/languages.mjs";
import { policies, policyPath } from "../src/website/policies.mjs";

const siteDirectory = process.env.LUX_SITE_DIR ? resolve(process.env.LUX_SITE_DIR) : null;
const skip = siteDirectory === null && "set LUX_SITE_DIR to an assembled site";
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}

const axeSource = createRequire(import.meta.url).resolve("axe-core/axe.min.js");
const types = new Map([
  [".html", "text/html; charset=utf-8"], [".css", "text/css"], [".js", "text/javascript"], [".mjs", "text/javascript"],
  [".json", "application/json"], [".svg", "image/svg+xml"], [".png", "image/png"], [".ttf", "font/ttf"],
]);
const ruleTags = ["wcag2a", "wcag2aa", "wcag21a", "wcag21aa", "wcag22aa"];
const extraRules = ["empty-table-header", "landmark-unique"];
const views = [
  { name: "desktop light", width: 1280, scheme: "light" },
  { name: "desktop dark", width: 1280, scheme: "dark" },
  { name: "phone light", width: 360, scheme: "light" },
  { name: "phone dark", width: 360, scheme: "dark" },
];

let browser;
let server;
let origin;
let paths;

async function websitePaths() {
  const found = [];
  for (const { id, dir } of languages) {
    const relative = ["", "brand/", "demo/", "inspect/", "marketplace/"];
    for (const policy of await policies(id)) relative.push(policyPath(policy.slug));
    for (const page of await guides(id)) relative.push(guidePath(page.slug));
    found.push(...relative.map((path) => `/${dir}${path}`));
  }
  found.push("/playground/", "/404.html");
  return found;
}

async function serve(request, response) {
  const file = resolve(join(siteDirectory, new URL(request.url, "http://site").pathname));
  if (file !== siteDirectory && !file.startsWith(siteDirectory + sep)) {
    response.writeHead(403).end();
    return;
  }
  const target = extname(file) === "" ? join(file, "index.html") : file;
  try {
    const body = await readFile(target);
    response.writeHead(200, { "content-type": types.get(extname(target)) ?? "application/octet-stream" }).end(body);
  } catch {
    response.writeHead(404).end();
  }
}

before(async () => {
  if (skip) return;
  const playwright = process.env.LUX_PLAYWRIGHT_PATH
    ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
    : await import("playwright");
  paths = await websitePaths();
  server = createServer(serve);
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  browser = await playwright[browserName].launch({ headless: true });
});

after(async () => {
  await browser?.close();
  server?.closeAllConnections();
  server?.close();
});

async function findings(page, path) {
  const response = await page.goto(origin + path, { waitUntil: "load" });
  if (!response.ok()) return [`${path}: HTTP ${response.status()}`];
  await page.addScriptTag({ path: axeSource });
  return page.evaluate(async ({ address, tags, rules }) => {
    const enabled = Object.fromEntries(rules.map((rule) => [rule, { enabled: true }]));
    const tagged = await globalThis.axe.run(document, { runOnly: tags, resultTypes: ["violations"] });
    const named = await globalThis.axe.run(document, { runOnly: rules, rules: enabled, resultTypes: ["violations"] });
    const found = [...tagged.violations, ...named.violations].map(
      (violation) => `${address}: ${violation.id} at ${violation.nodes[0].target.join(" ")}`);
    const root = document.documentElement;
    if (root.scrollWidth > root.clientWidth + 1) {
      found.push(`${address}: ${root.scrollWidth - root.clientWidth}px wider than the window`);
    }
    return found;
  }, { address: path, tags: ruleTags, rules: extraRules });
}

test("Escape returns keyboard focus to the guide menu or its visible search field", { skip }, async () => {
  const page = await browser.newPage({ viewport: { width: 360, height: 800 } });
  try {
    await page.goto(origin + "/es/guides/web/");
    const menu = page.locator("#menu");
    const search = page.locator("#query");
    await menu.press("Enter");
    await search.fill("web");
    await page.locator("#results a").first().press("Escape");
    assert.equal(await menu.getAttribute("aria-expanded"), "false");
    assert.equal(await menu.evaluate(button => button.matches(":focus")), true);
    assert.equal(await search.inputValue(), "");

    await page.setViewportSize({ width: 1280, height: 800 });
    await page.keyboard.press("/");
    await search.fill("web");
    await page.keyboard.press("Escape");
    assert.equal(await search.evaluate(field => field.matches(":focus")), true);
    assert.equal(await search.inputValue(), "");
    await page.setViewportSize({ width: 360, height: 800 });
    assert.equal(await menu.getAttribute("aria-expanded"), "false");
    assert.equal(await search.isVisible(), false);
  } finally {
    await page.close();
  }
});

for (const view of views) {
  test(`every website page passes the accessibility audit: ${view.name}`, { skip }, async () => {
    const context = await browser.newContext({
      viewport: { width: view.width, height: 800 },
      colorScheme: view.scheme,
      reducedMotion: "reduce",
      bypassCSP: true,
    });
    const page = await context.newPage();
    const failures = [];
    for (const path of paths) failures.push(...await findings(page, path));
    await context.close();
    assert.deepEqual(failures, []);
  });
}
