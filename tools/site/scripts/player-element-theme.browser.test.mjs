import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";
import { decodePng } from "./png-pixels.mjs";
import { SYSTEM_FONTS } from "../../../web/theme_values.mjs";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}

const repositoryRoot = resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const bindingsDirectory = resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web");
const skip = process.env.LUX_TEST_WASM_BINDINGS !== "1" && "needs the wasm-release module; set LUX_TEST_WASM_BINDINGS=1";

const types = new Map([[".mjs", "text/javascript"], [".css", "text/css"], [".svg", "image/svg+xml"], [".wasm", "application/wasm"]]);
const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/engine/", bindingsDirectory],
  ["/scripts/", resolve(repositoryRoot, "tools/site/scripts")],
];
const designTokens = resolve(repositoryRoot, "antumbra/generated/design-tokens.css");
const contentSecurityPolicy = "default-src 'self'; style-src 'self'; img-src 'self'; script-src 'self' 'wasm-unsafe-eval'";

const fontFile = resolve(repositoryRoot, "antumbra/desktop_ui/fonts/Inter-Regular.ttf");
const fontlessPolicy = "default-src 'none'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; img-src 'self'; connect-src 'self'";

const DAYLIGHT = "cat.lux.theme.daylight";
const COMET = "cat.lux.theme.comet";
const LASER = "cat.lux.theme.laser";
const DAWN = "cat.lux.theme.dawn";
const HORIZON = "cat.lux.theme.horizon";
const FIREFLY = "cat.lux.theme.firefly";
const WHITE_SERIALIZATIONS = ["rgb(255, 255, 255)", "color(display-p3 1 1 1)"];
const OFFICIAL = JSON.parse(await readFile(new URL("../../../themes/index.json", import.meta.url), "utf8")).themes
  .map(({ id }) => id);
const slot = (name, controls) => ({ item: "slot", slot: name, grow: false, controls });
const HYBRID_LAYOUT = {
  name: "hybrid",
  regions: [
    { region: "top", surface: null, rows: [[{ item: "title", grow: false }, { item: "spacer", grow: true },
      slot("top_trailing", ["settings", "volume"])]] },
    { region: "centre", surface: null, rows: [[slot("centre", ["play_pause"])]] },
    { region: "bottom", surface: null, rows: [[slot("leading", ["live"]), { item: "spacer", grow: true },
      { item: "time_secondary", grow: false }, slot("trailing", ["mute", "pip", "fullscreen"])]] },
    { region: "edge", surface: null, rows: [[{ item: "progress", grow: true, controls: ["seek_bar"] }]] },
  ],
};
const DECORATION = {
  view_box: [0, 0, 160, 4],
  nodes: [
    { element: "svg", parent: null, attributes: { viewBox: "0 0 160 4" }, commands: [] },
    { element: "path", parent: 0, attributes: {}, commands: [["M", 0, 0], ["L", 160, 0], ["L", 160, 1], ["L", 0, 1], ["Z"]] },
  ],
};
const PANEL_THEMES = ["dawn", "lumen", "daylight", "spectrum", "twilight", "horizon"]
  .map((name) => `cat.lux.theme.${name}`);

let browser;
let server;
let origin;

function page(body) {
  return `<!doctype html><html lang="en"><head><meta name="viewport" content="width=device-width, initial-scale=1"><title>theme</title>${body}</head><body><lux-player controls></lux-player></body></html>`;
}

before(async () => {
  if (skip) {
    return;
  }
  server = createServer(async (request, response) => {
    const path = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
    if (path === "/" || path === "/strict" || path === "/fontless" || path === "/page-styles") {
      const headers = { "content-type": "text/html" };
      if (path === "/strict") {
        headers["content-security-policy"] = contentSecurityPolicy;
      } else if (path === "/fontless") {
        headers["content-security-policy"] = fontlessPolicy;
      }
      const pageStyles = path === "/page-styles" ? '<link rel="stylesheet" href="/design-tokens.css">' : "";
      response.writeHead(200, headers).end(page(`<link rel="icon" href="/web/generated/icons/play.svg">${pageStyles}`));
      return;
    }
    if (path === "/design-tokens.css") {
      response.writeHead(200, { "content-type": "text/css" }).end(await readFile(designTokens));
      return;
    }
    for (const [prefix, target] of routes) {
      if (path.startsWith(prefix)) {
        const file = resolve(target, path.slice(prefix.length));
        if (!file.startsWith(target + sep)) {
          break;
        }
        try {
          const body = await readFile(file);
          response.writeHead(200, { "content-type": types.get(extname(file)) ?? "application/octet-stream" }).end(body);
          return;
        } catch {
          break;
        }
      }
    }
    response.writeHead(404).end();
  });
  await new Promise((resolveListen, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolveListen);
  });
  origin = `http://127.0.0.1:${server.address().port}`;
  browser = await playwright[browserName].launch();
});

after(async () => {
  try {
    await browser?.close();
  } finally {
    server?.close();
  }
});

async function withPlayer(options, body) {
  const { path = "/", settings = {}, context: contextOptions = {}, emulate = null, attributes = {},
    size = { width: 800, height: 450 }, playback = null, font = null, fontOrder = null, discreteFontTransition = true,
    reshape = null, client = browser } = options;
  const context = await client.newContext({ colorScheme: "dark", viewport: { width: 1000, height: 700 }, ...contextOptions });
  try {
    const tab = await context.newPage();
    if (emulate !== null) {
      const session = await context.newCDPSession(tab);
      await session.send("Emulation.setEmulatedMedia", { features: emulate });
    }
    const problems = [];
    tab.on("pageerror", (error) => problems.push(String(error)));
    if (!discreteFontTransition) {
      await tab.addInitScript(() => {
        const supports = CSS.supports.bind(CSS);
        CSS.supports = (...args) => args[0] === "transition-behavior" ? false : supports(...args);
      });
    }
    await tab.addInitScript(() => {
      globalThis.violations = [];
      document.addEventListener("securitypolicyviolation", (event) => {
        globalThis.violations.push(`${event.violatedDirective} ${event.blockedURI}`);
      });
    });
    await tab.goto(`${origin}${path}`);
    await tab.evaluate(async ({ values, hostAttributes, hostSize, shared, bundled, fontOrder, reshaped }) => {
      const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
      const { LuxPlayer } = await import("/web/lux.mjs");
      const { default: create } = await import("/engine/lux_web_bindings.mjs");
      const module = await create();
      const element = document.querySelector("lux-player");
      element.style.display = "block";
      element.style.width = `${hostSize.width}px`;
      element.style.height = `${hostSize.height}px`;
      for (const [name, value] of Object.entries(hostAttributes)) {
        element.setAttribute(name, value);
      }
      defineLuxPlayer();
      let shownUi = null;
      const errors = [];
      element.addEventListener("uierror", (event) => errors.push(String(event.detail.error)));
      if (bundled !== null || fontOrder !== null) {
        const create = element.uiFactory;
        element.uiFactory = (target, uiOptions) => {
          const ui = create(target, uiOptions);
          const read = ui.section.bind(ui);
          ui.section = (name) => {
            const section = read(name);
            if (name === "theme_fonts" && bundled !== null) {
              return { fonts: { ui: { family: "Bundled", faces: [{ data: bundled, style: "normal", weight: [400, 400] }] } } };
            }
            if (name !== "theme_tokens") {
              return section;
            }
            const tokens = structuredClone(section);
            tokens.tokens["typography.font_family.ui"].value = fontOrder ?? ["ui", "inherit", "system"];
            return tokens;
          };
          return ui;
        };
      }
      const reshapeSections = () => {
        if (reshaped === null) {
          return;
        }
        const create = element.uiFactory;
        element.uiFactory = (target, uiOptions) => {
          const ui = create(target, uiOptions);
          const read = ui.section.bind(ui);
          ui.section = (name) => {
            const section = read(name);
            if (name === "theme_surfaces" && reshaped.noise !== undefined && section.filters.bar_glass !== undefined) {
              const operations = [...section.filters.bar_glass.operations, { op: "noise", amount: reshaped.noise }];
              return { ...section, filters: { ...section.filters, bar_glass: { operations } } };
            }
            if (name === "layout" && reshaped.layout !== undefined) {
              return { ...section, ...reshaped.layout };
            }
            if (name === "theme_surfaces" && reshaped.decoration !== undefined) {
              return { ...section, surfaces: { ...section.surfaces, bar: { ...section.surfaces.bar, decoration: "added" } } };
            }
            if (name === "theme_icons" && reshaped.decoration !== undefined) {
              return { ...section, decorations: { added: reshaped.decoration } };
            }
            return section;
          };
          return ui;
        };
      };
      const player = LuxPlayer.create(module, { video: element.videoElement });
      for (const [key, value] of Object.entries(values)) {
        player.setSetting(key, value);
      }
      if (shared === null) {
        reshapeSections();
        element.player = player;
      } else {
        const { LuxUi } = await import("/web/lux_ui.mjs");
        const { FakeMediaPlayer } = await import("/scripts/fake-media-player.mjs");
        const { FakeLuxUi, defaultSections } = await import("/scripts/fake-ui.mjs");
        const microseconds = (seconds) => seconds * 1_000_000;
        const sections = defaultSections({
          layout: shared.layout, duration: microseconds(shared.duration), position: microseconds(shared.position),
          fraction: shared.position / shared.duration, elapsed: shared.position, total: shared.duration,
          ...(shared.live ? { live: true, atLiveEdge: shared.atLiveEdge ?? false, liveOffset: shared.liveOffset ?? 93_000_000 } : {}),
        });
        if (shared.themeLayout !== undefined) {
          sections.layout = structuredClone(shared.themeLayout);
        }
        if (shared.liveButton) {
          Object.assign(sections.controls.items.find((item) => item.name === "live"),
            { visible: true, enabled: true, focusable: true });
        }
        const fixedNames = [
          "controls", "menu", "seek_bar", "focus", "announcements", "modes",
          ...(shared.themeLayout === undefined ? [] : ["layout"]),
        ];
        class SharedStateUi extends FakeLuxUi {
          constructor(media, uiOptions) {
            super(media, uiOptions, sections);
            this.engineUi = LuxUi.create(player, uiOptions);
            this.engineUi.addEventListener("frame", (event) => {
              this.dispatchEvent(new CustomEvent("frame", { detail: event.detail }));
            });
          }

          takeFrame() {
            const fixed = super.takeFrame();
            const themed = this.engineUi.takeFrame();
            return { ...themed, changed: themed.changed | fixed.changed };
          }

          section(name) {
            return fixedNames.includes(name) ? super.section(name) : this.engineUi.section(name);
          }

          reportContexts(contexts) {
            this.engineUi.reportContexts(contexts);
          }

          reportGamut(gamut) {
            this.engineUi.reportGamut(gamut);
          }

          dispose() {
            this.engineUi.dispose();
            super.dispose();
          }
        }
        const media = new FakeMediaPlayer();
        media.getSetting = (key) => player.getSetting(key);
        media.duration = shared.duration;
        media.currentTime = shared.position;
        element.uiFactory = (source, uiOptions) => {
          shownUi = new SharedStateUi(source, uiOptions);
          return shownUi;
        };
        reshapeSections();
        element.player = media;
      }
      globalThis.fixture = { element, player, errors, get ui() { return shownUi; } };
    }, { values: settings, hostAttributes: attributes, hostSize: size, shared: playback, bundled: font, fontOrder, reshaped: reshape });
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".region") !== null);
    await body(tab);
    assert.deepEqual(await tab.evaluate(() => globalThis.fixture.errors), []);
    assert.deepEqual(await tab.evaluate(() => globalThis.violations), []);
    assert.deepEqual(problems, []);
  } finally {
    await context.close();
  }
}

function layoutSnapshot(tab) {
  return tab.evaluate(() => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const controls = (node) => [...node.querySelectorAll("[data-control]")]
      .filter((control) => !control.hidden)
      .map((control) => control.dataset.control);
    const describe = (item) => {
      const grows = item.classList.contains("grow") ? "*" : "";
      if (item.classList.contains("progress")) {
        return `progress${grows}(${controls(item).join(" ")})`;
      }
      if (item.dataset.slot !== undefined) {
        return `${item.dataset.slot}${grows}(${controls(item).join(" ")})`;
      }
      if (item.dataset.control !== undefined) {
        return item.dataset.control;
      }
      return `${item.getAttribute("part") ?? item.className.split(" ")[0]}${grows}`;
    };
    return Object.fromEntries([...shadow.querySelectorAll(".region")].map((region) => [
      region.dataset.region,
      [...region.querySelectorAll(":scope > .row")].map((row) => [...row.children].filter((item) => !item.hidden).map(describe)),
    ]));
  });
}

const layouts = [
  {
    name: "two_rows",
    settings: {},
    expected: {
      bottom: [
        ["progress*(seek_bar)"],
        ["leading(play_pause mute volume)", "time", "spacer*", "time time-secondary",
          "trailing(settings pip fullscreen)"],
      ],
    },
  },
  {
    name: "two_rows on a television",
    settings: { "ui.spatial_navigation": "on" },
    expected: {
      bottom: [
        ["progress*(seek_bar)"],
        ["leading(play_pause)", "time", "spacer*", "time time-secondary", "trailing(settings pip fullscreen)"],
      ],
    },
  },
  {
    name: "inline",
    settings: { "ui.theme.id": COMET },
    expected: {
      bottom: [
        ["leading(play_pause mute volume)", "time", "progress*(seek_bar)", "time time-secondary",
          "trailing(settings pip fullscreen)"],
      ],
    },
  },
  {
    name: "edge",
    settings: { "ui.theme.id": LASER },
    expected: {
      bottom: [["leading(play_pause)", "time", "spacer*", "time time-secondary",
        "trailing(mute volume settings pip fullscreen)"]],
      edge: [["progress*(seek_bar)"]],
    },
  },
  {
    name: "split",
    settings: { "ui.theme.id": HORIZON },
    expected: {
      bottom: [
        ["time", "spacer*", "time time-secondary"],
        ["progress*(seek_bar)"],
        ["leading(play_pause)", "spacer*", "trailing(mute volume settings pip fullscreen)"],
      ],
    },
  },
  {
    name: "hybrid",
    settings: { "ui.theme.id": LASER },
    reshape: { layout: HYBRID_LAYOUT },
    context: { hasTouch: true, isMobile: true, viewport: { width: 900, height: 700 } },
    expected: {
      top: [["title", "spacer*", "top_trailing(settings volume)"]],
      centre: [["centre(play_pause)"]],
      bottom: [["leading()", "spacer*", "time time-secondary", "trailing(mute pip fullscreen)"]],
      edge: [["progress*(seek_bar)"]],
    },
  },
];

for (const layout of layouts) {
  test(`draws the rows of the ${layout.name} layout`, { skip }, async () => {
    await withPlayer(layout, async (tab) => {
      assert.deepEqual(await layoutSnapshot(tab), layout.expected);
    });
  });
}

test("centres the centre region of the hybrid layout", { skip }, async () => {
  await withPlayer(layouts.find((layout) => layout.name === "hybrid"), async (tab) => {
    const offset = await tab.evaluate(() => {
      const element = globalThis.fixture.element;
      const bounds = element.getBoundingClientRect();
      const button = element.shadowRoot.querySelector('[data-region="centre"] [data-control="play_pause"]')
        .getBoundingClientRect();
      return Math.abs((button.left + button.right) / 2 - (bounds.left + bounds.right) / 2);
    });
    assert.ok(offset < 1, `play is ${offset}px from the middle`);
  });
});

function computedProperties(tab, names) {
  return tab.evaluate((wanted) => {
    const style = getComputedStyle(globalThis.fixture.element);
    return wanted.map((name) => style.getPropertyValue(name).trim());
  }, names);
}

function mergeTokens(into, from) {
  for (const [key, value] of Object.entries(from)) {
    if (key === "__proto__" || key === "constructor" || key === "prototype") {
      continue;
    }
    if (value !== null && typeof value === "object" && !Array.isArray(value)
      && into[key] !== null && typeof into[key] === "object") {
      mergeTokens(into[key], value);
    } else {
      into[key] = value;
    }
  }
  return into;
}

test("token merging ignores prototype-mutating keys", () => {
  const tokens = {};
  mergeTokens(tokens, JSON.parse('{"__proto__":{"polluted":true},"constructor":{"polluted":true},"prototype":{"polluted":true}}'));
  assert.equal(Object.getPrototypeOf(tokens), Object.prototype);
  assert.equal(Object.hasOwn(tokens, "__proto__"), false);
  assert.equal(Object.hasOwn(tokens, "constructor"), false);
  assert.equal(Object.hasOwn(tokens, "prototype"), false);
  assert.equal(Object.prototype.polluted, undefined);
});

async function themeColours(theme) {
  const tree = {};
  for (const file of ["primitives", "theme", "semantic", "components"]) {
    const path = resolve(repositoryRoot, `themes/${theme}/tokens/${file}.tokens.json`);
    mergeTokens(tree, JSON.parse(await readFile(path, "utf8")));
  }
  const resolved = (value) => {
    const alias = /^\{(.+)\}$/.exec(typeof value === "string" ? value : "");
    if (alias === null) {
      return value;
    }
    const node = alias[1].split(".").reduce((parent, key) => parent[key], tree);
    return resolved(node.$value ?? node.$root.$value);
  };
  const colours = [];
  const walk = (node, path, inherited) => {
    const type = node.$type ?? inherited;
    const value = node.$value ?? node.$root?.$value;
    if (type === "color" && value !== undefined) {
      const { hex, alpha = 1 } = resolved(value);
      const channels = [1, 3, 5].map((start) => Number.parseInt(hex.slice(start, start + 2), 16));
      colours.push([`--lux-${path.join("-")}`, `rgb(${channels.join(" ")} / ${alpha})`]);
    }
    for (const [key, child] of Object.entries(node)) {
      if (!key.startsWith("$") && child !== null && typeof child === "object") {
        walk(child, [...path, key], type);
      }
    }
  };
  walk(tree, [], undefined);
  return colours;
}

test("gives the default theme the colours its own tokens name", { skip }, async () => {
  const declared = await themeColours("dawn");
  await withPlayer({}, async (tab) => {
    const compared = await tab.evaluate((wanted) => {
      const themed = getComputedStyle(globalThis.fixture.element);
      const probe = document.createElement("span");
      document.body.append(probe);
      const surface = document.createElement("canvas").getContext("2d", { willReadFrequently: true });
      const paint = (value) => {
        probe.style.color = value;
        surface.clearRect(0, 0, 1, 1);
        surface.fillStyle = getComputedStyle(probe).color;
        surface.fillRect(0, 0, 1, 1);
        return [...surface.getImageData(0, 0, 1, 1).data];
      };
      return wanted.map(([name, colour]) => [name, themed.getPropertyValue(name).trim(), colour])
        .filter(([, value]) => value.startsWith("rgb("))
        .map(([name, value, colour]) => ({ name, declared: paint(colour), themed: paint(value) }));
    }, declared);
    assert.ok(compared.length > 20, `compared ${compared.length} colours`);
    assert.ok(compared.some(({ name }) => name === "--lux-player-seekbar-played"));
    assert.deepEqual(compared.filter(({ declared: named, themed }) =>
      named.some((channel, index) => Math.abs(channel - themed[index]) > 1)), []);
  });
});

test("draws theme icons as SVG elements", { skip }, async () => {
  await withPlayer({}, async (tab) => {
    const icon = await tab.evaluate(() => {
      const node = globalThis.fixture.element.shadowRoot.querySelector('[data-control="play_pause"] .icon');
      return {
        drawn: node.hasAttribute("data-drawn"),
        namespace: node.firstElementChild?.namespaceURI,
        paths: node.querySelectorAll("path").length,
        width: node.firstElementChild?.getBoundingClientRect().width,
      };
    });
    assert.equal(icon.drawn, true);
    assert.equal(icon.namespace, "http://www.w3.org/2000/svg");
    assert.ok(icon.paths > 0);
    assert.ok(icon.width > 0);
  });
});

test("draws a surface's decoration along the top of its region", { skip }, async () => {
  const decorations = (tab) => tab.evaluate(() => [...globalThis.fixture.element.shadowRoot.querySelectorAll(".decoration")]
    .map((node) => {
      const region = node.parentElement.getBoundingClientRect();
      const picture = node.firstElementChild.getBoundingClientRect();
      return {
        region: node.parentElement.dataset.region,
        spans: Math.round(picture.width) === Math.round(region.width),
        top: Math.round(picture.top - region.top),
        height: Math.round(picture.height),
      };
    }));
  await withPlayer({ reshape: { decoration: DECORATION } }, async (tab) => {
    assert.deepEqual(await decorations(tab), [{ region: "bottom", spans: true, top: 0, height: 4 }]);
  });
  await withPlayer({}, async (tab) => {
    assert.deepEqual(await decorations(tab), []);
  });
});

test("renders official themes under a strict content security policy", { skip }, async () => {
  for (const settings of [{}, { "ui.theme.id": COMET }, { "ui.theme.id": LASER }]) {
    await withPlayer({ path: "/strict", settings }, async (tab) => {
      assert.equal(await tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector("style")), null);
      assert.ok((await computedProperties(tab, ["--lux-color-accent-played"]))[0].startsWith("rgb("));
    });
  }
});

test("emits Display P3 colours only for a Display P3 screen", { skip }, async () => {
  await withPlayer({ emulate: [{ name: "color-gamut", value: "p3" }] }, async (tab) => {
    await tab.waitForFunction(() => getComputedStyle(globalThis.fixture.element)
      .getPropertyValue("--lux-color-accent-played").trim().startsWith("color(display-p3 "));
  });
  await withPlayer({ emulate: [{ name: "color-gamut", value: "srgb" }] }, async (tab) => {
    assert.ok((await computedProperties(tab, ["--lux-color-accent-played"]))[0].startsWith("rgb("));
  });
});

test("lets a page style on the host outrank a theme token", { skip }, async () => {
  await withPlayer({}, async (tab) => {
    const accent = await tab.evaluate(() => {
      const sheet = new CSSStyleSheet();
      sheet.replaceSync("lux-player { --lux-player-seekbar-played: rgb(1, 2, 3); }");
      document.adoptedStyleSheets = [sheet];
      const element = globalThis.fixture.element;
      const played = element.shadowRoot.querySelector(".played");
      return {
        token: getComputedStyle(element).getPropertyValue("--lux-player-seekbar-played").trim(),
        painted: getComputedStyle(played).backgroundColor,
      };
    });
    assert.deepEqual(accent, { token: "rgb(1, 2, 3)", painted: "rgb(1, 2, 3)" });
  });
});

test("leaves the page's root tokens in charge with page-tokens", { skip }, async () => {
  await withPlayer({ attributes: { "page-tokens": "" } }, async (tab) => {
    const accent = await tab.evaluate(async () => {
      const link = document.createElement("link");
      link.rel = "stylesheet";
      link.href = "/design-tokens.css";
      const loaded = new Promise((resolveLoad) => link.addEventListener("load", resolveLoad));
      document.head.append(link);
      await loaded;
      document.documentElement.style.setProperty("--lux-color-accent-played", "rgb(4, 5, 6)");
      const element = globalThis.fixture.element;
      const read = () => getComputedStyle(element).getPropertyValue("--lux-color-accent-played").trim();
      const kept = read();
      element.removeAttribute("page-tokens");
      const themed = read();
      element.setAttribute("page-tokens", "");
      const restored = read();
      element.removeAttribute("page-tokens");
      return { kept, themed: themed !== kept, restored, reused: read() === themed };
    });
    assert.deepEqual(accent, { kept: "rgb(4, 5, 6)", themed: true, restored: "rgb(4, 5, 6)", reused: true });
  });
});

test("tells the engine about a scheme change on the host", { skip }, async () => {
  await withPlayer({}, async (tab) => {
    await tab.evaluate(() => {
      const ui = globalThis.fixture.player.ui;
      const report = ui.reportContexts.bind(ui);
      globalThis.schemes = [];
      ui.reportContexts = (contexts) => {
        globalThis.schemes.push(contexts.scheme);
        report(contexts);
      };
      globalThis.fixture.element.setAttribute("data-lux-scheme", "light");
    });
    await tab.waitForFunction(() => globalThis.schemes.at(-1) === "light");
  });
});

test("goes back to the built-in structure when the player is removed", { skip }, async () => {
  await withPlayer({ settings: { "ui.theme.id": LASER } }, async (tab) => {
    const state = await tab.evaluate(() => {
      const element = globalThis.fixture.element;
      element.player = null;
      const shadow = element.shadowRoot;
      return {
        regions: shadow.querySelectorAll(".region").length,
        bar: shadow.querySelectorAll(".controls > .bar").length,
        accent: getComputedStyle(element).getPropertyValue("--lux-color-accent-played").trim(),
      };
    });
    assert.deepEqual(state, { regions: 0, bar: 1, accent: "" });
  });
});

function fontState(tab) {
  return tab.evaluate(async () => {
    const element = globalThis.fixture.element;
    await document.fonts.ready;
    const shadow = element.shadowRoot;
    const family = (selector) => getComputedStyle(shadow.querySelector(selector)).fontFamily;
    return {
      faces: [...document.fonts].filter((face) => face.family.includes("lux-theme-font-")).map((face) => face.status),
      host: getComputedStyle(element).fontFamily,
      time: family(".time"),
      menu: family(".menu"),
      captions: family(".captions"),
      overlay: family(".overlay"),
    };
  });
}

async function timeFonts(tab) {
  const session = await tab.context().newCDPSession(tab);
  await session.send("DOM.enable");
  await session.send("CSS.enable");
  const { root } = await session.send("DOM.getDocument", { depth: -1, pierce: true });
  const pending = [root];
  while (pending.length > 0) {
    const node = pending.pop();
    const attributes = node.attributes ?? [];
    if (attributes[attributes.indexOf("part") + 1] === "time" && attributes.includes("part")) {
      const { fonts } = await session.send("CSS.getPlatformFontsForNode", { nodeId: node.nodeId });
      return fonts.map(({ isCustomFont }) => isCustomFont);
    }
    pending.push(...node.children ?? [], ...node.shadowRoots ?? []);
  }
  return [];
}

test("draws every official theme in its own font order instead of the page font", { skip }, async () => {
  for (const pageFont of [null, "serif"]) {
    await withPlayer({ settings: { "ui.theme.id": OFFICIAL[0] } }, async (tab) => {
      if (pageFont !== null) {
        await tab.evaluate((font) => {
          document.body.style.fontFamily = font;
        }, pageFont);
      }
      for (const theme of OFFICIAL) {
        await tab.evaluate((id) => globalThis.fixture.player.setSetting("ui.theme.id", id), theme);
        await tab.waitForFunction((family) => getComputedStyle(globalThis.fixture.element.shadowRoot.querySelector(".time"))
          .fontFamily === family, SYSTEM_FONTS);
        const state = await fontState(tab);
        assert.deepEqual(state.faces, [], theme);
        assert.equal(state.time, SYSTEM_FONTS, theme);
        assert.equal(state.menu, SYSTEM_FONTS, theme);
        assert.equal(state.captions, state.host, theme);
        assert.equal(state.overlay, state.host, theme);
        if (pageFont === null) {
          assert.notEqual(state.time, state.host, theme);
        } else {
          assert.equal(state.host, pageFont, theme);
        }
      }
    });
  }
});

test("remeasures the compact bar when Inter arrives after the first layout", { skip }, async () => {
  const options = inFrame(frames[0], DAWN);
  options.size = { width: 400, height: 225 };
  const inter = (await readFile(fontFile)).toString("base64");
  await withPlayer(options, async (tab) => {
    const before = await tab.evaluate(async () => {
      const { element } = globalThis.fixture;
      await document.fonts.ready;
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      const clock = [...element.shadowRoot.querySelectorAll(".time")].find((node) =>
        node.textContent !== "" && node.getBoundingClientRect().width > 0);
      const row = clock.closest(".row");
      let measurements = 0;
      const scrollWidth = Object.getOwnPropertyDescriptor(Element.prototype, "scrollWidth").get;
      Object.defineProperty(row, "scrollWidth", { get() {
        measurements += 1;
        return scrollWidth.call(this);
      } });
      const sample = () => {
        const range = document.createRange();
        range.selectNodeContents(clock);
        const font = getComputedStyle(clock);
        return { width: range.getBoundingClientRect().width, family: font.fontFamily, weight: font.fontWeight,
          playerWidth: element.getBoundingClientRect().width, measurements };
      };
      let firstClockCell = clock.firstChild;
      globalThis.lateInter = {
        sample,
        remeasured: () => clock.firstChild !== firstClockCell,
        mark() {
          firstClockCell = clock.firstChild;
          measurements = 0;
        },
      };
      return sample();
    });
    assert.equal(before.family, SYSTEM_FONTS);
    assert.ok(before.width > 0);
    await tab.evaluate(async ({ encoded, weight }) => {
      const bytes = Uint8Array.from(atob(encoded), (byte) => byte.charCodeAt(0));
      const face = new FontFace("Inter", bytes, { weight });
      await face.load();
      globalThis.lateInter.mark();
      document.fonts.add(face);
      await document.fonts.ready;
    }, { encoded: inter, weight: before.weight });
    await tab.waitForFunction(() => globalThis.lateInter.remeasured() &&
      globalThis.lateInter.sample().measurements > 0);
    const after = await tab.evaluate(() => globalThis.lateInter.sample());
    assert.equal(after.family, before.family);
    assert.equal(after.playerWidth, before.playerWidth);
    assert.notEqual(after.width, before.width);
    assert.deepEqual(await timeFonts(tab), [true]);
  });
});

test("registered sheet and drawer themes restyle reconnecting during playback", { skip }, async (t) => {
  const dawn = await readFile(resolve(repositoryRoot, "themes/dawn.lux"), "utf8");
  const options = { ...inFrame(frames[0], DAWN), path: "/page-styles" };
  await withPlayer(options, async (tab) => {
    await tab.evaluate(() => globalThis.fixture.ui.update({ modes: {
      phase: "buffering", spinner: true, reconnecting: { attempt: 2, attempts: 3 },
    } }));
    const status = tab.locator("lux-player [part=reconnecting]");
    const card = status.locator(".reconnecting-body");
    await status.getByText("Reconnecting…", { exact: true }).waitFor();
    const weight = () => status.evaluate((node) => getComputedStyle(node).fontWeight);
    const look = () => card.evaluate((node) => {
      const style = getComputedStyle(node);
      return { background: style.backgroundColor, border: style.borderTopStyle, filter: style.backdropFilter };
    });
    const plain = await look();
    assert.equal(plain.background, "rgba(0, 0, 0, 0)");
    assert.equal(await weight(), "400");

    const looks = [];
    for (const style of ["sheet", "drawer"]) {
      const bundle = JSON.parse(dawn);
      const manifest = bundle.files["theme.json"];
      Object.assign(manifest, {
        id: `cat.lux.test.reconnecting.${style}`, settingsMenu: style, reconnecting: "settingsMenu", detailed: true,
      });
      const report = await tab.evaluate(({ text, id }) => {
        const { player } = globalThis.fixture;
        const registered = player.registerTheme(new TextEncoder().encode(text));
        player.setSetting("ui.theme.id", id);
        return registered;
      }, { text: JSON.stringify(bundle), id: manifest.id });
      if (report.diagnostics?.some(({ rule }) => rule === "theme.registry.unavailable")) {
        t.skip("this build has no runtime theme loader");
        return;
      }
      assert.equal(report.registered, true, JSON.stringify(report));
      await status.getByText("Attempt 2 of 3", { exact: true }).waitFor();
      await tab.locator(`lux-player .root[data-themed-reconnect][data-theme-style="${style}"] .reconnecting-body`).waitFor();
      assert.equal(await weight(), "500");
      looks.push(await look());
    }
    const [sheet, drawer] = looks;
    assert.equal(sheet.border, "solid");
    assert.match(sheet.filter, /^blur\(/);
    assert.equal(drawer.border, "none");
    assert.equal(drawer.filter, "none");
    assert.notEqual(sheet.background, plain.background);
    assert.notEqual(drawer.background, plain.background);
    assert.notEqual(sheet.background, drawer.background);
  });
});

test("draws interface text in a bundled font under a policy with no font-src", { skip }, async () => {
  const font = (await readFile(fontFile)).toString("base64");
  await withPlayer({ path: "/fontless", font }, async (tab) => {
    const state = await fontState(tab);
    assert.deepEqual(state.faces, ["loaded"]);
    assert.match(state.time, /^"?lux-theme-font-[0-9a-z]+-\d+-0"?, /);
    assert.ok(state.time.endsWith(`, ${state.host}, ${SYSTEM_FONTS}`), state.time);
    assert.equal(state.menu, state.time);
    assert.equal(state.captions, state.host);
    assert.equal(state.overlay, state.host);
    assert.deepEqual(await timeFonts(tab), [true]);
  });
});

test("replaces a compiled font with inherited text for a runtime bundle without a sanitiser", {
  skip: skip || process.env.LUX_TEST_FONT_FIXTURE !== "1",
}, async () => {
  const bundle = await readFile(resolve(repositoryRoot, "test/fixtures/theme_fonts/font.lux"), "utf8");
  await withPlayer({ path: "/fontless" }, async (tab) => {
    await tab.waitForFunction(() => [...document.fonts].some((face) => face.family.includes("lux-theme-font-") && face.status === "loaded"));
    const embedded = await fontState(tab);
    assert.deepEqual(embedded.faces, ["loaded"]);
    assert.match(embedded.time, /lux-theme-font-/);
    const report = await tab.evaluate((text) => globalThis.fixture.player.registerTheme(
      new TextEncoder().encode(text), { allowPublisherChange: true }), bundle);
    assert.equal(report.registered && report.applied, true, JSON.stringify(report));
    assert.ok(report.diagnostics.some(({ severity, rule }) => severity === "warning" && rule === "font_sanitiser_unavailable"));
    await tab.waitForFunction(() => ![...document.fonts].some((face) => face.family.includes("lux-theme-font-")));
    const runtime = await fontState(tab);
    assert.deepEqual(runtime.faces, []);
    assert.equal(runtime.time, runtime.host);
  });
});

test("falls back to the page font when the browser cannot read a bundled font", { skip }, async () => {
  const font = Buffer.from("not a font").toString("base64");
  await withPlayer({ path: "/fontless", font }, async (tab) => {
    await tab.waitForFunction(() => ![...document.fonts].some((face) => face.family.includes("lux-theme-font-")));
    assert.deepEqual(await timeFonts(tab), [false]);
  });
});

test("follows the page font and releases its bundled font with the element", { skip }, async () => {
  const font = (await readFile(fontFile)).toString("base64");
  await withPlayer({ font }, async (tab) => {
    await tab.evaluate(() => {
      globalThis.fixture.element.style.fontFamily = "monospace";
    });
    await tab.waitForFunction((systemFonts) => getComputedStyle(globalThis.fixture.element.shadowRoot.querySelector(".time"))
      .fontFamily.endsWith(`, monospace, ${systemFonts}`), SYSTEM_FONTS);
    const counts = await tab.evaluate(() => {
      const element = globalThis.fixture.element;
      const count = () => [...document.fonts].filter((face) => face.family.includes("lux-theme-font-")).length;
      const parent = element.parentNode;
      const seen = [count()];
      element.remove();
      seen.push(count());
      parent.append(element);
      seen.push(count());
      element.player = null;
      seen.push(count());
      return seen;
    });
    assert.deepEqual(counts, [1, 0, 1, 0]);
  });
});

async function assertSameSizeFontChange(tab, changeAncestor = false) {
  const ending = (family) => tab.waitForFunction(({ expectedFamily, systemFonts }) => {
    const element = globalThis.fixture.element;
    const host = getComputedStyle(element).fontFamily;
    const time = getComputedStyle(element.shadowRoot.querySelector(".time")).fontFamily;
    return host.includes(expectedFamily) && time.endsWith(`, ${host}, ${systemFonts}`);
  }, { expectedFamily: family, systemFonts: SYSTEM_FONTS });
  const probeSize = (family) => tab.evaluate(({ value, ancestor }) => {
    const element = globalThis.fixture.element;
    const target = ancestor ? element.parentElement : element;
    target.style.fontFamily = `serif, "${value}"`;
    const box = element.shadowRoot.querySelector(".inherited-probe").getBoundingClientRect();
    return [box.width, box.height];
  }, { value: family, ancestor: changeAncestor });
  const first = await probeSize("Lux Absent First");
  await ending("Lux Absent First");
  const second = await probeSize("Lux Absent Second");
  assert.deepEqual(second, first);
  await ending("Lux Absent Second");
}

test("follows a page font change that keeps the size of the probe", { skip }, async () => {
  const font = (await readFile(fontFile)).toString("base64");
  await withPlayer({ font }, assertSameSizeFontChange);
});

test("follows a same-size page font change without discrete transitions", { skip }, async () => {
  const font = (await readFile(fontFile)).toString("base64");
  await withPlayer({ font, discreteFontTransition: false }, async (tab) => {
    await tab.evaluate(() => {
      globalThis.fixture.element.shadowRoot.querySelector(".inherited-probe").style.transition = "none";
    });
    await assertSameSizeFontChange(tab, true);
    await assertSameSizeFontChange(tab);
  });
});

test("moves its bundled font into the document that adopts the element", { skip }, async () => {
  const font = (await readFile(fontFile)).toString("base64");
  await withPlayer({ font }, async (tab) => {
    const seen = await tab.evaluate(async () => {
      const element = globalThis.fixture.element;
      const count = (target) => [...target.fonts].filter((face) => face.family.includes("lux-theme-font-")).length;
      const counts = () => [count(document), count(frame.contentDocument)];
      const family = () => element.ownerDocument.defaultView
        .getComputedStyle(element.shadowRoot.querySelector(".time")).fontFamily;
      const parent = element.parentNode;
      const frame = document.createElement("iframe");
      parent.append(frame);
      const steps = [[...counts(), family()]];
      frame.contentDocument.body.append(element);
      await frame.contentDocument.fonts.ready;
      steps.push([...counts(), family()]);
      parent.append(element);
      await document.fonts.ready;
      steps.push([...counts(), family()]);
      frame.remove();
      return steps;
    });
    assert.deepEqual(seen.map(([outer, inner]) => [outer, inner]), [[1, 0], [0, 1], [1, 0]]);
    const names = seen.map(([, , family]) => /^"?(lux-theme-font-[0-9a-z]+-\d+-0)"?, /.exec(family)?.[1]);
    assert.equal(new Set(names).size, 3, JSON.stringify(seen));
    assert.ok(!names.includes(undefined), JSON.stringify(seen));
  });
});

test("leaves interface text alone for a theme with no bundled font", { skip }, async () => {
  await withPlayer({ fontOrder: ["inherit", "system"] }, async (tab) => {
    const state = await fontState(tab);
    assert.deepEqual(state.faces, []);
    assert.equal(state.time, state.host);
    assert.equal(state.menu, state.host);
  });
});

test("recreates a cached token sheet when the element moves to another document", { skip }, async () => {
  await withPlayer({}, async (tab) => {
    const seen = await tab.evaluate(async () => {
      const { element, player } = globalThis.fixture;
      const { LuxUiThemeSection } = await import("/web/lux_ui.mjs");
      const ui = player.ui;
      const section = ui.section.bind(ui);
      ui.section = (name) => name === "theme_tokens"
        ? { tokens: { "probe.adoption": { type: "number", value: 17 } } } : section(name);
      ui.dispatchEvent(new CustomEvent("frame", {
        detail: { changed: 1 << LuxUiThemeSection.THEME_TOKENS },
      }));

      const parent = element.parentNode;
      const frame = document.createElement("iframe");
      parent.append(frame);
      const read = () => {
        const view = element.ownerDocument.defaultView;
        return {
          owner: element.shadowRoot.adoptedStyleSheets[1] instanceof view.CSSStyleSheet,
          value: view.getComputedStyle(element).getPropertyValue("--lux-probe-adoption").trim(),
        };
      };
      const before = read();
      frame.contentDocument.body.append(element);
      const inside = read();
      parent.append(element);
      const after = read();
      frame.remove();
      ui.section = section;
      return [before, inside, after];
    });
    assert.deepEqual(seen, Array(3).fill({ owner: true, value: "17" }));
  });
});

const frames = [
  {
    name: "desktop", size: { width: 640, height: 360 }, density: "desktop", settings: {},
    context: { viewport: { width: 640, height: 360 } },
  },
  {
    name: "mobile", size: { width: 384, height: 216 }, density: "phone", settings: {},
    context: { hasTouch: true, isMobile: true, viewport: { width: 384, height: 216 } },
  },
  {
    name: "tv", size: { width: 960, height: 540 }, density: "tv", settings: { "ui.spatial_navigation": "on" },
    context: { viewport: { width: 960, height: 540 } },
  },
];

function inFrame(frame, theme, duration = 600) {
  return {
    settings: { "ui.theme.id": theme, ...frame.settings },
    context: frame.context,
    size: frame.size,
    attributes: { "data-lux-density": frame.density },
    playback: { layout: frame.name, duration, position: duration / 2 },
  };
}

test("list themes use their time separator beside the live badge", { skip }, async (t) => {
  for (const [name, mark, rtl = false] of [
    ["comet", "|"], ["glimmer", "|"], ["eclipse", "/"],
    ["laser", "\u00b7"], ["meridian", null], ["aurora", "/"],
    ["comet", "|", true],
  ]) {
    await t.test(rtl ? `${name} with mirrored controls` : name, async () => {
      const options = inFrame(frames[0], `cat.lux.theme.${name}`);
      Object.assign(options.playback, { live: true, liveButton: true, liveOffset: -93_000_000 });
      await withPlayer(options, async (tab) => {
        await tab.addStyleTag({ url: `${origin}/design-tokens.css` });
        if (rtl) {
          await tab.evaluate(() => globalThis.fixture.ui.update({ modes: { control_bar_rtl: true } }));
          await tab.locator("lux-player .controls[dir=rtl]").waitFor();
        }
        const liveClock = tab.locator("lux-player .time").filter({ hasText: /1:33/ });
        await liveClock.waitFor();
        const { content, gapToBadge, gapToClock } = await liveClock.evaluate((node, mirrored) => {
          const style = getComputedStyle(node, mirrored ? "::after" : "::before");
          const badge = node.getRootNode().querySelector('[data-control="live"] .label').getBoundingClientRect();
          const clock = node.getBoundingClientRect();
          return {
            content: style.content,
            gapToBadge: mirrored ? badge.left - clock.right + parseFloat(style.marginRight)
              : clock.left - badge.right + parseFloat(style.marginLeft),
            gapToClock: parseFloat(mirrored ? style.marginLeft : style.marginRight),
          };
        }, rtl);
        if (mark === null) {
          assert.equal(content, "none");
        } else {
          assert.equal(content, `"${mark}" / ""`);
          assert.ok(Math.abs(gapToBadge - 8) < 0.1, `badge gap: ${gapToBadge}px`);
          assert.equal(gapToClock, 8);
        }
      });
    });
  }
});

test("television keeps list live clocks at their theme size and draws the live badge focus", { skip }, async (t) => {
  for (const [name, size] of [
    ["comet", 15.5], ["glimmer", 15.5], ["eclipse", 13.5],
    ["laser", 14], ["meridian", 14], ["aurora", 13.5],
  ]) {
    await t.test(name, async () => {
      const frame = frames.at(-1);
      const options = inFrame({
        ...frame, size: { width: 1920, height: 1080 },
        context: { viewport: { width: 1920, height: 1080 } },
      }, `cat.lux.theme.${name}`);
      Object.assign(options.playback, { live: true, liveButton: true, atLiveEdge: true });
      await withPlayer(options, async (tab) => {
        await tab.addStyleTag({ url: `${origin}/design-tokens.css` });
        const badge = tab.locator('lux-player button[data-control="live"]');
        const label = badge.locator(".label");
        await badge.waitFor();
        const clock = tab.locator("lux-player .time").filter({ hasText: /1:33/ });
        await clock.waitFor();
        assert.equal(await clock.evaluate((node) => getComputedStyle(node).fontSize), `${size}px`);
        await tab.waitForFunction(() => {
          const edge = globalThis.fixture.element.shadowRoot.querySelector('button[data-control="live"] .label');
          return getComputedStyle(edge).backgroundColor === "rgba(255, 255, 255, 0.2)";
        });
        await tab.keyboard.press("Tab");
        await badge.focus();
        await tab.waitForFunction(() => {
          const button = globalThis.fixture.element.shadowRoot.querySelector('button[data-control="live"]');
          return getComputedStyle(button.querySelector(".label")).transform === "matrix(1.12, 0, 0, 1.12, 0, 0)";
        });
        const focus = await label.evaluate((node) => {
          const style = getComputedStyle(node);
          const pixel = document.createElement("canvas").getContext("2d");
          pixel.fillStyle = getComputedStyle(node, "::before").backgroundColor;
          pixel.fillRect(0, 0, 1, 1);
          return { face: [style.backgroundColor, style.color, style.borderRadius], dot: [...pixel.getImageData(0, 0, 1, 1).data] };
        });
        assert.deepEqual(focus.face, ["rgb(255, 255, 255)", "rgb(12, 16, 32)", "6px"]);
        assert.deepEqual(focus.dot, [240, 49, 74, 255]);
        await tab.evaluate(() => {
          const { ui } = globalThis.fixture;
          const items = ui.section("controls").items.map((item) =>
            item.name === "live" ? { ...item, label_key: "control.go_live" } : item);
          ui.update({ controls: { items } });
        });
        await tab.waitForFunction(() => {
          const label = globalThis.fixture.element.shadowRoot.querySelector('button[data-control="live"] .label');
          return getComputedStyle(label, "::before").backgroundColor === "rgb(12, 16, 32)";
        });
      });
    });
  }
});

test("edge live clocks keep their touch targets clear of the badge in both directions", { skip }, async () => {
  for (const name of ["laser", "beam"]) {
    const options = inFrame({
      ...frames[1], size: { width: 960, height: 540 },
      context: { ...frames[1].context, viewport: { width: 960, height: 540 } },
    }, `cat.lux.theme.${name}`);
    Object.assign(options.playback, { live: true, liveButton: true, liveOffset: -93_000_000 });
    await withPlayer(options, async (tab) => {
      for (const mirrored of [false, true]) {
        await tab.evaluate((rtl) => globalThis.fixture.ui.update({ modes: { control_bar_rtl: rtl } }), mirrored);
        const clock = tab.locator("lux-player .time").filter({ hasText: /1:33/ });
        await clock.waitFor();
        const hits = await clock.evaluate((node) => {
          const shadow = node.getRootNode();
          const box = node.getBoundingClientRect();
          const x = box.x + box.width / 2;
          const y = box.y + box.height / 2;
          return [
            [x, box.top - 19], [x, box.bottom + 3],
            [box.left + 1, y], [box.right + 7, y],
          ].map(([left, top]) => node.contains(shadow.elementFromPoint(left, top)));
        });
        assert.deepEqual(hits, [true, true, true, true], `${name} mirrored=${mirrored}`);
        assert.equal(await tab.locator("lux-player .live-clock-separator").count(), 1);
      }
    });
  }
});

function geometry(tab) {
  return tab.evaluate(async () => {
    const settle = () => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
    await settle();
    await settle();
    const element = globalThis.fixture.element;
    const shadow = element.shadowRoot;
    const host = element.getBoundingClientRect();
    const visible = (node) => node !== null && node.getClientRects().length > 0 && node.getBoundingClientRect().width > 0
      && getComputedStyle(node).visibility !== "hidden";
    const shown = [...shadow.querySelectorAll("button, input.volume:not([data-volume-popup]), .time, .seekbar")]
      .filter(visible)
      .flatMap((node) => (node.matches(".seekbar")
        ? [node.querySelector(".track"), node.querySelector(".seek-knob")].filter(visible) : [node])
        .map((part) => ({ node, name: node.dataset.control ?? node.className, box: part.getBoundingClientRect() })));
    const clipped = shown.filter(({ box }) => box.left < host.left - 0.5 || box.right > host.right + 0.5
      || box.top < host.top - 0.5 || box.bottom > host.bottom + 0.5).map(({ name }) => name);
    const overlaps = shown.flatMap((first, index) => shown.slice(index + 1)
      .filter((second) => second.node !== first.node && Math.min(first.box.right, second.box.right) - Math.max(first.box.left, second.box.left) > 0.5
        && Math.min(first.box.bottom, second.box.bottom) - Math.max(first.box.top, second.box.top) > 0.5)
      .map((second) => `${first.name}+${second.name}`));
    const centre = (node) => {
      const box = node.getBoundingClientRect();
      return (box.top + box.bottom) / 2;
    };
    const knob = shadow.querySelector(".seek-knob");
    const knobbed = visible(knob);
    return {
      clipped,
      overlaps,
      details: shown.map(({ name, box }) => ({
        name, x: box.x - host.x, y: box.y - host.y, width: box.width, height: box.height,
      })),
      seekWidth: shadow.querySelector(".seekbar").getBoundingClientRect().width,
      thumbOffset: knobbed ? Math.abs(centre(knob) - centre(shadow.querySelector(".seekbar .track"))) : 0,
      thumbRoom: knobbed ? host.bottom - centre(knob) : null,
    };
  });
}

function drawnTheme(tab) {
  return tab.evaluate(() => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const tokens = shadow.adoptedStyleSheets[1].cssRules[0].style;
    return {
      tokens: [...tokens].sort().map((name) => [name, tokens.getPropertyValue(name)]),
      regions: [...shadow.querySelectorAll(".region")].map((region) => [region.dataset.region, region.style.backgroundColor]),
      decorations: [...shadow.querySelectorAll(".decoration")].map((node) => node.parentElement.dataset.region),
      icons: [...shadow.querySelectorAll(".controls [data-control]:not([hidden]) [data-icon]")]
        .map((node) => [node.dataset.icon, node.innerHTML.replaceAll(/lux-icon-\d+-/g, "")]),
    };
  });
}

for (const theme of [DAYLIGHT, COMET, LASER]) {
  for (const frame of frames) {
    test(`keeps every ${frame.name} control of ${theme} usable`, { skip }, async () => {
      for (const duration of [600, 9000]) {
        await withPlayer(inFrame(frame, theme, duration), async (tab) => {
          const measured = await geometry(tab);
          assert.deepEqual({ clipped: measured.clipped, overlaps: measured.overlaps }, { clipped: [], overlaps: [] },
            `${theme} ${frame.name}: ${JSON.stringify(measured)}`);
          assert.ok(measured.seekWidth >= 132, `the seek bar is ${measured.seekWidth}px wide`);
          assert.ok(measured.thumbOffset <= 0.5, `the thumb is ${measured.thumbOffset}px off its track`);
          assert.ok(measured.thumbRoom === null || measured.thumbRoom >= 8,
            `the thumb has ${measured.thumbRoom}px below its centre`);
        });
      }
    });
  }
}

test("labels the HDR pill and hides it below 620px", { skip }, async () => {
  await withPlayer({
    settings: { "ui.theme.id": DAYLIGHT },
    size: { width: 620, height: 360 },
    playback: {
      layout: "desktop",
      duration: 600,
      position: 300,
      themeLayout: {
        active: true,
        ad_band: [],
        regions: [{ region: "bottom", rows: [[{ item: "slot", slot: "trailing", controls: [] }]] }],
      },
    },
  }, async (tab) => {
    await tab.evaluate(() => {
      const ui = globalThis.fixture.ui;
      const controls = ui.section("controls").items;
      const layout = {
        active: true,
        name: "two_rows",
        ad_band: [],
        spacing: { gap_px: 10, button_gap_px: 20, row_gap_px: 10, side_px: 18, bottom_px: 20, captions_px: 60 },
        regions: [{
          region: "bottom",
          rows: [[{ item: "slot", slot: "trailing", controls: ["hdr"] }]],
        }],
      };
      ui.update({
        controls: {
          items: [...controls, {
            control_id: 15,
            name: "hdr",
            kind: "toggle_button",
            role: "button",
            slot: "trailing",
            label_key: "control.hdr",
            icon_token: "",
            visible: true,
            enabled: true,
            focusable: true,
            pressed: true,
            expanded: null,
          }],
        },
        layout,
      });
    });
    const measure = (width, height = 360) => tab.evaluate(async ({ width, height }) => {
      const element = globalThis.fixture.element;
      element.shadowRoot.querySelector(".root").setAttribute("data-controls", "visible");
      element.style.width = `${width}px`;
      element.style.height = `${height}px`;
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      const button = element.shadowRoot.querySelector('[data-control="hdr"]');
      const label = button.querySelector(".label");
      const style = getComputedStyle(label);
      return {
        ariaLabel: button.getAttribute("aria-label"),
        pressed: button.getAttribute("aria-pressed"),
        text: label.textContent,
        visible: button.checkVisibility(),
        appearance: {
          background: style.backgroundColor,
          border: style.borderColor,
          borderRadius: style.borderRadius,
          borderWidth: style.borderWidth,
          stroke: style.getPropertyValue("--hdr-badge-stroke").trim(),
          color: style.color,
          fontSize: style.fontSize,
          fontWeight: style.fontWeight,
          letterSpacing: style.letterSpacing,
          lineHeight: style.lineHeight,
          padding: style.padding,
          transitionDuration: style.transitionDuration,
        },
      };
    }, { width, height });
    const wide = await measure(620);
    assert.deepEqual(wide, {
      ariaLabel: "HDR", pressed: "true", text: "HDR", visible: true,
      appearance: {
        background: "rgb(255, 255, 255)",
        border: "rgb(255, 255, 255)",
        borderRadius: "6px",
        borderWidth: "1px",
        stroke: "1.5px",
        color: "rgb(12, 16, 32)",
        fontSize: "10px",
        fontWeight: "700",
        letterSpacing: "0.4px",
        lineHeight: "10px",
        padding: "3px 5px",
        transitionDuration: "0.15s",
      },
    });
    const target = await tab.evaluate(() => {
      const button = globalThis.fixture.element.shadowRoot.querySelector('[data-control="hdr"]');
      const { width, height } = button.getBoundingClientRect();
      const label = button.querySelector(".label").getBoundingClientRect();
      return { width, height, reachInline: width - label.width, reachBlock: height - label.height };
    });
    assert.ok(target.width >= 24 && target.height >= 24, `HDR hit target is ${target.width}x${target.height}`);
    assert.equal(target.reachInline, 16);
    assert.equal(target.reachBlock, 24);
    await tab.getByRole("button", { name: "HDR", exact: true }).click();
    const activation = await tab.evaluate(() => globalThis.fixture.ui.calls
      .find(([method, kind, options]) => method === "dispatch" && kind === "ACTIVATE" && options.argument === 15));
    assert.ok(activation, "the HDR pill sends its shared activation intent");
    await tab.mouse.move(0, 0);
    assert.deepEqual(await measure(619), {
      ariaLabel: "HDR", pressed: "true", text: "HDR", visible: false,
      appearance: wide.appearance,
    });
    assert.equal((await measure(390, 693)).visible, true);
    await tab.evaluate(() => {
      const ui = globalThis.fixture.ui;
      ui.update({ layout: { ...ui.section("layout"), name: "inline" } });
    });
    assert.equal((await measure(390, 693)).visible, false);
    const remoteAppearance = await tab.evaluate(() => {
      const element = globalThis.fixture.element;
      const root = element.shadowRoot.querySelector(".root");
      root.setAttribute("data-layout", "tv");
      const style = getComputedStyle(root.querySelector('[data-control="hdr"] .label'));
      return { background: style.backgroundColor, color: style.color };
    });
    assert.deepEqual(remoteAppearance, {
      background: "rgba(255, 255, 255, 0.2)",
      color: "rgb(255, 255, 255)",
    });
    await tab.evaluate(async () => {
      const ui = globalThis.fixture.ui;
      const controls = ui.section("controls").items;
      ui.update({
        controls: {
          items: controls.map((control) => control.name === "hdr"
            ? { ...control, pressed: false } : control),
        },
      });
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
    });
    const inactive = await measure(620);
    assert.equal(inactive.pressed, "false");
    assert.deepEqual(inactive.appearance, {
      ...wide.appearance,
      background: "rgba(0, 0, 0, 0)",
      border: "rgba(255, 255, 255, 0.62)",
      color: "rgba(255, 255, 255, 0.78)",
      transitionDuration: "0.14s, 0.12s, 0.14s, 0.1s, 0.12s",
    });
  });
});

test("folds the centre controls of a short player into the bottom row and restores them", { skip }, async () => {
  const [, mobile] = frames;
  const size = { width: 384, height: 160 };
  await withPlayer({ ...inFrame(mobile, LASER), size, reshape: { layout: HYBRID_LAYOUT } }, async (tab) => {
    const place = () => tab.evaluate(async () => {
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      const shadow = globalThis.fixture.element.shadowRoot;
      const button = shadow.querySelector('[data-control="play_pause"]');
      return { region: button.closest(".region").dataset.region, focused: shadow.activeElement === button };
    });
    const resize = (width, height) => tab.evaluate((size) => {
      globalThis.fixture.element.style.width = `${size.width}px`;
      globalThis.fixture.element.style.height = `${size.height}px`;
    }, { width, height });
    await tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector('[data-control="play_pause"]').focus());
    assert.deepEqual(await place(), { region: "bottom", focused: true });
    await tab.setViewportSize({ width: 800, height: 450 });
    await resize(800, 450);
    assert.deepEqual(await place(), { region: "centre", focused: true });
    await tab.setViewportSize({ width: 384, height: 160 });
    await resize(384, 160);
    assert.deepEqual(await place(), { region: "bottom", focused: true });
    await tab.evaluate(() => {
      const style = document.createElement("style");
      style.textContent = '.region[data-region="bottom"] [data-control="play_pause"] { flex: 0 0 100%; }';
      globalThis.fixture.element.shadowRoot.append(style);
    });
    const heights = [240, 256, 272, 288, 304, 320, 336, 352, 368, 384];
    const growing = new Map();
    for (const height of heights) {
      await resize(384, height);
      growing.set(height, await place());
    }
    assert.deepEqual(growing.get(heights.at(-1)), { region: "centre", focused: true });
    for (const height of heights.toReversed()) {
      await resize(384, height);
      assert.deepEqual(await place(), growing.get(height), `at ${height}px`);
    }
  });
});

test("keeps VOD progress beside Play while it fits and wraps when the controls crowd it", { skip }, async () => {
  const [desktop] = frames;
  for (const [width, height, density, liveButton, separate] of [
    [480, 270, "desktop", false, false],
    [340, 270, "desktop", false, false],
    [340, 270, "desktop", true, true],
    [340, 450, "tv", true, true],
  ]) {
    const size = { width, height };
    const framed = inFrame(desktop, COMET);
    const playback = { ...framed.playback, liveButton };
    const narrow = {
      ...framed, playback, size, context: { viewport: size }, attributes: { "data-lux-density": density },
    };
    await withPlayer(narrow, async (tab) => {
      const measured = await geometry(tab);
      assert.deepEqual({ clipped: measured.clipped, overlaps: measured.overlaps }, { clipped: [], overlaps: [] },
        `${width}x${height} ${density}: ${JSON.stringify(measured)}`);
      assert.ok(measured.seekWidth >= 132, `the seek bar is ${measured.seekWidth}px wide at ${width}px`);
      const differentRow = await tab.evaluate(() => {
        const shadow = globalThis.fixture.element.shadowRoot;
        const progress = shadow.querySelector(".seekbar .track").getBoundingClientRect();
        const play = shadow.querySelector('[data-control="play_pause"]').getBoundingClientRect();
        return progress.bottom <= play.top || progress.top >= play.bottom;
      });
      assert.equal(differentRow, separate, `the progress row at ${width}px with ${density} targets`);
    });
  }
});

test("the progress of a theme with its own spacing narrows on a phone before it leaves the row of the buttons", { skip }, async () => {
  const phone = frames.find(({ name }) => name === "mobile");
  for (const [width, height] of [[360, 640], [360, 203], [480, 270]]) {
    const size = { width, height };
    const framed = { ...inFrame(phone, "cat.lux.theme.firefly"), size, context: { ...phone.context, viewport: size } };
    await withPlayer(framed, async (tab) => {
      const measured = await geometry(tab);
      assert.deepEqual({ clipped: measured.clipped, overlaps: measured.overlaps }, { clipped: [], overlaps: [] });
      const [track, play] = await tab.evaluate(() => {
        const shadow = globalThis.fixture.element.shadowRoot;
        return [".track", '[data-control="play_pause"]'].map((name) => {
          const box = shadow.querySelector(name).getBoundingClientRect();
          return { top: box.top, bottom: box.bottom, width: box.width };
        });
      });
      assert.ok(track.top > play.top && track.bottom < play.bottom, `one row at ${width}px`);
      assert.ok(track.width >= 48, `the track is ${track.width}px wide at ${width}px`);
    });
  }
});

function seekReach(tab) {
  return tab.evaluate(() => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const bar = shadow.querySelector(".controls .seekbar");
    const track = bar.querySelector(".track").getBoundingClientRect();
    const host = globalThis.fixture.element.getBoundingClientRect();
    const x = track.left + track.width / 2;
    const hits = [];
    for (let y = host.top + 0.25; y < host.bottom; y += 0.5) {
      const found = shadow.elementFromPoint(x, y);
      if (found !== null && bar.contains(found)) hits.push(y);
    }
    return { above: track.top - hits[0], below: hits.at(-1) - track.bottom };
  });
}

test("gives the seek bar the design's area above and below its track", { skip }, async () => {
  const [desktop, mobile] = frames;
  const size = { width: 960, height: 540 };
  for (const [theme, pointer, touch] of [
    ["comet", [14, 14], [26, 14]],
    ["dawn", [14, 14], [26, 14]],
    ["horizon", [14, 14], [12, 16]],
    ["laser", [14, 0], [46, 0]],
    ["beam", [14, 0], [46, 0]],
  ]) {
    for (const [frame, [above, below]] of [[desktop, pointer], [mobile, touch]]) {
      const context = { ...frame.context, viewport: { width: 1000, height: 700 }, reducedMotion: "reduce" };
      await withPlayer({ ...inFrame(frame, `cat.lux.theme.${theme}`), size, context }, async (tab) => {
        const measured = await seekReach(tab);
        assert.ok(Math.abs(measured.above - above) <= 1 && Math.abs(measured.below - below) <= 1,
          `${theme} ${frame.name}: ${measured.above} above and ${measured.below} below`);
      });
    }
  }
});

test("keeps every theme token on the host when the controls are made again", { skip }, async () => {
  const attributes = { "data-lux-density": "desktop" };
  await withPlayer({ settings: { "ui.theme.id": DAYLIGHT }, attributes, size: { width: 960, height: 540 } }, async (tab) => {
    const states = await tab.evaluate(async (themes) => {
      const { element, player } = globalThis.fixture;
      const factory = element.uiFactory;
      const frames = async () => {
        for (let frame = 0; frame < 4; frame += 1) {
          await new Promise(requestAnimationFrame);
        }
      };
      const states = [];
      const record = async (name, density) => {
        await frames();
        element.showControls();
        await frames();
        const declared = element.shadowRoot.adoptedStyleSheets[1].cssRules[0].style;
        const computed = getComputedStyle(element);
        const names = [...declared].filter((property) => property.startsWith("--"));
        const button = element.shadowRoot.querySelector("button[data-control=\"play_pause\"]:not([hidden])");
        states.push({
          name,
          density,
          tokens: names.length,
          stale: names.filter((property) => computed.getPropertyValue(property).trim()
            !== declared.getPropertyValue(property).trim()),
          button: `${button.offsetWidth}x${button.offsetHeight}`,
        });
      };
      const show = async (density, { theme = themes[0], direction = "ltr", width = 960 } = {}) => {
        const phone = density === "phone";
        screen.style.width = `${phone ? 384 : width}px`;
        screen.style.height = `${phone ? 216 : 540}px`;
        screen.dir = direction;
        element.setAttribute("data-lux-density", density);
        if (player.getSetting("ui.theme.id") !== theme) {
          player.setSetting("ui.theme.id", theme);
        }
        player.setSetting("ui.spatial_navigation", density === "tv" ? "on" : "auto");
        element.uiFactory = factory;
        const name = `${theme} ${density} ${direction} ${width}`;
        await record(name, theme === themes[0] && direction === "ltr" && width === 960 ? density : null);
      };

      const screen = document.body.appendChild(document.createElement("div"));
      screen.style.width = "960px";
      screen.style.height = "540px";
      const fill = new CSSStyleSheet();
      fill.replaceSync("lux-player { display: block; width: 100%; height: 100%; }");
      document.adoptedStyleSheets = [fill];
      element.removeAttribute("style");
      screen.append(element);

      await record("start", "desktop");
      for (const density of ["tv", "desktop", "tv", "desktop", "phone", "desktop", "tv", "phone", "tv", "desktop"]) {
        await show(density);
      }
      for (const theme of themes.slice(1)) {
        await show("desktop", { theme });
        await show("tv", { theme, direction: "rtl" });
        await show("phone", { theme, direction: "rtl" });
      }
      await show("desktop", { width: 640 });
      await show("tv", { direction: "rtl" });
      const section = document.body.appendChild(document.createElement("section"));
      section.dir = "rtl";
      section.append(screen);
      await show("desktop");
      document.body.append(screen);
      await show("tv");
      await show("desktop");
      return states;
    }, [DAYLIGHT, COMET, LASER, DAWN]);

    assert.ok(states.every(({ tokens }) => tokens > 0));
    assert.deepEqual(states.filter(({ stale }) => stale.length > 0)
      .map(({ name, stale }) => `${name}: ${stale.length} stale, first ${stale[0]}`), []);
    const buttons = (density) => [...new Set(states.filter((state) => state.density === density)
      .map(({ button }) => button))];
    assert.equal(buttons("desktop").length, 1, `desktop buttons ${buttons("desktop")}`);
    assert.equal(buttons("tv").length, 1, `TV buttons ${buttons("tv")}`);
    assert.notEqual(buttons("desktop")[0], buttons("tv")[0]);
  });
});

test("follows a live theme switch while idle without rebuilding the controls", { skip }, async () => {
  const choose = (id, options = []) => ({ "ui.theme.id": id, "ui.theme.options": options });
  const sequence = [
    choose(DAYLIGHT), choose(COMET), choose(LASER), choose(DAYLIGHT), choose(LASER), choose(COMET), choose(DAYLIGHT),
    choose(LASER, ["controls=always"]), choose(LASER), choose(LASER, ["fill=ambient"]), choose(DAYLIGHT),
  ];
  const fresh = new Map();
  for (const settings of sequence) {
    const key = JSON.stringify(settings);
    if (!fresh.has(key)) {
      await withPlayer({ settings }, async (tab) => {
        fresh.set(key, { layout: await layoutSnapshot(tab), drawn: await drawnTheme(tab) });
      });
    }
  }
  const newlyDrawn = (settings) => fresh.get(JSON.stringify(settings));
  assert.notDeepEqual(newlyDrawn(choose(DAYLIGHT)).layout, newlyDrawn(choose(LASER)).layout);
  assert.notDeepEqual(newlyDrawn(choose(DAYLIGHT)).drawn.tokens, newlyDrawn(choose(LASER)).drawn.tokens);
  await withPlayer({ settings: sequence[0] }, async (tab) => {
    await tab.evaluate(() => {
      const { element, player } = globalThis.fixture;
      globalThis.kept = { ui: player.ui, play: element.shadowRoot.querySelector('[data-control="play_pause"]') };
    });
    for (const settings of sequence.slice(1)) {
      await tab.evaluate((values) => {
        for (const [key, value] of Object.entries(values)) {
          globalThis.fixture.player.setSetting(key, value);
        }
      }, settings);
      await tab.evaluate(() => new Promise((settled) => requestAnimationFrame(
        () => requestAnimationFrame(() => settled()))));
      assert.deepEqual({ layout: await layoutSnapshot(tab), drawn: await drawnTheme(tab) }, newlyDrawn(settings),
        JSON.stringify(settings));
    }
    assert.deepEqual(await tab.evaluate(() => {
      const { element, player } = globalThis.fixture;
      return {
        ui: player.ui === globalThis.kept.ui,
        play: element.shadowRoot.querySelector('[data-control="play_pause"]') === globalThis.kept.play,
      };
    }), { ui: true, play: true });
  });
});

test("replaces theme declarations without interpreting values as CSS declarations", { skip }, async () => {
  await withPlayer({ path: "/strict" }, async (tab) => {
    const frames = await tab.evaluate(async () => {
      const { element, player } = globalThis.fixture;
      const { LuxUiThemeSection } = await import("/web/lux_ui.mjs");
      const ui = player.ui;
      const section = ui.section.bind(ui);
      const frame = { changed: 1 << LuxUiThemeSection.THEME_TOKENS };
      const replaceSync = CSSStyleSheet.prototype.replaceSync;
      let batchWrites = 0;
      CSSStyleSheet.prototype.replaceSync = function (text) {
        batchWrites += 1;
        replaceSync.call(this, text);
      };
      const apply = (tokens) => {
        batchWrites = 0;
        ui.section = (name) => (name === "theme_tokens" ? { tokens } : section(name));
        ui.dispatchEvent(new CustomEvent("frame", { detail: frame }));
        const style = getComputedStyle(element);
        return {
          old: style.getPropertyValue("--lux-probe-old").trim(),
          current: style.getPropertyValue("--lux-probe-current").trim(),
          fallback: style.getPropertyValue("--lux-probe-fallback").trim(),
          opacity: style.opacity,
          batchWrites,
        };
      };
      const frames = [
        apply({ "probe.old": { type: "number", value: 1 } }),
        apply({
          "probe.old": { type: "number", value: "2; opacity: 0" },
          "probe.current": { type: "number", value: 3 },
          "probe.fallback": { type: "number", value: 5 },
        }),
        apply({ "probe.current": { type: "number", value: 4 } }),
        apply({ "probe.old": { type: "number", value: 1 } }),
        apply({ "probe.current": { type: "number", value: 6 } }),
        apply({ "probe.old": { type: "number", value: 1 } }),
        apply({ "probe.current": { type: "number", value: 4 } }),
      ];
      ui.section = section;
      CSSStyleSheet.prototype.replaceSync = replaceSync;
      return frames;
    });
    assert.deepEqual(frames, [
      { old: "1", current: "", fallback: "", opacity: "1", batchWrites: 1 },
      { old: "", current: "3", fallback: "5", opacity: "1", batchWrites: 0 },
      { old: "", current: "4", fallback: "", opacity: "1", batchWrites: 1 },
      { old: "1", current: "", fallback: "", opacity: "1", batchWrites: 0 },
      { old: "", current: "6", fallback: "", opacity: "1", batchWrites: 1 },
      { old: "1", current: "", fallback: "", opacity: "1", batchWrites: 0 },
      { old: "", current: "4", fallback: "", opacity: "1", batchWrites: 1 },
    ]);
    assert.deepEqual(await tab.evaluate(() => globalThis.violations), []);
  });
});

test("applies 400 theme properties within the switch budget", { skip }, async (t) => {
  const budget = process.env.LUX_THEME_SWITCH_STRICT === "1" ? 1 : 8;
  await withPlayer({}, async (tab) => {
    const measured = await tab.evaluate(async () => {
      const { element, player } = globalThis.fixture;
      const { LuxUiThemeSection } = await import("/web/lux_ui.mjs");
      const shadow = element.shadowRoot;
      const names = Array.from({ length: 400 }, (_, index) => `budget.colour_${index}`);
      const themes = [0, 1].map((variant) => ({
        tokens: Object.fromEntries(names.map((name, index) => [name, {
          type: "color",
          value: { space: "srgb", red: (index % 100) / 100, green: variant, blue: 0.5, alpha: 1 },
        }])),
      }));
      const probes = Array.from({ length: 200 }, (_, index) => {
        const probe = document.createElement("span");
        probe.style.color = `var(--lux-budget-colour_${index})`;
        shadow.append(probe);
        return probe;
      });
      const ui = player.ui;
      const section = ui.section.bind(ui);
      let variant = 0;
      ui.section = (name) => (name === "theme_tokens" ? themes[variant] : section(name));
      const frame = { changed: 1 << LuxUiThemeSection.THEME_TOKENS };
      const apply = () => {
        variant = 1 - variant;
        ui.dispatchEvent(new CustomEvent("frame", { detail: frame }));
        return probes.map((probe) => getComputedStyle(probe).color);
      };
      apply();
      const switches = 50;
      const startedAt = performance.now();
      for (let index = 0; index < switches; index += 1) {
        apply();
      }
      const milliseconds = (performance.now() - startedAt) / switches;
      const colours = [apply()[1], apply()[1]];
      ui.section = section;
      return { milliseconds, colours };
    });
    assert.notEqual(measured.colours[0], measured.colours[1]);
    t.diagnostic(`${measured.milliseconds.toFixed(3)} ms a switch of 400 properties and 200 elements`);
    assert.ok(measured.milliseconds <= budget, `${measured.milliseconds} ms is over ${budget} ms`);
  });
});

const GLASS = { "ui.theme.id": FIREFLY, "ui.surface.glass.enabled": true };
const NOISY = { noise: 0.03 };
const GLASS_BAR = { settings: GLASS, reshape: NOISY };

function dockState(tab) {
  return tab.evaluate(() => {
    const region = globalThis.fixture.element.shadowRoot.querySelector(".region[data-region=\"bottom\"]");
    const layer = region.querySelector(":scope > .glass");
    return {
      glass: region.hasAttribute("data-glass"),
      filter: layer === null ? null : getComputedStyle(layer).backdropFilter,
      layers: layer === null ? [] : [...layer.children].map((child) => child.className),
      background: getComputedStyle(region).backgroundColor,
    };
  });
}

async function assertSolidDock(tab, message) {
  await tab.waitForFunction(() => {
    const region = globalThis.fixture.element.shadowRoot.querySelector(".region[data-region=\"bottom\"]");
    return region.querySelector(":scope > .glass") === null && region.getAnimations().length === 0
      && getComputedStyle(region).backgroundColor !== "rgba(0, 0, 0, 0)";
  });
  assert.equal((await dockState(tab)).glass, false, message);
}

async function assertGlassDock(tab, message) {
  await tab.waitForFunction(() => {
    const region = globalThis.fixture.element.shadowRoot.querySelector(".region[data-region=\"bottom\"]");
    return region.querySelector(":scope > .glass") !== null && region.getAnimations().length === 0;
  });
  assert.deepEqual(await dockState(tab), {
    glass: true,
    filter: "blur(20px) saturate(1.65)",
    layers: ["glass-noise", "glass-tint"],
    background: "rgba(0, 0, 0, 0)",
  }, message);
}

const volumeLooks = [
  {
    theme: FIREFLY,
    glass: true,
    dot: 0,
    settings: { "ui.theme.id": FIREFLY, "ui.surface.glass.enabled": true },
    reshape: NOISY,
    checkDock: true,
  },
  {
    theme: "cat.lux.theme.lantern",
    glass: true,
    dot: 0,
    settings: { "ui.theme.id": "cat.lux.theme.lantern" },
    reshape: null,
    checkDock: false,
  },
  {
    theme: "cat.lux.theme.lumen",
    glass: false,
    dot: 14,
    settings: { "ui.theme.id": "cat.lux.theme.lumen" },
    reshape: null,
    checkDock: false,
  },
];

for (const engine of ["chromium", "webkit"]) {
  test(`${engine} keeps the Mac seek head at contact across the official themes and widths`, { skip }, async () => {
    const client = engine === "chromium" ? browser : await playwright.webkit.launch();
    try {
      await withPlayer({ client, playback: { duration: 100, position: 20, layout: "desktop" } }, async (tab) => {
        const cases = await tab.evaluate(async (themes) => {
          const { element, player, ui } = globalThis.fixture;
          const shadow = element.shadowRoot;
          const track = shadow.querySelector("[part=seekbar-track]");
          const knob = shadow.querySelector("[part=seekbar-knob]");
          const frame = () => new Promise((done) => requestAnimationFrame(done));
          const cases = [];
          const wheel = (x, y, deltaX, momentum = false) => {
            const event = new WheelEvent("wheel", {
              bubbles: true, composed: true, cancelable: true, clientX: x, clientY: y, deltaX, deltaY: 1,
            });
            Object.defineProperty(event, "momentum", { value: momentum });
            track.dispatchEvent(event);
            return event.defaultPrevented;
          };
          for (const rtl of [false, true]) {
            ui.update({ modes: { control_bar_rtl: rtl } });
            for (const theme of themes) {
              player.setSetting("ui.theme.id", theme);
              for (const width of [960, 560, 390]) {
                element.style.width = `${width}px`;
                element.style.height = `${width * 9 / 16}px`;
                await frame();
                await frame();
                const before = track.getBoundingClientRect();
                const x = before.left + before.width * .64;
                const y = before.top + before.height / 2;
                window.dispatchEvent(new PointerEvent("pointermove", { pointerType: "mouse", clientX: 1, clientY: 1 }));
                await frame();
                const consumed = wheel(x, y, 0);
                const errors = [];
                const sample = (expected) => {
                  const box = knob.getBoundingClientRect();
                  errors.push(Math.abs(box.left + box.width / 2 - expected));
                };
                sample(x);
                await frame();
                sample(x);
                wheel(x, y, -13);
                sample(x + 13);
                await frame();
                sample(x + 13);
                wheel(x, y, -100, true);
                cases.push({ theme, width, rtl, consumed, errors });
              }
            }
          }
          return cases;
        }, OFFICIAL);
        assert.equal(cases.length, 102);
        for (const { consumed, errors, ...where } of cases) {
          assert.equal(consumed, true, JSON.stringify(where));
          assert.ok(errors.every((error) => error <= 1), JSON.stringify({ ...where, errors }));
        }
      });
    } finally {
      if (client !== browser) await client.close();
    }
  });
}

test("Mac finger scrolling starts at the contact on an open themed volume slider", { skip }, async () => {
  await withPlayer({ settings: { "ui.theme.id": DAWN }, context: { reducedMotion: "reduce" } }, async (tab) => {
    const mute = tab.getByRole("button", { name: "Mute", exact: true });
    await tab.evaluate(() => { globalThis.fixture.player.volume = .25; });
    await tab.mouse.move(1, 1);
    await mute.evaluate(async (button) => {
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      const box = button.getBoundingClientRect();
      const point = { bubbles: true, composed: true, pointerType: "mouse", pointerId: 1,
        isPrimary: true, button: 0, clientX: box.left + box.width / 2, clientY: box.top + box.height / 2 };
      button.dispatchEvent(new PointerEvent("pointerdown", { ...point, buttons: 1 }));
      button.dispatchEvent(new PointerEvent("pointerup", point));
      button.dispatchEvent(new PointerEvent("click", { ...point, detail: 1 }));
    });
    const input = tab.getByRole("slider", { name: "Volume", exact: true });
    await input.waitFor();
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("input.volume")
      .hasAttribute("data-volume-open"));
    const actual = await input.evaluate(async (node) => {
      const line = node.parentElement.querySelector(".volume-track").getBoundingClientRect();
      const { element, player } = globalThis.fixture;
      window.dispatchEvent(new PointerEvent("pointermove", { pointerType: "mouse", clientX: 1, clientY: 1 }));
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      const fire = (target, deltaX, momentum) => {
        const event = new WheelEvent("wheel", { bubbles: true, composed: true, cancelable: true, deltaX,
          clientX: line.left + line.width * .7, clientY: line.top + line.height / 2 });
        Object.defineProperty(event, "momentum", { value: momentum });
        target.dispatchEvent(event);
        return event.defaultPrevented;
      };
      const started = fire(node, 0, false);
      const startLevel = player.volume;
      const moved = fire(element.shadowRoot.querySelector(".surface"), -line.width * .1, false);
      const released = fire(element.shadowRoot.querySelector(".surface"), -line.width, true);
      return { started, moved, released, startLevel, finalLevel: player.volume };
    });
    assert.equal(actual.started, true);
    assert.equal(actual.moved, true);
    assert.equal(actual.released, true);
    assert.ok(Math.abs(actual.startLevel - .7) < .005, JSON.stringify(actual));
    assert.ok(Math.abs(actual.finalLevel - .8) < .005, JSON.stringify(actual));
  });
});

for (const { theme, glass, dot, settings, reshape, checkDock } of volumeLooks) {
  test(`renders ${theme}'s upward volume ${glass ? "as a glass capsule" : "as a bare line"}`, { skip }, async () => {
    await withPlayer({ settings, context: { reducedMotion: "reduce" }, reshape }, async (tab) => {
      if (checkDock) await assertGlassDock(tab, "volume");
      await tab.evaluate(() => { globalThis.fixture.player.volume = 0.5; });
      const mute = tab.getByRole("button", { name: "Mute", exact: true });
      const slider = tab.getByRole("slider", { name: "Volume", exact: true });
      await mute.hover();
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector("input.volume").hasAttribute("data-volume-open"));
      assert.equal(await slider.getAttribute("aria-orientation"), "vertical");
      assert.equal(await slider.getAttribute("aria-valuetext"), "50%");
      const drawn = () => slider.evaluate((node) => {
        const frame = node.parentElement;
        const track = frame.querySelector(".volume-track");
        const dot = frame.querySelector(".volume-knob");
        const speaker = frame.parentElement.querySelector('[data-control="mute"]').getBoundingClientRect();
        const computed = getComputedStyle(frame);
        const box = frame.getBoundingClientRect();
        const line = track.getBoundingClientRect();
        return {
          capsule: frame.hasAttribute("data-volume-capsule"),
          background: computed.backgroundColor,
          border: computed.borderTopWidth,
          frame: [box.width, box.height],
          offCentre: Math.abs(box.x + box.width / 2 - speaker.x - speaker.width / 2),
          track: [line.width, line.height],
          fill: frame.querySelector(".volume-fill").getBoundingClientRect().height,
          dot: getComputedStyle(dot).display === "none" || getComputedStyle(dot).visibility === "hidden"
            || Number(getComputedStyle(dot).opacity) === 0 || getComputedStyle(dot).scale === "0"
            ? 0 : dot.getBoundingClientRect().width,
          awake: parseFloat(computed.getPropertyValue("--volume-awake")),
        };
      });
      await tab.locator(".volume-frame > input.volume").hover();
      const look = await drawn();
      assert.equal(look.capsule, glass);
      assert.equal(look.background, glass ? "rgba(16, 18, 30, 0.68)" : "rgba(0, 0, 0, 0)");
      assert.equal(look.border, glass ? "1px" : "0px");
      assert.deepEqual(look.frame, [glass ? 38 : 44, 124]);
      assert.ok(look.offCentre <= 0.5, `the slider is ${look.offCentre}px off the speaker`);
      assert.deepEqual(look.track, [look.awake, 96]);
      assert.equal(look.fill, 48);
      assert.equal(look.dot, dot);
      await mute.hover();
      for (const level of [0, 1]) {
        await tab.evaluate((value) => { globalThis.fixture.player.volume = value; }, level);
        await tab.waitForFunction((value) => globalThis.fixture.element.shadowRoot
          .querySelector("input.volume").getAttribute("aria-valuetext") === `${value * 100}%`, level);
        assert.equal((await drawn()).fill, level * 96);
      }
    });
  });
}

for (const theme of ["cat.lux.theme.laser", "cat.lux.theme.beam"]) {
  test(`keeps the seek line of ${theme} pressable under the open volume`, { skip }, async () => {
    await withPlayer({ settings: { "ui.theme.id": theme }, size: { width: 400, height: 225 }, context: { reducedMotion: "reduce" } }, async (tab) => {
      const mute = tab.getByRole("button", { name: "Mute", exact: true });
      await mute.waitFor();
      await mute.hover();
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector(".volume-frame[data-volume-mode=\"side\"] > input.volume[data-volume-open]"));
      const reached = await tab.evaluate(() => {
        const shadow = globalThis.fixture.element.shadowRoot;
        const bottom = shadow.querySelector("#root").getBoundingClientRect().bottom;
        const line = shadow.querySelector(".volume-track").getBoundingClientRect();
        const under = (x, y) => shadow.elementFromPoint(x, y)?.closest("button, .seekbar, .volume-frame")?.classList[0];
        const at = [0.05, 0.5, 0.95].map((part) => line.left + line.width * part);
        return {
          slider: at.map((x) => under(x, line.top + line.height / 2)),
          seek: [0.25, 0.5, 0.75].flatMap((part) => Array.from({ length: 18 }, (_, height) => (
            under(line.left + line.width * part, bottom - height - 1)))),
        };
      });
      assert.deepEqual(reached.slider, ["volume-frame", "volume-frame", "volume-frame"]);
      assert.deepEqual(new Set(reached.seek), new Set(["seekbar"]));
    });
  });
}

async function stripeContrast(tab) {
  const row = await tab.evaluate(() => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const region = shadow.querySelector(".region[data-region=\"bottom\"]").getBoundingClientRect();
    return { x: region.left + region.width / 4, y: region.top + 8, width: region.width / 2 };
  });
  const image = decodePng(await tab.screenshot({
    scale: "css", caret: "initial", clip: { x: row.x, y: row.y, width: row.width, height: 1 },
  }));
  const reds = Array.from({ length: image.width }, (_, x) => image.pixel(x, 0)[0]);
  return Math.max(...reds) - Math.min(...reds);
}

function stripeVideo(tab) {
  return tab.evaluate(() => {
    const canvas = globalThis.fixture.element.canvasElement;
    canvas.hidden = false;
    canvas.width = 800;
    canvas.height = 450;
    const painter = canvas.getContext("2d");
    for (let x = 0; x < 800; x += 20) {
      painter.fillStyle = "#fff";
      painter.fillRect(x, 0, 10, 450);
      painter.fillStyle = "#000";
      painter.fillRect(x + 10, 0, 10, 450);
    }
  });
}

test("blurs the picture behind a glass surface", { skip }, async () => {
  await withPlayer({ ...GLASS_BAR, path: "/strict" }, async (tab) => {
    await assertGlassDock(tab, "glass bar");
    await stripeVideo(tab);
    await tab.evaluate(() => {
      globalThis.fixture.element.shadowRoot.querySelector(".region .glass-tint").style.setProperty("background-color",
        "transparent");
    });
    const blurred = await stripeContrast(tab);
    await tab.evaluate(() => {
      globalThis.fixture.element.shadowRoot.querySelector(".region > .glass").style.setProperty("backdrop-filter", "none");
    });
    const sharp = await stripeContrast(tab);
    assert.ok(sharp > 200, `stripes behind the dock: ${sharp}`);
    assert.ok(blurred < sharp / 4, `the backdrop filter leaves ${blurred} of ${sharp}`);
    await tab.evaluate(() => globalThis.fixture.element.setAttribute("data-lux-contrast", "high"));
    await assertSolidDock(tab, "high contrast");
    assert.equal(await stripeContrast(tab), 0);
  });
});

test("draws no glass for a theme without a glass surface or with page tokens", { skip }, async () => {
  const layers = (tab) => tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelectorAll(".region > .glass").length);
  await withPlayer({ settings: { "ui.surface.glass.enabled": true } }, async (tab) => {
    assert.equal(await layers(tab), 0);
  });
  await withPlayer({ ...GLASS_BAR, attributes: { "page-tokens": "" } }, async (tab) => {
    assert.equal(await layers(tab), 0);
  });
});

test("follows a change of the glass setting at the next update", { skip }, async () => {
  await withPlayer(GLASS_BAR, async (tab) => {
    await assertGlassDock(tab, "before");
    await tab.evaluate(() => {
      globalThis.fixture.player.setSetting("ui.surface.glass.enabled", false);
      globalThis.fixture.element.setAttribute("poster", "");
    });
    await assertSolidDock(tab, "turned off");
  });
});

test("keeps glass solid while the setting or the low-memory profile asks", { skip }, async () => {
  for (const settings of [{ "ui.surface.glass.enabled": false }, { "perf.profile": "low_memory" }]) {
    await withPlayer({ ...GLASS_BAR, settings: { ...GLASS, ...settings } }, async (tab) => {
      await assertSolidDock(tab, JSON.stringify(settings));
    });
  }
});

test("switches glass to solid for reduced transparency and back", { skip }, async () => {
  await withPlayer(GLASS_BAR, async (tab) => {
    const session = await tab.context().newCDPSession(tab);
    const transparency = (value) => session.send("Emulation.setEmulatedMedia", {
      features: [{ name: "prefers-reduced-transparency", value }],
    });
    await assertGlassDock(tab, "before");
    await transparency("reduce");
    await assertSolidDock(tab, "reduced");
    await transparency("no-preference");
    await assertGlassDock(tab, "after");
  });
});

test("is solid from the first protected event until the next load", { skip }, async () => {
  await withPlayer(GLASS_BAR, async (tab) => {
    await assertGlassDock(tab, "clear");
    const sequence = await tab.evaluate(() => {
      const element = globalThis.fixture.element;
      const glass = () => element.shadowRoot.querySelectorAll(".region > .glass").length;
      element.videoElement.dispatchEvent(new Event("encrypted"));
      const protectedGlass = glass();
      element.videoElement.dispatchEvent(new Event("emptied"));
      return [protectedGlass, glass()];
    });
    assert.deepEqual(sequence, [0, 1]);
  });
});

const SWEPT_WIDTHS = [200, 239, 240, 260, 339, 340, 479, 480, 619, 620, 700];

function misfits(tab, width, language) {
  return tab.evaluate(async (wanted) => {
    const element = globalThis.fixture.element;
    element.setAttribute("lang", wanted.language);
    element.style.width = `${wanted.width}px`;
    element.style.height = "";
    for (let frame = 0; frame < 4; frame += 1) {
      await new Promise((done) => requestAnimationFrame(done));
    }
    const shadow = element.shadowRoot;
    const host = element.getBoundingClientRect();
    const shown = [...shadow.querySelectorAll("button, input.volume:not([data-volume-popup]), .time, .seekbar")]
      .filter((node) => node.getClientRects().length > 0 && node.getBoundingClientRect().width > 1
        && node.checkVisibility({ opacityProperty: true, visibilityProperty: true }))
      .map((node) => ({ node, name: node.dataset.control ?? node.className, box: node.getBoundingClientRect() }));
    const found = shown.filter(({ box }) => box.left < host.left - 0.5 || box.right > host.right + 0.5
      || box.top < host.top - 0.5 || box.bottom > host.bottom + 0.5).map(({ name }) => `clipped ${name}`);
    for (const { node, name } of shown) {
      const text = document.createRange();
      text.selectNodeContents(node);
      const written = node.matches(".time") ? text.getBoundingClientRect().width : node.scrollWidth;
      if (node.textContent.trim() !== "" && node.clientWidth > 0 && written > node.clientWidth + 1) {
        found.push(`spilt ${name}`);
      }
    }
    const drawn = ({ node, box }) => [...node.querySelectorAll(node.matches(".seekbar") ? ".track" : ".label:not(:empty), svg")]
      .map((part) => part.getBoundingClientRect()).find((part) => part.width > 0 && part.height > 0) ?? box;
    shown.forEach((first, index) => shown.slice(index + 1).forEach((second) => {
      const one = drawn(first);
      const two = drawn(second);
      if (Math.min(one.right, two.right) - Math.max(one.left, two.left) > 0.5
        && Math.min(one.bottom, two.bottom) - Math.max(one.top, two.top) > 0.5) {
        found.push(`overlap ${first.name}+${second.name}`);
      }
    }));
    for (const item of shown.filter(({ node }) => node.matches("button, .seekbar") && !node.disabled
      && getComputedStyle(node).pointerEvents !== "none")) {
      const box = drawn(item);
      const hit = shadow.elementFromPoint((box.left + box.right) / 2, (box.top + box.bottom) / 2);
      if (hit === null || !item.node.contains(hit)) {
        found.push(`unreachable ${item.name} under ${hit?.dataset.control ?? hit?.getAttribute("class")}`);
      }
    }
    return found.map((problem) => `${wanted.language} ${wanted.width}: ${problem}`);
  }, { width, language });
}

for (const theme of [DAYLIGHT, COMET, LASER, DAWN]) {
  test(`cuts and overlaps nothing of ${theme} from 200 to 700px in English, Spanish and Catalan`, { skip }, async () => {
    const [desktop, mobile] = frames;
    for (const frame of [desktop, mobile]) {
      for (const live of [false, true]) {
        const options = inFrame(frame, theme);
        options.playback.live = live;
        const size = { width: 700, height: 394 };
        const viewport = { width: 800, height: 600 };
        await withPlayer({ ...options, size, context: { ...options.context, viewport } }, async (tab) => {
          await tab.evaluate(() => {
            const sheet = new CSSStyleSheet();
            sheet.replaceSync("[data-chrome=\"stats\"] { display: none !important; }");
            const shadow = globalThis.fixture.element.shadowRoot;
            shadow.adoptedStyleSheets = [...shadow.adoptedStyleSheets, sheet];
          });
          const found = [];
          for (const language of ["en", "es", "ca"]) {
            for (const width of SWEPT_WIDTHS) {
              found.push(...await misfits(tab, width, language));
            }
          }
          assert.deepEqual(found, [], `${frame.name}, ${live ? "live" : "on demand"}`);
        });
      }
    }
  });
}

function cramped(tab, width) {
  return tab.evaluate(async (wanted) => {
    const element = globalThis.fixture.element;
    element.style.width = `${wanted}px`;
    element.style.height = "";
    for (let frame = 0; frame < 4; frame += 1) {
      await new Promise((done) => requestAnimationFrame(done));
    }
    const shadow = element.shadowRoot;
    const targets = [...shadow.querySelectorAll("button, input.volume:not([data-volume-popup]), .seekbar")]
      .filter((node) => node.getClientRects().length > 0 && !node.disabled && node.getBoundingClientRect().width > 1
        && node.checkVisibility({ opacityProperty: true, visibilityProperty: true })
        && getComputedStyle(node).pointerEvents !== "none");
    return targets.flatMap((node) => {
      const box = node.getBoundingClientRect();
      const owned = [-11.5, 11.5].every((across) => [-11.5, 11.5].every((down) => {
        const hit = shadow.elementFromPoint(box.x + box.width / 2 + across, box.y + box.height / 2 + down);
        return node.contains(hit);
      }));
      const name = node.dataset.control ?? node.getAttribute("class");
      return owned && box.width >= 24 && box.height >= 24 ? [] : [`${wanted}: ${name} ${box.width}x${box.height}`];
    });
  }, width);
}

test("has an official theme to sweep", () => {
  assert.equal(OFFICIAL.length, 17);
});

for (const theme of OFFICIAL) {
  test(`keeps every target of ${theme} at 24px or more from 200 to 700px`, { skip }, async () => {
    const [desktop, mobile] = frames;
    for (const frame of [desktop, mobile]) {
      for (const live of [false, true]) {
        const options = inFrame(frame, theme);
        options.playback.live = live;
        const size = { width: 700, height: 394 };
        const viewport = { width: 800, height: 600 };
        await withPlayer({ ...options, size, context: { ...options.context, viewport } }, async (tab) => {
          const found = [];
          for (const width of SWEPT_WIDTHS) {
            found.push(...await cramped(tab, width));
          }
          assert.deepEqual(found, [], `${frame.name}, ${live ? "live" : "on demand"}`);
        });
      }
    }
  });
}

function skipMisfits(tab, width, height, side, sequence) {
  return tab.evaluate(async (wanted) => {
    const element = globalThis.fixture.element;
    element.style.width = `${wanted.width}px`;
    element.style.height = `${wanted.height}px`;
    const settle = async () => {
      for (let frame = 0; frame < 6; frame += 1) {
        await new Promise((done) => requestAnimationFrame(done));
      }
    };
    await settle();
    globalThis.fixture.ui.update({ modes: {
      chrome_visible: true, skip: { side: wanted.side, seconds: 10, sequence: wanted.sequence },
    } });
    await settle();
    const shadow = element.shadowRoot;
    const face = shadow.querySelector(".skip-face");
    if (face === null || face.getClientRects().length === 0) return ["missing"];
    await Promise.all(face.getAnimations({ subtree: true }).map((animation) => animation.finished));
    await settle();
    const host = element.getBoundingClientRect();
    const parts = [...face.querySelectorAll("b, svg > path")].map((node) => node.getBoundingClientRect());
    const skip = {
      left: Math.min(...parts.map(({ left }) => left)), right: Math.max(...parts.map(({ right }) => right)),
      top: Math.min(...parts.map(({ top }) => top)), bottom: Math.max(...parts.map(({ bottom }) => bottom)),
    };
    const found = skip.left < host.left - 0.5 || skip.right > host.right + 0.5
      || skip.top < host.top - 0.5 || skip.bottom > host.bottom + 0.5 ? ["clipped"] : [];
    const cue = shadow.querySelector("[data-caption-cue]");
    if (cue === null) found.push("no caption to clear");
    const others = [...shadow.querySelectorAll("button, input.volume:not([data-volume-popup]), .time, .seekbar, [data-caption-cue]")]
      .filter((node) => node.getClientRects().length > 0
        && node.checkVisibility({ opacityProperty: true, visibilityProperty: true }));
    for (const node of others) {
      const painted = node.matches(".seekbar") ? node.querySelector(".track")
        : node.matches("button") ? node.querySelector("svg, .label:not(:empty)") : node;
      const box = (painted ?? node).getBoundingClientRect();
      const across = node === cue || Math.min(box.right, skip.right) - Math.max(box.left, skip.left) > 0.5;
      if (box.width > 1 && across
        && Math.min(box.bottom, skip.bottom) - Math.max(box.top, skip.top) > 0.5) {
        found.push(`over ${node.dataset.control ?? (node.matches("[data-caption-cue]") ? "caption" : node.className)}`);
      }
    }
    return found.map((problem) => `${wanted.width}x${wanted.height} ${wanted.side}: ${problem}`);
  }, { width, height, side, sequence });
}

const captionCue = {
  version: 1, showing: 1, safe_area: { inset_percent: 0 }, avoid_controls: true,
  preferences: {
    enabled: null, font_family: null, font_size_scale: null, text_color: null, text_opacity: null,
    background_color: null, background_opacity: null, window_color: null, window_opacity: null,
    edge_style: null, position_offset_percent: null,
  },
  cues: [{
    id: "1", start_us: 0, end_us: 600_000_000, region: null, writing_mode: "horizontal", direction: "ltr",
    text_align: "centre", placement: "flow",
    box: {
      horizontal: { from: "start", anchor: "centre", unit: "percent", offset: 50, extent: 100 },
      vertical: { from: "end", anchor: "end", unit: "lines", offset: 0, extent: null },
    },
    fade_in_us: 0, fade_out_us: 0, font_size_basis_height: 0, ruby: null,
    runs: [{
      text: "One line", voice: "", language: "", classes: [],
      bold: false, italic: false, underline: false, font_family: null, font_size: 0, colour: null,
    }],
  }],
  bitmap_cues: [],
};

test("keeps the finger seek preview clear of captions in every theme, size and language", {
  skip,
  timeout: 180_000,
}, async () => {
  const options = inFrame(frames[0], OFFICIAL[0]);
  options.size = { width: 960, height: 540 };
  options.context = { ...options.context, hasTouch: true, viewport: { width: 1000, height: 800 } };
  await withPlayer(options, async (tab) => {
    await tab.evaluate((document) => {
      globalThis.captionDocument = structuredClone(document);
      globalThis.captionVersion = 1;
      const { element } = globalThis.fixture;
      element.captionsFactory = () => ({
        take: () => ({ changed: true, version: globalThis.captionVersion, showing: 1, cueCount: 1 }),
        read: () => globalThis.captionDocument,
      });
      element.player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
      element.player.emit("loadedmetadata");
      globalThis.fixture.ui.update({ modes: { chrome_visible: true } });
    }, captionCue);
    await tab.locator("lux-player [data-caption-cue]").waitFor({ state: "attached" });
    const session = await tab.context().newCDPSession(tab);
    const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
    const sizes = [[960, 540], [600, 338], [400, 225], [330, 587], [390, 693]];
    const languages = [
      ["en", "A caption that needs room"],
      ["es", "Un subtítulo largo que necesita espacio"],
      ["ca", "Un subtítol llarg que necessita espai"],
    ];
    const settle = () => tab.evaluate(() => new Promise((resolve) => {
      requestAnimationFrame(() => requestAnimationFrame(resolve));
    }));
    try {
      for (const theme of OFFICIAL) {
        for (const [width, height] of sizes) {
          await tab.evaluate(({ id, w, h }) => {
            globalThis.fixture.element.style.width = `${w}px`;
            globalThis.fixture.element.style.height = `${h}px`;
            globalThis.fixture.player.setSetting("ui.theme.id", id);
          }, { id: theme, w: width, h: height });
          await settle();
          for (const [language, text] of languages) {
            await tab.evaluate(({ lang, caption }) => {
              const { element } = globalThis.fixture;
              element.lang = lang;
              const current = globalThis.captionDocument;
              current.cues[0].runs[0].text = caption;
              globalThis.captionVersion += 1;
              element.player.emit("loadedmetadata");
            }, { lang: language, caption: text });
            await settle();
            const track = await tab.locator("lux-player [part=seekbar-track]").boundingBox();
            await touch("touchStart", {
              id: 1, x: Math.round(track.x + track.width / 2), y: Math.round(track.y + track.height / 2),
            });
            for (const fraction of [0.1, 0.5, 0.9]) {
              await touch("touchMove", {
                id: 1, x: Math.round(track.x + track.width * fraction),
                y: Math.round(track.y + track.height / 2),
              });
              const visibility = await tab.locator("lux-player [part=captions]").evaluate((node) => getComputedStyle(node).visibility);
              if (width < 480) {
                const state = await tab.evaluate(() => {
                  const root = globalThis.fixture.element.shadowRoot.querySelector("[part=root]");
                  const captions = root.querySelector("[part=captions]");
                  return {
                    width: captions.clientWidth,
                    dragging: root.querySelector(".seekbar").hasAttribute("data-finger-scrub"),
                    narrow: root.hasAttribute("data-preview-hides-captions"),
                  };
                });
                assert.equal(visibility, "hidden", `${theme}, ${width}x${height}, ${language}: ${JSON.stringify(state)}`);
              } else {
                const gap = await tab.evaluate(() => {
                  const root = globalThis.fixture.element.shadowRoot;
                  const cue = root.querySelector("[data-caption-cue]").getBoundingClientRect();
                  const preview = root.querySelector(".scrub-time").getBoundingClientRect();
                  return Math.max(cue.left - preview.right, preview.left - cue.right,
                    cue.top - preview.bottom, preview.top - cue.bottom);
                });
                assert.ok(gap >= 5, `${theme}, ${width}x${height}, ${language}, ${fraction}: ${gap}px`);
              }
            }
            await touch("touchEnd");
          }
        }
      }
    } finally {
      await session.detach();
    }
  });
});

for (const [theme, look] of [["cat.lux.theme.comet", "number"], ["cat.lux.theme.dawn", "arrow"]]) {
  test(`keeps the ${look} skip feedback clear of the controls and above a one-line caption at each width`, { skip }, async () => {
    const [desktop, mobile] = frames;
    for (const frame of [desktop, mobile]) {
      const size = { width: 700, height: 394 };
      const context = { ...frame.context, viewport: { width: 800, height: 1400 } };
      await withPlayer({ ...inFrame(frame, theme), size, context }, async (tab) => {
        await tab.evaluate((document) => {
          const { element } = globalThis.fixture;
          element.captionsFactory = () => ({
            take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
            read: () => document,
          });
          element.player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
          element.player.emit("loadedmetadata");
        }, captionCue);
        await tab.locator("lux-player [data-caption-cue]").waitFor({ state: "attached" });
        const found = [];
        let sequence = 0;
        for (const width of SWEPT_WIDTHS) {
          const heights = [Math.round(width * 9 / 16), ...(width <= 480 ? [Math.round(width * 16 / 9)] : [])];
          for (const height of heights) {
            for (const side of ["back", "forward"]) {
              sequence += 1;
              found.push(...await skipMisfits(tab, width, height, side, sequence));
            }
          }
        }
        assert.equal(await tab.locator("lux-player .skip-feedback").getAttribute("data-look"), look);
        assert.deepEqual(found, [], frame.name);
      });
    }
  });
}

test("keeps mini list categories padded and gives the remaining width to options", { skip }, async () => {
  const [desktop] = frames;
  const size = { width: 240, height: 135 };
  await withPlayer({ ...inFrame(desktop, "cat.lux.theme.comet"), size, context: { viewport: size } }, async (tab) => {
    for (const rtl of [false, true]) {
      const result = await tab.evaluate(async (rtl) => {
        const { element, ui } = globalThis.fixture;
        const item = (id, text, kind, children = []) => ({
          id, label_key: "menu.literal", label_args: { text }, kind, selected: kind === "choice", children,
        });
        ui.update({
          modes: { ...ui.section("modes"), rtl },
          menu: { open: true, path: [], highlighted: 0, root: item("", "", "submenu", [
            item("quality", "Quality", "submenu", [item("quality:auto", "Auto, 1440p", "choice")]),
            item("audio", "Audio", "submenu", [item("en", "English", "choice")]),
          ]) },
        });
        await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
        const menu = element.shadowRoot.querySelector(".menu");
        await Promise.allSettled(menu.getAnimations({ subtree: true }).map((animation) => animation.finished));
        const categories = [...menu.querySelectorAll("[data-category]")].map((row) => {
          const shape = row.getBoundingClientRect();
          const label = row.querySelector(".menu-label").getBoundingClientRect();
          const style = getComputedStyle(row, "::before");
          return {
            width: shape.width, before: label.left - shape.left, after: shape.right - label.right,
            reach: rtl ? style.right : style.left,
          };
        });
        const option = menu.querySelector(".menu-options [data-index]");
        const label = option.querySelector(".menu-label");
        return { categories, width: option.getBoundingClientRect().width, clipping: label.scrollWidth - label.clientWidth };
      }, rtl);
      assert.equal(result.categories.length, 2);
      assert.notEqual(result.categories[0].width, result.categories[1].width);
      for (const row of result.categories) {
        assert.ok(row.width <= 90);
        assert.ok(Math.abs(row.before - 10) < .1);
        assert.ok(Math.abs(row.after - 10) < .1);
        assert.equal(row.reach, "-34px");
      }
      assert.ok(result.width > 140);
      assert.equal(result.clipping, 0);
    }
  });
});

test("paints the TV quality Auto pill and segments with their selected fills", { skip }, async () => {
  const tv = frames.find(({ name }) => name === "tv");
  const size = { width: 1920, height: 1080 };
  for (const theme of ["lumen", "spectrum"]) {
    await withPlayer({ ...inFrame(tv, `cat.lux.theme.${theme}`), size,
      context: { viewport: size, reducedMotion: "reduce" } }, async (tab) => {
      await tab.evaluate(() => {
        const choice = (id, text, selected, extra = {}) => ({
          id, label_key: "menu.literal", label_args: { text }, kind: "choice", selected, children: [], ...extra,
        });
        const quality = {
          id: "quality", label_key: "menu.quality", label_args: {}, kind: "submenu", children: [
            choice("1440p", "1440p", false, { group: "menu.quality", video: { height: 1440 } }),
            choice("quality:auto", "Auto", true, { video: { height: 1440 } }),
            choice("av1", "AV1", true, { group: "menu.codec" }),
          ],
        };
        globalThis.fixture.ui.update({
          menu: { open: true, path: [0], highlighted: 0, root: { children: [quality] } },
        });
      });
      const pill = tab.locator('lux-player .menu-pill[aria-checked="true"]');
      const segment = tab.locator('lux-player .menu-segment [aria-checked="true"]');
      const background = (item) => item.evaluate((node) => getComputedStyle(node).backgroundColor);
      assert.equal(await background(pill), "rgba(255, 255, 255, 0.26)");
      assert.equal(await background(segment), "rgba(255, 255, 255, 0.3)");
    });
  }
});

test("keeps the settings menu of a short wide player inside it", { skip }, async () => {
  const [desktop] = frames;
  const size = { width: 640, height: 200 };
  await withPlayer({ ...inFrame(desktop, DAYLIGHT), size, context: { viewport: size } }, async (tab) => {
    const measured = await tab.evaluate(async () => {
      const leaf = (id, key, children = []) => ({
        id, label_key: key, label_args: {}, kind: children.length > 0 ? "choice" : "submenu", selected: false, children,
      });
      globalThis.fixture.ui.update({ menu: { open: true, path: [], highlighted: 0, root: leaf("", "", [
        leaf("audio", "menu.audio"), leaf("captions", "menu.captions"), leaf("quality", "menu.quality"), leaf("speed", "menu.speed"),
      ]) } });
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      const element = globalThis.fixture.element;
      const menu = element.shadowRoot.querySelector("[part~=menu]");
      const scroller = menu.querySelector(".menu-scroll");
      const host = element.getBoundingClientRect();
      const panel = menu.getBoundingClientRect();
      const fades = scroller.hasAttribute("data-more") && getComputedStyle(scroller).maskImage !== "none";
      return { above: panel.top - host.top, scrolls: scroller.scrollHeight > scroller.clientHeight, fades };
    });
    assert.ok(measured.above >= 0, `the menu starts ${-measured.above}px above the player`);
    assert.equal(measured.scrolls, true);
    assert.equal(measured.fades, true);

    const scroller = tab.locator("lux-player .menu-scroll");
    for (const remaining of [7, 6, 0, 7]) {
      const actual = await scroller.evaluate((node, remaining) => {
        node.scrollTop = node.scrollHeight - node.clientHeight - remaining;
        return node.scrollHeight - node.clientHeight - node.scrollTop;
      }, remaining);
      assert.equal(actual, remaining);
      await tab.waitForFunction(({ remaining }) => {
        const node = globalThis.fixture.element.shadowRoot.querySelector(".menu-scroll");
        return (getComputedStyle(node).maskImage !== "none") === (remaining > 6);
      }, { remaining });
    }
  });
});

test("a landscape panel covers chrome below 800 px on touch", { skip }, async () => {
  const cases = [
    { width: 339, themes: [PANEL_THEMES[0]], expected: "hidden", corner: "10px" },
    { width: 400, themes: PANEL_THEMES, expected: "hidden", corner: "12px" },
    { width: 479, themes: [PANEL_THEMES[0]], expected: "hidden", corner: "12px" },
    { width: 480, themes: [PANEL_THEMES[0]], expected: "hidden" },
    { width: 400, themes: [PANEL_THEMES[0]], expected: "hidden", touch: false },
    { width: 620, themes: [PANEL_THEMES[0]], expected: "hidden" },
    { width: 700, themes: PANEL_THEMES, expected: "hidden" },
    { width: 799, themes: [PANEL_THEMES[0]], expected: "hidden" },
    { width: 800, themes: [PANEL_THEMES[0]], expected: "visible" },
    { width: 700, themes: [PANEL_THEMES[0]], expected: "visible", touch: false },
  ];
  for (const { width, themes, expected, touch = true, corner } of cases) {
    const size = { width, height: Math.max(200, Math.round(width * 9 / 16)) };
    for (const theme of themes) {
      await withPlayer({
        settings: { "ui.theme.id": theme },
        context: { hasTouch: touch, isMobile: touch, viewport: size, reducedMotion: "reduce" },
        size,
      }, async (tab) => {
        await tab.addStyleTag({ content: "body { margin: 0; }" });
        const gear = tab.locator("lux-player [data-control=settings]");
        if (touch) {
          await gear.tap();
        } else {
          await gear.click();
        }
        await tab.waitForFunction(({ expected, touch }) => {
          const shadow = globalThis.fixture.element.shadowRoot;
          const menu = shadow.querySelector(".menu");
          const root = shadow.querySelector(".root");
          return menu !== null && !menu.hidden && root.hasAttribute("data-touch-input") === touch
            && getComputedStyle(shadow.querySelector(".controls")).visibility === expected
            && getComputedStyle(shadow.querySelector(".captions")).visibility === expected;
        }, { expected, touch });
        const menu = tab.locator("lux-player .menu");
        const frame = await menu.boundingBox();
        const player = await tab.locator("lux-player .root").boundingBox();
        assert.ok(frame && player, `${theme} at ${width}px`);
        assert.equal(player.x, 0);
        const bottom = player.y + player.height - frame.y - frame.height;
        if (width < 480) {
          assert.equal(frame.x, player.x);
          assert.equal(frame.y, player.y);
          assert.equal(frame.width, player.width);
          assert.equal(bottom, touch ? 20 : 0, `${theme} at ${width}px: ${JSON.stringify({ frame, player })}`);
          if (corner) assert.equal(await menu.evaluate((node) => getComputedStyle(node).borderRadius), corner);
        } else if (expected === "hidden") {
          assert.equal(bottom, 10);
          assert.ok(frame.y >= player.y + 10);
          assert.equal(await menu.evaluate((node) => getComputedStyle(node).maxHeight), "calc(100% - 20px)");
        } else {
          assert.equal(bottom, 72);
        }
        if (touch && width < 480) {
          await tab.locator("lux-player .menu-close").tap();
        } else if (touch) {
          await tab.touchscreen.tap(20, 20);
        } else {
          await tab.keyboard.press("Escape");
        }
        await menu.waitFor({ state: "hidden" });
        assert.equal(await tab.locator("lux-player .controls").evaluate((node) => getComputedStyle(node).visibility), "visible");
      });
    }
  }
});

test("compact settings panels round their corners for mouse input", { skip }, async () => {
  const cases = [
    { width: 339, themes: [DAWN], radius: "10px" },
    { width: 400, themes: PANEL_THEMES, radius: "12px" },
    { width: 479, themes: [DAWN], radius: "12px" },
    { width: 480, themes: [DAWN], radius: "16px" },
  ];
  for (const { width, themes, radius } of cases) {
    const size = { width, height: Math.round(width * 9 / 16) };
    for (const theme of themes) {
      await withPlayer({
        settings: { "ui.theme.id": theme },
        context: { viewport: size, reducedMotion: "reduce" },
        size,
      }, async (tab) => {
        await tab.locator("lux-player [data-control=settings]").click();
        const menu = tab.locator("lux-player .menu[data-menu-style=panel]");
        await menu.waitFor({ state: "visible" });
        assert.equal(await menu.evaluate((node) => getComputedStyle(node).borderRadius), radius, `${theme} at ${width}px`);
      });
    }
  }
});

test("a theme can choose the landscape touch sheet cutoff and inset", { skip }, async (t) => {
  const size = { width: 750, height: 420 };
  const bundle = JSON.parse(await readFile(resolve(repositoryRoot, "themes/dawn.lux"), "utf8"));
  const manifest = bundle.files["theme.json"];
  manifest.id = "cat.lux.test.touch.sheet";
  manifest.settingsMenu = "sheet";
  manifest.settings["ui.controls.touch_menu_cover_below_px"] = 750;
  manifest.settings["ui.controls.touch_menu_inset_px"] = 16;
  await withPlayer({ context: { viewport: size, hasTouch: true, isMobile: true, reducedMotion: "reduce" }, size }, async (tab) => {
    const report = await tab.evaluate(({ text, id }) => {
      const { player } = globalThis.fixture;
      const registered = player.registerTheme(new TextEncoder().encode(text));
      player.setSetting("ui.theme.id", id);
      return registered;
    }, { text: JSON.stringify(bundle), id: manifest.id });
    if (report.diagnostics?.some(({ rule }) => rule === "theme.registry.unavailable")) {
      t.skip("this build has no runtime theme loader");
      return;
    }
    assert.equal(report.registered, true, JSON.stringify(report));
    await tab.locator("lux-player [data-control=settings]").tap();
    const menu = tab.locator('lux-player .menu[data-menu-style="sheet"]:not([hidden])');
    await menu.waitFor();
    const root = tab.locator("lux-player .root");
    const coverage = () => root.evaluate((node) => getComputedStyle(node.querySelector(".controls")).visibility);
    assert.equal(await coverage(), "visible");
    for (const [width, gap] of [[749, 16], [400, 32]]) {
      await tab.locator("lux-player").evaluate((element, pixels) => {
        element.style.width = `${pixels}px`;
        element.style.height = `${Math.round(pixels * 9 / 16)}px`;
      }, width);
      await tab.waitForFunction((width) => {
        const root = globalThis.fixture.element.shadowRoot.querySelector(".root");
        const menu = root.querySelector(".menu");
        const small = width < 480;
        return root.clientWidth === width && root.hasAttribute("data-touch-menu-width")
          && !root.hasAttribute("data-theme-portrait")
          && root.hasAttribute("data-width-small") === small
          && menu.hasAttribute("data-small") === small;
      }, width);
      const player = await root.boundingBox();
      const frame = await menu.boundingBox();
      assert.equal(player.y + player.height - frame.y - frame.height, gap);
      assert.equal(await coverage(), "hidden");
    }
  });
});

for (const [name, surface, listed] of [["daylight", "box", true], ["dawn", "bare", false]]) {
  test(`opens the ${surface} statistics panel of the ${name} theme`, { skip }, async () => {
    const bundle = await readFile(resolve(repositoryRoot, `themes/${name}.lux`), "utf8");
    await withPlayer({}, async (tab) => {
      await tab.evaluate(({ text, id }) => {
        const { player } = globalThis.fixture;
        player.registerTheme(new TextEncoder().encode(text), { allowPublisherChange: true });
        player.setSetting("ui.theme.id", id);
      }, { text: bundle, id: `cat.lux.theme.${name}` });
      const settings = tab.getByRole("button", { name: "Settings", exact: true });
      const panel = tab.locator("lux-player [part=stats]");
      const row = tab.getByRole("menuitem", { name: "Statistics", exact: true });
      await settings.focus();
      await tab.keyboard.press("Enter");
      await tab.getByRole("menu").first().waitFor();
      if (listed) {
        await row.focus();
        await tab.keyboard.press("Enter");
      } else {
        assert.equal(await row.count(), 0);
        await tab.keyboard.press("Escape");
        await tab.evaluate(() => { globalThis.fixture.element.statsVisible = true; });
      }
      await panel.waitFor();
      assert.equal(await panel.getAttribute("data-surface"), surface);
      await tab.getByRole("menu").first().waitFor({ state: "hidden" });
      assert.equal(await tab.locator("lux-player .stats-shade").isVisible(), surface === "bare");
      assert.equal(await tab.evaluate(() => globalThis.fixture.element.shadowRoot.activeElement?.dataset.control), "settings");
    });
  });
}

test("keeps the loading-ring shadow aligned with its spinner when statistics are open", { skip }, async () => {
  await withPlayer({}, async (tab) => {
    await tab.evaluate(() => { globalThis.fixture.element.statsVisible = true; });
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".stats").hidden === false);
    const centres = await tab.evaluate(() => {
      const root = globalThis.fixture.element.shadowRoot.querySelector(".root");
      const spinner = root.querySelector(".spinner");
      const shadow = root.querySelector(".ring-shadow");
      root.setAttribute("data-loading-ring", "");
      root.style.setProperty("--ring-area", "72px");
      root.style.setProperty("--ring-top", "0.5");
      spinner.hidden = false;
      shadow.hidden = false;
      const centre = (node) => {
        const bounds = node.getBoundingClientRect();
        return bounds.left + bounds.width / 2;
      };
      const loading = [centre(spinner), centre(shadow)];
      root.setAttribute("data-reconnecting", "");
      const reconnecting = [centre(spinner), centre(shadow)];
      return { loading, reconnecting };
    });
    assert.equal(centres.loading[0], centres.loading[1]);
    assert.notEqual(centres.reconnecting[0], centres.loading[0]);
    assert.equal(centres.reconnecting[0], centres.reconnecting[1]);
  });
});

test("fills the code squares of a glass theme darker", { skip }, async () => {
  const bundle = await readFile(resolve(repositoryRoot, "themes/opal.lux"), "utf8");
  await withPlayer({}, async (tab) => {
    const fill = () => tab.locator("lux-player .statistics-square").last()
      .evaluate((square) => getComputedStyle(square).backgroundColor);
    assert.equal(await fill(), "rgba(6, 9, 20, 0.45)");
    await tab.evaluate((text) => {
      const { player } = globalThis.fixture;
      player.registerTheme(new TextEncoder().encode(text), { allowPublisherChange: true });
      player.setSetting("ui.theme.id", "cat.lux.theme.opal");
    }, bundle);
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
      .querySelector(".statistics-code").hasAttribute("data-glass"));
    assert.equal(await fill(), "rgba(16, 18, 30, 0.62)");
  });
});

test("lets every official theme control be pressed as soon as it starts to show", { skip }, async () => {
  await withPlayer({}, async (tab) => {
    for (const theme of OFFICIAL) {
      const name = theme.replace("cat.lux.theme.", "");
      const bundle = await readFile(resolve(repositoryRoot, `themes/${name}.lux`), "utf8");
      await tab.evaluate(({ text, id }) => {
        const { player } = globalThis.fixture;
        player.registerTheme(new TextEncoder().encode(text), { allowPublisherChange: true });
        player.setSetting("ui.theme.id", id);
      }, { text: bundle, id: theme });
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector("[part=controls]").hasAttribute("data-themed"));
      await tab.evaluate(async () => {
        const { element } = globalThis.fixture;
        const waitFrame = () => new Promise((done) => requestAnimationFrame(done));
        await waitFrame();
        await waitFrame();
        element.ui.dispatch("HIDE_CONTROLS");
      });
      await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot
        .querySelector("[part=root]").getAttribute("data-controls") === "hidden");
      const target = await tab.evaluate(async () => {
        const { element } = globalThis.fixture;
        const shadow = element.shadowRoot;
        element.ui.dispatch("SHOW_CONTROLS");
        await new Promise((done) => requestAnimationFrame(done));
        const buttons = [...shadow.querySelectorAll(".controls button:not([hidden])")]
          .filter((button) => !button.disabled && button.getBoundingClientRect().width > 0);
        const blocked = [];
        for (const button of buttons) {
          const box = button.getBoundingClientRect();
          const hit = shadow.elementFromPoint(box.left + box.width / 2, box.top + box.height / 2);
          if (hit === null || !button.contains(hit)) {
            blocked.push(`${button.dataset.control}:${hit?.getAttribute("class") ?? "null"}`);
          }
        }
        const targetButton = buttons[0];
        const box = targetButton.getBoundingClientRect();
        globalThis.clickedDuringShow = false;
        targetButton.addEventListener("click", () => {
          globalThis.clickedDuringShow = true;
        }, { once: true });
        return { blocked, control: targetButton.dataset.control, x: box.left + box.width / 2, y: box.top + box.height / 2 };
      });
      assert.deepEqual(target.blocked, [], `${theme} had blocked controls during show`);
      await tab.mouse.click(target.x, target.y);
      assert.equal(await tab.evaluate(() => globalThis.clickedDuringShow), true, `${theme} ${target.control} did not receive click`);
    }
  });
});

test("touch, mouse, keyboard and the remote each have one accessible Pause at every width", { skip }, async () => {
  for (const television of [false, true]) {
    await withPlayer({
      context: { hasTouch: true, reducedMotion: "reduce" },
      settings: { "ui.spatial_navigation": television ? "on" : "off" },
      playback: { layout: television ? "tv" : "desktop", duration: 180, position: 60 },
    }, async (tab) => {
      await tab.evaluate(async () => {
        const { controlsSection } = await import("/scripts/fake-ui.mjs");
        globalThis.fixture.ui.update({ controls: controlsSection({ playing: true }),
          modes: { phase: "playing" } });
      });
      const player = tab.locator("lux-player");
      const root = player.locator(".root");
      const pause = player.getByRole("button", { name: "Pause", exact: true });
      const surface = player.locator(".surface");
      const bar = player.locator('button[data-control="play_pause"]');
      const centre = player.locator(".centre-play");
      const activatePause = async (input, width, centreButton, activate) => {
        await tab.evaluate(() => { globalThis.fixture.ui.calls.length = 0; });
        await activate();
        const call = centreButton ? "TOGGLE_PLAY" : "ACTIVATE";
        const actions = await tab.evaluate((kind) => globalThis.fixture.ui.intents(kind), call);
        assert.deepEqual(actions, [call], `${input} Pause at ${width}`);
      };
      const checkGeometry = async (input, width) => {
        const { overlaps, covered, clipped } = await root.evaluate((node) => {
          const shadow = node.getRootNode();
          const playerBox = shadow.host.getBoundingClientRect();
          const buttons = [...node.querySelectorAll(".controls button[data-control], .region-host button[data-control], .centre-play")]
            .map((button) => ({ button, box: button.getBoundingClientRect(), name: button.dataset.control ?? "centre" }))
            .filter(({ button, box }) => box.width > 0 && !button.disabled && getComputedStyle(button).visibility === "visible");
          const overlaps = [];
          const covered = [];
          const clipped = [];
          for (const [index, { button, box, name }] of buttons.entries()) {
            const hit = shadow.elementFromPoint(box.left + box.width / 2, box.top + box.height / 2);
            if (!button.contains(hit)) covered.push({ name, hit: hit?.className, y: box.top + box.height / 2 });
            const face = name === "centre" ? box : button.querySelector(".icon").getBoundingClientRect();
            if (face.left < playerBox.left - .5 || face.right > playerBox.right + .5
              || face.top < playerBox.top - .5 || face.bottom > playerBox.bottom + .5) {
              clipped.push({ name, face: face.toJSON(), player: playerBox.toJSON() });
            }
            for (const other of buttons.slice(index + 1)) {
              const mark = other.name === "centre" ? other.box : other.button.querySelector(".icon").getBoundingClientRect();
              if (Math.min(face.right, mark.right) - Math.max(face.left, mark.left) > .5
                && Math.min(face.bottom, mark.bottom) - Math.max(face.top, mark.top) > .5) {
                overlaps.push([name, other.name]);
              }
            }
          }
          return { overlaps, covered, clipped };
        });
        assert.deepEqual(overlaps, [], `${input} overlap at ${width}`);
        assert.deepEqual(clipped, [], `${input} clipped controls at ${width}`);
        assert.deepEqual(covered, [], `${input} covered controls at ${width}`);
      };
      for (const width of [240, 300, 340, 400, 560, 960]) {
        await player.evaluate((element, size) => {
          element.style.width = `${size}px`;
          element.style.height = `${size * 9 / 16}px`;
        }, width);
        await tab.evaluate(() => new Promise((done) =>
          requestAnimationFrame(() => requestAnimationFrame(done))));
        const picture = await surface.boundingBox();
        assert.equal(await root.evaluate((node) => node.clientWidth), width);
        if (!television) {
          await tab.touchscreen.tap(picture.x + picture.width / 4, picture.y + 24);
          assert.equal(await pause.count(), 1, `touch at ${width}`);
          assert.equal(await centre.isVisible(), width >= 340, `centre at ${width}`);
          assert.equal(await bar.isVisible(), width < 340, `bar at ${width}`);
          await checkGeometry("touch", width);
          await activatePause("touch", width, width >= 340, () => pause.tap());
          await tab.mouse.move(picture.x + 20, picture.y + 24);
          await tab.mouse.click(picture.x + 20, picture.y + 24);
          await checkGeometry("mouse", width);
          await activatePause("mouse", width, false, () => pause.click());
        }
        const input = television ? "TV" : "keyboard";
        assert.equal(await pause.count(), 1, `${input} at ${width}`);
        assert.equal(await bar.isVisible(), true);
        await checkGeometry(input, width);
        await tab.keyboard.press("Tab");
        await pause.focus();
        assert.equal(await root.getAttribute("data-keyboard-focus"), "");
        const focus = await pause.evaluate((button, white) => {
          const face = getComputedStyle(button.querySelector(".icon"));
          return white.includes(face.backgroundColor) || face.outlineStyle === "solid"
            || getComputedStyle(button).outlineStyle === "solid";
        }, WHITE_SERIALIZATIONS);
        assert.ok(focus, `${input} focus at ${width}`);
        await activatePause(input, width, false, () => tab.keyboard.press("Enter"));
      }
    });
  }
});

const compactWindows = [[240, 135], [300, 169], [339, 191], [340, 192], [300, 450]];
const compactLanguages = ["en", "ca", "ar-XB"];

function compactMoment(tab, moment, rtl, code = 1010) {
  return tab.evaluate(async ({ moment, rtl, code }) => {
    const { controlsSection, defaultSections } = await import("/scripts/fake-ui.mjs");
    const { element, ui } = globalThis.fixture;
    const base = defaultSections({ rtl, layout: ui.section("modes").layout, duration: 600_000_000, position: 228_000_000 });
    const seek_bar = { ...base.seek_bar, ad: undefined };
    const modes = { ...base.modes, phase: moment === "paused" ? "paused" : "playing",
      reconnecting: undefined, notice: undefined };
    const menu = base.menu;
    const upNext = moment === "up next" ? { countdown_seconds: 8, label_key: "notice.up_next" } : undefined;
    element.nextVideo = upNext ? { title: "La pròxima pel·lícula", duration: 600 } : null;
    element.statsVisible = false;
    const controls = controlsSection({
      playing: !["paused", "replay", "up next"].includes(moment),
      phase: ["replay", "up next"].includes(moment) ? "ended" : "playing", upNext,
    });
    if (["replay", "up next"].includes(moment)) {
      Object.assign(modes, { phase: "ended", up_next: upNext });
    } else if (moment === "settings") {
      const choice = (id, label, selected) => ({
        id, label_key: "menu.literal", label_args: { text: label }, kind: "choice", selected, children: [],
      });
      Object.assign(menu, { open: true, root: { children: [
        { id: "quality", label_key: "menu.quality", kind: "submenu",
          children: [{ ...choice("quality:auto", "Auto", true), video: { height: 1440 } },
            choice("v0", "1440p", false)] },
        { id: "audio", label_key: "menu.audio", kind: "submenu",
          children: [choice("a0", "Català", true)] },
      ] } });
    } else if (moment === "loading" || moment === "reconnecting") {
      Object.assign(modes, { phase: "buffering", spinner: true,
        reconnecting: moment === "reconnecting" ? { attempt: 2, attempts: 3 } : undefined });
    } else if (moment === "notice") {
      modes.notice = { code: 0, sequence: 1, kind: "connection_lost" };
    } else if (moment === "error" || moment === "error details") {
      modes.phase = "error";
      modes.error = { code, retryable: true, details: { open: moment === "error details",
        rows: Array.from({ length: 12 }, (_, i) => ({
          label_key: i % 2 ? "error.detail.reason" : "error.detail.name",
          value: "Server is temporarily unable to serve the request", limit: 0,
        })),
      } };
    } else if (moment === "muted ad" || moment === "ad") {
      Object.assign(modes.ad, { active: true, skip: "available", phase: "playing" });
      seek_bar.ad = { position_us: 6_000_000, duration_us: 15_000_000, anchor_us: 0, rate: 0 };
      for (const item of controls.items) {
        if (["seek_bar", "settings", "ad_learn_more", "skip_ad", "mute"].includes(item.name)) {
          const visible = !["seek_bar", "settings"].includes(item.name)
            && (item.name !== "mute" || moment === "muted ad");
          Object.assign(item, { visible, enabled: visible, focusable: visible });
          if (item.name === "mute") {
            Object.assign(item, { label_key: "control.unmute", icon_token: "icon.volume_off" });
          }
        }
      }
    }
    ui.update({ modes, controls, menu, seek_bar });
    element.statsVisible = moment === "statistics";
    await new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve)));
  }, { moment, rtl, code });
}

async function compactMeasurements(tab, selectors) {
  return tab.evaluate((selectors) => {
    const { element } = globalThis.fixture;
    const root = element.shadowRoot.querySelector(".root");
    const frame = root.getBoundingClientRect();
    const measured = {};
    for (const selector of selectors) {
      const node = root.querySelector(selector);
      if (!node) continue;
      const box = node.getBoundingClientRect();
      const style = getComputedStyle(node);
      measured[selector] = {
        visible: box.width > 0 && box.height > 0 && style.visibility === "visible" && Number(style.opacity) > 0,
        top: box.top - frame.top, bottom: frame.bottom - box.bottom,
        left: box.left - frame.left, right: frame.right - box.right,
        x: box.x + box.width / 2, y: box.y + box.height / 2,
        width: box.width, height: box.height, font: style.fontSize, opacity: Number(style.opacity),
      };
    }
    return { nodes: measured, width: frame.width, height: frame.height };
  }, selectors);
}

function compactControlsFit(boxes, context) {
  for (const [index, box] of boxes.entries()) {
    insideCompactPlayer(box, context);
    for (const other of boxes.slice(0, index)) {
      const overlap = Math.abs(box.x - other.x) < (box.width + other.width) / 2 - 0.5
        && Math.abs(box.y - other.y) < (box.height + other.height) / 2 - 0.5;
      assert.equal(overlap, false, `${context} ${JSON.stringify({ box, other })}`);
    }
  }
}

function insideCompactPlayer(box, context) {
  assert.ok(box?.visible, context);
  for (const edge of ["top", "bottom", "left", "right"]) {
    assert.ok(box[edge] >= -0.5, `${context} ${edge} ${JSON.stringify(box)}`);
  }
}

const pauseWidths = [...compactWindows.slice(0, 4), [400, 225], [560, 315], [960, 540]];
const COMPACT_SEEK = ".seekbar";
const COMPACT_CENTRE = '[data-control="replay_centre"]';
const COMPACT_PLAY = '.controls [data-control="play_pause"]';

for (const theme of OFFICIAL) {
  test(`pause and focus across player widths in ${theme.split(".").at(-1)}`, { skip }, async () => {
    for (const television of [false, true]) {
      await withPlayer({
        context: { hasTouch: !television, reducedMotion: "reduce" },
        settings: { "ui.theme.id": theme, "ui.spatial_navigation": television ? "on" : "off" },
        playback: { layout: television ? "tv" : "desktop", duration: 600, position: 228 },
      }, async (tab) => {
        await tab.addStyleTag({ url: `${origin}/design-tokens.css` });
        const root = tab.locator("lux-player .root");
        const pause = tab.getByRole("button", { name: "Pause", exact: true });
        const bar = root.locator(COMPACT_PLAY);
        const centre = root.locator(".centre-play");
        const activatePause = async (activate, where) => {
          await tab.evaluate(() => { globalThis.fixture.ui.calls.length = 0; });
          await activate();
          const activated = await tab.evaluate(() => globalThis.fixture.ui.calls.some(
            ([kind, name, options]) => kind === "dispatch" &&
              (name === "TOGGLE_PLAY" || (name === "ACTIVATE" && options.argument === 1))));
          assert.ok(activated, where);
        };
        for (const [width, height] of pauseWidths) {
          await tab.locator("lux-player").evaluate((node, [width, height]) => {
            node.style.width = `${width}px`;
            node.style.height = `${height}px`;
          }, [width, height]);
          await compactMoment(tab, "playing", false);
          await root.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
          assert.equal(await root.evaluate((node) => node.clientWidth), width);
          assert.equal(await root.getAttribute("data-compact-player") !== null, width < 340);
          const frame = await root.boundingBox();
          const checkPause = async (input, touchCentre, loading = false) => {
            const where = `${width} px by ${input}`;
            assert.equal(await pause.count(), 1, where);
            assert.equal(await bar.isVisible(), !touchCentre, where);
            const centreVisible = await centre.isVisible();
            if (!loading || touchCentre) assert.equal(centreVisible, touchCentre, where);
            if (loading && centreVisible) {
              const face = await centre.evaluate((node) => ({
                icon: getComputedStyle(node.querySelector(".icon")).opacity,
                accessible: node.getAttribute("aria-hidden") === "false",
                pointable: getComputedStyle(node).pointerEvents !== "none",
              }));
              assert.deepEqual(face, { icon: "0", accessible: touchCentre, pointable: touchCentre }, where);
            }
            const failure = await pause.evaluate((button, byPointer) => {
              const shadow = button.getRootNode();
              const frame = shadow.querySelector(".root").getBoundingClientRect();
              const box = button.getBoundingClientRect();
              if (box.left < frame.left - 0.5 || box.top < frame.top - 0.5 ||
                  box.right > frame.right + 0.5 || box.bottom > frame.bottom + 0.5) return "outside the player";
              if (byPointer) {
                const hit = shadow.elementFromPoint(box.x + box.width / 2, box.y + box.height / 2);
                if (!button.contains(hit)) return `covered by ${hit?.outerHTML.slice(0, 160)}`;
              }
              const icons = [...shadow.querySelectorAll(":is(.controls, .region-host) button[data-control] .icon")];
              if (button.matches(".centre-play")) icons.push(button);
              const visible = [];
              for (const icon of icons) {
                const face = icon.getBoundingClientRect();
                if (!face.width || !face.height || getComputedStyle(icon).visibility !== "visible") continue;
                const name = icon.closest("button").dataset.control ?? "centre";
                if (face.left < frame.left - 0.5 || face.top < frame.top - 0.5 ||
                    face.right > frame.right + 0.5 || face.bottom > frame.bottom + 0.5) return `${name} outside the player`;
                for (const [otherName, other] of visible) {
                  if (face.left < other.right - 0.5 && face.right > other.left + 0.5 &&
                      face.top < other.bottom - 0.5 && face.bottom > other.top + 0.5) return `${name} overlaps ${otherName}`;
                }
                visible.push([name, face]);
              }
              return null;
            }, input === "touch" || input === "mouse");
            assert.equal(failure, null, where);
          };
          if (!television) {
            await tab.touchscreen.tap(frame.x + 24, frame.y + 24);
            await checkPause("touch", width >= 340);
            await compactMoment(tab, "loading", false);
            await checkPause("touch", width >= 340, true);
            await activatePause(() => pause.tap(), `touch Pause while loading at ${width} px`);
            await compactMoment(tab, "paused", false);
            const play = tab.getByRole("button", { name: "Play", exact: true });
            assert.equal(await play.count(), 1, `touch Play at ${width} px`);
            assert.equal(await bar.isVisible(), width < 340);
            assert.equal(await centre.isVisible(), width >= 340);
            await activatePause(() => play.tap(), `touch Play at ${width} px`);
            await compactMoment(tab, "playing", false);
            await tab.mouse.click(frame.x + 20, frame.y + 24);
            await checkPause("mouse", false);
            await compactMoment(tab, "loading", false);
            await checkPause("mouse", false, true);
            await activatePause(() => pause.click(), `mouse Pause while loading at ${width} px`);
            await compactMoment(tab, "playing", false);
          }
          await bar.focus();
          if (television) {
            await tab.keyboard.press("ArrowRight");
            assert.ok(await tab.evaluate(() => globalThis.fixture.ui.calls.some(
              ([kind, name]) => (kind === "key" && name === "ArrowRight") || name === "NAVIGATE")));
          } else {
            await tab.keyboard.press("Tab");
            await tab.keyboard.press("Shift+Tab");
          }
          await checkPause(television ? "TV" : "keyboard", false);
          assert.equal(await root.getAttribute("data-keyboard-focus"), "");
          const missingFocus = await root.evaluate((node, white) => {
            const shadow = node.getRootNode();
            const original = shadow.activeElement;
            const buttons = [...node.querySelectorAll(":is(.controls, .region-host) button[data-control]")];
            const missing = [];
            for (const button of buttons) {
              if (button.disabled || button.closest("[hidden], [inert], .parked") ||
                  !button.getClientRects().length || getComputedStyle(button).visibility !== "visible") continue;
              button.focus({ preventScroll: true });
              const face = getComputedStyle(button.querySelector(".icon") ?? button);
              const body = getComputedStyle(button);
              if (shadow.activeElement !== button || ![face, body].some((style) =>
                white.includes(style.backgroundColor) || style.outlineStyle === "solid")) {
                missing.push(button.dataset.control);
              }
            }
            original?.focus({ preventScroll: true });
            return missing;
          }, WHITE_SERIALIZATIONS);
          assert.deepEqual(missingFocus, [], `focus at ${width} px by ${television ? "TV" : "keyboard"}`);
          await compactMoment(tab, "loading", false);
          await checkPause(television ? "TV" : "keyboard", false, true);
          await activatePause(() => bar.press("Enter"), `Pause by key while loading at ${width} px`);
          if (!television && width < 340) {
            await compactMoment(tab, "notice", false);
            const lines = await root.locator(".notice-text").evaluate((node) => {
              const range = document.createRange();
              range.selectNodeContents(node);
              return new Set([...range.getClientRects()].map(({ top }) => top)).size;
            });
            assert.ok(lines > 0 && lines <= 2, `English notice at ${width} px has ${lines} lines`);
            if (theme.endsWith(".beam")) {
              const player = tab.locator("lux-player");
              await player.evaluate((node) => { node.lang = "ca"; });
              await compactMoment(tab, "error", false, 4001);
              const offsets = await root.locator(".error-title").evaluate((node) => {
                const range = document.createRange();
                range.selectNodeContents(node);
                const frame = node.getRootNode().querySelector(".root").getBoundingClientRect();
                return [...range.getClientRects()].map((line) =>
                  line.left + line.width / 2 - (frame.left + frame.width / 2));
              });
              if (width === 240) assert.equal(offsets.length, 2);
              assert.ok(offsets.every((offset) => Math.abs(offset) <= 0.5), `Beam title at ${width} px`);
              await player.evaluate((node) => { node.lang = "en"; });
            }
          }
        }
      });
    }
  });
}

for (const theme of OFFICIAL) {
  test(`compact playback moments in ${theme.split(".").at(-1)}`, { skip }, async () => {
    await withPlayer({
      size: { width: 240, height: 135 }, context: { hasTouch: true, reducedMotion: "reduce" },
      settings: { "ui.theme.id": theme, "ui.scroll_on_line": "both" },
      playback: { layout: "desktop", duration: 600, position: 228 },
    }, async (tab) => {
      const root = tab.locator("lux-player .root");
      const session = await tab.context().newCDPSession(tab);
      const endTouch = () => session.send("Input.dispatchTouchEvent", { type: "touchEnd", touchPoints: [] });
      for (const [width, height] of compactWindows) {
        const compact = width < 340 && height <= width;
        for (const lang of compactLanguages) {
          const rtl = lang === "ar-XB";
          await tab.evaluate(({ width, height, lang }) => {
            const { element } = globalThis.fixture;
            element.lang = lang;
            element.style.width = `${width}px`;
            element.style.height = `${height}px`;
          }, { width, height, lang });
          await tab.waitForFunction(({ width, height }) => {
            const root = globalThis.fixture.element.shadowRoot.querySelector(".root");
            return root.clientWidth === width && root.clientHeight === height &&
              root.hasAttribute("data-compact-player") === (width < 340 && height <= width);
          }, { width, height });
          for (const touch of [false, true]) {
            const at = `${width}x${height}, ${lang}, ${touch ? "touch" : "mouse"}`;
            await compactMoment(tab, "playing", rtl);
            const frame = await root.boundingBox();
            if (touch) {
              await tab.touchscreen.tap(frame.x + 24, frame.y + 24);
            } else {
              await tab.mouse.move(frame.x + 20, frame.y + 24);
              await tab.mouse.click(frame.x + 20, frame.y + 24);
            }
            assert.equal(await root.getAttribute("data-touch-input") !== null, touch, at);
            const [settings, fullscreen] = ['[data-control="settings"]', '.controls [data-control="fullscreen"]'];
            await compactMoment(tab, "replay", rtl);
            let { nodes, height: actualHeight } = await compactMeasurements(tab,
              [COMPACT_CENTRE, COMPACT_PLAY, COMPACT_SEEK, settings, fullscreen]);
            if (compact) {
              assert.equal(nodes[COMPACT_SEEK].opacity, 0, at);
              assert.equal(nodes[COMPACT_PLAY].visible, false, at);
              insideCompactPlayer(nodes[COMPACT_CENTRE], at);
              assert.ok(Math.abs(nodes[COMPACT_CENTRE].top + nodes[COMPACT_CENTRE].height / 2 - actualHeight / 2) <= 0.5, at);
              compactControlsFit([nodes[COMPACT_CENTRE], nodes[settings], nodes[fullscreen]], at);
              if (await root.getAttribute("data-control-glass") !== null) {
                const panel = await root.locator('.controls .region[data-region="bottom"]').evaluate((node) => {
                  const style = getComputedStyle(node);
                  const layers = [...node.querySelectorAll(":scope > :is(.glass, .region-backdrop)")];
                  return [style.backgroundColor, style.backgroundImage, style.boxShadow, style.backdropFilter,
                    layers.every((layer) => getComputedStyle(layer).display === "none")];
                });
                assert.deepEqual(panel, ["rgba(0, 0, 0, 0)", "none", "none", "none", true], at);
              }
              const seek = nodes[COMPACT_SEEK];
              await tab.evaluate(() => { globalThis.fixture.ui.calls.length = 0; });
              if (touch) {
                await session.send("Input.dispatchTouchEvent", {
                  type: "touchStart", touchPoints: [{ x: seek.x, y: seek.y }],
                });
                await session.send("Input.dispatchTouchEvent", {
                  type: "touchMove", touchPoints: [{ x: seek.x + 12, y: seek.y }],
                });
                await endTouch();
              } else {
                await tab.mouse.move(seek.x, seek.y);
                await tab.mouse.wheel(0, 60);
                await tab.mouse.down();
                await tab.mouse.move(seek.x + 12, seek.y);
                await tab.mouse.up();
              }
              const calls = await tab.evaluate(() => globalThis.fixture.ui.calls);
              assert.equal(calls.some((row) => /^(SEEK|SCRUB)/.test(row[1])), false, at);
            } else {
              assert.notEqual(await root.getAttribute("data-ending-line-hidden"), "", at);
            }
            await compactMoment(tab, "up next", rtl);
            ({ nodes } = await compactMeasurements(tab, [".up-next", COMPACT_PLAY, COMPACT_SEEK]));
            if (compact) {
              assert.equal(nodes[".up-next"].bottom, 44, at);
              assert.equal(nodes[COMPACT_SEEK].opacity, 0, at);
              insideCompactPlayer(nodes[COMPACT_PLAY], at);
            }
            await compactMoment(tab, "statistics", rtl);
            const stats = await root.locator(".stats").evaluate((panel) => {
              const rows = [...panel.querySelectorAll(".stats-row")];
              const style = getComputedStyle(panel);
              const before = panel.scrollTop;
              panel.scrollTop += 30;
              return {
                font: style.fontSize, direction: style.direction, padding: [style.paddingTop, style.paddingLeft],
                column: getComputedStyle(rows[0]).gridTemplateColumns.split(" ")[0],
                spaces: rows.map((row) => getComputedStyle(row).paddingInlineEnd),
                scrolled: panel.scrollTop > before,
                overflow: panel.scrollWidth > panel.clientWidth,
              };
            });
            if (height <= width) {
              assert.equal(stats.font, "12px", at);
              assert.equal(stats.scrolled, true, at);
              assert.equal(stats.overflow, false, at);
            }
            if (compact) {
              assert.deepEqual([stats.direction, stats.padding, stats.column], [rtl ? "rtl" : "ltr", ["10px", "12px"], "86px"], at);
              assert.deepEqual(stats.spaces, stats.spaces.map((_, index) => index < 3 ? "28px" : "0px"), at);
            }
            await compactMoment(tab, "settings", rtl);
            const menu = root.locator(".menu");
            if (compact && await menu.getAttribute("data-menu-style") === "list") {
              const fit = await menu.locator(".menu-options").evaluate((node) => {
                const category = node.previousElementSibling;
                const style = getComputedStyle(category);
                const width = category.getBoundingClientRect().width
                  - parseFloat(style.paddingInlineStart) - parseFloat(style.paddingInlineEnd);
                const option = node.querySelector(".menu-label");
                return [width, option.scrollWidth - option.clientWidth];
              });
              assert.ok(fit[0] <= 90 && fit[1] <= 1, `${at} ${fit}`);
            }
            if (compact && ["sheet", "drawer"].includes(await menu.getAttribute("data-menu-style"))) {
              ({ nodes } = await compactMeasurements(tab, [".menu-title", ".menu-close"]));
              assert.ok(Math.abs(nodes[".menu-title"].y - nodes[".menu-close"].y) <= 0.5, at);
              const quality = menu.locator(":is(.menu-quality, .menu-quality-line) .menu-lab");
              assert.equal(await quality.evaluate((node) => getComputedStyle(node).fontSize), "11px", at);
            }

            for (const [moment, selector] of [["loading", ".spinner"], ["reconnecting", ".reconnecting"], ["notice", ".notice"]]) {
              await compactMoment(tab, moment, rtl);
              ({ nodes } = await compactMeasurements(tab, [selector, ".spinner"]));
              if (compact) {
                insideCompactPlayer(nodes[selector], `${at} ${moment}`);
                assert.equal(await root.locator(".captions").evaluate((node) => getComputedStyle(node).visibility), "hidden", at);
                if (moment === "notice") {
                  assert.equal(await root.locator(".notice-close").isVisible(), false, at);
                  assert.equal(await root.locator(".notice > .icon").isVisible(), false, at);
                }
                if (moment === "reconnecting") {
                  if (await root.getAttribute("data-compact-reconnect-in-bar") !== null) {
                    const inset = theme === DAYLIGHT ? 14 : 22;
                    assert.equal(nodes[selector].bottom, inset, at);
                  } else {
                    const disc = await root.getAttribute("data-ring-disc") !== null;
                    const middle = nodes[".spinner"].top + nodes[".spinner"].height / 2;
                    assert.ok(Math.abs(nodes[selector].top - middle - (disc ? 24 : 20)) <= 0.5, at);
                  }
                }
              } else {
                const unchanged = await root.evaluate((node, selector) => {
                  const bounds = () => node.querySelector(selector).getBoundingClientRect().toJSON();
                  const before = bounds();
                  node.removeAttribute("data-compact-messages");
                  const after = bounds();
                  node.setAttribute("data-compact-messages", "");
                  return JSON.stringify(before) === JSON.stringify(after);
                }, selector);
                assert.equal(unchanged, true, `${at} ${moment}`);
              }
            }
            await compactMoment(tab, "error details", rtl);
            const details = await root.locator(".error").evaluate((panel) => {
              const back = panel.querySelector(".error-back");
              const y = back.getBoundingClientRect().y;
              panel.scrollTop = panel.scrollHeight;
              const fade = getComputedStyle(panel.querySelector(".error-body"), "::after");
              return { y, after: back.getBoundingClientRect().y, scrolled: panel.scrollTop > 0,
                fade: fade.backgroundImage, overlap: fade.marginBlockStart };
            });
            if (compact) {
              assert.equal(details.scrolled, true, at);
              assert.equal(details.y, details.after, at);
              assert.match(details.fade, /linear-gradient/, at);
              assert.equal(details.overlap, "-22px", at);
              await compactMoment(tab, "error", rtl);
              assert.equal(await root.locator(".error").evaluate((panel) => panel.scrollTop), 0, at);
              if (theme.endsWith(".beam")) {
                ({ nodes } = await compactMeasurements(tab, [".error-title"]));
                insideCompactPlayer(nodes[".error-title"], at);
                assert.equal(await root.locator(".error-title").evaluate((node) => getComputedStyle(node).textAlign), "center", at);
              }
            }

            const adControls = [COMPACT_PLAY, '.controls [data-control="ad_learn_more"]', '.controls [data-control="skip_ad"]', fullscreen];
            let muted;
            for (const moment of ["muted ad", "ad"]) {
              await compactMoment(tab, moment, rtl);
              ({ nodes } = await compactMeasurements(tab, [...adControls, ".ad-container"]));
              if (compact) {
                compactControlsFit(adControls.map((selector) => nodes[selector]), `${at} ${moment}`);
                const creative = nodes[".ad-container"];
                assert.ok(creative.height > 0 && adControls.every((selector) =>
                  nodes[selector].top >= creative.top + creative.height - 0.5), `${at} ${moment} covers the ad`);
                const spacing = await root.evaluate((node) => ({
                  glass: node.hasAttribute("data-control-glass"),
                  side: node.style.getPropertyValue("--ad-bar-side"),
                  gap: node.style.getPropertyValue("--ad-bar-button-gap"),
                }));
                if (spacing.glass) assert.equal(spacing.side, "8px", at);
                if (touch || spacing.glass) assert.equal(spacing.gap, touch ? "8px" : "7px", at);
                assert.ok(adControls.every((selector) => Math.abs(nodes[selector].y - nodes[COMPACT_PLAY].y) <= 0.5), at);
                assert.equal(await root.locator('[data-control="skip_ad"] .icon').isVisible(), false, at);
                if (muted !== undefined) assert.equal(nodes[adControls[2]].x, muted, at);
                muted = nodes[adControls[2]].x;
              }
            }
            await compactMoment(tab, "playing", rtl);
            if (touch) {
              const track = await root.locator(".seekbar .track").boundingBox();
              await session.send("Input.dispatchTouchEvent", {
                type: "touchStart", touchPoints: [{ x: track.x + track.width / 2, y: track.y + track.height / 2 }],
              });
              if (compact && /\.(laser|beam)$/.test(theme)) {
                assert.equal(await root.locator(".captions").evaluate((node) => getComputedStyle(node).visibility), "hidden", at);
              }
              await endTouch();
              assert.equal(await root.getAttribute("data-ending-line-hidden"), null, at);
            }
          }
        }
      }
    });
  });
}

test("compact Replay keeps the television button and follows the motion preference", { skip }, async () => {
  for (const television of [false, true]) {
    await withPlayer({
      size: { width: 300, height: 169 }, context: { reducedMotion: "no-preference" },
      settings: { "ui.theme.id": "cat.lux.theme.opal", "ui.spatial_navigation": television ? "on" : "off" },
      playback: { layout: television ? "tv" : "desktop", duration: 600, position: 228 },
    }, async (tab) => {
      const root = tab.locator("lux-player .root");
      const seek = root.locator(COMPACT_SEEK);
      await compactMoment(tab, "replay", false);
      assert.equal(await seek.evaluate((node) => getComputedStyle(node).transitionDuration), "0.2s");
      assert.equal(await seek.evaluate((node) => getComputedStyle(node).transitionTimingFunction), "ease");
      await tab.waitForFunction(() => {
        const seek = globalThis.fixture.element.shadowRoot.querySelector(".seekbar");
        return getComputedStyle(seek).opacity === "0";
      });
      const { nodes } = await compactMeasurements(tab, [COMPACT_PLAY]);
      assert.equal(nodes[COMPACT_PLAY].visible, television);
      assert.equal(await seek.evaluate((node) => node.inert), true);
      assert.equal(await root.locator('.region[data-region="bottom"]').evaluate((node) => getComputedStyle(node).backgroundColor),
        "rgba(0, 0, 0, 0)");
      await compactMoment(tab, "playing", false);
      await tab.waitForFunction(() => {
        const seek = globalThis.fixture.element.shadowRoot.querySelector(".seekbar");
        return getComputedStyle(seek).opacity === "1";
      });
      assert.equal(await seek.evaluate((node) => node.inert), false);
      await tab.emulateMedia({ reducedMotion: "reduce" });
      assert.equal(await seek.evaluate((node) => getComputedStyle(node).transitionDuration), "0s");
    });
  }
});

test("compact statistics scroll with a wheel and a finger", { skip }, async () => {
  await withPlayer({
    size: { width: 240, height: 135 }, context: { hasTouch: true, reducedMotion: "reduce" },
    settings: { "ui.theme.id": LASER },
    playback: { layout: "desktop", duration: 600, position: 228 },
  }, async (tab) => {
    const player = tab.locator("lux-player");
    const stats = player.locator(".stats");
    await compactMoment(tab, "statistics", false);
    let box = await stats.boundingBox();
    await tab.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await tab.mouse.wheel(0, 60);
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".stats").scrollTop > 0);

    await compactMoment(tab, "playing", false);
    const frame = await player.boundingBox();
    await tab.touchscreen.tap(frame.x + 24, frame.y + 24);
    await compactMoment(tab, "statistics", false);
    await stats.evaluate((panel) => { panel.scrollTop = 0; });
    box = await stats.boundingBox();
    const session = await tab.context().newCDPSession(tab);
    await session.send("Input.synthesizeScrollGesture", {
      x: Math.round(box.x + box.width / 2), y: Math.round(box.y + box.height * 0.85),
      yDistance: -Math.round(box.height * 0.65), gestureSourceType: "touch", preventFling: true,
    });
    const result = await stats.evaluate((panel) => {
      const box = panel.getBoundingClientRect();
      return {
        scroll: panel.scrollTop, height: panel.clientHeight, content: panel.scrollHeight,
        touch: getComputedStyle(panel).touchAction, overflow: getComputedStyle(panel).overflowY,
        hit: panel.getRootNode().elementFromPoint(box.x + box.width / 2, box.y + box.height * 0.85)?.className,
      };
    });
    assert.ok(result.scroll > 0, JSON.stringify(result));
  });
});
