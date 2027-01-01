import assert from "node:assert/strict";
import { existsSync } from "node:fs";
import { readdir, readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, join, relative, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { pathToFileURL } from "node:url";

import { hasPolicy } from "./content-security-policy.mjs";

const siteDirectory = process.env.LUX_SITE_DIR ? resolve(process.env.LUX_SITE_DIR) : null;
const skip = siteDirectory === null && "set LUX_SITE_DIR to an assembled site";
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}
const withEngine = siteDirectory !== null && existsSync(join(siteDirectory, "playground/checker/lux_theme_check.wasm"));
const withDemoEngine = siteDirectory !== null && existsSync(join(siteDirectory, "demo/engine/lux_web_bindings.wasm"));
const unpolicedRoutes = ["api/cpp/", "conformance/"];

const types = new Map([
  [".html", "text/html; charset=utf-8"], [".css", "text/css"], [".js", "text/javascript"], [".mjs", "text/javascript"],
  [".json", "application/json"], [".svg", "image/svg+xml"], [".png", "image/png"], [".ttf", "font/ttf"],
  [".woff2", "font/woff2"], [".wasm", "application/wasm"], [".mp4", "video/mp4"], [".webm", "video/webm"],
  [".vtt", "text/vtt"],
]);

let browser;
let server;
let origin;
let pages;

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
  const entries = await readdir(siteDirectory, { withFileTypes: true, recursive: true });
  pages = entries
    .filter((entry) => entry.isFile() && entry.name.endsWith(".html"))
    .map((entry) => relative(siteDirectory, join(entry.parentPath, entry.name)).split(sep).join("/"))
    .filter((path) => !unpolicedRoutes.some((route) => path.startsWith(route)))
    .toSorted();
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

async function watched(options = {}) {
  const context = await browser.newContext({ viewport: { width: 1280, height: 800 }, ...options });
  const violations = [];
  await context.exposeBinding("reportViolation", ({ page }, violation) => {
    violations.push(`${new URL(page.url()).pathname}: ${violation}`);
  });
  await context.addInitScript(() => {
    document.addEventListener("securitypolicyviolation", (event) => {
      globalThis.reportViolation(`${event.effectiveDirective} blocked ${event.blockedURI}`);
    });
  });
  const page = await context.newPage();
  const errors = [];
  page.on("pageerror", (error) => errors.push(`${new URL(page.url()).pathname}: ${error.message}`));
  return { context, page, violations, errors };
}

test("every published page carries a content security policy", { skip }, async () => {
  const unprotected = [];
  for (const path of pages) {
    if (!hasPolicy(await readFile(join(siteDirectory, path), "utf8"))) unprotected.push(path);
  }
  assert.ok(pages.length > 0);
  assert.deepEqual(unprotected, []);
});

test("no page is blocked by its own policy", { skip, timeout: 600_000 }, async () => {
  const { context, page, violations } = await watched();
  for (const path of pages) {
    await page.goto(`${origin}/${path.replace(/index\.html$/, "")}`, { waitUntil: "load" });
  }
  await context.close();
  assert.deepEqual(violations, []);
});

test("documentation search works under the policy", { skip }, async () => {
  const { context, page, violations, errors } = await watched();
  await page.goto(`${origin}/overview/`);
  const button = page.locator("button[data-open-modal]");
  const keys = await button.locator("kbd kbd").allTextContents();
  assert.ok(keys.length > 0);
  assert.equal(await button.getAttribute("aria-label"), ["Search", ...keys].join(" "));
  await button.click();
  await page.locator("#starlight__search input").fill("theme");
  await page.locator("#starlight__search .pagefind-ui__result-link").first().waitFor();
  await context.close();
  assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
});

test("the playground loads its engine and checks a theme under its policy", { skip: skip || !withEngine }, async () => {
  const { context, page, violations, errors } = await watched();
  await page.goto(`${origin}/playground/`);
  await page.locator("#play-preview:not([disabled])").waitFor();
  await page.locator("#play-preview").click();
  await page.waitForFunction(() => document.getElementById("preview").currentTime > 0);
  await page.locator("#theme-bundle:not([disabled])").waitFor();
  await page.locator("#theme-bundle").setInputFiles(join(import.meta.dirname, "../../../themes/daylight.lux"));
  await page.locator("#theme-check-status", { hasText: /pass|error|warning|problem/i }).waitFor();
  await context.close();
  assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
});

test("the published demo lists themes and names a shared calibration preset in each language", { skip }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    const officialThemes = JSON.parse(await readFile(join(siteDirectory, "demo/themes.json"), "utf8"));
    const themeIds = officialThemes.map(({ id }) => id);
    const themeNames = officialThemes.map(({ name }) => name);
    assert.equal(officialThemes.length, 17);
    assert.equal(themeIds[0], "cat.lux.theme.dawn");
    assert.equal(themeNames[0], "Dawn");
    assert.doesNotMatch(themeNames.join("\n"), /\b(?:classic|edge|inline)\b/i);
    for (const [path, label, presetTitle] of [
      ["demo/", "Theme", "A/V calibration markers in MPEG-TS"],
      ["es/demo/", "Diseño", "Marcas de calibración en MPEG-TS"],
      ["ca/demo/", "Tema", "Marques de calibratge en MPEG-TS"],
    ]) {
      await page.goto(`${origin}/${path}?preset=av-markers-ts`);
      const themes = page.getByRole("combobox", { name: label, exact: true });
      await themes.waitFor({ timeout: 5_000 });
      await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
      const options = themes.locator("option");
      assert.deepEqual(await options.evaluateAll((items) => items.map(({ value }) => value)), themeIds, path);
      assert.deepEqual(await options.allTextContents(), themeNames, path);
      assert.equal(await themes.inputValue(), "cat.lux.theme.dawn", path);
      const selected = page.locator('button[data-preset="av-markers-ts"][aria-pressed="true"]');
      await selected.getByText("HLS", { exact: true }).waitFor();
      assert.equal(await selected.getAttribute("title"), presetTitle);
      if (withDemoEngine) {
        const poster = page.locator("#poster.initial");
        await poster.waitFor();
        assert.equal(await poster.locator("span").textContent(), presetTitle + " · HLS");
        assert.ok((await poster.getByRole("button").getAttribute("aria-label")).endsWith(presetTitle + " · HLS"));
      }
    }
    assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
  } finally {
    await context.close();
  }
});

test("the published demo previews and resets theme options in each language", { skip }, async () => {
  const { context, page, violations, errors } = await watched({ viewport: { width: 390, height: 844 } });
  try {
    for (const [path, next, reset, skipSeconds] of [
      ["demo/", "Next theme", "Reset preview settings", "Skip seconds"],
      ["es/demo/", "Diseño siguiente", "Restablecer ajustes de vista previa", "Segundos de salto"],
      ["ca/demo/", "Tema següent", "Restableix els ajustos de previsualització", "Segons de salt"],
    ]) {
      await page.goto(`${origin}/${path}?preset=av-markers-ts`);
      await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
      const themes = page.locator("#theme-select");
      const defaultTheme = await themes.inputValue();
      await page.getByRole("button", { name: next, exact: true }).press("Enter");
      await page.waitForFunction(
        (id) => document.getElementById("theme-select").value !== id, defaultTheme,
      );
      await themes.selectOption("cat.lux.theme.laser");
      await page.getByLabel("Controls", { exact: true }).selectOption("always");
      await page.getByRole("spinbutton", { name: skipSeconds, exact: true }).waitFor();
      await page.waitForFunction(() => new URLSearchParams(location.hash.slice(1))
        .get("set.ui.theme.options") === "controls=always");
      const link = new URL(await page.locator("#permalink").inputValue());
      assert.equal(link.searchParams.get("preset"), "av-markers-ts");
      assert.equal(new URLSearchParams(link.hash.slice(1)).get("set.ui.theme.options"), "controls=always");
      await page.getByRole("button", { name: reset, exact: true }).click();
      await page.waitForFunction(() => !location.hash.includes("set.ui.theme"));
      assert.equal(await themes.inputValue(), defaultTheme);
    }
    assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
  } finally {
    await context.close();
  }
});

test("the published demo offers the sample ad in each language", { skip: skip || !withDemoEngine }, async () => {
  const { context, page, violations, errors } = await watched({ viewport: { width: 390, height: 844 } });
  try {
    await page.route("https://media.lux.cat/**", (route) => route.abort());
    for (const [path, play] of [
      ["demo/", "Play a sample ad"],
      ["es/demo/", "Reproducir un anuncio de ejemplo"],
      ["ca/demo/", "Reprodueix un anunci d’exemple"],
    ]) {
      await page.goto(`${origin}/${path}?preset=av-markers-ts`);
      await page.locator("html[data-demo=ready][data-engine=ready]").waitFor();
      await page.locator("#poster.initial").waitFor();
      await page.getByRole("button", { name: play, exact: true }).click();
      await page.locator("#player video[data-sample-ad]").waitFor({ state: "attached" });
      await page.locator("#player").waitFor();
      assert.equal(await page.locator("#poster.initial").count(), 0, path);
    }
    assert.deepEqual(violations, []);
    assert.deepEqual(errors.filter((error) => !error.includes("media.lux.cat") && !error.includes("ERR_FAILED")), []);
  } finally {
    await context.close();
  }
});

test("a guide example uses the compiled themes in the published demo", { skip: skip || !withDemoEngine }, async () => {
  const { context, page } = await watched();
  try {
    await page.route("https://interactive-examples.mdn.mozilla.net/**", (route) => route.abort());
    await page.goto(`${origin}/guides/web/`);
    await page.locator("aside .sample").click();
    assert.equal(new URL(page.url()).searchParams.get("preset"), "flower-progressive");
    await page.locator("html[data-demo=ready][data-engine=ready]").waitFor();
    await page.getByRole("combobox", { name: "Theme", exact: true }).selectOption("cat.lux.theme.laser");
    await page.locator('#player [data-region="edge"]').waitFor({ state: "attached" });
    const report = await page.locator("#player").evaluate((element) => element.player.getThemeReport());
    assert.equal(report.id, "cat.lux.theme.laser");
    assert.equal(report.applied, true);
  } finally {
    await context.close();
  }
});

function assertPreviewPolicy(violations, errors) {
  const unexpected = errors.filter((error) => browserName !== "webkit" ||
    error !== "/: ResizeObserver loop completed with undelivered notifications.");
  assert.deepEqual({ violations, errors: unexpected }, { violations: [], errors: [] });
}

test("the homepage loads its preview engine only after Play", { skip, timeout: 120_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const previewRequests = [];
  page.on("request", (request) => {
    const path = new URL(request.url()).pathname;
    if (/^\/demo\/(?:engine\.mjs|(?:lux|engine|media)\/)/.test(path)) previewRequests.push(path);
  });
  try {
    for (const [path, label, themeLabel] of [
      ["es/", "Reproducir vista previa", "Diseño"],
      ["ca/", "Reprodueix la previsualització", "Tema"],
      ["", "Play preview", "Theme"],
    ]) {
      await page.goto(`${origin}/${path}`, { waitUntil: "networkidle" });
      const play = page.getByRole("button", { name: label, exact: true });
      await play.and(page.locator(":enabled")).waitFor();
      await page.getByRole("combobox", { name: themeLabel, exact: true }).and(page.locator(":enabled")).waitFor();
      assert.deepEqual(previewRequests, [], path);
    }
    const themes = page.getByRole("combobox", { name: "Theme", exact: true });
    await themes.selectOption("cat.lux.theme.laser");
    assert.deepEqual(previewRequests, []);
    await page.getByRole("button", { name: "Play preview", exact: true }).press("Enter");
    if (withDemoEngine) {
      await page.locator("#screen.started").waitFor();
      await page.waitForFunction(() => document.querySelector("#player").currentTime > 0);
      assert.ok(previewRequests.includes("/demo/engine/lux_web_bindings.wasm"));
      const media = await page.evaluate(() =>
        typeof MediaSource !== "function" && typeof ManagedMediaSource === "function" ? "index.m3u8" : "hero.webm");
      assert.ok(previewRequests.includes(`/demo/media/hero/${media}`));
      assert.equal(await page.locator("#poster").getAttribute("inert"), "");
      const edge = page.locator('#player [data-region="edge"]');
      await edge.waitFor({ state: "attached" });
      const player = page.locator("#player");
      const playback = await player.evaluateHandle((element) => element.player);
      await themes.selectOption("cat.lux.theme.daylight");
      await edge.waitFor({ state: "detached" });
      assert.equal(await player.evaluate((element, original) => element.player === original, playback), true);
      const report = await player.evaluate((element) => element.player.getThemeReport());
      assert.equal(report.id, "cat.lux.theme.daylight");
      assert.equal(report.applied, true);
      await playback.dispose();
    } else {
      await page.locator("#message", { hasText: "The Lux engine could not load in this browser." }).waitFor();
      assert.equal(await page.getByRole("button", { name: "Play preview", exact: true }).isEnabled(), true);
    }
    assert.ok(previewRequests.includes("/demo/engine.mjs"));
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage offers another Play gesture when the browser blocks the first", { skip: skip || !withDemoEngine }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.addInitScript(async () => {
      const { prototype } = await customElements.whenDefined("lux-player");
      const play = prototype.play;
      prototype.play = function () {
        prototype.play = play;
        return Promise.reject(new DOMException("Playback needs another gesture", "NotAllowedError"));
      };
    });
    await page.goto(`${origin}/`);
    const play = page.getByRole("button", { name: "Play preview", exact: true });
    await play.press("Enter");
    await page.getByRole("alert").filter({ hasText: "Press play again to start the preview." }).waitFor();
    assert.equal(await play.isEnabled(), true);
    await play.press("Enter");
    await page.locator("#screen.started").waitFor();
    assert.equal(await page.locator("#message").isHidden(), true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("website pages load the compressed font", { skip }, async () => {
  const { context, page, violations } = await watched();
  const fonts = [];
  page.on("response", (response) => {
    if (response.url().includes("/fonts/")) fonts.push(`${response.status()} ${new URL(response.url()).pathname}`);
  });
  await page.goto(`${origin}/guides/web/`);
  const faces = await page.evaluate(async () => (await document.fonts.load('400 16px "Open Sans"')).map(
    (face) => face.status));
  await context.close();
  assert.deepEqual(faces, ["loaded"]);
  assert.deepEqual(fonts, ["200 /fonts/open-sans/OpenSans.woff2"]);
  assert.deepEqual(violations, []);
});

test("the guide search placeholder fits its field", { skip }, async () => {
  const { context, page } = await watched();
  const clipped = [];
  for (const path of ["guides/web/", "es/guides/web/", "ca/guides/web/"]) {
    for (const width of [901, 1100, 1280]) {
      await page.setViewportSize({ width, height: 800 });
      await page.goto(`${origin}/${path}`);
      const spare = await page.evaluate(async () => {
        await document.fonts.ready;
        const input = document.getElementById("query");
        const measure = document.createElement("canvas").getContext("2d");
        measure.font = getComputedStyle(input).font;
        return input.clientWidth - measure.measureText(input.placeholder).width;
      });
      if (spare < 6) clipped.push(`${path} at ${width}px has ${Math.round(spare)}px to spare`);
    }
  }
  await context.close();
  assert.deepEqual(clipped, []);
});
