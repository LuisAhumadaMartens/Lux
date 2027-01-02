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
const withDrawings = siteDirectory !== null && existsSync(join(siteDirectory, "themes/drawn"));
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
  await page.locator("#theme-bundle").setInputFiles(join(import.meta.dirname, "../../../themes/dawn.lux"));
  await page.locator("#theme-check-status", { hasText: /pass|error|warning|problem/i }).waitFor();
  await context.close();
  assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
});

const website = [["", "en-GB"], ["es/", "es-CL"], ["ca/", "ca"]];
const retired = ["cat.lux.theme.classic", "cat.lux.theme.inline", "cat.lux.theme.edge"];
const shownTheme = (page) => page.locator("#theme-list button[aria-pressed=true]").getAttribute("data-theme");

async function serveHomeFilm(page) {
  await page.route("https://media.lux.cat/**", async (route) => {
    const name = new URL(route.request().url()).pathname.split("/").at(-1);
    const file = join(siteDirectory, "demo/media/hero", name === "master.m3u8" ? "index.m3u8" : name);
    await route.fulfill({ path: file, headers: { "access-control-allow-origin": "*" } });
  });
}

test("the published demo lists the current themes and offers each film in both formats in each language", { skip }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    for (const [path, label, own] of [
      ["demo/", "Themes", "Use your own"],
      ["es/demo/", "Diseños", "Usa el tuyo"],
      ["ca/demo/", "Temes", "Fes servir el teu"],
    ]) {
      await page.goto(`${origin}/${path}?preset=av-markers-ts`);
      await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
      const themes = page.getByRole("group", { name: label, exact: true }).getByRole("button");
      const ids = await themes.evaluateAll((buttons) => buttons.map((button) => button.dataset.theme));
      assert.ok(ids.length > 1, path);
      assert.deepEqual(ids.filter((id) => retired.includes(id)), []);
      assert.equal(await shownTheme(page), "cat.lux.theme.dawn");
      const films = JSON.parse(await readFile(join(siteDirectory, "demo/films.json"), "utf8"));
      const offered = await page.locator("button[data-preset]").evaluateAll((buttons) => buttons.map((button) => button.title));
      assert.deepEqual(offered, films.flatMap(({ title }) => [`${title}, HLS`, `${title}, DASH`]));
      const address = page.locator("#source-input");
      assert.equal(await address.isVisible(), false);
      await page.getByRole("button", { name: own, exact: true }).click();
      await address.waitFor();
    }
    assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
  } finally {
    await context.close();
  }
});

test("choosing DASH for one film leaves the other films on HLS", { skip, timeout: 60_000 }, async () => {
  const { context, page } = await watched();
  try {
    await page.goto(`${origin}/demo/`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    const films = JSON.parse(await readFile(join(siteDirectory, "demo/films.json"), "utf8"));
    const chosen = await page.evaluate(([first, second]) => {
      const clicked = [];
      const list = document.getElementById("preset-list");
      list.addEventListener("click", (event) => {
        const preset = event.target.closest("button[data-preset]")?.dataset.preset;
        if (preset) clicked.push(preset);
      }, true);
      list.querySelector(`button[data-preset="${first}-dash"]`).click();
      list.querySelector(`[data-film="${second}"] .film-play`).click();
      list.querySelector(`[data-film="${first}"] .film-play`).click();
      return clicked;
    }, films.map(({ id }) => id));
    assert.deepEqual(chosen, [`${films[0].id}-dash`, `${films[1].id}-hls`, `${films[0].id}-dash`]);
  } finally {
    await context.close();
  }
});

test("an address with a broken anchor still changes the page in place", { skip, timeout: 60_000 }, async () => {
  const { context, page, errors } = await watched();
  try {
    await page.goto(`${origin}/guides/web/`);
    await page.evaluate(() => {
      globalThis.sameDocument = true;
      const link = document.querySelector('a[href$="/guides/live-streaming/"]');
      link.href += "#100%";
      link.click();
    });
    await page.waitForURL("**/guides/live-streaming/#100%");
    await page.waitForFunction(() => document.activeElement?.id === "main");
    assert.equal(await page.evaluate(() => globalThis.sameDocument), true);
    assert.deepEqual(errors, []);
  } finally {
    await context.close();
  }
});

test("the published demo previews and resets theme options in each language", { skip }, async () => {
  const { context, page, violations, errors } = await watched({ viewport: { width: 390, height: 844 } });
  try {
    for (const [path, controls, reset, skipSeconds] of [
      ["demo/", "Controls", "Reset", "Skip seconds"],
      ["es/demo/", "Controles", "Restablecer", "Segundos de salto"],
      ["ca/demo/", "Controls", "Restableix", "Segons de salt"],
    ]) {
      await page.goto(`${origin}/${path}?preset=av-markers-ts`);
      await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
      await page.locator('#theme-list [data-theme="cat.lux.theme.opal"]').press("Enter");
      await page.waitForFunction(() => location.hash.includes("cat.lux.theme.opal"));
      assert.equal(await shownTheme(page), "cat.lux.theme.opal");
      assert.equal(await page.locator(".facts:visible").getAttribute("data-theme"), "cat.lux.theme.opal");
      await page.locator("#theme-picker").getByLabel(controls, { exact: true }).selectOption("always");
      await page.getByRole("spinbutton", { name: skipSeconds, exact: true }).waitFor();
      await page.waitForFunction(() => new URLSearchParams(location.hash.slice(1))
        .get("set.ui.theme.options") === "controls=always");
      const link = new URL(page.url());
      assert.equal(link.searchParams.get("preset"), "av-markers-ts");
      assert.equal(new URLSearchParams(link.hash.slice(1)).get("set.ui.theme.options"), "controls=always");
      await page.getByRole("button", { name: reset, exact: true }).click();
      await page.waitForFunction(() => !location.hash.includes("set.ui.theme"));
      assert.equal(await shownTheme(page), "cat.lux.theme.dawn");
    }
    assert.deepEqual({ violations, errors }, { violations: [], errors: [] });
  } finally {
    await context.close();
  }
});

test("the marketplace shows one moment in every theme and opens a theme in the inspector", { skip: skip || !withDrawings }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.goto(`${origin}/demo/?preset=av-markers-ts`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    await page.waitForFunction(() => [...document.querySelectorAll("#theme-list .preview")]
      .every((tile) => tile.querySelector(":scope > .drawn") && tile.querySelector(".piece .drawn")));
    await page.goto(`${origin}/marketplace/`);
    await page.getByRole("heading", { name: "Marketplace", exact: true }).waitFor();
    for (const moment of await page.locator("input[name=moment]").all()) {
      await moment.check();
      const wanted = { settings: ".menu", statistics: ".stats", error: ".error", loading: ".spinner" }[await moment.inputValue()] ?? ".controls";
      await page.waitForFunction(([value, part]) => [...document.querySelectorAll(".wall .preview")].every((host) =>
        host.dataset.moment === value && host.querySelector(".drawn")?.shadowRoot.querySelector(part)?.checkVisibility()),
      [await moment.inputValue(), wanted]);
    }
    await page.getByRole("link", { name: /^Beam/ }).click();
    await page.waitForURL("**/inspect/#theme=beam");
    assert.equal(await page.locator("#theme-list [aria-pressed=true]").getAttribute("data-theme"), "beam");
    assert.deepEqual({ violations, errors: errors.filter((error) => withDemoEngine || !error.includes("/inspect/")) }, { violations: [], errors: [] });
  } finally {
    await context.close();
  }
});

test("the inspector puts the real player into the chosen theme, moment and size", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/inspect/#theme=opal&moment=settings`);
    await page.locator("html[data-inspect=ready]").waitFor();
    const player = page.locator("#player");
    const shown = (selector) => page.waitForFunction((part) => document.querySelector("#player").shadowRoot.querySelector(part)?.checkVisibility(), selector);
    const themeOf = () => player.evaluate((element) => element.player.getThemeReport().id);
    assert.equal(await themeOf(), "cat.lux.theme.opal");
    await shown(".menu");
    for (const [moment, part] of [["statistics", ".stats"], ["loading", ".spinner"], ["error", ".error"], ["ended", ".replay-overlay"]]) {
      await page.locator(`input[name=moment][value=${moment}]`).check();
      await shown(part);
    }
    await page.locator("input[name=moment][value=controls]").check();
    await page.locator("input[name=moment][value=controls]").focus();
    for (const moment of ["settings", "statistics", "ended"]) {
      await page.keyboard.press("ArrowRight");
      await page.waitForTimeout(600);
      assert.equal(await page.evaluate(() => document.activeElement.value), moment);
    }
    await page.locator("input[name=moment][value=controls]").check();
    await page.waitForFunction(() => !document.querySelector("#player").player.ended);
    await page.locator('#theme-list [data-theme="lumen"]').click();
    await page.waitForFunction(() => document.querySelector("#player").player.getThemeReport().id === "cat.lux.theme.lumen");
    const width = () => player.evaluate((element) => element.getBoundingClientRect().width);
    const before = await width();
    await page.locator("input[name=size][value=small]").check();
    assert.ok(await width() < before);
    assert.match(page.url(), /theme=lumen/);
    assert.match(page.url(), /size=small/);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the inspector keeps the player at its real size inside every drawn place", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
  const real = { large: 854, medium: 640, small: 426, mini: 320, tiny: 240, phone: 390, sideways: 844, tablet: 1024, tv: 1280 };
  const fit = (size) => page.evaluate((size) => {
    const box = (node) => node.getBoundingClientRect();
    const screen = document.querySelector(".stage .screen");
    const stage = document.querySelector(".stage");
    const slot = document.querySelector(`[data-place="${size}"] .slot`) ?? stage;
    return {
      width: screen.offsetWidth,
      fills: box(screen).width / box(stage).width,
      cut: Math.max(box(stage).x - box(screen).x, box(stage).y - box(screen).y, box(screen).right - box(stage).right, box(screen).bottom - box(stage).bottom),
      off: Math.max(...["x", "y", "width", "height"].map((side) => Math.abs(box(screen)[side] - box(slot)[side]))),
      sideways: document.documentElement.scrollWidth - innerWidth,
    };
  }, size);
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/inspect/#size=tv`);
    await page.locator("html[data-inspect=ready]").waitFor();
    for (const viewport of [{ width: 1280, height: 900 }, { width: 820, height: 900 }, { width: 600, height: 900 }, { width: 390, height: 844 }]) {
      await page.setViewportSize(viewport);
      for (const [size, width] of Object.entries(real)) {
        await page.locator(`input[name=size][value=${size}]`).check();
        await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
        const found = await fit(size);
        if (size !== "large" || viewport.width < 900) assert.equal(found.width, width, size);
        assert.ok(found.cut < 1, `${size} is cut by ${found.cut}px at ${viewport.width}`);
        if (size === "tiny") assert.ok(viewport.width > 1000 ? found.fills < 0.25 : viewport.width > 400 || found.fills > 0.85, `tiny fills ${found.fills} at ${viewport.width}`);
        assert.ok(found.off < 1, `${size} is ${found.off}px away from its place`);
        assert.equal(found.sideways, 0, size);
      }
    }
    await page.locator(".stage").scrollIntoViewIfNeeded();
    await page.evaluate(() => document.querySelector("#player").showControls());
    const line = page.locator("#player .seekbar .track");
    await line.waitFor();
    await line.evaluate(async (node) => {
      for (let before = -1, still = 0; still < 10; still += 1) {
        const { y } = node.getBoundingClientRect();
        if (y !== before) still = 0;
        before = y;
        await new Promise(requestAnimationFrame);
      }
    });
    const track = await line.boundingBox();
    await page.mouse.click(track.x + track.width / 2, track.y + track.height / 2);
    await page.waitForFunction(() => {
      const { player } = document.querySelector("#player");
      return Math.abs(player.currentTime / player.duration - 0.5) < 0.03;
    });
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the inspector opens on a size that is easy to tap on a phone and remembers Large", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched({ viewport: { width: 390, height: 844 } });
  const size = () => page.evaluate(() => [document.querySelector("input[name=size]:checked").value, document.querySelector(".stage").dataset.size]);
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/inspect/`);
    await page.locator("html[data-inspect=ready]").waitFor();
    assert.deepEqual(await size(), ["mini", "mini"]);
    assert.equal(new URL(page.url()).hash, "");
    await page.locator("input[name=size][value=large]").check();
    assert.equal(new URL(page.url()).hash, "#size=large");
    await page.reload();
    await page.locator("html[data-inspect=ready]").waitFor();
    assert.deepEqual(await size(), ["large", "large"]);
    await page.locator("#lab-reset").click();
    assert.deepEqual(await size(), ["mini", "mini"]);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the remote beside the TV drives the player", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
  const state = () => page.locator("#player").evaluate((element) => {
    const { player, shadowRoot: root } = element;
    const active = root.activeElement;
    return {
      layout: root.querySelector(".root").dataset.layout,
      activeTag: active?.localName,
      activeLabel: active?.getAttribute("aria-label"),
      activeText: active?.textContent,
      menuVisible: root.querySelector(".menu").checkVisibility(),
      backVisible: root.querySelector(".menu-back")?.checkVisibility(),
      paused: player.paused,
      muted: player.muted,
      volume: player.volume,
    };
  });
  const until = async (read) => {
    for (const end = Date.now() + 10_000; !read(await state());) {
      assert.ok(Date.now() < end, `still waiting for ${read}`);
      await page.waitForTimeout(50);
    }
  };
  const press = (key) => page.locator(`[data-remote=${key}]`).click();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/inspect/#size=tv`);
    await page.locator("html[data-inspect=ready]").waitFor();
    assert.equal((await state()).layout, "tv");
    for (const name of ["Picture in picture", "Full screen"]) assert.equal(await page.locator("#player").getByRole("button", { name }).count(), 0, name);
    await press("right");
    await until(({ activeTag }) => activeTag === "button");
    const first = (await state()).activeLabel;
    await press("right");
    await until(({ activeTag, activeLabel }) => activeTag === "button" && activeLabel !== first);
    await press("settings");
    await until(({ menuVisible }) => menuVisible);
    const row = (await state()).activeText;
    await press("down");
    await until(({ activeText }) => activeText !== undefined && activeText !== row);
    await press("ok");
    await until(({ backVisible }) => backVisible);
    await press("back");
    await press("back");
    await until(({ menuVisible }) => !menuVisible);
    await press("play");
    await until(({ paused }) => !paused);
    await page.locator("[data-remote=play]").focus();
    await page.keyboard.press("Enter");
    await until(({ paused }) => paused);
    assert.equal(await page.evaluate(() => document.activeElement.dataset.remote), "play");
    await press("mute");
    await until(({ muted }) => !muted);
    await press("quieter");
    await until(({ volume }) => volume < 1);
    await page.locator('a[hreflang^="es"]').first().evaluate((link) => link.click());
    await page.locator('.remote[aria-label="Control remoto"]').waitFor();
    assert.equal(await page.locator("[data-remote=back]").getAttribute("aria-label"), "Volver");
    assert.equal((await state()).layout, "tv");
    await page.locator("input[name=size][value=medium]").check();
    await until(({ layout }) => layout !== "tv");
    assert.equal(await page.locator(".remote").isVisible(), false);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the inspector turns the loading ring and hides it on Controls", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/inspect/#moment=loading`);
    await page.locator("html[data-inspect=ready]").waitFor();
    const ring = page.locator("#player .spinner > svg");
    await ring.waitFor();
    const transform = () => ring.evaluate(node => getComputedStyle(node).transform);
    const before = await transform();
    await page.waitForTimeout(250);
    assert.notEqual(await transform(), before);
    await page.locator("input[name=moment][value=controls]").check();
    await ring.waitFor({ state: "hidden" });
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the demo keeps a visitor's own videos until they are removed", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/demo/?preset=av-markers-ts`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    const open = page.getByRole("button", { name: "Use your own", exact: true });
    const form = page.locator("#source-form");
    await open.click();
    await form.getByRole("button", { name: "Close", exact: true }).click();
    assert.equal(await form.isVisible(), false);
    await open.click();
    await page.locator("#source-input").press("Escape");
    assert.equal(await form.isVisible(), false);
    await open.click();
    await page.locator("#source-input").fill("https://media.lux.cat/mine/master.m3u8");
    await page.locator("#source-input").press("Enter");
    const mine = page.getByRole("button", { name: "Play mine", exact: true });
    await mine.waitFor();
    assert.equal(await mine.getAttribute("aria-pressed"), "true");
    assert.equal(await form.isVisible(), false);
    assert.equal(await mine.evaluate(button => button === document.activeElement), true);
    await page.goto(`${origin}/es/demo/?preset=av-markers-ts`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    await page.getByRole("button", { name: "Reproducir mine", exact: true }).waitFor();
    await page.getByRole("button", { name: "Quitar mine", exact: true }).click();
    assert.equal(await page.locator("#own-videos").isVisible(), false);
    assert.equal(await page.evaluate(() => localStorage.getItem("lux.videos")), "[]");
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("a focus ring appears for the keyboard and not for the pointer", { skip }, async () => {
  const { context, page } = await watched();
  try {
    await page.goto(`${origin}/marketplace/`);
    const ring = (selector) => page.evaluate((wanted) => {
      const dots = document.querySelector("#focus-dots");
      if (dots.dataset.state !== "on") return false;
      const [item, halo] = [document.querySelector(wanted), dots].map((element) => element.getBoundingClientRect());
      return halo.left <= item.left && halo.right >= item.right && halo.top <= item.top && halo.bottom >= item.bottom;
    }, selector);
    await page.locator("input[value=ended]").click();
    assert.equal(await ring("label:has([value=ended])"), false);
    await page.locator("input[value=ended]").focus();
    await page.keyboard.press("ArrowRight");
    await page.waitForTimeout(600);
    assert.equal(await page.locator("input[value=ad]").isChecked(), true);
    assert.equal(await ring("label:has([value=ad])"), true);
    await page.locator("input[value=controls]").click();
    assert.equal(await ring("label:has([value=controls])"), false);
  } finally {
    await context.close();
  }
});

test("every list in the demo opens as the site's own menu and the engine settings open by group", { skip, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/demo/?preset=av-markers-ts`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    const list = page.locator("#theme-picker").getByLabel("Film size", { exact: true });
    const menu = page.getByRole("listbox", { name: "Film size", exact: true });
    await page.getByText("Film size", { exact: true }).click();
    await menu.getByRole("option", { name: "Stretch", exact: true }).click();
    assert.equal(await list.inputValue(), "stretch");
    await list.focus();
    await page.keyboard.press("Enter");
    await menu.waitFor();
    await page.keyboard.press("Home");
    await page.keyboard.press("Enter");
    assert.equal(await list.inputValue(), "contain");
    await menu.waitFor({ state: "hidden" });
    assert.equal(await list.evaluate((element) => element === document.activeElement), true);
    await page.keyboard.press("Enter");
    await page.keyboard.press("Escape");
    await menu.waitFor({ state: "hidden" });

    const skip = page.locator("#theme-picker .stepper");
    const seconds = Number(await skip.locator("input").inputValue());
    await skip.locator("[data-step=more]").click();
    assert.equal(Number(await skip.locator("input").inputValue()), seconds + 1);
    await skip.locator("[data-step=more]").hover();
    await page.mouse.down();
    await page.waitForTimeout(700);
    await page.mouse.up();
    const held = await skip.locator("input").inputValue();
    assert.ok(Number(held) > seconds + 2, held);

    await page.getByText("All engine settings", { exact: false }).click();
    const open = page.locator(".setting-group[open]");
    assert.equal(await open.count(), 0);
    await page.locator('.setting-group:has([data-group="abr"]) > summary').click();
    await page.locator('.setting-group:has([data-group="live"]) > summary').click();
    assert.equal(await open.count(), 1);
    await page.locator("#filter").fill("forward_goal");
    assert.deepEqual(await page.locator(".lux-setting:visible").evaluateAll((rows) => rows.map((row) => row.dataset.key)), ["buffer.forward_goal_ms"]);
    await page.locator('.lux-setting[data-key="buffer.forward_goal_ms"] input').first().fill("12000");
    await page.locator('.setting-group:has([data-group="buffer"]) .badge', { hasText: "1 changed" }).waitFor();
    const goal = page.locator('.lux-setting[data-key="buffer.forward_goal_ms"] .stepper');
    await goal.locator("[data-step=more]").click();
    assert.equal(await goal.locator("input").inputValue(), "13000");
    await goal.locator("[data-step=less]").click();
    assert.equal(await goal.locator("input").inputValue(), "12000");
    await page.locator("#filter").fill("");
    assert.equal(await open.count(), 0);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the fields of the demo follow the site's own design", { skip, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/demo/?preset=av-markers-ts`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    const row = (key) => page.locator(`.lux-setting[data-key="${key}"]`);
    const move = (field, value) => field.evaluate((element, next) => {
      element.value = next;
      element.dispatchEvent(new Event("input", { bubbles: true }));
    }, value);

    await page.locator("#own-open").click();
    const address = page.locator("#source-input");
    const problem = page.locator("#source-input-note");
    await address.fill("ftp://media.example/a.mp4");
    await address.press("Enter");
    assert.match(await problem.innerText(), /Only http and https/);
    assert.equal(await page.locator("#message").isVisible(), false);
    assert.equal(await address.getAttribute("aria-invalid"), "true");
    await page.evaluate((href) => window.luxSwitchLanguage(href), `${origin}/es/demo/?preset=av-markers-ts`);
    await page.locator("html[lang=es-CL]").waitFor();
    assert.match(await problem.innerText(), /Solo|solo/);
    await address.press("Backspace");
    assert.equal(await problem.isVisible(), false);
    assert.equal(await address.getAttribute("aria-invalid"), null);
    await page.evaluate((href) => window.luxSwitchLanguage(href), `${origin}/demo/?preset=av-markers-ts`);
    await page.locator("html[lang=en-GB]").waitFor();

    await page.getByText("All engine settings", { exact: false }).click();
    const filter = page.getByLabel("Find a setting", { exact: true });
    await filter.fill("colour");
    const colour = row("text.text_colour");
    const code = colour.getByLabel("text.text_colour, colour code", { exact: true });
    assert.equal(await code.inputValue(), "#FFFFFF");
    await move(colour.getByRole("slider"), "560");
    assert.equal(await colour.getByRole("slider").getAttribute("aria-valuetext"), "#9900FF");
    await code.fill("#329d");
    await code.press("Enter");
    assert.equal(await code.inputValue(), "#9900FF");
    await code.fill("#f00");
    await code.press("Enter");
    assert.equal(await code.inputValue(), "#FF0000");
    await code.fill("329dff");
    await code.press("Enter");
    assert.equal(await code.inputValue(), "#329DFF");
    await colour.getByRole("button", { name: "Reset text.text_colour", exact: true }).click();
    await page.waitForFunction((element) => element.value === "#FFFFFF", await code.elementHandle());
    assert.equal(await colour.getByRole("slider").inputValue(), "0");

    await page.getByRole("button", { name: "Clear search", exact: true }).click();
    assert.equal(await filter.inputValue(), "");
    assert.equal(await filter.evaluate((element) => element === document.activeElement), true);
    assert.equal(await page.getByRole("button", { name: "Clear search", exact: true }).isVisible(), false);

    await filter.fill("ui.controls.volume_step");
    const volume = row("ui.controls.volume_step");
    const filled = () => volume.getByRole("slider").evaluate((element) => Number(element.style.getPropertyValue("--p")));
    const before = await filled();
    await volume.locator("[data-step=more]").click();
    await page.waitForFunction(([element, last]) => Number(element.style.getPropertyValue("--p")) > last, [await volume.getByRole("slider").elementHandle(), before]);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("hints use the site's own design for the pointer and the keyboard", { skip }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.emulateMedia({ colorScheme: "dark" });
    await page.goto(`${origin}/guides/start/`);
    const hint = page.getByRole("tooltip");
    const scheme = page.locator("#scheme");
    await scheme.hover();
    await hint.waitFor();
    assert.equal(await hint.innerText(), "Switch to light mode");
    assert.equal(await scheme.getAttribute("title"), null);
    await hint.hover();
    await page.waitForTimeout(300);
    assert.equal(await hint.isVisible(), true);
    await page.mouse.move(20, 500);
    await hint.waitFor({ state: "hidden" });
    assert.equal(await scheme.getAttribute("title"), "Switch to light mode");
    await scheme.click();
    await page.mouse.move(20, 500);
    await page.waitForTimeout(300);
    assert.equal(await scheme.getAttribute("title"), "Switch to dark mode");
    await page.evaluate(() => document.documentElement.classList.remove("pointing"));
    await page.locator("#language").focus();
    await hint.waitFor();
    assert.equal(await hint.innerText(), "Language");
    await page.keyboard.press("Escape");
    await hint.waitFor({ state: "hidden" });

    await page.locator("#query").fill("theme");
    await page.getByRole("button", { name: "Clear search", exact: true }).click();
    assert.equal(await page.locator("#query").inputValue(), "");
    assert.equal(await page.locator("#results").isVisible(), false);
    assert.equal(await page.locator("#links").isVisible(), true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the demo lists each subtitle once and opens the next film when a subtitle file is missing", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  for (const missing of [false, true]) {
    const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
    try {
      await serveHomeFilm(page);
      if (missing) await page.route("**/films/*.vtt", (route) => route.fulfill({ status: 404 }));
      await page.goto(`${origin}/demo/`);
      await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
      const amount = (wanted) => page.waitForFunction((count) => {
        const tracks = [...document.querySelector("#player").player.getTextTracks()];
        const labels = tracks.map((track) => track.label);
        for (const track of tracks) track.dispose();
        return labels.length === count && new Set(labels).size === count;
      }, wanted);
      const choose = async (film) => {
        await page.locator(`[data-film="${film}"] .film-play`).click();
        await page.waitForFunction((name) => document.querySelector("#player").getAttribute("src").includes(name), film);
      };
      await amount(missing ? 0 : 3);
      await choose("chile");
      await amount(0);
      await choose("golden-gate");
      await amount(missing ? 0 : 3);
      assertPreviewPolicy(violations, errors);
    } finally {
      await context.close();
    }
  }
});

test("one page blends into the next where the browser can do it", { skip, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.addInitScript(() => window.addEventListener("pagereveal", ({ viewTransition }) => {
      viewTransition?.ready.then(() => document.documentElement.dataset.blended = "true", () => {});
    }));
    await page.goto(`${origin}/privacy/`);
    const able = await page.evaluate(() => "CSSViewTransitionRule" in window && "onpagereveal" in window);
    await page.getByRole("link", { name: "Docs", exact: true }).click();
    await page.waitForURL("**/guides/start/");
    if (able) await page.locator("html[data-blended=true]").waitFor({ timeout: 10_000 });
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("a guide opens without loading the page again and Back returns to the same place", { skip, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.goto(`${origin}/guides/start/`);
    await page.evaluate(() => {
      window.sameDocument = true;
      scrollTo({ top: 400, behavior: "instant" });
    });
    await page.locator('#links a[href$="/guides/add-subtitles/"]').click();
    await page.locator('#links a[aria-current=page][href$="/guides/add-subtitles/"]').waitFor();
    assert.match(await page.title(), /^Add subtitles/);
    assert.match(page.url(), /\/guides\/add-subtitles\/$/);
    assert.equal(await page.evaluate(() => scrollY), 0);
    await page.goBack();
    await page.locator('#links a[aria-current=page][href$="/guides/start/"]').waitFor();
    await page.waitForFunction(() => scrollY === 400);
    await page.evaluate(() => {
      history.forward();
      setTimeout(() => history.back(), 30);
    });
    await page.waitForTimeout(600);
    assert.match(page.url(), /\/guides\/start\/$/);
    assert.match(await page.title(), /^Start here/);
    assert.equal(await page.evaluate(() => window.sameDocument), true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

async function chooseLanguage(page, tag) {
  await page.locator("#language").click();
  await page.locator(`#languages a[lang="${tag}"]`).click();
  await page.waitForFunction((lang) => document.documentElement.lang === lang, tag);
}

test("the demo changes language without leaving the page or losing a choice", { skip, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/demo/?preset=golden-gate-hls`);
    await page.locator("html[data-demo=ready]").waitFor({ timeout: 15_000 });
    await page.evaluate(() => globalThis.stayed = true);
    await page.locator('#theme-list [data-theme="cat.lux.theme.opal"]').click();
    await page.locator("#theme-picker").getByLabel("Controls", { exact: true }).selectOption("always");
    for (const [tag, path, controls, skipSeconds] of [
      ["es-CL", "/es/demo/", "Controles", "Segundos de salto"],
      ["ca", "/ca/demo/", "Controls", "Segons de salt"],
      ["en-GB", "/demo/", "Controls", "Skip seconds"],
    ]) {
      await chooseLanguage(page, tag);
      assert.equal(new URL(page.url()).pathname, path);
      assert.equal(await page.evaluate(() => globalThis.stayed), true);
      assert.equal(await shownTheme(page), "cat.lux.theme.opal");
      assert.equal(await page.locator("#theme-picker").getByLabel(controls, { exact: true }).inputValue(), "always");
      await page.getByRole("spinbutton", { name: skipSeconds, exact: true }).waitFor();
      assert.equal(await page.locator('[data-film="golden-gate"] .formats button').count(), 2);
      if (withDemoEngine) {
        const spoken = await page.locator("#player").evaluate((element) => {
          const tracks = [...element.player.getTextTracks()];
          const shown = tracks.filter((track) => track.mode === 2).map((track) => track.language);
          for (const track of tracks) track.dispose();
          return [element.lang, ...shown];
        });
        assert.deepEqual(spoken, [tag, tag.split("-")[0]]);
      }
    }
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("a guide changes language in place and keeps the reader where they were", { skip }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.goto(`${origin}/guides/control-the-player-from-code/`);
    await page.evaluate(() => globalThis.stayed = true);
    const third = page.locator("main article h2").nth(2);
    await third.evaluate((heading) => scrollBy({ top: heading.getBoundingClientRect().top - 60, behavior: "instant" }));
    const top = () => third.evaluate((heading) => heading.getBoundingClientRect().top);
    const before = await top();
    for (const [tag, path] of [["es-CL", "/es"], ["ca", "/ca"], ["en-GB", ""]]) {
      await page.evaluate((lang) => document.querySelector(`#languages a[lang="${lang}"]`).click(), tag);
      await page.waitForFunction((lang) => document.documentElement.lang === lang, tag);
      assert.equal(new URL(page.url()).pathname, `${path}/guides/control-the-player-from-code/`);
      assert.equal(await page.evaluate(() => globalThis.stayed), true);
      assert.ok(Math.abs(await top() - before) < 3, tag);
      assert.equal(await page.locator("article .snippet button").count(), await page.locator("article pre").count());
    }
    await page.goBack();
    await page.waitForFunction(() => document.documentElement.lang === "ca");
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
      await page.getByRole("button", { name: play, exact: true }).click();
      await page.locator("#player video[data-sample-ad]").waitFor({ state: "attached" });
      assert.equal(await page.locator("#poster").isHidden(), true, path);
    }
    assert.deepEqual(violations, []);
    assert.deepEqual(errors.filter((error) => !error.includes("media.lux.cat") && !error.includes("ERR_FAILED")), []);
  } finally {
    await context.close();
  }
});

test("every link into the demo names a video that the demo can open", { skip }, async () => {
  const json = async (path) => JSON.parse(await readFile(join(siteDirectory, path), "utf8"));
  const known = new Set((await json("demo/films.json")).flatMap(({ id }) => [`${id}-hls`, `${id}-dash`]));
  for (const { id, url } of existsSync(join(siteDirectory, "demo/presets.json")) ? await json("demo/presets.json") : []) {
    if (/^(?:\.\/|https:\/\/lux\.cat\/demo\/)/.test(url)) known.add(id);
  }
  const linked = new Set();
  for (const path of pages) {
    for (const [, id] of (await readFile(join(siteDirectory, path), "utf8")).matchAll(/demo\/\?preset=([\w-]+)/g)) linked.add(id);
  }
  assert.ok(linked.size > 0);
  assert.deepEqual([...linked].filter((id) => !known.has(id)), []);
});

test("a guide example uses the compiled themes in the published demo", { skip: skip || !withDemoEngine }, async () => {
  const { context, page } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/guides/web/`);
    await page.locator("aside .sample").click();
    assert.equal(new URL(page.url()).searchParams.get("preset"), "golden-gate-hls");
    await page.locator("html[data-demo=ready][data-engine=ready]").waitFor();
    await page.locator('#theme-list [data-theme="cat.lux.theme.daylight"]').click();
    await page.waitForFunction(() => document.querySelector("#player").player.getThemeReport().id === "cat.lux.theme.daylight");
    const report = await page.locator("#player").evaluate((element) => element.player.getThemeReport());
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

test("the homepage has the real player ready and changes language without leaving the page", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await page.locator("#screen.started").waitFor();
    const player = page.locator("#player");
    assert.equal(await player.evaluate((element) => element.player.paused), true);
    assert.equal(await player.evaluate((element) => element.player.getThemeReport().id), "cat.lux.theme.dawn");
    const playback = await player.evaluateHandle((element) => element.player);
    await player.evaluate((element) => element.player.play());
    await page.waitForFunction(() => document.querySelector("#player").player.currentTime > 0.3);
    for (const [path, tag] of [...website.slice(1), website[0]]) {
      const before = await player.evaluate((element) => element.player.currentTime);
      await page.locator("#language").click();
      await page.locator(`#languages a[lang="${tag}"]`).click();
      await page.waitForFunction((lang) => document.documentElement.lang === lang, tag);
      assert.equal(new URL(page.url()).pathname, `/${path}`);
      assert.equal(await player.getAttribute("lang"), tag);
      assert.equal(await player.evaluate((element, original) => element.player === original, playback), true);
      assert.ok(await player.evaluate((element, time) => element.player.ended || element.player.currentTime >= time, before));
    }
    await playback.dispose();
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

const showIs = (page, wanted) => page.evaluate(({ state, step, size }) => {
  const show = document.getElementById("show");
  return (!state || show.dataset.state === state) && (!step || show.querySelector(".active").dataset.step === step)
    && (!size || show.querySelector(".stage").dataset.size === size);
}, wanted);

async function untilShow(page, wanted, limit = 20_000) {
  const end = Date.now() + limit;
  while (!await showIs(page, wanted)) {
    assert.ok(Date.now() < end, `the show never reached ${JSON.stringify(wanted)}`);
    await page.waitForTimeout(100);
  }
}

test("the homepage show moves through its steps without moving the page", { skip: skip || !withDemoEngine, timeout: 120_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/es/`);
    await page.locator("#show").evaluate((show) => show.scrollIntoView({ block: "start", behavior: "instant" }));
    await untilShow(page, { state: "showing", step: "subtitles" });
    const place = () => page.locator("#show .stage").evaluate((stage) => Math.round(stage.getBoundingClientRect().top + scrollY));
    await page.waitForTimeout(600);
    const first = await place();
    for (const [step, size] of [["remote", "tv"], ["quality", "large"], ["ads", "large"]]) {
      await page.locator(`#show [data-step="${step}"] > button`).click();
      const strayed = await page.locator("#show .stage").evaluate((stage, wanted) => new Promise((resolve) => {
        const end = performance.now() + 900;
        let worst = 0;
        const look = () => {
          worst = Math.max(worst, Math.abs(stage.getBoundingClientRect().top + scrollY - wanted));
          if (performance.now() < end) requestAnimationFrame(look);
          else resolve(worst);
        };
        look();
      }), first);
      assert.ok(strayed <= 2, `the player strayed ${strayed} px on the way to ${step}`);
      await untilShow(page, { state: "showing", step, size });
      await page.waitForTimeout(600);
      assert.ok(Math.abs(await place() - first) <= 1, `${step} moved the player`);
    }
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage show gives way to the visitor, goes on five seconds later and can be paused", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const subtitles = () => page.locator("#show-player").evaluate((element) => {
    const tracks = [...element.player.getTextTracks()];
    const shown = tracks.filter((track) => track.mode === 2).map((track) => track.language);
    for (const track of tracks) track.dispose();
    return shown;
  });
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await page.locator("#show").evaluate((show) => show.scrollIntoView({ block: "start", behavior: "instant" }));
    await untilShow(page, { state: "showing", step: "subtitles" });
    await page.locator('#show input[value="es"]').check();
    await page.locator("#show-pause").focus();
    const taken = Date.now();
    await untilShow(page, { state: "yours" }, 2000);
    await page.waitForTimeout(2000);
    assert.deepEqual(await subtitles(), ["es"]);
    assert.equal(await showIs(page, { state: "yours" }), true);
    assert.match((await page.locator("#show-pause").textContent()).replace(/\s+/g, " ").trim(), /^Continue the tour ?[1-4] s$/);
    const ring = () => page.locator("#show-pause .left").evaluate((circle) => getComputedStyle(circle).opacity);
    assert.equal(await ring(), "1");
    await untilShow(page, { state: "showing" }, 8000);
    assert.ok(Date.now() - taken >= 4500);
    await page.waitForTimeout(500);
    assert.equal(await ring(), "0");
    const pause = page.locator("#show-pause");
    await pause.press("Enter");
    assert.equal((await pause.textContent()).trim(), "Play the tour");
    await untilShow(page, { state: "idle" }, 2000);
    assert.equal(await page.locator("#show-player").evaluate((element) => element.player.paused), true);
    await pause.press("Enter");
    await untilShow(page, { state: "showing" });
    await page.evaluate(() => scrollTo({ top: 0, behavior: "instant" }));
    await untilShow(page, { state: "idle" }, 5000);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage show stays still when the visitor asks for less motion", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await page.locator("#show").evaluate((show) => show.scrollIntoView({ block: "start", behavior: "instant" }));
    await page.waitForFunction(() => !!document.querySelector("#show-player").player);
    assert.equal(await page.locator("#show .cover").evaluate((cover) => cover.inert), false);
    await page.waitForTimeout(1500);
    assert.equal(await showIs(page, { state: "idle", step: "subtitles" }), true);
    assert.equal((await page.locator("#show-pause").textContent()).trim(), "Play the tour");
    assert.equal(await page.locator("#show-player").evaluate((element) => element.player.paused), true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("scrolling takes one real player through every theme and screen and back", { skip: skip || !withDemoEngine, timeout: 120_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const now = () => page.evaluate(() => {
    const element = document.getElementById("journey-player");
    return {
      theme: element.player?.getThemeReport().id, density: element.getAttribute("data-lux-density") ?? "desktop",
      title: document.querySelector(".titles .now strong").textContent,
      focused: document.activeElement === document.body ? "nothing" : document.activeElement.textContent.trim(), pinned: Math.round(document.querySelector(".pin").getBoundingClientRect().top),
    };
  });
  const until = async (wanted) => {
    const end = Date.now() + 15_000;
    for (let state = await now(); ; state = await now()) {
      if (Object.entries(wanted).every(([key, value]) => state[key] === value)) return state;
      assert.ok(Date.now() < end, `wanted ${JSON.stringify(wanted)}, found ${JSON.stringify(state)}`);
      await page.waitForTimeout(100);
    }
  };
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    const stops = await page.evaluate(() => {
      const top = document.querySelector(".track").getBoundingClientRect().top + scrollY;
      const [first] = document.querySelectorAll(".road i");
      return [...document.querySelectorAll(".road i")].map((stop) => ({
        y: top + stop.offsetTop - first.offsetTop + stop.offsetHeight * 0.1, device: stop.dataset.device, theme: stop.dataset.theme,
      }));
    });
    const names = await page.locator(".titles strong").allTextContents();
    assert.equal(stops.length, names.length);
    const densities = { laptop: "desktop", tv: "tv", tablet: "tablet", phone: "phone", wide: "desktop" };
    let focused = "nothing";
    const order = [...stops.keys()];
    const back = [...order].reverse().filter((index) => index % 4 === 0);
    for (const [step, i] of [...order, ...back].entries()) {
      if (step === order.length) {
        focused = await page.locator(".rail button").first().evaluate((button) => {
          button.focus({ preventScroll: true });
          return button.textContent;
        });
      }
      await page.evaluate((y) => scrollTo({ top: y, behavior: "instant" }), stops[i].y);
      const state = await until({ theme: stops[i].theme, title: names[i], density: densities[stops[i].device], focused });
      assert.equal(state.pinned, 0);
    }
    await page.locator(".rail button", { hasText: names.at(-1) }).evaluate((button) => button.click());
    await until({ title: names.at(-1) });
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the screen changes its shape without a jump between two devices", { skip, timeout: 60_000 }, async () => {
  const { context, page } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    const edges = await page.evaluate(() => {
      const top = document.querySelector(".track").getBoundingClientRect().top + scrollY;
      const stops = [...document.querySelectorAll(".road i")];
      return stops.filter((stop, i) => i && stop.dataset.device !== stops[i - 1].dataset.device).map((stop) => top + stop.offsetTop - stops[0].offsetTop);
    });
    assert.equal(edges.length, 4);
    const read = () => page.evaluate(() => [".body", ".film", ".foot"].flatMap((name) => {
      const { x, y, width, height } = document.querySelector(name).getBoundingClientRect();
      return [x, y, width, height];
    }));
    const shape = async (y) => {
      await page.evaluate((to) => new Promise((resolve) => {
        scrollTo({ top: to, behavior: "instant" });
        requestAnimationFrame(() => requestAnimationFrame(resolve));
      }), y);
      let last = await read();
      for (let same = 0; same < 4;) {
        await page.waitForTimeout(120);
        const next = await read();
        same = next.every((value, i) => value === last[i]) ? same + 1 : 0;
        last = next;
      }
      return last;
    };
    for (const edge of edges) {
      const before = await shape(edge - 2);
      const after = await shape(edge + 2);
      const worst = Math.max(...before.map((value, i) => Math.abs(value - after[i])));
      assert.ok(worst < 30, `the screen jumped ${worst} px`);
    }
  } finally {
    await context.close();
  }
});

const inView = (page, selector) => page.locator(selector).evaluate((part) => part.scrollIntoView({ block: "start", behavior: "instant" }));
const running = (page) => page.evaluate(() => ["player", "show-player", "journey-player"].filter((id) => document.getElementById(id).player?.paused === false));

async function untilRunning(page, wanted) {
  const end = Date.now() + 15_000;
  for (let now = await running(page); now.join() !== wanted.join(); now = await running(page)) {
    assert.ok(Date.now() < end, `wanted ${wanted.join()} to play, found ${now.join()}`);
    await page.waitForTimeout(100);
  }
}

const homePlayback = { skip: skip || !withDemoEngine, timeout: 90_000 };
const scenes = [
  ["player", "#screen", "#centre"],
  ["show-player", "#show .stage", "#show .cover button"],
  ["journey-player", "#themes .pin", "#themes .cover button"],
];

function hidePage(page, hidden) {
  return page.evaluate((value) => {
    Object.defineProperty(document, "hidden", { configurable: true, get: () => value });
    document.dispatchEvent(new Event("visibilitychange"));
  }, hidden);
}

async function language(page, tag) {
  await page.evaluate((lang) => document.querySelector(`#languages a[lang="${lang}"]`).click(), tag);
  await page.waitForFunction((lang) => document.documentElement.lang === lang, tag);
}

function saveData(page) {
  return page.addInitScript(() => Object.defineProperty(navigator, "connection", { value: { saveData: true } }));
}

function atJourney(page, name, part) {
  return page.evaluate(({ name, part }) => {
    const track = document.querySelector("#themes .track");
    const first = track.querySelector(".road i");
    const stop = name ? track.querySelector(`.road [data-act="${name}"]`) : first;
    scrollTo({ top: track.getBoundingClientRect().top + scrollY + stop.offsetTop - first.offsetTop + stop.offsetHeight * part,
      behavior: "instant" });
  }, { name, part });
}

test("homepage playback rejects late starts for all three players", homePlayback, async () => {
  for (const [id, target, button] of scenes) {
    for (const hidden of [false, true]) {
      const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
      const release = Promise.withResolvers();
      const requested = Promise.withResolvers();
      try {
        await saveData(page);
        await serveHomeFilm(page);
        await page.route("**/demo/engine/*.wasm", async (route) => {
          requested.resolve();
          await release.promise;
          await route.continue();
        });
        await page.goto(`${origin}/`);
        await inView(page, target);
        await page.evaluate((id) => {
          window.playEvents = 0;
          document.getElementById(id).addEventListener("play", () => window.playEvents++);
        }, id);
        await page.locator(button).click();
        await requested.promise;
        if (hidden) await hidePage(page, true);
        else await inView(page, id === "player" ? "#start" : ".intro");
        release.resolve();
        await page.waitForFunction((id) => !!document.getElementById(id).player, id);
        await page.waitForTimeout(450);
        assert.equal(await page.evaluate(() => window.playEvents), 0, `${id}, ${hidden ? "hidden" : "scrolled away"}`);
        assert.deepEqual(await running(page), []);
        if (hidden) {
          await hidePage(page, false);
          await page.waitForTimeout(250);
          assert.equal(await page.evaluate(() => window.playEvents), 0, `${id} restarted a cancelled request`);
        }
        assertPreviewPolicy(violations, errors);
      } finally {
        release.resolve();
        await context.close();
      }
    }
  }
});

test("homepage playback follows the player's presentation through a handoff", homePlayback, async () => {
  for (const [kind, [id, target, button]] of [
    ["picture-in-picture", scenes[0]], ["dialog", scenes[1]], ["fullscreen", scenes[2]],
  ]) {
    const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
    try {
      await saveData(page);
      await serveHomeFilm(page);
      await page.goto(`${origin}/`);
      await inView(page, target);
      await page.locator(button).click();
      await untilRunning(page, [id]);
      await page.locator(`#${id}`).evaluate(async (element, kind) => {
        element.player.loop = true;
        if (kind === "dialog") {
          element.player.setSetting("ui.fullscreen.mode", "pseudo");
          await element.requestFullscreen();
          if (element.fullscreenMode !== "pseudo") throw Error("The page-filling dialog did not open");
        } else if (kind === "fullscreen") {
          Object.defineProperty(document, "fullscreenElement", { configurable: true, get: () => element });
          document.dispatchEvent(new Event("fullscreenchange"));
        } else {
          Object.defineProperty(document, "pictureInPictureElement", { configurable: true, get: () => element });
          element.videoElement.dispatchEvent(new Event("enterpictureinpicture"));
        }
      }, kind);
      await hidePage(page, true);
      await page.waitForTimeout(250);
      assert.deepEqual(await running(page), [id], `${kind} was interrupted by a hidden tab`);
      await hidePage(page, false);
      await inView(page, id === "player" ? "#start" : ".intro");
      await page.waitForTimeout(300);
      assert.deepEqual(await running(page), [id], `${kind} was interrupted by scrolling`);
      await page.locator(`#${id}`).evaluate(async (element, kind) => {
        if (kind === "dialog") await element.exitFullscreen();
        else if (kind === "fullscreen") {
          delete document.fullscreenElement;
          document.dispatchEvent(new Event("fullscreenchange"));
        } else {
          delete document.pictureInPictureElement;
          element.videoElement.dispatchEvent(new Event("leavepictureinpicture"));
        }
      }, kind);
      await untilRunning(page, []);
      assertPreviewPolicy(violations, errors);
    } finally {
      await context.close();
    }
  }
});

test("homepage playback resumes page pauses independently of visitor pauses and control use", homePlayback, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await atJourney(page, null, 0.4);
    await untilRunning(page, ["journey-player"]);
    const journey = page.locator("#journey-player");
    await journey.locator(".root").focus();
    await page.keyboard.press("Shift");
    await hidePage(page, true);
    await untilRunning(page, []);
    await hidePage(page, false);
    await untilRunning(page, ["journey-player"]);
    assert.equal(await journey.evaluate((element) => element.player.muted), true);
    await journey.evaluate((element) => {
      element.player.muted = false;
      element.pause();
    });
    await untilRunning(page, []);
    await inView(page, ".intro");
    await atJourney(page, null, 0.4);
    await page.waitForTimeout(350);
    assert.deepEqual(await running(page), []);
    await page.emulateMedia({ reducedMotion: "reduce" });
    await inView(page, "#show .stage");
    await page.locator("#show .cover button").click();
    await page.locator("#show .cover.gone").waitFor({ state: "attached" });
    await hidePage(page, true);
    await untilRunning(page, []);
    await hidePage(page, false);
    await untilRunning(page, ["show-player"]);
    assert.equal(await page.locator("#show-player").evaluate((element) => element.player.muted), true);
    assert.equal(await showIs(page, { state: "idle" }), true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("homepage playback holds the tour for focused controls across a handoff", homePlayback, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    await untilShow(page, { state: "showing", step: "subtitles" });
    const radio = page.locator('#show input[name="show-track"]:checked');
    await radio.focus();
    await untilShow(page, { state: "yours" }, 2000);
    await hidePage(page, true);
    await untilRunning(page, []);
    await hidePage(page, false);
    await untilRunning(page, ["show-player"]);
    assert.equal(await showIs(page, { state: "yours", step: "subtitles" }), true);
    assert.equal(await radio.evaluate((input) => input === document.activeElement), true);
    await page.locator('#show [data-step="remote"] > button').evaluate((button) => button.click());
    await untilShow(page, { state: "showing", step: "remote", size: "tv" });
    const remote = page.locator('#show [data-remote="up"]');
    await remote.focus();
    await untilShow(page, { state: "yours" }, 2000);
    await page.waitForTimeout(6000);
    assert.equal(await remote.evaluate((button) => button === document.activeElement && button.checkVisibility()), true);
    const quality = page.locator('#show [data-step="quality"] > button');
    await quality.evaluate((button) => button.click());
    await untilShow(page, { state: "showing", step: "quality", size: "large" });
    assert.equal(await quality.evaluate((button) => button === document.activeElement), true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("homepage playback accepts focus that arrives without a key or pointer event", homePlayback, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    for (const [id, target] of scenes.slice(1)) {
      await inView(page, target);
      await untilRunning(page, [id]);
      const accepted = await page.locator(`#${id}`).evaluate((element) => {
        document.querySelector("#language").focus({ preventScroll: true });
        const root = element.shadowRoot.querySelector(".root");
        root.focus({ preventScroll: true });
        return element.shadowRoot.activeElement === root;
      });
      assert.equal(accepted, true, id);
      if (id === "show-player") await untilShow(page, { state: "yours" }, 2000);
    }
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("homepage playback keeps the watching film when the tour is stopped or refused", homePlayback, async () => {
  for (const reducedMotion of ["reduce", "no-preference"]) {
    const { context, page, violations, errors } = await watched({ viewport: { width: 1280, height: 1150 }, reducedMotion });
    try {
      await serveHomeFilm(page);
      await page.addInitScript(async () => {
        const { prototype } = await customElements.whenDefined("lux-player");
        const play = prototype.play;
        window.tourAttempts = 0;
        prototype.play = function () {
          if (this.id !== "show-player") return play.call(this);
          window.tourAttempts++;
          return Promise.reject(new DOMException("Playback needs a gesture", "NotAllowedError"));
        };
      });
      await page.goto(`${origin}/`);
      await page.locator("#screen.started").waitFor();
      await page.locator("#player").evaluate((element) => {
        element.player.loop = true;
        return element.play();
      });
      await untilRunning(page, ["player"]);
      await page.evaluate(() => {
        const stage = document.querySelector("#show .stage").getBoundingClientRect();
        scrollTo({ top: scrollY + stage.top + stage.height * 0.51 - innerHeight, behavior: "instant" });
      });
      await page.waitForFunction(() => !!document.querySelector("#show-player").player);
      if (reducedMotion === "no-preference") await page.waitForFunction(() => window.tourAttempts > 0);
      await page.waitForTimeout(300);
      const visible = await page.locator("#screen").evaluate((screen) => {
        const rect = screen.getBoundingClientRect();
        return (Math.min(innerHeight, rect.bottom) - Math.max(0, rect.top)) / rect.height;
      });
      assert.ok(visible >= 0.25, `the hero fixture was only ${visible} visible`);
      assert.deepEqual(await running(page), ["player"]);
      assert.equal(await showIs(page, { state: "idle" }), true);
      assertPreviewPolicy(violations, errors);
    } finally {
      await context.close();
    }
  }
});

test("homepage playback translates engine errors and retries only on Play", homePlayback, async () => {
  const { context, page } = await watched({ reducedMotion: "reduce" });
  let requests = 0;
  let offline = true;
  try {
    await serveHomeFilm(page);
    await page.route("**/demo/engine/*.wasm", (route) => {
      requests++;
      return offline ? route.abort() : route.continue();
    });
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    const error = page.locator("#show .problem");
    await error.filter({ hasText: "The Lux engine could not load in this browser." }).waitFor();
    const before = requests;
    await language(page, "es-CL");
    assert.match(await error.textContent(), /No se pudo cargar el motor de Lux/);
    for (const step of ["quality", "remote", "subtitles"]) {
      await page.locator(`#show [data-step="${step}"] > button`).click();
      await page.locator(`#show [data-step="${step}"].active`).waitFor();
    }
    await page.locator('#show input[value="ca"]').check();
    await inView(page, "#themes");
    await page.locator(".rail button").nth(1).click();
    const journeyError = page.locator("#themes .problem");
    await journeyError.filter({ hasText: "No se pudo cargar el motor de Lux" }).waitFor();
    await page.locator(".rail button").nth(2).click();
    await language(page, "ca");
    assert.match(await journeyError.textContent(), /No s’ha pogut carregar el motor de Lux/);
    assert.match(await error.textContent(), /No s’ha pogut carregar el motor de Lux/);
    await page.waitForTimeout(300);
    assert.equal(requests, before);
    offline = false;
    await page.locator("#themes .cover button").click();
    await untilRunning(page, ["journey-player"]);
    assert.equal(requests, before + 1);
    await journeyError.waitFor({ state: "hidden" });
    await page.goBack();
    await page.waitForFunction(() => document.documentElement.lang === "es-CL");
    await page.locator(".rail button").nth(3).click();
    assert.equal(await page.locator(".rail button").nth(3).getAttribute("aria-pressed"), "true");
  } finally {
    await context.close();
  }
});

test("homepage playback clears journey actions before yielding or deferring", homePlayback, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    const journey = page.locator("#journey-player");
    const stats = () => journey.evaluate((element) => element.statsVisible);
    const menu = () => journey.evaluate((element) => element.shadowRoot.querySelector(".menu").checkVisibility());
    const takeControl = async () => {
      await journey.locator(".root").focus();
      await page.keyboard.press("Shift");
    };
    await atJourney(page, "statistics", 0.55);
    await page.waitForFunction(() => document.querySelector("#journey-player").statsVisible);
    await takeControl();
    await atJourney(page, "statistics", 0.94);
    await page.waitForTimeout(500);
    assert.equal(await stats(), false, "statistics stayed open after control use");
    await atJourney(page, "settings", 0.55);
    await page.waitForFunction(() => document.querySelector("#journey-player").shadowRoot.querySelector(".menu").checkVisibility());
    await hidePage(page, true);
    await page.waitForFunction(() => !document.querySelector("#journey-player").shadowRoot.querySelector(".menu").checkVisibility());
    await language(page, "es-CL");
    await page.setViewportSize({ width: 1260, height: 800 });
    await page.waitForTimeout(350);
    assert.equal(await menu(), false, "layout reopened the menu without a turn");
    assert.equal(await stats(), false);
    assert.deepEqual(await running(page), []);
    await hidePage(page, false);
    await atJourney(page, "scrub", 0.5);
    await page.waitForFunction(() => document.querySelector("#journey-player").player.paused);
    await takeControl();
    await atJourney(page, "scrub", 0.96);
    await untilRunning(page, ["journey-player"]);
    await journey.evaluate((element) => element.pause());
    await atJourney(page, "scrub", 0.5);
    await atJourney(page, "scrub", 0.96);
    await page.waitForTimeout(400);
    assert.deepEqual(await running(page), []);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("only the homepage player in view plays and all of them rest in a hidden tab", { skip: skip || !withDemoEngine, timeout: 120_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const hide = (hidden) => page.evaluate((value) => {
    Object.defineProperty(document, "hidden", { configurable: true, get: () => value });
    document.dispatchEvent(new Event("visibilitychange"));
  }, hidden);
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await page.locator("#screen.started").waitFor();
    await page.locator("#player").evaluate((element) => {
      element.player.muted = true;
      return element.player.play();
    });
    await untilRunning(page, ["player"]);
    await inView(page, "#show");
    await untilRunning(page, ["show-player"]);
    await hide(true);
    await untilRunning(page, []);
    assert.equal(await showIs(page, { state: "idle" }), true);
    await hide(false);
    await untilRunning(page, ["show-player"]);
    await inView(page, "#themes > .track");
    await untilRunning(page, ["journey-player"]);
    await hide(true);
    await untilRunning(page, []);
    await hide(false);
    await untilRunning(page, ["journey-player"]);
    await page.evaluate(() => scrollTo({ top: 0, behavior: "instant" }));
    await untilRunning(page, ["player"]);
    await page.locator("#player").evaluate((element) => element.player.pause());
    await inView(page, "#show");
    await untilRunning(page, ["show-player"]);
    await page.evaluate(() => scrollTo({ top: 0, behavior: "instant" }));
    await untilRunning(page, []);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage show ends its ad when the visitor leaves and plays it again on return", { skip: skip || !withDemoEngine, timeout: 90_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const ads = () => page.locator("#show-player").evaluate((element) => element.adContainer.querySelectorAll("video").length);
  const untilAds = async (wanted) => {
    const end = Date.now() + 10_000;
    while (await ads() !== wanted) {
      assert.ok(Date.now() < end, `wanted ${wanted} ads`);
      await page.waitForTimeout(100);
    }
  };
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    await untilShow(page, { state: "showing", step: "subtitles" });
    await page.locator('#show [data-step="ads"] > button').click();
    await untilAds(1);
    await page.evaluate(() => scrollTo({ top: 0, behavior: "instant" }));
    await untilAds(0);
    await inView(page, "#show");
    await untilShow(page, { state: "showing", step: "ads" });
    await untilAds(1);
    await page.locator("#show-pause").click();
    await untilAds(0);
    await untilRunning(page, []);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage show closes its menu when another step is chosen", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const menu = () => page.locator("#show-player").evaluate((element) => element.shadowRoot.querySelector(".menu")?.checkVisibility() ?? false);
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    await untilShow(page, { state: "showing", step: "subtitles" });
    await page.locator('#show [data-step="remote"] > button').click();
    for (const end = Date.now() + 15_000; !await menu();) {
      assert.ok(Date.now() < end, "the menu never opened");
      await page.waitForTimeout(100);
    }
    await page.waitForTimeout(500);
    await page.locator('#show [data-step="quality"] > button').click();
    await page.waitForTimeout(1000);
    assert.equal(await menu(), false);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage show keeps its screen and follows the subtitles when the language changes", { skip: skip || !withDemoEngine, timeout: 90_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    await untilShow(page, { state: "showing", step: "subtitles" });
    await page.locator('#show [data-step="remote"] > button').click();
    await untilShow(page, { state: "showing", step: "remote", size: "tv" });
    await page.locator("#show-pause").click();
    await untilShow(page, { state: "idle" });
    for (const [tag, language] of [["es-CL", "es"], ["ca", "ca"]]) {
      await page.evaluate((wanted) => document.querySelector(`#languages a[lang="${wanted}"]`).click(), tag);
      const end = Date.now() + 10_000;
      while (await page.evaluate(() => document.documentElement.lang) !== tag) {
        assert.ok(Date.now() < end, `the page never changed to ${tag}`);
        await page.waitForTimeout(50);
      }
      assert.equal(await page.locator("#show .stage").getAttribute("data-size"), "tv");
      assert.equal(await page.locator('#show input[name="show-track"]:checked').inputValue(), language);
    }
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage show waits while the keyboard is inside a step", { skip: skip || !withDemoEngine, timeout: 90_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    await untilShow(page, { state: "showing", step: "subtitles" });
    await page.locator('#show [data-step="subtitles"] > button').press("Enter");
    await page.keyboard.press(browserName === "webkit" ? "Alt+Tab" : "Tab");
    const focused = () => page.evaluate(() => document.activeElement.name);
    assert.equal(await focused(), "show-track");
    await untilShow(page, { state: "yours" }, 2000);
    await page.waitForTimeout(9000);
    assert.equal(await focused(), "show-track");
    assert.equal(await showIs(page, { state: "yours", step: "subtitles" }), true);
    await page.locator("#show-pause").focus();
    await untilShow(page, { state: "showing" }, 8000);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage steps still open and say so when the engine cannot load", { skip, timeout: 60_000 }, async () => {
  for (const reducedMotion of ["reduce", "no-preference"]) {
    const { context, page, errors } = await watched({ reducedMotion });
    try {
      await page.route("**/demo/engine/**", (route) => route.abort());
      await page.goto(`${origin}/`);
      await inView(page, "#show");
      await page.locator("#show .problem", { hasText: "The Lux engine could not load in this browser." }).waitFor();
      await page.locator('#show [data-step="quality"] > button').click();
      await page.locator('#show [data-step="quality"].active').waitFor();
      await page.waitForTimeout(300);
      assert.deepEqual(errors.filter((error) => !/Failed to load resource|ERR_FAILED|ResizeObserver/.test(error)), []);
    } finally {
      await context.close();
    }
  }
});

test("the theme scene draws nothing while nobody scrolls and leaves no open menu behind", { skip: skip || !withDemoEngine, timeout: 90_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const menu = () => page.evaluate(() => document.getElementById("journey-player").shadowRoot?.querySelector(".menu")?.checkVisibility() ?? false);
  const untilMenu = async (wanted) => {
    const end = Date.now() + 15_000;
    while (await menu() !== wanted) {
      assert.ok(Date.now() < end, `the menu never became ${wanted ? "open" : "closed"}`);
      await page.waitForTimeout(100);
    }
  };
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    const inside = await page.evaluate(() => {
      const top = document.querySelector(".track").getBoundingClientRect().top + scrollY;
      const stop = document.querySelector('.road [data-act="settings"]');
      return top + stop.offsetTop - document.querySelector(".road i").offsetTop + stop.offsetHeight * 0.6;
    });
    await page.evaluate((top) => scrollTo({ top, behavior: "instant" }), inside);
    await untilMenu(true);
    await page.waitForTimeout(2500);
    const drawn = await page.evaluate(() => new Promise((resolve) => {
      const space = document.querySelector("#themes .space");
      const measure = space.getBoundingClientRect.bind(space);
      let times = 0;
      space.getBoundingClientRect = () => {
        times += 1;
        return measure();
      };
      setTimeout(() => {
        delete space.getBoundingClientRect;
        resolve(times);
      }, 1000);
    }));
    assert.equal(drawn, 0);
    await page.evaluate(() => scrollTo({ top: 0, behavior: "instant" }));
    await untilMenu(false);
    await page.evaluate((top) => scrollTo({ top, behavior: "instant" }), inside);
    await untilMenu(true);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the theme scene still changes themes after reduced motion is turned off", { skip: skip || !withDemoEngine, timeout: 90_000 }, async () => {
  const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
  const theme = () => page.locator("#journey-player").evaluate((element) => element.player?.getSetting("ui.theme.id"));
  const untilTheme = async (wanted) => {
    const end = Date.now() + 15_000;
    while (await theme() !== wanted) {
      assert.ok(Date.now() < end, `the theme never became ${wanted}`);
      await page.waitForTimeout(100);
    }
  };
  try {
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#themes > .track");
    const ids = await page.locator(".road i").evaluateAll((stops) => stops.map((stop) => stop.dataset.theme));
    await page.locator(".rail button").nth(3).click();
    await untilTheme(ids[3]);
    await page.emulateMedia({ reducedMotion: "no-preference" });
    await page.waitForTimeout(300);
    await page.evaluate(() => {
      const top = document.querySelector(".track").getBoundingClientRect().top + scrollY;
      const stops = document.querySelectorAll(".road i");
      scrollTo({ top: top + stops[6].offsetTop - stops[0].offsetTop + 20, behavior: "instant" });
    });
    await untilTheme(ids[6]);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage scenes offer Play again when the browser refuses to start the film", { skip: skip || !withDemoEngine, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await page.addInitScript(() => {
      const play = HTMLMediaElement.prototype.play;
      HTMLMediaElement.prototype.play = function () {
        return window.allowPlay ? play.call(this) : Promise.reject(new DOMException("Playback needs a gesture", "NotAllowedError"));
      };
    });
    await page.setViewportSize({ width: 1280, height: 800 });
    await serveHomeFilm(page);
    await page.goto(`${origin}/`);
    await inView(page, "#show");
    const button = page.locator("#show .cover:not(.gone) button");
    await page.waitForTimeout(2500);
    await button.waitFor();
    assert.equal(await showIs(page, { state: "idle" }), true);
    await page.evaluate(() => window.allowPlay = true);
    await button.click();
    await untilShow(page, { state: "showing", step: "subtitles" });
    await untilRunning(page, ["show-player"]);
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the code box changes its height to fit each example", { skip }, async () => {
  const { context, page, violations, errors } = await watched({ reducedMotion: "reduce" });
  try {
    await page.goto(`${origin}/`);
    const heights = [];
    for (const button of await page.locator(".options button").all()) {
      await button.click();
      assert.equal(await page.locator(".example:visible").count(), 1);
      heights.push(await page.locator(".guide").evaluate((guide) => guide.offsetHeight));
    }
    assert.ok(Math.max(...heights) - Math.min(...heights) > 100, heights.join(" "));
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage waits for Play when the visitor saves data", { skip, timeout: 60_000 }, async () => {
  const { context, page, violations, errors } = await watched();
  const requests = [];
  page.on("request", (request) => {
    const path = new URL(request.url()).pathname;
    if (/^\/demo\/(?:engine\.mjs|(?:lux|engine|media)\/)/.test(path)) requests.push(path);
  });
  try {
    await serveHomeFilm(page);
    await page.addInitScript(() => Object.defineProperty(Navigator.prototype, "connection", { get: () => ({ saveData: true }) }));
    await page.goto(`${origin}/`, { waitUntil: "networkidle" });
    assert.deepEqual(requests, []);
    await page.getByRole("button", { name: "Play preview", exact: true }).press("Enter");
    if (withDemoEngine) {
      await page.locator("#screen.started").waitFor();
      await page.waitForFunction(() => document.querySelector("#player").player.currentTime > 0);
      assert.equal(await page.locator("#poster").getAttribute("inert"), "");
    } else {
      await page.locator("#message", { hasText: "The Lux engine could not load in this browser." }).waitFor();
      assert.equal(await page.getByRole("button", { name: "Play preview", exact: true }).isEnabled(), true);
    }
    assertPreviewPolicy(violations, errors);
  } finally {
    await context.close();
  }
});

test("the homepage asks for another Play gesture when the browser blocks the first", { skip: skip || !withDemoEngine }, async () => {
  const { context, page, violations, errors } = await watched();
  try {
    await serveHomeFilm(page);
    await page.addInitScript(async () => {
      Object.defineProperty(Navigator.prototype, "connection", { get: () => ({ saveData: true }) });
      const { prototype } = await customElements.whenDefined("lux-player");
      const play = prototype.play;
      prototype.play = function () {
        prototype.play = play;
        return Promise.reject(new DOMException("Playback needs another gesture", "NotAllowedError"));
      };
    });
    await page.goto(`${origin}/`);
    await page.getByRole("button", { name: "Play preview", exact: true }).press("Enter");
    const message = page.locator("#message");
    await message.filter({ hasText: "Press play again to start the preview." }).waitFor();
    await page.getByRole("button", { name: "Play preview", exact: true }).press("Enter");
    await message.waitFor({ state: "hidden" });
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
