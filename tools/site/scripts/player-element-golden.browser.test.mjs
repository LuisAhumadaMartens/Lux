import assert from "node:assert/strict";
import { existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, resolve } from "node:path";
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
const goldenDirectory = resolve(repositoryRoot, "test/umbra/ui/golden");
const snapshotDirectory = resolve(repositoryRoot, "test/web/ui_aria");
const update = process.env.LUX_UPDATE_ARIA === "1";
const types = new Map([[".mjs", "text/javascript"], [".css", "text/css"], [".svg", "image/svg+xml"], [".json", "application/json"]]);
const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/fake.mjs", resolve(repositoryRoot, "tools/site/scripts/fake-media-player.mjs")],
  ["/fake-ui.mjs", resolve(repositoryRoot, "tools/site/scripts/fake-ui.mjs")],
  ["/tokens.css", resolve(repositoryRoot, "antumbra/generated/design-tokens.css")],
];

const goldens = readdirSync(goldenDirectory).filter((name) => name.endsWith(".json")).sort().map((name) => name.slice(0, -5));

let browser;
let server;
let origin;

before(async () => {
  server = createServer(async (request, response) => {
    const path = request.url.split("?")[0];
    for (const [prefix, target] of routes) {
      if (path === prefix || (prefix.endsWith("/") && path.startsWith(prefix))) {
        const file = prefix.endsWith("/") ? resolve(target, path.slice(prefix.length)) : target;
        if (file.startsWith(target)) {
          try {
            response.writeHead(200, { "content-type": types.get(extname(file)) ?? "application/octet-stream" }).end(await readFile(file));
            return;
          } catch {
            break;
          }
        }
      }
    }
    response.writeHead(200, { "content-type": "text/html" }).end(
      "<!doctype html><html lang=\"en\"><head><title>golden</title><link rel=\"stylesheet\" href=\"/tokens.css\"></head><body></body></html>");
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
  if (server?.listening) {
    server.closeAllConnections();
    await new Promise((resolveClose) => server.close(resolveClose));
  }
});

async function render(viewModel, inspect, { width = 640, height, layout } = {}) {
  const context = await browser.newContext({
    viewport: { width: 900, height: height === undefined ? 600 : 650 },
    reducedMotion: "reduce", hasTouch: layout === "mobile",
  });
  try {
    const page = await context.newPage();
    await page.goto(`${origin}/`);
    await page.evaluate(async ({ sections, width, height, layout }) => {
      const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
      const { FakeMediaPlayer } = await import("/fake.mjs");
      const { FakeLuxUi } = await import("/fake-ui.mjs");
      defineLuxPlayer();
      document.body.innerHTML = "<lux-player id=\"p\" controls></lux-player>";
      const element = document.getElementById("p");
      element.style.display = "block";
      element.style.width = `${width}px`;
      if (height !== undefined) element.style.height = `${height}px`;
      element.uiFactory = (player, options) => {
        const ui = new FakeLuxUi(player, options, sections);
        ui.clock = sections.seek_bar.playhead.anchor_us;
        return ui;
      };
      element.player = new FakeMediaPlayer({
        "ui.pip.enabled": false,
        ...(layout === undefined ? {} : { "ui.spatial_navigation": layout === "tv" ? "on" : "off" }),
      });
    }, { sections: viewModel, width, height, layout });
    return await inspect(page.locator("lux-player"));
  } finally {
    await context.close();
  }
}

function snapshotOf(viewModel) {
  return render(viewModel, async (player) => `${await player.ariaSnapshot()}\n`);
}

test("every golden scenario has a recorded ARIA snapshot and every snapshot has a scenario", () => {
  if (update) {
    mkdirSync(snapshotDirectory, { recursive: true });
    return;
  }
  const recorded = existsSync(snapshotDirectory) ? readdirSync(snapshotDirectory).map((name) => name.replace(/\.aria\.yml$/, "")).sort() : [];
  assert.deepEqual(recorded, goldens);
});

for (const name of goldens) {
  test(`the element renders the ${name} scenario to its recorded ARIA snapshot`, async () => {
    const scenario = JSON.parse(readFileSync(resolve(goldenDirectory, `${name}.json`), "utf8"));
    const actual = await snapshotOf(scenario.view_model);
    const file = resolve(snapshotDirectory, `${name}.aria.yml`);
    if (update) {
      writeFileSync(file, actual);
      return;
    }
    assert.equal(actual, readFileSync(file, "utf8"));
  });
}

test("an ad hides the plug-in panel even if the menu section still contains it", async () => {
  const { view_model: ad } = JSON.parse(readFileSync(resolve(goldenDirectory, "ad_break_provider.json"), "utf8"));
  for (const style of ["panel", "list", "sheet", "drawer"]) {
    const { menu, theme_animations } = chapterPanel(style);
    const snapshot = await snapshotOf({ ...ad, menu, theme_animations });
    assert.doesNotMatch(snapshot, /Chapters|Opening|Credits|menuitem/, style);
  }
});

function chapterPanel(style) {
  const { view_model: view } = JSON.parse(readFileSync(resolve(goldenDirectory, "chapters_panel.json"), "utf8"));
  view.theme_animations = { settings_menu: style, detailed: true };
  return view;
}

function chapterSettings(view) {
  const page = view.menu.root;
  const paged = ["sheet", "drawer"].includes(view.theme_animations.settings_menu);
  const parent = { ...page, id: "settings", children: paged ? [{ ...page, id: "section", children: [page] }] : [page] };
  return { ...view, menu: { ...view.menu, plugin: false, path: paged ? [0, 0] : [0], root: parent } };
}

async function menuLook(player) {
  const menu = player.locator(".menu");
  await menu.waitFor({ state: "visible" });
  return menu.evaluate((node) => {
    const look = (item, properties) => {
      if (item === null || getComputedStyle(item).display === "none") return null;
      const { x, y, width, height } = item.getBoundingClientRect();
      const css = getComputedStyle(item);
      return { box: [x, y, width, height], css: properties.map((name) => css.getPropertyValue(name)) };
    };
    const active = node.getRootNode().activeElement;
    const rows = [...node.querySelectorAll("[data-index]")];
    const back = node.querySelector(".menu-back");
    return {
      style: node.dataset.menuStyle,
      plugin: node.hasAttribute("data-plugin"),
      z: Number(getComputedStyle(node).zIndex),
      surface: look(node, ["border-radius", "background", "box-shadow", "font-size", "overflow"]),
      back: look(back, ["padding", "font-size", "font-weight", "border-radius"]),
      close: look(node.querySelector(".menu-close"), ["background", "border-radius"]),
      rows: rows.map((row) => ({
        role: row.getAttribute("role"),
        label: row.textContent,
        row: look(row, ["padding", "border-radius", "font-size", "font-weight", "color", "background-color", "opacity", "outline"]),
        mark: look(row.querySelector(".menu-dot, .menu-check, .icon"), ["background-color", "color"]),
      })),
      focus: rows.indexOf(active),
      extras: node.querySelectorAll("[data-break], .menu-tag, [data-menu-control]").length,
    };
  });
}

test("the chapter panel matches a Dawn settings page across player layouts", async () => {
  const { settingsMenu } = JSON.parse(readFileSync(resolve(repositoryRoot, "themes/dawn/theme.json"), "utf8"));
  const view = chapterPanel(settingsMenu);
  for (const frame of [
    { width: 800, height: 450, layout: "desktop" },
    { width: 400, height: 225, layout: "mobile" },
    { width: 330, height: 587, layout: "mobile" },
    { width: 800, height: 450, layout: "tv" },
  ]) {
    view.modes.layout = frame.layout;
    const { z, plugin, ...panel } = await render(view, menuLook, frame);
    const { z: settingsZ, plugin: settingsPlugin, ...settings } = await render(chapterSettings(view), menuLook, frame);
    assert.equal(panel.style, "panel");
    assert.equal(panel.focus, 0);
    assert.equal(panel.surface.css.at(-1), "visible");
    assert.ok(plugin && !settingsPlugin && z >= settingsZ);
    assert.deepEqual(panel, settings, JSON.stringify(frame));
  }
});

test("a list, sheet and drawer share their settings surface and choice rows with the chapter panel", async () => {
  for (const style of ["list", "sheet", "drawer"]) {
    const view = chapterPanel(style);
    const panel = await render(view, menuLook);
    const settings = await render(chapterSettings(view), menuLook);
    assert.equal(panel.style, style);
    assert.ok(panel.plugin && panel.back !== null);
    assert.equal(panel.focus, 0);
    assert.equal(panel.extras, 0);
    assert.deepEqual(panel.surface, settings.surface, style);
    assert.deepEqual(panel.rows, settings.rows, style);
    assert.deepEqual(panel.close, settings.close, style);
    if (style !== "list") assert.deepEqual(panel.back, settings.back, style);
  }
});

test("sheet and drawer settings use the designed compact geometry", async () => {
  for (const style of ["sheet", "drawer"]) {
    for (const [width, height, layout] of [
      [400, 225, "desktop"], [400, 225, "mobile"], [600, 338, "desktop"],
      [620, 394, "mobile"], [799, 394, "mobile"], [800, 394, "mobile"],
      [700, 394, "desktop"], [390, 693, "mobile"],
    ]) {
      const view = chapterSettings(chapterPanel(style));
      view.modes.layout = layout;
      await render(view, async (player) => {
        const measurement = await player.locator(".menu").evaluate((menu) => {
          const { bottom, right, top, width } = menu.getBoundingClientRect();
          const root = menu.getRootNode().querySelector(".root");
          const close = menu.querySelector(".menu-close");
          const closeBox = close.getBoundingClientRect();
          return {
            bottom: root.getBoundingClientRect().bottom - bottom,
            width,
            close: getComputedStyle(close).display === "none" ? null
              : [closeBox.top - top, right - closeBox.right, closeBox.width, closeBox.height],
            padding: getComputedStyle(menu).padding,
            room: getComputedStyle(menu).maxHeight,
            chrome: getComputedStyle(root.querySelector(".controls")).visibility,
          };
        });
        const name = `${style}, ${width}x${height}, ${layout}`;
        const drawer = style === "drawer";
        if (width === 400) {
          assert.deepEqual(measurement.close, [8, 10, 26, 26], name);
          assert.equal(measurement.padding, drawer ? "14px 12px 16px" : "10px 14px", name);
          assert.equal(measurement.bottom, !drawer && layout === "mobile" ? 20 : 0, name);
        } else if (width === 600) {
          const inset = drawer ? 14 : 15;
          assert.deepEqual(measurement.close, [inset, inset, 26, 26], name);
        } else if (width === 390) {
          assert.equal(measurement.bottom, 8, name);
        } else if (drawer) {
          assert.equal(measurement.bottom, 0, name);
          assert.equal(measurement.width, 304, name);
          assert.equal(measurement.chrome, "visible", name);
        } else if (layout === "mobile" && width < 800) {
          assert.equal(measurement.bottom, 10, name);
          assert.equal(measurement.width, 470, name);
          assert.equal(measurement.room, "calc(100% - 20px)", name);
          assert.equal(measurement.chrome, "hidden", name);
        } else {
          assert.equal(measurement.bottom, 84, name);
          assert.equal(measurement.chrome, "visible", name);
        }
      }, { width, height, layout });
    }
  }
});

test("a television settings sheet uses the designed insets in either direction", async () => {
  for (const [rows, bottom] of [[1, 84], [2, 98]]) {
    for (const rtl of [false, true]) {
      const view = chapterSettings(chapterPanel("sheet"));
      view.modes = { ...view.modes, layout: "tv", rtl };
      view.layout = { active: false, regions: [{ region: "bottom", rows: Array.from({ length: rows }, () => []) }] };
      await render(view, async (player) => {
        const menu = player.locator(".menu");
        await menu.waitFor({ state: "visible" });
        const insets = await menu.evaluate((node, rtl) => {
          const root = node.getRootNode().querySelector(".root");
          const bounds = root.getBoundingClientRect();
          const box = node.getBoundingClientRect();
          return [rtl ? box.left - bounds.left : bounds.right - box.right, bounds.bottom - box.bottom, box.width];
        }, rtl);
        assert.deepEqual(insets, [20, bottom, 424], `${rows} rows, rtl=${rtl}`);
      }, { width: 1920, height: 1080, layout: "tv" });
    }
  }
});

test("plug-in rows keep their roles and labels when their identifiers match settings", async () => {
  for (const style of ["panel", "list", "sheet", "drawer"]) {
    const view = chapterPanel(style);
    const [opening, credits] = view.menu.root.children;
    view.menu.root.children = [
      { ...opening, kind: "submenu", children: [credits], selected: false },
      { ...credits, id: "control:statistics", kind: "toggle", selected: true },
      { ...opening, id: "quality:auto", video: { height: 2160 }, group: "menu.quality" },
    ];
    const panel = await render(view, menuLook, { width: 330, height: 587, layout: "mobile" });
    assert.equal(panel.extras, 0, style);
    assert.deepEqual(panel.rows.map(({ role, label }) => [role, label]), [
      ["menuitem", "Opening"], ["menuitemcheckbox", "Credits"], ["menuitemradio", "Opening"],
    ], style);
  }
});
