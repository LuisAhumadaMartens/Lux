import assert from "node:assert/strict";
import { readdirSync, readFileSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { createRequire } from "node:module";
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
const axeSource = createRequire(import.meta.url).resolve("axe-core/axe.min.js");
const types = new Map([[".mjs", "text/javascript"], [".css", "text/css"], [".svg", "image/svg+xml"], [".json", "application/json"]]);
const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/fake.mjs", resolve(repositoryRoot, "tools/site/scripts/fake-media-player.mjs")],
  ["/fake-ui.mjs", resolve(repositoryRoot, "tools/site/scripts/fake-ui.mjs")],
  ["/tokens.css", resolve(repositoryRoot, "antumbra/generated/design-tokens.css")],
];
const blocking = new Set(["serious", "critical"]);

const goldens = readdirSync(goldenDirectory).filter((name) => name.endsWith(".json")).sort().map((name) => name.slice(0, -5));
const profiles = [
  { name: "desktop", context: { viewport: { width: 900, height: 600 }, reducedMotion: "reduce" }, settings: {}, scenarios: goldens },
  {
    name: "mobile",
    context: { viewport: { width: 800, height: 600 }, hasTouch: true, isMobile: true, reducedMotion: "reduce" },
    settings: { "ui.spatial_navigation": "off" },
    scenarios: ["ad_break_skippable", "captions_menu_open", "error", "menu_open", "paused", "playing", "speed_menu_open"],
  },
  {
    name: "tv",
    context: { viewport: { width: 1280, height: 720 }, reducedMotion: "reduce" },
    settings: { "ui.spatial_navigation": "on" },
    scenarios: ["ad_break_skippable", "captions_menu_open", "error", "menu_open", "paused", "playing", "speed_menu_open", "tv_focus_seek_bar", "tv_focus_volume"],
  },
];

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
      "<!doctype html><html lang=\"en\"><head><title>axe</title><link rel=\"stylesheet\" href=\"/tokens.css\"></head><body></body></html>");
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

async function scan(profile, viewModel, prepare = null) {
  const context = await browser.newContext(profile.context);
  try {
    const page = await context.newPage();
    await page.goto(`${origin}/`);
    await page.addScriptTag({ path: axeSource });
    await page.evaluate(async ({ sections, settings }) => {
      const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
      const { FakeMediaPlayer } = await import("/fake.mjs");
      const { FakeLuxUi } = await import("/fake-ui.mjs");
      defineLuxPlayer();
      document.body.innerHTML = "<main><lux-player id=\"p\" controls style=\"display:block;width:640px\"></lux-player></main>";
      const element = document.getElementById("p");
      element.uiFactory = (player, options) => {
        const ui = new FakeLuxUi(player, options, sections);
        ui.clock = sections.seek_bar.playhead.anchor_us;
        return ui;
      };
      element.player = new FakeMediaPlayer({ "ui.pip.enabled": false, "ui.keyboard_shortcuts.enabled": true, ...settings });
    }, { sections: viewModel, settings: profile.settings });
    if (prepare !== null) {
      await page.locator("lux-player").evaluate(prepare);
    }
    const analysed = await page.evaluate(() => globalThis.axe.run(document, { resultTypes: ["violations"] }));
    const rendered = await page.locator("lux-player").evaluate((element) => element.shadowRoot.querySelectorAll("[part]").length);
    return { violations: analysed.violations, rendered };
  } finally {
    await context.close();
  }
}

function describe(violations) {
  return violations.map((violation) => `${violation.id} (${violation.impact}): ${violation.nodes.map((node) => node.target.join(" ")).join(", ")}`);
}

for (const profile of profiles) {
  for (const name of profile.scenarios) {
    test(`axe finds no serious or critical violation in the ${name} scenario on the ${profile.name} layout`, async () => {
      const scenario = JSON.parse(readFileSync(resolve(goldenDirectory, `${name}.json`), "utf8"));
      const { violations, rendered } = await scan(profile, scenario.view_model);
      assert.ok(rendered > 0, "the element rendered parts");
      assert.deepEqual(describe(violations.filter((violation) => blocking.has(violation.impact))), []);
    });
  }
}

test("axe finds no serious or critical violation in the open volume popup", async () => {
  const scenario = JSON.parse(readFileSync(resolve(goldenDirectory, "paused.json"), "utf8"));
  const { violations } = await scan(profiles[0], scenario.view_model, (element) => {
    const volume = element.shadowRoot.querySelector("[data-control=volume]");
    volume.focus();
    if (!volume.hasAttribute("data-volume-open")) {
      throw new Error("The focused volume popup did not open");
    }
  });
  assert.deepEqual(describe(violations.filter((violation) => blocking.has(violation.impact))), []);
});

test("the scan reaches the shadow tree and fails when a control loses its accessible name", async () => {
  const scenario = JSON.parse(readFileSync(resolve(goldenDirectory, "playing.json"), "utf8"));
  const { violations } = await scan(profiles[0], scenario.view_model, (element) => {
    const button = element.shadowRoot.querySelector("[data-control=play_pause]");
    button.removeAttribute("aria-label");
    button.textContent = "";
  });
  assert.ok(violations.some((violation) => violation.id === "button-name" && blocking.has(violation.impact)));
});
