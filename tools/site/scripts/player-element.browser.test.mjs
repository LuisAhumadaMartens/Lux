import assert from "node:assert/strict";
import { readFile, writeFile } from "node:fs/promises";
import { createServer } from "node:http";
import { extname, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";

import { contrastRatio } from "../playground/theme.mjs";
import { decodePng } from "./png-pixels.mjs";
import { fittedVolumeLength } from "../../../web/volume_slider.mjs";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");
const browserName = process.env.LUX_BROWSER || "chromium";
if (!["chromium", "firefox", "webkit"].includes(browserName)) {
  throw new Error(`Unsupported browser: ${browserName}`);
}

const repositoryRoot = fileURLToPath(new URL("../../../", import.meta.url));
const types = new Map([
  [".mjs", "text/javascript"],
  [".css", "text/css"],
  [".svg", "image/svg+xml"],
  [".json", "application/json"],
  [".ttf", "font/ttf"],
]);
const routes = [
  ["/web/", "web/"],
  ["/fake.mjs", "tools/site/scripts/fake-media-player.mjs"],
  ["/fake-ui.mjs", "tools/site/scripts/fake-ui.mjs"],
  ["/tokens.css", "antumbra/generated/design-tokens.css"],
  ["/site.css", "tools/site/public/site.css"],
  ["/home.css", "tools/site/public/home.css"],
];

test("a narrow volume slider reaches the specified minimum length", () => {
  assert.equal(fittedVolumeLength(58, 62), 44);
  assert.equal(fittedVolumeLength(58, 61), 0);
});

function withoutTables(font, tags) {
  const count = font.readUInt16BE(4);
  const records = [];
  for (let index = 0; index < count; index += 1) {
    const at = 12 + (index * 16);
    const tag = font.toString("latin1", at, at + 4);
    if (!tags.includes(tag)) {
      records.push({ tag, checksum: font.readUInt32BE(at + 4), offset: font.readUInt32BE(at + 8), length: font.readUInt32BE(at + 12) });
    }
  }
  let offset = 12 + (records.length * 16);
  const header = Buffer.alloc(offset);
  font.copy(header, 0, 0, 12);
  header.writeUInt16BE(records.length, 4);
  const searchRange = 2 ** Math.floor(Math.log2(records.length)) * 16;
  header.writeUInt16BE(searchRange, 6);
  header.writeUInt16BE(Math.floor(Math.log2(records.length)), 8);
  header.writeUInt16BE((records.length * 16) - searchRange, 10);
  const bodies = [];
  records.forEach((record, index) => {
    const at = 12 + (index * 16);
    header.write(record.tag, at, "latin1");
    header.writeUInt32BE(record.checksum, at + 4);
    header.writeUInt32BE(offset, at + 8);
    header.writeUInt32BE(record.length, at + 12);
    const body = Buffer.alloc(Math.ceil(record.length / 4) * 4);
    font.copy(body, 0, record.offset, record.offset + record.length);
    bodies.push(body);
    offset += body.length;
  });
  return Buffer.concat([header, ...bodies]);
}

let browser;
let server;
let origin;

before(async () => {
  server = createServer(async (request, response) => {
    const path = request.url.split("?")[0];
    for (const [prefix, target] of routes) {
      const directory = prefix.endsWith("/");
      if (path === prefix || (directory && path.startsWith(prefix))) {
        const file = resolve(repositoryRoot, target + (directory ? path.slice(prefix.length) : ""));
        if (!directory || file.startsWith(resolve(repositoryRoot, target) + sep)) {
          try {
            response.writeHead(200, { "content-type": types.get(extname(file)) ?? "application/octet-stream" }).end(await readFile(file));
            return;
          } catch {
            break;
          }
        }
      }
    }
    if (path === "/inter.ttf" || path === "/inter-without-tnum.ttf") {
      const bytes = await readFile(resolve(repositoryRoot, "antumbra/desktop_ui/fonts/Inter-Regular.ttf"));
      response.writeHead(200, { "content-type": "font/ttf" }).end(path === "/inter.ttf" ? bytes : withoutTables(bytes, ["GSUB"]));
      return;
    }
    if (path === "/poster.svg") {
      response.writeHead(200, { "content-type": "image/svg+xml" }).end("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" height=\"2\"/>");
      return;
    }
    response.writeHead(200, { "content-type": "text/html" }).end(
      "<!doctype html><html lang=\"en\"><head><title>player</title><meta name=\"viewport\" content=\"width=device-width, initial-scale=1, viewport-fit=cover\"><link rel=\"stylesheet\" href=\"/tokens.css\"></head><body></body></html>");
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

async function open(options = {}, { settings = {}, attributes = "src=\"https://media.example/a.m3u8\" controls", state = {}, sections = {}, init = null, pageErrors = null } = {}) {
  const context = await browser.newContext(options);
  if (init !== null) {
    await context.addInitScript(init);
  }
  const page = await context.newPage();
  if (pageErrors !== null) {
    page.on("pageerror", (error) => pageErrors.push(error.message));
  }
  await page.goto(`${origin}/`);
  await page.evaluate(async ({ settings: initial, attributes: markup, state: patch, sections: overrides }) => {
    const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
    const { FakeMediaPlayer } = await import("/fake.mjs");
    const { FakeLuxUi, defaultSections } = await import("/fake-ui.mjs");
    defineLuxPlayer();
    document.body.innerHTML = `<lux-player id="p" style="display:block;width:640px;max-width:100%" ${markup}></lux-player>`;
    const player = new FakeMediaPlayer(initial);
    Object.assign(player, patch);
    const element = document.getElementById("p");
    globalThis.fixture = { element, player, ui: null, overrides };
    element.uiFactory = (target, uiOptions) => {
      globalThis.fixture.ui = new FakeLuxUi(target, uiOptions, defaultSections({ rtl: uiOptions.rtl, ...overrides }));
      return globalThis.fixture.ui;
    };
    element.player = player;
  }, { settings, attributes, state, sections });
  return { context, page };
}

const playing = { duration: 100, currentTime: 20, buffered: [{ start: 0, end: 50 }], seekable: [{ start: 0, end: 100 }] };
const defaults = {
  "ui.keyboard_shortcuts.enabled": true,
  "ui.spatial_navigation": "auto",
};

async function withPlayer(options, config, body) {
  const { context, page } = await open(options, config);
  try {
    await body(page);
  } finally {
    await context.close();
  }
}

const fixture = async (page, inspect, argument) => {
  const handle = await page.evaluateHandle(() => globalThis.fixture);
  try {
    return await handle.evaluate(inspect, argument);
  } finally {
    await handle.dispose();
  }
};
const rawIntents = (page) => fixture(page, ({ ui }) => ui.calls.filter((call) => call[0] === "dispatch").map((call) => [call[1], call[2]]));
const intents = async (page) => (await rawIntents(page)).filter(([kind]) => !kind.startsWith("POINTER_") && kind !== "USE_INPUT");
const keys = (page) => fixture(page, ({ ui }) => ui.calls.filter((call) => call[0] === "key").map((call) => call[1]));
const clearCalls = (page) => fixture(page, ({ ui }) => { ui.calls.length = 0; });
const update = (page, patch) => page.evaluate(async (value) => {
  const { controlsSection } = await import("/fake-ui.mjs");
  const resolved = { ...value };
  if (value.controlsOverrides !== undefined) {
    resolved.controls = controlsSection(value.controlsOverrides);
    delete resolved.controlsOverrides;
  }
  globalThis.fixture.ui.update(resolved);
}, patch);
const text = (page, selector) => page.locator(`lux-player ${selector}`).textContent();
const scalePlayer = (page, scale) => fixture(page, ({ element }, factor) => {
  element.style.transformOrigin = "top left";
  element.style.transform = `scale(${factor})`;
}, scale);

test("a themed Replay disc keeps its smaller glyph across the responsive widths", async () => {
  const colour = { red: 16 / 255, green: 18 / 255, blue: 30 / 255, alpha: .62 };
  const surface = { kind: "solid", color: colour };
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults,
    state: { ...playing, currentTime: 100 },
    sections: { phase: "ended", themeSurfaces: { surfaces: { "replay-disc": surface } } },
  }, async (page) => {
    const player = page.locator("lux-player");
    const centre = player.locator('button[data-control="replay_centre"]');
    const icon = centre.locator(".icon");
    assert.equal(await centre.evaluate((button) => getComputedStyle(button).backgroundColor),
      "rgba(16, 18, 30, 0.62)");
    for (const [width, glyph] of [[640, 36], [620, 36], [619, 30], [560, 30], [400, 30], [300, 30], [200, 30]]) {
      await player.evaluate((element, value) => { element.style.width = `${value}px`; }, width);
      assert.equal((await icon.boundingBox()).width, glyph);
    }
    await update(page, { theme_surfaces: { surfaces: {} } });
    assert.equal((await icon.boundingBox()).width, 40);
    assert.equal(await centre.evaluate((button) => getComputedStyle(button).backgroundColor), "rgba(0, 0, 0, 0)");
    for (const [kind, border] of [["disc", "0px"], ["glass", "1px"]]) {
      await update(page, { layout: { active: true, regions: [], centre_play: kind } });
      assert.equal(await centre.evaluate((button) => getComputedStyle(button).backgroundColor),
        "rgba(16, 18, 30, 0.62)");
      assert.equal(await centre.evaluate((button) => getComputedStyle(button).borderTopWidth), border);
      assert.equal((await icon.boundingBox()).width, 30);
    }
  });
});

test("the Replay circle and its button share one centre", async () => {
  const drawing = await readFile(new URL("../../../web/generated/icons/replay.svg", import.meta.url), "utf8");
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults,
    state: { ...playing, currentTime: 100 },
    sections: { phase: "ended" },
  }, async (page) => {
    const centre = page.locator('lux-player button[data-control="replay_centre"]');
    for (const width of [640, 400, 300]) {
      await page.locator("lux-player").evaluate((element, value) => { element.style.width = `${value}px`; }, width);
      const offsets = await centre.evaluate((button, source) => {
        const middle = (box) => [box.left + box.width / 2, box.top + box.height / 2];
        const icon = button.querySelector(".icon").getBoundingClientRect();
        const at = middle(button.getBoundingClientRect());
        const path = new DOMParser().parseFromString(source, "image/svg+xml").querySelector("path").getAttribute("d");
        const ring = document.createElementNS("http://www.w3.org/2000/svg", "path");
        ring.setAttribute("d", path.slice(path.lastIndexOf("M")));
        const canvas = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        canvas.append(ring);
        document.body.append(canvas);
        const box = ring.getBBox();
        canvas.remove();
        const scale = icon.width / 24;
        return [icon.left + (box.x + box.width / 2) * scale - at[0], icon.top + (box.y + box.height / 2) * scale - at[1]];
      }, drawing);
      assert.ok(offsets.every((offset) => Math.abs(offset) < .3), `${width}: ${offsets}`);
    }
  });
});

test("the skip feedback draws each look, adds up, and leaves", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const player = page.locator("lux-player");
    const feedback = player.locator(".skip-feedback");
    const face = feedback.locator(".skip-face");
    const layout = { active: true, regions: [], centre_play: "bare", skip_feedback: "number" };
    const skip = (side, seconds, sequence) => update(page, { modes: { skip: { side, seconds, sequence } } });
    await player.evaluate((element) => {
      element.style.width = "960px";
      element.style.height = "540px";
    });
    await update(page, { layout });
    assert.equal(await feedback.count(), 0);
    await skip("forward", 5, 1);
    assert.equal(await feedback.textContent(), "+5");
    assert.equal(await feedback.getAttribute("aria-hidden"), "true");
    assert.equal(await face.evaluate((node) => getComputedStyle(node).fontSize), "36px");
    assert.equal(await face.evaluate((node) => getComputedStyle(node).pointerEvents), "none");
    const centre = async () => {
      const box = await face.boundingBox();
      const bounds = await player.boundingBox();
      return [Math.round(box.x + box.width / 2 - bounds.x), Math.round(box.y + box.height / 2 - bounds.y)];
    };
    await face.evaluate((node) => Promise.all(node.getAnimations().map((animation) => animation.finished)));
    assert.deepEqual(await centre(), [768, 270]);
    await skip("forward", 10, 2);
    assert.equal(await feedback.textContent(), "+10");
    assert.equal(await feedback.count(), 1);
    await skip("back", 5, 3);
    assert.equal(await feedback.textContent(), "\u22125");
    await face.evaluate((node) => Promise.all(node.getAnimations().map((animation) => animation.finished)));
    assert.deepEqual(await centre(), [192, 270]);

    await update(page, { layout: { ...layout, skip_feedback: "arrow" } });
    await skip("back", 10, 4);
    assert.equal(await feedback.textContent(), "10");
    assert.equal(await feedback.locator("svg").count(), 1);
    assert.equal((await face.boundingBox()).width, 72);
    for (const [kind, border, background] of [
      ["disc", "0px", "rgba(16, 18, 30, 0.62)"], ["glass", "1px", "rgba(16, 18, 30, 0.62)"], ["bare", "0px", "rgba(0, 0, 0, 0)"],
    ]) {
      await update(page, { layout: { ...layout, skip_feedback: "arrow", centre_play: kind } });
      assert.equal(await face.evaluate((node) => getComputedStyle(node).backgroundColor), background);
      assert.equal(await face.evaluate((node) => getComputedStyle(node).borderTopWidth), border);
    }

    for (const [menu, arrival] of [["list", "translateX(-18px)"], ["sheet", "scale(0.9)"], ["drawer", "translateX(-46px)"], ["panel", ""]]) {
      await update(page, { theme_animations: { settings_menu: menu, animations: {} } });
      assert.equal(await feedback.getAttribute("data-menu"), menu);
      assert.equal(await feedback.evaluate((node) => getComputedStyle(node).getPropertyValue("--skip-arrival")), arrival);
    }

    await update(page, { modes: { skip: undefined } });
    await feedback.waitFor({ state: "detached" });
    await skip("forward", 5, 5);
    await update(page, { layout: { active: true, regions: [], centre_play: "bare" } });
    assert.equal(await feedback.count(), 0);
  });
});

test("the skip circle stays around its number while it turns", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const player = page.locator("lux-player");
    await player.evaluate((element) => {
      element.style.width = "960px";
      element.style.height = "540px";
    });
    const layout = { active: true, regions: [], skip_feedback: "arrow" };
    let sequence = 0;
    for (const kind of ["bare", "disc"]) {
      for (const side of ["forward", "back"]) {
        await update(page, { layout: { ...layout, centre_play: kind }, modes: { skip: { side, seconds: 5, sequence: sequence += 1 } } });
        const firstTurn = await player.locator(".skip-ring").evaluate((ring) => ring.getAnimations()
          .flatMap((animation) => animation.effect.getKeyframes()).find(({ offset, rotate }) => offset === .4 && rotate)?.rotate);
        assert.equal(firstTurn, side === "back" ? "-48deg" : "48deg");
        await update(page, { modes: { skip: { side, seconds: 10, sequence: sequence += 1 } } });
        const { middles, degrees } = await player.locator(".skip-feedback").evaluate(async (feedback) => {
          const face = feedback.querySelector(".skip-face");
          const ring = face.querySelector("svg");
          const turn = ring.parentElement.getAnimations().findLast((animation) => animation.effect.getKeyframes().some(({ rotate }) => rotate !== undefined));
          face.style.animation = "none";
          face.style.transition = "none";
          face.getBoundingClientRect();
          for (const animation of face.getAnimations()) animation.finish();
          turn.pause();
          await turn.ready;
          const around = (selector) => {
            const box = selector.getBoundingClientRect();
            return [box.left + box.width / 2, box.top + box.height / 2];
          };
          const arc = [...ring.querySelectorAll(":scope > path")][0];
          const points = [0, .25, .5, .75].map((part) => arc.getPointAtLength(arc.getTotalLength() * part));
          const degrees = turn.effect.getKeyframes().find(({ offset }) => offset === .4).rotate;
          const middles = [0, .1, .25, .4, .7, .95].map((part) => {
            turn.currentTime = part * turn.effect.getTiming().duration;
            const centre = around(face);
            const matrix = arc.getScreenCTM();
            return points.map((point) => {
              const placed = new DOMPoint(point.x, point.y).matrixTransform(matrix);
              return Math.hypot(placed.x - centre[0], placed.y - centre[1]);
            });
          });
          return { middles, degrees };
        });
        assert.equal(degrees, side === "back" ? "-48deg" : "48deg");
        const radii = middles.flat();
        assert.ok(radii[0] > 10, String(radii[0]));
        assert.ok(radii.every((radius) => Math.abs(radius - radii[0]) < .1), `${kind} ${side}: ${radii.map((radius) => radius.toFixed(2))}`);
      }
    }
  });
});

test("the skip feedback also answers a player without a theme layout", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    const player = page.locator("lux-player");
    const feedback = player.locator(".skip-feedback");
    await player.evaluate((element) => {
      element.style.width = "960px";
      element.style.height = "540px";
    });
    await update(page, { layout: { active: false, regions: [], skip_feedback: "number" } });
    await update(page, { modes: { skip: { side: "forward", seconds: 5, sequence: 1 } } });
    assert.equal(await feedback.textContent(), "+5");
    const face = await feedback.locator(".skip-face").boundingBox();
    const bar = await player.locator(".progress").boundingBox();
    assert.ok(face.y + face.height <= bar.y, `${face.y + face.height} <= ${bar.y}`);
  });
});

test("the skip feedback stands still with reduced motion", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    const player = page.locator("lux-player");
    const face = player.locator(".skip-feedback .skip-face");
    await update(page, { layout: { active: true, regions: [], centre_play: "bare", skip_feedback: "arrow" } });
    await update(page, { modes: { skip: { side: "forward", seconds: 5, sequence: 1 } } });
    await update(page, { modes: { skip: { side: "forward", seconds: 10, sequence: 2 } } });
    assert.equal(await face.evaluate((node) => node.getAnimations({ subtree: true }).length), 0);
  });
});

test("a finished live stream says so, and only while it is the ended one", async () => {
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults,
    state: { ...playing, currentTime: 100 },
    sections: { phase: "ended", liveEnded: "notice.live_ended" },
  }, async (page) => {
    const notice = page.locator("lux-player [part=live-ended]");
    await notice.waitFor();
    assert.equal(await notice.textContent(), "This live stream has ended");
    await page.evaluate(async () => {
      const { defaultSections } = await import("/fake-ui.mjs");
      globalThis.fixture.ui.update({ modes: defaultSections({ phase: "playing" }).modes });
    });
    await notice.waitFor({ state: "hidden" });
  });
});

test("the finished live stream line sits where the design puts it at every width", async () => {
  const cases = [
    { width: 960, height: 540, underReplay: 320, alone: 258, size: "16px" },
    { width: 560, height: 315, underReplay: 191.5, alone: 191.5, size: "16px" },
    { width: 400, height: 225, underReplay: 124.25, alone: 102.5, size: "14px" },
    { width: 220, height: 124, underReplay: 82.84, alone: 54, size: "11.5px" },
  ];
  await withPlayer({ reducedMotion: "reduce", viewport: { width: 1000, height: 700 } }, {
    settings: defaults,
    state: { ...playing, currentTime: 100 },
    sections: { phase: "ended", liveEnded: "notice.live_ended" },
  }, async (page) => {
    const player = page.locator("lux-player");
    const notice = player.locator("[part=live-ended]");
    const measure = () => notice.evaluate((node) => ({
      top: node.getBoundingClientRect().top - node.getRootNode().host.getBoundingClientRect().top,
      size: getComputedStyle(node).fontSize,
      weight: getComputedStyle(node).fontWeight,
    }));
    for (const alone of [false, true]) {
      if (alone) {
        await page.evaluate(async () => {
          const { controlsSection } = await import("/fake-ui.mjs");
          const controls = controlsSection({ phase: "ended" });
          controls.items = controls.items.filter((item) => item.name !== "replay_centre");
          globalThis.fixture.ui.update({ controls });
        });
      }
      for (const item of cases) {
        await player.evaluate((node, { width, height }) => {
          node.style.width = `${width}px`;
          node.style.height = `${height}px`;
        }, item);
        await page.waitForFunction((width) => {
          const root = globalThis.fixture.element.shadowRoot.querySelector(".root");
          return root.hasAttribute("data-width-compact") === width < 620 &&
            root.hasAttribute("data-width-small") === width < 480 &&
            root.hasAttribute("data-width-minimal") === width < 240;
        }, item.width);
        const at = `${item.width}px ${alone ? "without" : "with"} replay`;
        const { top, size, weight } = await measure();
        assert.equal(size, item.size, at);
        assert.equal(weight, "700", at);
        const expected = alone ? item.alone : item.underReplay;
        assert.ok(Math.abs(top - expected) <= 0.6, `${at}: ${top} is not ${expected}`);
        if (item.width < 240 && !alone) {
          const clear = await player.evaluate((host) => {
            const text = document.createRange();
            text.selectNodeContents(host.shadowRoot.querySelector("[part=live-ended]"));
            const button = host.shadowRoot.querySelector('button[data-control="fullscreen"]').getBoundingClientRect();
            return [...text.getClientRects()].every((line) =>
              line.right <= button.left || line.left >= button.right || line.bottom <= button.top || line.top >= button.bottom);
          });
          assert.ok(clear, `${at}: the line crosses the full screen button`);
        }
      }
    }
  });
});

test("the Up next ring lasts as long as the countdown and stops while it is held", async () => {
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults,
    state: { ...playing, currentTime: 100 },
    sections: { phase: "ended" },
  }, async (page) => {
    await fixture(page, ({ element }) => { element.nextVideo = { title: "Next film" }; });
    const patch = (value) => page.evaluate(async (sections) => {
      const { defaultSections } = await import("/fake-ui.mjs");
      const base = defaultSections({ phase: "ended", upNext: { countdown_seconds: 5, label_key: "notice.up_next_in" } });
      globalThis.fixture.ui.update({
        modes: base.modes,
        ...(sections.menu === undefined ? {} : { menu: { ...base.menu, open: sections.menu } }),
        ...(sections.scrub === undefined ? {} : { seek_bar: { ...base.seek_bar, scrub: sections.scrub } }),
      });
    }, value);
    const card = page.locator("lux-player [part=up-next]");
    const held = () => card.evaluate((node) => node.hasAttribute("data-held"));
    await patch({});
    await card.waitFor();
    assert.equal(await card.evaluate((node) => node.style.getPropertyValue("--up-next-duration")), "5s");
    assert.equal(await held(), false);
    await patch({ menu: true });
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=up-next][data-held]") !== null);
    await patch({ menu: false, scrub: { fraction: 0.5, position_us: 50_000_000 } });
    assert.equal(await held(), true);
    await patch({ scrub: null });
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=up-next][data-held]") === null);
  });
});

test("ended video exposes centre and bar replay for mouse, touch and keyboard", async () => {
  await withPlayer({ hasTouch: true, reducedMotion: "reduce" }, {
    settings: defaults,
    state: { ...playing, currentTime: 100 },
    sections: { phase: "ended", fraction: 1, elapsed: 100, position: 100_000_000 },
  }, async (page) => {
    const centre = page.locator('lux-player button[data-control="replay_centre"][aria-label="Replay"]');
    const bar = page.locator('lux-player button[data-control="play_pause"][aria-label="Replay"]');
    const overlay = page.locator("lux-player .replay-overlay");
    const root = page.locator("lux-player .root");
    const bounds = await root.boundingBox();
    const button = await centre.boundingBox();
    assert.equal(button.width, 72);
    assert.equal(button.height, 72);
    assert.equal(button.x + button.width / 2, bounds.x + bounds.width / 2);
    assert.equal(button.y + button.height / 2, bounds.y + bounds.height / 2);
    assert.equal(await overlay.evaluate((node) => getComputedStyle(node).backgroundColor), "rgba(4, 6, 16, 0.56)");
    assert.equal(await centre.evaluate((node) => getComputedStyle(node).color), "rgb(255, 255, 255)");
    assert.equal(await page.locator("lux-player .captions").isVisible(), false);
    assert.equal(await page.locator("lux-player .controls").evaluate((node) => getComputedStyle(node).backgroundColor),
      "rgba(0, 0, 0, 0)");

    for (const [target, id] of [[centre, 11], [bar, 1]]) {
      await clearCalls(page);
      await target.click();
      await target.press("Enter");
      assert.deepEqual(await intents(page), Array.from({ length: 2 }, () => ["ACTIVATE", { argument: id }]));
    }

    await clearCalls(page);
    await centre.tap();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 11 }]]);
    assert.equal(await bar.isVisible(), false);
    await centre.click();
    assert.equal(await bar.isVisible(), true);

    for (const [width, target, glyph, position] of [
      [560, 56, 54, .5], [400, 56, 40, .41], [300, 46, 40, .41], [200, 40, 40, .41],
    ]) {
      await page.locator("lux-player").evaluate(async (element, value) => {
        element.style.width = `${value}px`;
        await new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve)));
      }, width);
      const narrow = await root.boundingBox();
      const replay = await centre.boundingBox();
      const minimum = await centre.evaluate((node) => parseFloat(getComputedStyle(node).minWidth));
      assert.equal(replay.width, Math.max(target, minimum));
      assert.equal((await centre.locator(".icon").boundingBox()).width, glyph);
      assert.ok(Math.abs(replay.y + replay.height / 2 - narrow.y - narrow.height * position) < 1);
      if (width < 240) {
        assert.equal(await bar.isVisible(), false);
      }
    }

    const ad = await fixture(page, ({ ui }) => ui.section("modes").ad);
    await update(page, {
      modes: { ad: { ...ad, active: true } },
      controlsOverrides: { phase: "ended", adActive: true },
    });
    assert.equal(await centre.count(), 0);
    assert.equal(await overlay.isVisible(), false);
    await update(page, {
      modes: { phase: "playing", ad },
      controlsOverrides: { playing: true },
    });
    assert.equal(await overlay.isVisible(), false);
  });
});

test("the element reflects its attributes and keeps playsinline on the video", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls autoplay muted poster=\"/poster.svg\"",
    state: { ...playing, currentTime: 0 },
    sections: { phase: "idle" },
  }, async (page) => {
    assert.equal(await fixture(page, ({ player }) => player.src), "https://media.example/a.m3u8");
    assert.equal(await fixture(page, ({ player }) => player.autoplay), true);
    assert.equal(await fixture(page, ({ player }) => player.muted), true);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.playsInline), true);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.hasAttribute("playsinline")), true);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.controls), false);
    assert.equal(await fixture(page, ({ element }) => element.canvasElement.hidden), true);
    assert.equal(await page.locator("lux-player img[part=poster]").isVisible(), true);
    await update(page, { modes: { phase: "playing" } });
    assert.equal(await page.locator("lux-player img[part=poster]").isVisible(), false);
    await fixture(page, ({ element }) => { element.src = "https://media.example/b.m3u8"; element.removeAttribute("muted"); element.autoplay = false; });
    assert.equal(await fixture(page, ({ player }) => player.src), "https://media.example/b.m3u8");
    assert.equal(await fixture(page, ({ player }) => player.muted), false);
    assert.equal(await fixture(page, ({ player }) => player.autoplay), false);
    assert.equal(await fixture(page, ({ element }) => element.controls), true);
  });
});

test("the element returns the player's ad time mapping result", async () => {
  await withPlayer({}, {}, async (page) => {
    const results = await fixture(page, ({ element, player }) => {
      const mapping = {
        contentTimeForStreamTime: (time) => time,
        streamTimeForContentTime: (time) => time,
        previousBreakForStreamTime: () => null
      };
      player.setAdTimeMapping = (value) => value === mapping;
      const accepted = element.setAdTimeMapping(mapping);
      player.setAdTimeMapping = (value) => value === null;
      const refused = element.setAdTimeMapping(mapping);
      const cleared = element.setAdTimeMapping(null);
      element.detachPlayer();
      return { accepted, refused, cleared, detached: element.setAdTimeMapping(null) };
    });
    assert.deepEqual(results, { accepted: true, refused: false, cleared: true, detached: false });
  });
});

test("the ad container sits above the controls and takes pointer events only during a break", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls",
    state: { ...playing, currentTime: 0 },
    sections: { phase: "playing" },
  }, async (page) => {
    assert.equal(await fixture(page, ({ element }) => element.adContainer.getAttribute("part")), "ad-container");
    assert.equal(await fixture(page, ({ element }) => element.adContainer.getRootNode() === element.shadowRoot), true);
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element.adContainer).pointerEvents), "none");
    const layers = await fixture(page, ({ element }) => [Number(getComputedStyle(element.adContainer).zIndex), Number(getComputedStyle(element.shadowRoot.querySelector(".controls")).zIndex)]);
    assert.ok(layers[0] > layers[1], String(layers));
    await fixture(page, ({ element }) => { element.adContainer.toggleAttribute("data-active", true); });
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element.adContainer).pointerEvents), "auto");
    await fixture(page, ({ element }) => { element.adContainer.toggleAttribute("data-active", false); });
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element.adContainer).pointerEvents), "none");
  });
});

const adMode = { active: true, owner: "ad", skip: "waiting", phase: "playing", provider_owns_skip: true, show_countdown: true, show_pod_position: true, countdown_seconds: 3, pod_index: 1, pod_size: 2 };

const attachRefitRecorder = async (page) => {
  await page.evaluate(async () => {
    const { createImaAdsSession } = await import("/web/lux_ima_ads_session.mjs");
    const { element, player } = globalThis.fixture;
    globalThis.refits = [];
    class FakeAds extends EventTarget {
      constructor(options) {
        super();
        this.container = options.adContainer;
      }

      initialize() {}

      requestAds() {
        return Promise.resolve({ cuePoints: [] });
      }

      start() {
        return true;
      }

      fit(options) {
        globalThis.refits.push({ width: this.container.clientWidth, height: this.container.clientHeight, fullscreen: options.fullscreen });
        return true;
      }

      destroy() {}
    }
    player.committedOutput = "mse";
    player.getSetting = () => undefined;
    globalThis.fixture.session = createImaAdsSession({
      loadImaSdk: () => Promise.resolve({}),
      LuxImaAds: FakeAds,
      bridgeImaAds: () => ({ destroy() {} }),
      probeAdLayering: undefined,
    }, { element, adTagUrl: "https://ads.example/vast" });
    await new Promise((resolve) => setTimeout(resolve, 0));
  });
};

const startAdBreak = async (page) => {
  await update(page, { modes: { ad: adMode } });
  await fixture(page, ({ element }) => { element.adContainer.toggleAttribute("data-active", true); });
};

const rects = (page) => fixture(page, ({ element }) => {
  const box = (node) => { const r = node.getBoundingClientRect(); return { top: r.top, bottom: r.bottom, left: r.left, right: r.right }; };
  const parts = element.shadowRoot;
  return { root: box(parts.querySelector(".root")), container: box(element.adContainer), band: box(parts.querySelector(".ad-band")), controls: box(parts.querySelector(".controls")) };
});

test("during an ad break the container stops above the band and the controls, and nothing of Lux covers it", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls",
    state: { ...playing, currentTime: 0 },
    sections: { phase: "playing" },
  }, async (page) => {
    await startAdBreak(page);
    await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    const box = await rects(page);
    assert.ok(box.container.bottom <= box.band.top + 0.5, JSON.stringify(box));
    assert.ok(box.band.bottom <= box.controls.top + 0.5, JSON.stringify(box));
    assert.equal(box.container.top, box.root.top);
    const probe = await fixture(page, async ({ element }) => {
      const { probeAdLayering } = await import("/web/ima_layering_probe.mjs");
      return probeAdLayering({ container: element.adContainer, steps: 8 });
    });
    assert.equal(probe.clear, true, JSON.stringify(probe.obstructions));
    assert.equal(probe.samples, 64);
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element.shadowRoot.querySelector(".captions")).display), "none");
    await update(page, { modes: { ad: { ...adMode, active: false } } });
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector(".root").style.getPropertyValue("--lux-ad-controls-inset")), "");
    const after = await rects(page);
    assert.equal(after.container.bottom, after.root.bottom);
  });
});

test("a CSS-scaled player reserves the same layout space for ads", async () => {
  const sizes = [];
  for (const scale of [1, .78, .5]) {
    await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing, sections: { phase: "playing" } }, async (page) => {
      await scalePlayer(page, scale);
      await startAdBreak(page);
      const box = await rects(page);
      const gap = (box.controls.top - box.band.bottom) / scale;
      assert.ok(gap >= -.01 && gap < 1.01, `${scale}: ${gap}`);
      assert.ok(Math.abs(box.container.bottom - box.band.top) < .01, JSON.stringify(box));
      const size = await fixture(page, ({ element }) => [element.adContainer.clientWidth, element.adContainer.clientHeight]);
      assert.ok(size.every((value) => value > 0));
      sizes.push(size);
    });
  }
  assert.deepEqual(sizes, [sizes[0], sizes[0], sizes[0]]);
});

test("the probe reports Lux chrome that overlaps the ad container", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls",
    state: { ...playing, currentTime: 0 },
    sections: { phase: "playing" },
  }, async (page) => {
    await startAdBreak(page);
    await fixture(page, ({ element }) => {
      const node = document.createElement("div");
      node.setAttribute("part", "intruder");
      node.style.cssText = "position:absolute;inset:0;z-index:99999";
      element.shadowRoot.querySelector(".root").append(node);
    });
    const probe = await fixture(page, async ({ element }) => {
      const { probeAdLayering } = await import("/web/ima_layering_probe.mjs");
      return probeAdLayering({ container: element.adContainer, steps: 4 });
    });
    assert.equal(probe.clear, false);
    assert.ok(probe.obstructions.some((item) => item.kind === "hit" && item.part === "intruder"), JSON.stringify(probe.obstructions));
    assert.ok(probe.obstructions.some((item) => item.kind === "overlap" && item.part === "intruder"), JSON.stringify(probe.obstructions));
  });
});

test("skip and learn more inside the container receive real clicks while the band's controls stay reachable", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls",
    state: { ...playing, currentTime: 0 },
    sections: { phase: "playing" },
  }, async (page) => {
    await startAdBreak(page);
    await fixture(page, ({ element }) => {
      globalThis.adClicks = [];
      for (const [name, anchor] of [["skip", "right:0;bottom:0"], ["learn-more", "left:0;top:0"]]) {
        const button = document.createElement("button");
        button.textContent = name;
        button.style.cssText = "position:absolute;width:90px;height:40px;" + anchor;
        button.addEventListener("click", () => globalThis.adClicks.push(name));
        element.adContainer.append(button);
      }
    });
    for (const name of ["skip", "learn-more"]) {
      await page.locator(`lux-player button:text-is("${name}")`).click();
    }
    assert.deepEqual(await page.evaluate(() => globalThis.adClicks), ["skip", "learn-more"]);
    const box = await rects(page);
    const target = await fixture(page, ({ element }, { x, y }) => {
      const top = element.shadowRoot.elementsFromPoint(x, y)[0];
      return element.adContainer.contains(top) ? "container" : top.closest(".controls") ? "controls" : top.className;
    }, { x: (box.controls.left + box.controls.right) / 2, y: (box.controls.top + box.controls.bottom) / 2 });
    assert.equal(target, "controls");
  });
});

test("the session refits the ad when the player resizes and when it enters fullscreen", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls",
    state: { ...playing, currentTime: 0 },
    sections: { phase: "playing" },
  }, async (page) => {
    await attachRefitRecorder(page);
    await startAdBreak(page);
    await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    await page.evaluate(() => { globalThis.refits.length = 0; });
    await fixture(page, ({ element }) => { element.style.width = "480px"; });
    await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(resolve)));
    const [first] = await page.evaluate(() => globalThis.refits);
    assert.ok(first, "the container size change reached the provider within a frame");
    assert.equal(first.width, 480);
    assert.equal(first.fullscreen, false);
    await fixture(page, ({ element }) => { element.dispatchEvent(new CustomEvent("presentationresize", { detail: { presentation: "fullscreen" } })); });
    assert.equal((await page.evaluate(() => globalThis.refits)).at(-1).fullscreen, true);
    await page.evaluate(() => globalThis.fixture.session.destroy());
  });
});

test("the source is applied when the player is attached after the attribute", async () => {
  const { context, page } = await open({}, { settings: defaults, attributes: "controls" });
  try {
    await fixture(page, ({ element }) => { element.player = null; element.setAttribute("src", "https://media.example/late.mpd"); });
    assert.equal(await fixture(page, ({ player }) => player.src), "");
    await page.evaluate(async () => {
      const { FakeMediaPlayer } = await import("/fake.mjs");
      globalThis.fixture.second = new FakeMediaPlayer();
      globalThis.fixture.element.player = globalThis.fixture.second;
    });
    assert.equal(await page.evaluate(() => globalThis.fixture.second.src), "https://media.example/late.mpd");
    assert.equal(await page.evaluate(() => globalThis.fixture.element.player === globalThis.fixture.second), true);
  } finally {
    await context.close();
  }
});

test("a UI is created with the layout and direction of the surface and disposed on detach", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    assert.deepEqual(await fixture(page, ({ ui }) => ui.options), { layout: "desktop", rtl: false, drawsThemeLayout: true });
    assert.equal(await fixture(page, ({ element, ui }) => element.ui === ui), true);
    await fixture(page, ({ element }) => { element.setAttribute("lang", "ar-XB"); });
    assert.equal(await fixture(page, () => globalThis.fixture.ui.options.rtl), true);
    assert.equal(await fixture(page, ({ element }) => element.ui === globalThis.fixture.ui), true);
    await fixture(page, ({ element, ui }) => { globalThis.fixture.previous = ui; element.detachPlayer(); });
    assert.equal(await page.evaluate(() => globalThis.fixture.previous.disposed), true);
    assert.equal(await fixture(page, ({ element }) => element.ui), null);
    assert.equal(await page.getByRole("button", { name: "Play" }).count(), 0);
  });
  await withPlayer({ viewport: { width: 800, height: 600 }, hasTouch: true, isMobile: true }, { settings: defaults, state: playing }, async (page) => {
    assert.equal((await fixture(page, ({ ui }) => ui.options)).layout, "mobile");
  });
  await withPlayer({ viewport: { width: 800, height: 600 }, hasTouch: true, isMobile: true }, { settings: { ...defaults, "ui.spatial_navigation": "off" }, state: playing }, async (page) => {
    assert.equal((await fixture(page, ({ ui }) => ui.options)).layout, "mobile");
  });
  await withPlayer({}, { settings: { ...defaults, "ui.spatial_navigation": "on" }, state: playing }, async (page) => {
    assert.equal((await fixture(page, ({ ui }) => ui.options)).layout, "tv");
  });
});

test("reported ad events reach the UI, survive a rebuild and end with their player", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const reported = () => fixture(page, () => globalThis.fixture.ui.calls.filter((call) => call[0] === "ad").map((call) => call[1]));
    assert.equal(await fixture(page, ({ element }) => ["adbreakstart", "adstart", "adprogress", "adprogress", "adpause"].every((type) => element.reportAdEvent({ type }))), true);
    assert.deepEqual(await reported(), ["adbreakstart", "adstart", "adprogress", "adprogress", "adpause"]);
    await fixture(page, ({ element }) => { element.uiFactory = element.uiFactory; });
    assert.deepEqual(await reported(), ["adstart", "adprogress", "adpause"]);
    await fixture(page, ({ element }) => {
      element.reportAdEvent({ type: "adresume" });
      element.reportAdEvent({ type: "adbreakend" });
      element.uiFactory = element.uiFactory;
    });
    assert.deepEqual(await reported(), []);
    await fixture(page, ({ element, player }) => {
      element.reportAdEvent({ type: "adbreakstart" });
      globalThis.fixture.player = player;
      element.detachPlayer();
    });
    assert.equal(await fixture(page, ({ element }) => element.reportAdEvent({ type: "adpause" })), false);
    await fixture(page, ({ element }) => { element.player = globalThis.fixture.player; });
    assert.deepEqual(await reported(), []);
  });
});

test("a player without a UI module leaves the element working and reports the failure", async () => {
  const context = await browser.newContext();
  const page = await context.newPage();
  try {
    await page.goto(`${origin}/`);
    const result = await page.evaluate(async () => {
      const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
      const { FakeMediaPlayer } = await import("/fake.mjs");
      defineLuxPlayer();
      document.body.innerHTML = "<lux-player id=\"p\" controls src=\"https://media.example/a.m3u8\"></lux-player>";
      const element = document.getElementById("p");
      const failures = [];
      element.addEventListener("uierror", (event) => failures.push(event.detail.error.name));
      const player = new FakeMediaPlayer();
      element.player = player;
      return { failures, src: player.src, ui: element.ui, buttons: element.shadowRoot.querySelectorAll(".leading > *, .trailing > *").length };
    });
    assert.equal(result.failures.length, 1);
    assert.equal(result.src, "https://media.example/a.m3u8");
    assert.equal(result.ui, null);
    assert.equal(result.buttons, 0);
  } finally {
    await context.close();
  }
});

test("player events are re-dispatched and a control click sends its intent", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ element }) => {
      globalThis.seen = [];
      ["play", "pause", "timeupdate"].forEach((type) => element.addEventListener(type, (event) => globalThis.seen.push([type, event.detail.type])));
    });
    await page.getByRole("button", { name: "Play" }).click();
    await fixture(page, ({ player }) => { player.emit("play"); player.emit("timeupdate"); player.emit("pause"); });
    assert.deepEqual(await page.evaluate(() => globalThis.seen), [["play", "play"], ["timeupdate", "timeupdate"], ["pause", "pause"]]);
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 1 }]]);
    assert.deepEqual(await fixture(page, ({ player }) => player.calls.filter(([name]) => name !== "src").map(([name]) => name)), []);
  });
});

for (const [language, mirror] of [["en", false], ["ar", true]]) {
  test(`the ${language} volume slider shows its track filled to the set level`, async () => {
    const attributes = `controls lang="${language}"`;
    await withPlayer({ deviceScaleFactor: 1, reducedMotion: "reduce" }, { settings: defaults, attributes, sections: { volume: 0.25 } }, async (page) => {
      await update(page, { modes: { control_bar_rtl: mirror } });
      const slider = page.locator("lux-player input.volume");
      const mute = page.getByRole("button", { name: "Mute" });
      await mute.hover();
      await page.locator("lux-player button[data-control=mute][aria-expanded=true]").waitFor();
      assert.equal(await slider.getAttribute("aria-orientation"), "horizontal");
      const colours = async () => {
        const shot = (await slider.locator("..").screenshot()).toString("base64");
        return page.evaluate(async (data) => {
          const image = new Image();
          image.src = `data:image/png;base64,${data}`;
          await image.decode();
          const canvas = document.createElement("canvas");
          canvas.width = image.width;
          canvas.height = image.height;
          const context = canvas.getContext("2d");
          context.drawImage(image, 0, 0);
          const pixel = (x, y) => [...context.getImageData(Math.floor(x), Math.floor(y), 1, 1).data];
          const at = (fraction) => pixel(image.width * fraction, image.height / 2);
          const above = pixel(image.width / 2, 0);
          return { start: at(0.14), middle: at(0.5), end: at(0.86), above };
        }, shot);
      };
      const painted = async () => {
        const { start, middle, end, above } = await colours();
        return mirror ? { filled: end, empty: middle, far: start, above } : { filled: start, empty: middle, far: end, above };
      };
      const same = (first, second) => first.every((channel, index) => Math.abs(channel - second[index]) <= 4);
      const low = await painted();
      assert.equal(same(low.filled, low.empty), false, JSON.stringify(low));
      assert.equal(same(low.far, low.empty), true, JSON.stringify(low));
      assert.equal(same(low.empty, low.above), false, JSON.stringify(low));
      await slider.evaluate((node) => {
        node.value = "0.8";
        node.dispatchEvent(new Event("input", { bubbles: true }));
      });
      const high = await painted();
      assert.equal(same(high.empty, high.filled), true, JSON.stringify(high));
      assert.equal(same(high.far, high.filled), false, JSON.stringify(high));
    });
  });
}

const upwards = { active: false, regions: [], volume_direction: "upwards" };
const expanded = (mute, value) => mute.evaluate((node, wanted) => new Promise((resolve) => {
  const check = () => (node.getAttribute("aria-expanded") === wanted ? resolve() : requestAnimationFrame(check));
  check();
}), String(value));
const toRightGroup = (page) => fixture(page, ({ ui }) => {
  const controls = ui.section("controls");
  const moved = (item) => item.name === "mute" || item.name === "volume";
  const items = controls.items.map((item) => (moved(item) ? { ...item, slot: "trailing" } : item));
  ui.update({ controls: { ...controls, items: [...items.filter(moved), ...items.filter((item) => !moved(item))] } });
});
const size = async (locator) => {
  const box = await locator.boundingBox();
  return [Math.round(box.width), Math.round(box.height)];
};

for (const sideways of [false, true]) {
  const orientation = sideways ? "horizontal" : "vertical";
  const sections = sideways ? { volume: 0.25 } : { volume: 0.25, layout_section: upwards };
  const arranged = async (page) => {
    if (!sideways) {
      await update(page, { layout: upwards });
    }
  };

  test(`a CSS-scaled player keeps the ${orientation} volume level under the pointer`, async () => {
    for (const scale of [.5, .78, 1]) {
      await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections }, async (page) => {
        await arranged(page);
        await scalePlayer(page, scale);
        const mute = page.getByRole("button", { name: "Mute" });
        await mute.hover();
        await expanded(mute, true);
        const track = page.locator("lux-player .volume-track");
        const line = await track.boundingBox();
        const along = (fraction) => sideways
          ? [line.x + line.width * fraction, line.y + line.height / 2]
          : [line.x + line.width / 2, line.y + line.height * (1 - fraction)];
        await page.mouse.move(...along(.25));
        await page.mouse.down();
        await page.mouse.move(...along(.75), { steps: 3 });
        await page.mouse.up();
        const levels = (await intents(page)).filter(([kind]) => kind === "SET_VOLUME").map(([, { value }]) => value);
        assert.ok(Math.abs(levels[0] - .25) < .02, `${scale}: ${levels}`);
        assert.ok(Math.abs(levels.at(-1) - .75) < .02, `${scale}: ${levels}`);
      });
    }
  });

  test(`the ${orientation} volume animates pointing and successive level changes`, async () => {
    await withPlayer({}, { settings: defaults, sections: { volume: 0.5 } }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      const volume = page.getByRole("slider", { name: "Volume" });
      await page.clock.install();
      await page.clock.pauseAt(Date.now() + 10_000);
      await mute.hover();
      await page.clock.runFor(400);
      await expanded(mute, true);
      await volume.locator("..").evaluate((frame) => { frame.style.transition = "none"; });
      const track = volume.locator("..").locator(".volume-track");
      const box = await track.boundingBox();
      const along = (fraction) => sideways
        ? [box.x + box.width * fraction, box.y + box.height / 2]
        : [box.x + box.width / 2, box.y + box.height * (1 - fraction)];
      const drawn = () => volume.locator("..").evaluate((frame) => ({
        dot: Number(frame.style.getPropertyValue("--volume-fraction")),
        solid: Number(frame.style.getPropertyValue("--volume-solid")),
        soft: Number(frame.style.getPropertyValue("--volume-soft")),
      }));
      await page.mouse.move(...along(0.8));
      let line = await drawn();
      assert.ok(Math.abs(line.soft - 0.5) < 0.03, JSON.stringify(line));
      await page.clock.runFor(90);
      line = await drawn();
      assert.ok(line.soft > 0.7 && line.soft < 0.8, JSON.stringify(line));
      await page.clock.runFor(100);
      line = await drawn();
      assert.ok(Math.abs(line.soft - 0.8) < 0.03);
      await page.mouse.move(1, 1);
      await page.clock.runFor(85);
      line = await drawn();
      assert.ok(line.soft > 0.5 && line.soft < 0.6, JSON.stringify(line));
      await page.clock.runFor(100);
      assert.equal((await drawn()).soft, 0);
      await update(page, { controlsOverrides: { volume: 0.8 } });
      line = await drawn();
      assert.ok(Math.abs(line.dot - 0.5) < 0.03);
      await page.clock.runFor(85);
      const midway = (await drawn()).dot;
      assert.ok(midway > 0.6 && midway < 0.8);
      await update(page, { controlsOverrides: { volume: 0.2 } });
      line = await drawn();
      assert.ok(Math.abs(line.dot - midway) < 0.03);
      await page.clock.runFor(190);
      line = await drawn();
      assert.ok(Math.abs(line.dot - 0.2) < 0.03);
    });
  });

  test(`the ${orientation} volume shows pointing and ends interrupted drags`, async () => {
    await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: 0.5 } }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      const volume = page.getByRole("slider", { name: "Volume" });
      await mute.hover();
      await expanded(mute, true);
      const track = volume.locator("..").locator(".volume-track");
      const box = await track.boundingBox();
      const along = (fraction) => sideways
        ? [box.x + box.width * fraction, box.y + box.height / 2]
        : [box.x + box.width / 2, box.y + box.height * (1 - fraction)];
      const drawn = () => volume.locator("..").evaluate((frame) => ({
        dot: Number(frame.style.getPropertyValue("--volume-fraction")),
        solid: Number(frame.style.getPropertyValue("--volume-solid")),
        soft: Number(frame.style.getPropertyValue("--volume-soft")),
      }));
      await page.mouse.move(...along(0.8));
      let line = await drawn();
      assert.ok(Math.abs(line.dot - 0.5) < 0.02);
      assert.ok(Math.abs(line.solid - 0.5) < 0.02);
      assert.ok(Math.abs(line.soft - 0.8) < 0.03);
      await page.mouse.move(...along(0.2));
      line = await drawn();
      assert.ok(Math.abs(line.dot - 0.5) < 0.02);
      assert.ok(Math.abs(line.solid - 0.2) < 0.03);
      assert.ok(Math.abs(line.soft - 0.5) < 0.02);

      for (const ending of ["blur", "pagehide", "visibilitychange", "contextmenu", "pointercancel", "lostpointercapture", "pointermove"]) {
        await page.mouse.move(...along(0.4));
        await clearCalls(page);
        await page.mouse.down();
        await page.mouse.move(...along(0.6));
        const before = (await intents(page)).filter(([kind]) => kind === "SET_VOLUME");
        assert.ok(before.length >= 1, ending);
        await volume.evaluate((node, kind) => {
          if (kind === "blur") {
            window.dispatchEvent(new Event("blur"));
          } else if (kind === "pagehide") {
            window.dispatchEvent(new Event("pagehide"));
          } else if (kind === "visibilitychange") {
            Object.defineProperty(document, "hidden", { configurable: true, value: true });
            document.dispatchEvent(new Event("visibilitychange"));
            delete document.hidden;
          } else if (kind === "contextmenu") {
            window.dispatchEvent(new MouseEvent("contextmenu", { bubbles: true, button: 2 }));
          } else {
            const event = new PointerEvent(kind, { bubbles: true, pointerId: 1, pointerType: "mouse", buttons: 0 });
            (kind === "pointermove" ? window : node).dispatchEvent(event);
          }
        }, ending);
        await page.mouse.move(...along(0.9));
        await page.mouse.up();
        const after = (await intents(page)).filter(([kind]) => kind === "SET_VOLUME");
        assert.equal(after.length, before.length, ending);
        assert.ok(Math.abs(Number(await volume.inputValue()) - before.at(-1)[1].value) < 0.001, ending);
      }
      await page.mouse.move(...along(0.4));
      await clearCalls(page);
      await page.mouse.down();
      await volume.evaluate((node) => {
        node.dispatchEvent(new FocusEvent("blur", { bubbles: true }));
        window.dispatchEvent(new PointerEvent("pointermove", { pointerId: 99, pointerType: "mouse", buttons: 0 }));
      });
      await page.mouse.move(...along(0.6));
      assert.ok((await intents(page)).filter(([kind]) => kind === "SET_VOLUME").length >= 2);
      await page.mouse.up();
      await page.clock.install();
      await page.clock.pauseAt(Date.now() + 10_000);
      await page.mouse.move(...along(0.4));
      await page.mouse.down();
      await page.mouse.move(...along(0.6));
      await page.mouse.up();
      await page.clock.runFor(1_000);
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
    });
  });

  test(`the ${orientation} volume popup works with mouse and keyboard without disturbing the bar`, async () => {
    await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: sections.volume } }, async (page) => {
      await arranged(page);
      await toRightGroup(page);
      const mute = page.getByRole("button", { name: "Mute" });
      const volume = page.getByRole("slider", { name: "Volume" });
      const play = page.getByRole("button", { name: "Play", exact: true });
      const settings = page.getByRole("button", { name: "Settings", exact: true });
      const boxes = () => Promise.all([play.boundingBox(), settings.boundingBox()]);
      const closed = await boxes();
      const speaker = await mute.boundingBox();
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
      await mute.hover();
      await expanded(mute, true);
      assert.equal(await volume.getAttribute("aria-orientation"), orientation);
      assert.equal(await volume.getAttribute("aria-valuetext"), "25%");
      const frame = volume.locator("..");
      assert.deepEqual(await size(frame), sideways ? [96, 24] : [44, 124]);
      assert.deepEqual(await size(volume), sideways ? [116, 40] : [44, 116]);
      if (!sideways) {
        assert.equal(await frame.locator(".volume-track").evaluate((node) => getComputedStyle(node).backgroundColor),
          "rgba(255, 255, 255, 0.3)");
      }
      assert.deepEqual(await boxes(), closed);
      const opened = await mute.boundingBox();
      assert.equal(Math.round(speaker.x - opened.x), sideways ? 13 + 96 + 5 : 0);
      if (sideways) {
        const line = await frame.boundingBox();
        assert.ok(Math.abs(line.x - (opened.x + opened.width) - 13) < 0.5);
      } else {
        const icon = await mute.locator(".icon").boundingBox();
        const track = await frame.locator(".volume-track").boundingBox();
        assert.ok(Math.abs(track.height - 96) < 0.5);
        assert.ok(Math.abs(icon.y + icon.height / 2 - 12 - (track.y + track.height) - 14) < 0.5);
        await page.mouse.move(speaker.x + speaker.width / 2, speaker.y - 5);
        assert.equal(await mute.getAttribute("aria-expanded"), "true");
      }
      await clearCalls(page);
      await page.evaluate(() => { document.body.style.minHeight = "200vh"; });
      await volume.hover();
      await volume.evaluate((node) => {
        node.addEventListener("wheel", (event) => {
          globalThis.volumeWheelNatural = event.webkitDirectionInvertedFromDevice ?? /^Mac/.test(navigator.platform);
        }, { once: true });
      });
      const scrollTop = await page.evaluate(() => window.scrollY);
      await page.mouse.wheel(0, 80);
      await page.waitForFunction(() => globalThis.fixture.ui.intents("VOLUME_STEPS").length === 1);
      assert.equal(await page.evaluate(() => window.scrollY), scrollTop);
      const natural = await page.evaluate(() => globalThis.volumeWheelNatural);
      assert.deepEqual(await intents(page), [["VOLUME_STEPS", { argument: natural ? 1 : -1 }]]);
      await clearCalls(page);
      const line = await frame.locator(".volume-track").boundingBox();
      const along = (fraction) => sideways
        ? [line.x + line.width * fraction, line.y + line.height / 2]
        : [line.x + line.width / 2, line.y + line.height * (1 - fraction)];
      await page.mouse.click(...along(0.5));
      const change = (await intents(page)).find(([kind]) => kind === "SET_VOLUME");
      assert.ok(change && Math.abs(change[1].value - 0.5) < 0.02, JSON.stringify(change));
      for (const [fraction, expected] of [[-0.05, 0], [1.05, 1]]) {
        await clearCalls(page);
        await page.mouse.click(...along(fraction));
        assert.equal((await intents(page)).findLast(([kind]) => kind === "SET_VOLUME")[1].value, expected);
      }
      await clearCalls(page);
      await page.mouse.move(...along(0.5));
      await page.mouse.down();
      await page.mouse.move(...along(2), { steps: 4 });
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      assert.equal((await intents(page)).findLast(([kind]) => kind === "SET_VOLUME")[1].value, 1);
      await page.mouse.up();
      assert.equal((await intents(page)).some(([kind]) => kind === "ACTIVATE"), false);
      await play.hover();
      await expanded(mute, false);
      await play.focus();
      await page.keyboard.press("Tab");
      await expanded(mute, true);
      await volume.focus();
      assert.equal(await volume.evaluate((node) => node === node.getRootNode().activeElement), true);
      await clearCalls(page);
      await page.keyboard.press(sideways ? "ArrowRight" : "ArrowUp");
      assert.deepEqual(await intents(page), [["VOLUME_STEPS", { argument: 1 }]]);
    });
  });

  test(`an arrow key shows the ${orientation} volume popup for a moment`, async () => {
    await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      await page.clock.install();
      await page.clock.pauseAt(Date.now() + 10_000);
      await fixture(page, ({ element, ui }) => {
        ui.handledKeys.add("ArrowUp");
        element.shadowRoot.querySelector(".root").focus();
      });
      await page.keyboard.press("ArrowUp");
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      await page.clock.runFor(1150);
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      await page.clock.runFor(100);
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
      await page.getByRole("button", { name: "Play", exact: true }).focus();
      await page.keyboard.press("ArrowUp");
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
    });
  });

  test(`the first touch opens the ${orientation} volume popup and the second mutes`, async () => {
    await withPlayer({ hasTouch: true, reducedMotion: "reduce" }, {
      settings: defaults,
      sections: { volume: 0.25 },
      init: () => {
        const matchMedia = window.matchMedia.bind(window);
        window.matchMedia = (query) => query === "(any-pointer: fine)"
          ? Object.assign(new EventTarget(), { matches: true })
          : matchMedia(query);
      },
    }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      const volume = page.getByRole("slider", { name: "Volume" });
      await mute.tap();
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      assert.equal(await volume.getAttribute("aria-orientation"), orientation);
      assert.deepEqual(await size(volume), sideways ? [116, 40] : [44, 116]);
      assert.deepEqual(await intents(page), []);
      await mute.tap();
      assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
      await volume.tap();
      const change = (await intents(page)).find(([kind]) => kind === "SET_VOLUME");
      assert.ok(change && Math.abs(change[1].value - 0.5) < 0.1, JSON.stringify(change));
      await page.getByRole("button", { name: "Play", exact: true }).tap();
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
      await mute.tap();
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      const root = { children: [{ label_key: "menu.layout", kind: "choice", selected: true, children: [] }] };
      await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
      await clearCalls(page);
      await mute.tap();
      assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
    });
  });

  test("a second finger cannot take over a touch volume drag or reach the page", async () => {
    await withPlayer({
      viewport: { width: 720, height: 405 }, hasTouch: true, reducedMotion: "reduce",
    }, {
      settings: defaults,
      sections: { volume: 0.25 },
      init: () => {
        const matchMedia = window.matchMedia.bind(window);
        window.matchMedia = (query) => query === "(any-pointer: fine)"
          ? Object.assign(new EventTarget(), { matches: true })
          : matchMedia(query);
      },
    }, async (page) => {
      await arranged(page);
      await page.getByRole("button", { name: "Mute" }).tap();
      const volume = page.getByRole("slider", { name: "Volume" });
      assert.equal(await volume.getAttribute("data-volume-open"), "");
      const track = volume.locator("..").locator(".volume-track");
      const box = await track.boundingBox();
      const vertical = (await volume.getAttribute("aria-orientation")) === "vertical";
      const point = (id, fraction) => ({
        id,
        x: Math.round(vertical ? box.x + box.width / 2 : box.x + box.width * fraction),
        y: Math.round(vertical ? box.y + box.height * (1 - fraction) : box.y + box.height / 2),
      });
      const play = await page.getByRole("button", { name: "Play", exact: true }).boundingBox();
      const session = await page.context().newCDPSession(page);
      const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
      await page.evaluate(() => {
        globalThis.parentTouchEvents = [];
        for (const type of ["pointerdown", "pointermove", "pointerup", "touchstart", "touchmove", "touchend"]) {
          window.addEventListener(type, () => globalThis.parentTouchEvents.push(type));
        }
      });
      try {
        await touch("touchStart", point(1, 0.25));
        await touch("touchMove", point(1, 0.4));
        await touch("touchStart", point(1, 0.4), {
          id: 2, x: Math.round(play.x + play.width / 2), y: Math.round(play.y + play.height / 2),
        });
        await touch("touchMove", point(1, 0.7), {
          id: 2, x: Math.round(play.x + play.width / 2), y: Math.round(play.y + play.height / 2),
        });
        const changes = (await intents(page)).filter(([kind]) => kind === "SET_VOLUME");
        assert.ok(changes.length >= 2, JSON.stringify(changes));
        assert.ok(Math.abs(changes.at(-1)[1].value - 0.7) < 0.03, JSON.stringify(changes));
        assert.equal((await intents(page)).some(([kind]) => kind === "ACTIVATE"), false);
        assert.deepEqual(await page.evaluate(() => globalThis.parentTouchEvents), []);
        const menu = await page.evaluate(() => {
          const event = new MouseEvent("contextmenu", { bubbles: true, cancelable: true, composed: true });
          document.body.dispatchEvent(event);
          return event.defaultPrevented;
        });
        assert.equal(menu, true);
        await touch("touchMove", point(1, 0.8), {
          id: 2, x: Math.round(play.x + play.width / 2), y: Math.round(play.y + play.height / 2),
        });
        const afterMenu = (await intents(page)).filter(([kind]) => kind === "SET_VOLUME");
        assert.ok(afterMenu.length > changes.length, "the long-press menu does not end the volume drag");
        await touch("touchEnd");
      } finally {
        await session.detach();
      }
    });
  });

  test("an outside touch closes the volume popup without activating its target", async () => {
    await withPlayer({
      viewport: { width: 720, height: 405 }, hasTouch: true, reducedMotion: "reduce",
    }, {
      settings: defaults,
      sections: { volume: 0.25 },
      init: () => {
        const matchMedia = window.matchMedia.bind(window);
        window.matchMedia = (query) => query === "(any-pointer: fine)"
          ? Object.assign(new EventTarget(), { matches: true })
          : matchMedia(query);
      },
    }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      await mute.tap();
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      await page.evaluate(() => {
        globalThis.parentTouchEvents = [];
        for (const type of ["pointerdown", "pointerup", "touchstart", "touchend", "click"]) {
          window.addEventListener(type, () => globalThis.parentTouchEvents.push(type));
        }
      });
      await clearCalls(page);
      await page.getByRole("button", { name: "Play", exact: true }).tap();
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
      assert.deepEqual(await intents(page), []);
      assert.deepEqual(await page.evaluate(() => globalThis.parentTouchEvents), []);
    });
  });

  test("a touch volume drag ends on cancellation and when the page is hidden", {
    skip: browserName !== "chromium" && "Requires Chromium touch event injection",
  }, async () => {
    await withPlayer({
      viewport: { width: 720, height: 405 }, hasTouch: true, reducedMotion: "reduce",
    }, {
      settings: defaults,
      sections: { volume: 0.25 },
      init: () => {
        const matchMedia = window.matchMedia.bind(window);
        window.matchMedia = (query) => query === "(any-pointer: fine)"
          ? Object.assign(new EventTarget(), { matches: true })
          : matchMedia(query);
      },
    }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      await mute.tap();
      const volume = page.getByRole("slider", { name: "Volume" });
      const track = volume.locator("..").locator(".volume-track");
      const session = await page.context().newCDPSession(page);
      const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
      const point = async (fraction) => {
        const box = await track.boundingBox();
        const vertical = (await volume.getAttribute("aria-orientation")) === "vertical";
        return {
          id: 1,
          x: Math.round(vertical ? box.x + box.width / 2 : box.x + box.width * fraction),
          y: Math.round(vertical ? box.y + box.height * (1 - fraction) : box.y + box.height / 2),
        };
      };
      const setCount = async () => (await intents(page)).filter(([kind]) => kind === "SET_VOLUME").length;
      try {
        for (const ending of ["cancel", "hidden"]) {
          if (await volume.getAttribute("data-volume-open") === null) {
            await mute.tap();
          }
          await clearCalls(page);
          await touch("touchStart", await point(0.25));
          await touch("touchMove", await point(0.6));
          const beforeEnd = await setCount();
          assert.ok(beforeEnd > 0, ending);
          if (ending === "cancel") {
            await touch("touchCancel");
          } else {
            await page.evaluate(() => {
              Object.defineProperty(document, "hidden", { configurable: true, value: true });
              document.dispatchEvent(new Event("visibilitychange"));
              delete document.hidden;
            });
            assert.equal(await volume.locator("..").getAttribute("data-volume-drag"), null, ending);
            assert.equal(await setCount(), beforeEnd, ending);
            await touch("touchEnd");
          }
          assert.equal(await volume.locator("..").getAttribute("data-volume-drag"), null, ending);
          assert.equal(await setCount(), beforeEnd, ending);
        }
      } finally {
        await session.detach();
      }
    });
  });

  test(`pulling from the speaker drags the ${orientation} volume without muting`, async () => {
    await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
      await arranged(page);
      const mute = page.getByRole("button", { name: "Mute" });
      const volume = page.getByRole("slider", { name: "Volume" });
      const speaker = await mute.boundingBox();
      const [x, y] = [speaker.x + speaker.width / 2, speaker.y + speaker.height / 2];
      await page.clock.install();
      await page.clock.pauseAt(Date.now() + 10_000);
      await page.mouse.move(x, y);
      await page.mouse.down();
      await page.mouse.move(sideways ? x + 5 : x, sideways ? y : y - 5);
      assert.equal(await mute.getAttribute("aria-expanded"), "false");
      await page.mouse.move(sideways ? x + 8 : x, sideways ? y : y - 8);
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      const line = await volume.locator("..").locator(".volume-track").boundingBox();
      const reached = sideways ? line.x <= x + 8 : line.y + line.height >= y - 8;
      assert.equal((await intents(page)).some(([kind]) => kind === "SET_VOLUME"), reached);
      await page.mouse.move(...(sideways ? [line.x + line.width * 0.75, y] : [x, line.y + line.height * 0.25]), { steps: 3 });
      const change = (await intents(page)).findLast(([kind]) => kind === "SET_VOLUME");
      assert.ok(change && Math.abs(change[1].value - 0.75) < 0.02, JSON.stringify(change));
      await page.mouse.up();
      assert.equal((await intents(page)).some(([kind]) => kind === "ACTIVATE"), false);
    });
  });
}

test("the volume opens after the pointer rests and closes after it leaves", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const play = page.getByRole("button", { name: "Play", exact: true });
    await update(page, { layout: upwards });
    const speaker = await mute.boundingBox();
    await page.clock.install();
    await page.clock.pauseAt(Date.now() + 10_000);
    await page.mouse.move(speaker.x + speaker.width / 2, speaker.y + speaker.height / 2);
    await page.clock.runFor(60);
    assert.equal(await mute.getAttribute("aria-expanded"), "false");
    await page.clock.runFor(50);
    assert.equal(await mute.getAttribute("aria-expanded"), "true");
    await play.hover();
    await page.clock.runFor(190);
    assert.equal(await mute.getAttribute("aria-expanded"), "true");
    await page.clock.runFor(60);
    assert.equal(await mute.getAttribute("aria-expanded"), "false");
    await mute.hover();
    await page.clock.runFor(40);
    await play.hover();
    await page.clock.runFor(200);
    assert.equal(await mute.getAttribute("aria-expanded"), "false");
  });
});

test("a click where the speaker was still mutes after it slid away", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
    await toRightGroup(page);
    const mute = page.getByRole("button", { name: "Mute" });
    const speaker = await mute.boundingBox();
    const [x, y] = [speaker.x + speaker.width / 2, speaker.y + speaker.height / 2];
    await page.clock.install();
    await page.clock.pauseAt(Date.now() + 10_000);
    await page.mouse.move(x, y);
    await page.clock.runFor(100);
    assert.equal(await mute.getAttribute("aria-expanded"), "false");
    await page.clock.runFor(40);
    assert.equal(await mute.getAttribute("aria-expanded"), "true");
    await page.mouse.click(x + 3, y);
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
    await clearCalls(page);
    await page.mouse.down();
    await page.mouse.move(x - 7, y, { steps: 3 });
    await page.mouse.up();
    const changes = await intents(page);
    assert.ok(changes.length > 0 && changes.every(([kind]) => kind === "SET_VOLUME"), JSON.stringify(changes));
  });
});

test("the sideways volume takes the length the player leaves it", async () => {
  await withPlayer({ reducedMotion: "reduce", viewport: { width: 900, height: 600 } }, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const frame = page.locator("lux-player .volume-frame");
    const opened = async (width) => {
      await page.mouse.move(0, 0);
      await page.getByRole("button", { name: "Play", exact: true }).focus();
      await expanded(mute, false);
      await page.locator("lux-player").evaluate((node, value) => { node.style.width = `${value}px`; }, width);
      await mute.focus();
      await page.keyboard.press("Shift+Tab");
      await page.keyboard.press("Tab");
      await expanded(mute, true);
      return Math.round((await frame.boundingBox()).width);
    };
    assert.equal(await opened(620), 96);
    assert.equal(await opened(619), 72);
    assert.equal(await opened(479), 58);
  });
});

test("a phone's speaker only mutes", async () => {
  await withPlayer({ hasTouch: true }, { settings: defaults, sections: { volume: 0.25, layout: "mobile" } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.tap();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
    assert.equal(await mute.getAttribute("aria-expanded"), null);
    assert.equal(await page.getByRole("slider", { name: "Volume" }).count(), 0);
  });
});

test("a touch-only tablet with a desktop layout keeps volume to mute", async () => {
  await withPlayer({ hasTouch: true, viewport: { width: 800, height: 600 } }, {
    settings: defaults,
    sections: { volume: 0.25, layout: "desktop" },
    init: () => {
      const matchMedia = window.matchMedia.bind(window);
      window.matchMedia = (query) => {
        if (query === "(pointer: coarse)") {
          return Object.assign(new EventTarget(), { matches: true });
        }
        if (query === "(any-pointer: fine)") {
          return Object.assign(new EventTarget(), { matches: false });
        }
        if (query === "(any-pointer: none)") {
          return Object.assign(new EventTarget(), { matches: false });
        }
        return matchMedia(query);
      };
    },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    assert.equal(await page.getByRole("slider", { name: "Volume" }).count(), 0);
    await mute.tap();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
    assert.equal(await mute.getAttribute("aria-expanded"), null);
  });
});

test("a touchscreen computer under 480 px mutes on the first tap", async () => {
  await withPlayer({
    hasTouch: true,
    reducedMotion: "reduce",
    viewport: { width: 479, height: 270 },
  }, {
    settings: defaults,
    sections: { volume: 0.25, layout: "desktop" },
    init: () => {
      const matchMedia = window.matchMedia.bind(window);
      window.matchMedia = (query) => query === "(any-pointer: fine)"
        ? Object.assign(new EventTarget(), { matches: true })
        : matchMedia(query);
    },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const volume = page.getByRole("slider", { name: "Volume" });
    await mute.tap();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
    assert.equal(await mute.getAttribute("aria-expanded"), "false");
    assert.equal(await volume.getAttribute("data-volume-open"), null);
  });
});

test("removing the fine pointer closes an open volume popup", async () => {
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults,
    sections: { volume: 0.25 },
    init: () => {
      const matchMedia = window.matchMedia.bind(window);
      const finePointer = new EventTarget();
      finePointer.matches = true;
      window.matchMedia = (query) => query === "(any-pointer: fine)"
        ? finePointer
        : matchMedia(query);
      globalThis.removeFinePointer = () => {
        finePointer.matches = false;
        finePointer.dispatchEvent(new Event("change"));
      };
    },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const volume = page.locator("lux-player input.volume");
    await mute.hover();
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot
      .querySelector("input.volume").hasAttribute("data-volume-open"));
    await page.evaluate(() => globalThis.removeFinePointer());
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot
      .querySelector(".volume-frame").dataset.volumeMode === "off");
    assert.equal(await volume.getAttribute("data-volume-open"), null);
    assert.equal(await mute.getAttribute("aria-expanded"), null);
  });
});

test("page scrolling past the volume waits for a pause, but finger scrolling does not", async () => {
  await withPlayer({}, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.hover();
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    await clearCalls(page);
    const result = await fixture(page, ({ element, ui }) => {
      const button = element.shadowRoot.querySelector('[data-control="mute"]');
      const slider = element.shadowRoot.querySelector('input[data-control="volume"]');
      const box = button.getBoundingClientRect();
      const x = box.left + box.width / 2;
      const y = box.top + box.height / 2;
      const now = performance.now() + 1000;
      const fire = (target, time, clientX = x, clientY = y) => {
        const event = new WheelEvent("wheel", {
          bubbles: true, cancelable: true, composed: true, clientX, clientY, deltaY: 12,
        });
        Object.defineProperty(event, "timeStamp", { value: now + time });
        target.dispatchEvent(event);
        return event.defaultPrevented;
      };
      const prevented = [
        fire(document.body, 0), fire(button, 100), fire(slider, 400),
        fire(button, 701), fire(slider, 710), fire(document.body, 720),
        fire(button, 730), fire(button, 740, x + 20, y),
      ];
      return { prevented, changes: ui.intents("SET_VOLUME").length };
    });
    assert.deepEqual(result.prevented, [false, false, false, true, true, false, false, true]);
    assert.equal(result.changes, 3);
  });
});

test("a native page scroll stays with the page as the volume control appears", async () => {
  await withPlayer({}, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const box = await mute.boundingBox();
    await fixture(page, ({ element }) => {
      document.body.style.minHeight = "300vh";
      element.style.position = "fixed";
      element.style.pointerEvents = "none";
    });
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.wheel(0, 100);
    await page.waitForFunction(() => window.scrollY > 0);
    const before = await page.evaluate(() => window.scrollY);
    await clearCalls(page);
    await fixture(page, ({ element }) => { element.style.pointerEvents = ""; });
    await page.mouse.wheel(0, 100);
    await page.waitForFunction((y) => window.scrollY > y || globalThis.fixture.ui.intents("SET_VOLUME").length > 0, before);
    assert.ok(await page.evaluate(() => window.scrollY) > before);
    assert.deepEqual(await intents(page), []);
  });
});

test("touch reported as mouse away from a parked cursor opens volume before muting", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, sections: { volume: 0.25 } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const tap = async (button, time) => {
      const bounds = button.getBoundingClientRect();
      const send = (target, type, timeStamp, options) => {
        const event = new PointerEvent(type, {
          bubbles: true, composed: true, pointerId: 1, pointerType: "mouse", isPrimary: true, ...options,
        });
        Object.defineProperty(event, "timeStamp", { value: timeStamp });
        target.dispatchEvent(event);
      };
      const atButton = { clientX: bounds.x + bounds.width / 2, clientY: bounds.y + bounds.height / 2 };
      send(window, "pointermove", time - 20, { clientX: 0, clientY: 0 });
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      send(button, "pointerenter", time, { ...atButton, bubbles: false });
      send(button, "pointerdown", time + 1, { ...atButton, buttons: 1 });
      send(button, "pointerup", time + 50, atButton);
      send(button, "click", time + 51, { ...atButton, detail: 1 });
    };
    await mute.evaluate(tap, 100);
    assert.equal(await mute.getAttribute("aria-expanded"), "true");
    assert.deepEqual(await size(page.getByRole("slider", { name: "Volume" })), [116, 40]);
    assert.deepEqual(await intents(page), []);
    await mute.evaluate(tap, 200);
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
  });
});

test("TV retains mute and omits the volume slider", async () => {
  await withPlayer({}, { settings: defaults, sections: { layout: "tv" } }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.hover();
    assert.equal(await mute.getAttribute("aria-expanded"), null);
    assert.equal(await page.getByRole("slider", { name: "Volume" }).count(), 0);
    await mute.click();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
  });
});

test("a theme chooses whether the volume opens upwards", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const volume = page.getByRole("slider", { name: "Volume" });
    await mute.hover();
    await expanded(mute, true);
    assert.equal(await volume.getAttribute("aria-orientation"), "horizontal");
    await page.mouse.move(0, 0);
    await update(page, { layout: upwards });
    await mute.focus();
    await page.keyboard.press("Shift+Tab");
    await page.keyboard.press("Tab");
    await expanded(mute, true);
    assert.equal(await volume.getAttribute("aria-orientation"), "vertical");
  });
});

for (const mode of ["both", "seek", "volume", "none"]) {
  test(`volume scrolling follows scroll mode ${mode}`, async () => {
    await withPlayer({}, {
      settings: { ...defaults, "ui.scroll_on_line": mode },
      sections: { volume: 0.25 },
    }, async (page) => {
      const results = await fixture(page, ({ element }) => {
        const input = element.shadowRoot.querySelector('[data-control="volume"]');
        const rect = input.getBoundingClientRect();
        const dispatch = (deltaY, deltaMode) => {
          const event = new WheelEvent("wheel", {
            bubbles: true, cancelable: true, composed: true, deltaY, deltaMode,
            clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2,
          });
          Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: false });
          input.dispatchEvent(event);
          return event.defaultPrevented;
        };
        const trackpad = [dispatch(12, 0), dispatch(-12, 0)];
        const trackpadIntents = globalThis.fixture.ui.calls
          .filter((call) => call[0] === "dispatch" && call[1] === "SET_VOLUME")
          .map((call) => call[2]);
        globalThis.fixture.ui.calls.length = 0;
        const notches = [dispatch(3, 1), dispatch(-3, 1)];
        return { trackpad, trackpadIntents, notches };
      });
      const allowed = mode === "both" || mode === "volume";
      assert.deepEqual(results.trackpad, [allowed, allowed]);
      assert.deepEqual(results.notches, [allowed, allowed]);
      if (allowed) {
        assert.deepEqual(results.trackpadIntents, [{ value: 0.125 }, { value: 0.25 }]);
        assert.deepEqual(await intents(page), [
          ["VOLUME_STEPS", { argument: -1 }],
          ["VOLUME_STEPS", { argument: 1 }],
        ]);
      } else {
        assert.deepEqual(results.trackpadIntents, []);
        assert.deepEqual(await intents(page), []);
      }
    });
  });
}

test("volume scroll direction follows wheel properties and both axes", async () => {
  await withPlayer({}, {
    settings: { ...defaults, "ui.scroll_on_line": "volume" },
    sections: { volume: 0.5 },
  }, async (page) => {
    const defaultNatural = await page.evaluate(() => /^Mac/.test(navigator.platform));
    for (const inverted of [undefined, true, false]) {
      const values = await fixture(page, ({ element, ui }, { inverted: direction }) => {
        const input = element.shadowRoot.querySelector('[data-control="volume"]');
        const rect = input.getBoundingClientRect();
        const dispatch = (deltaX, deltaY, deltaMode = 0, momentum = undefined) => {
          const event = new WheelEvent("wheel", {
            bubbles: true, cancelable: true, composed: true, deltaX, deltaY, deltaMode,
            clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2,
          });
          Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: direction ?? undefined });
          Object.defineProperty(event, "momentum", { value: momentum });
          input.dispatchEvent(event);
          return Number(input.value);
        };
        const values = [dispatch(0, 12), dispatch(0, -12)];
        const style = getComputedStyle(input);
        const range = input.getAttribute("aria-orientation") === "vertical"
          ? 96
          : input.clientWidth - Number.parseFloat(style.paddingLeft) - Number.parseFloat(style.paddingRight);
        const sideways = Math.max(1, range) / 4;
        values.push(dispatch(sideways, 0), dispatch(-sideways, 0));
        ui.calls.length = 0;
        dispatch(0, 3, 1);
        dispatch(0, -3, 1);
        dispatch(0, 3, 1, true);
        return values;
      }, { inverted: inverted ?? null });
      const natural = inverted ?? defaultNatural;
      assert.deepEqual(values, [
        0.5 + (natural ? 1 : -1) * (12 / 96),
        0.5,
        natural ? 0.25 : 0.75,
        0.5,
      ]);
      assert.deepEqual(await intents(page), [
        ["VOLUME_STEPS", { argument: natural ? 1 : -1 }],
        ["VOLUME_STEPS", { argument: natural ? -1 : 1 }],
      ]);
    }
  });
});

for (const mode of ["both", "seek", "volume", "none"]) {
  test(`seek-line scrolling follows scroll mode ${mode}`, async () => {
    await withSeekBar(async (page) => {
      await restCursorOnSeekBar(page, 0.7);
      await clearCalls(page);
      const allowed = mode === "both" || mode === "seek";
      assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1, inverted: false }], 0.7), [allowed]);
      assert.deepEqual(await scrubbed(page), allowed ? ["SCRUB_BEGIN 0.20", "SCRUB_MOVE 0.10"] : []);
    }, { settings: { ...defaults, "ui.scroll_on_line": mode } });
  });
}

test("seek scroll direction follows wheel properties and both axes", async () => {
  for (const inverted of [undefined, true, false]) {
    for (const axis of ["vertical", "horizontal"]) {
      await withSeekBar(async (page) => {
        const defaultNatural = await page.evaluate(() => new WheelEvent("wheel").webkitDirectionInvertedFromDevice
          ?? /^Mac/.test(navigator.platform));
        const natural = inverted ?? defaultNatural;
        const width = await seekTrackWidth(page);
        await restCursorOnSeekBar(page, 0.7);
        await clearCalls(page);
        const amount = axis === "vertical" ? 12 / width : 0.1;
        const sign = axis === "vertical" ? (natural ? 1 : -1) : (natural ? -1 : 1);
        const events = axis === "vertical"
          ? [{ y: 12, inverted }, { y: -12, inverted }]
          : [{ x: 0.1, inverted }, { x: -0.1, inverted }];
        assert.deepEqual(await scrollSeekBar(page, events, 0.7), [true, true]);
        assert.deepEqual(await scrubbed(page), [
          "SCRUB_BEGIN 0.20",
          `SCRUB_MOVE ${(0.2 + amount * sign).toFixed(2)}`,
          "SCRUB_MOVE 0.20",
        ]);
      }, { settings: { ...defaults, "ui.scroll_on_line": "seek" } });
    }
  }
});

test("seek wheel steps follow wheel properties in both directions", async () => {
  for (const inverted of [undefined, true, false]) {
    await withSeekBar(async (page) => {
      await restCursorOnSeekBar(page, 0.7);
      await clearCalls(page);
      assert.deepEqual(await scrollSeekBar(page, [
        { y: 3, mode: 1, inverted }, { y: -3, mode: 1, inverted },
      ], 0.7), [true, true]);
      const natural = inverted ?? await page.evaluate(() => new WheelEvent("wheel").webkitDirectionInvertedFromDevice
        ?? /^Mac/.test(navigator.platform));
      assert.deepEqual(await intents(page), [
        ["SEEK_STEPS", { argument: natural ? 1 : -1 }],
        ["SEEK_STEPS", { argument: natural ? -1 : 1 }],
      ]);
    }, { settings: { ...defaults, "ui.scroll_on_line": "seek" } });
  }
});

test("volume scroll hands ownership back to the page after a 300 ms pause", async () => {
  await withPlayer({}, {
    settings: { ...defaults, "ui.scroll_on_line": "volume" },
    sections: { volume: 0.25 },
  }, async (page) => {
    const prevented = await fixture(page, ({ element }) => {
      const input = element.shadowRoot.querySelector('[data-control="volume"]');
      const rect = input.getBoundingClientRect();
      const now = performance.now();
      const fire = (target, time) => {
        const event = new WheelEvent("wheel", {
          bubbles: true, cancelable: true, composed: true, deltaY: 12,
          clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2,
        });
        Object.defineProperty(event, "timeStamp", { value: now + time });
        Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: false });
        target.dispatchEvent(event);
        return event.defaultPrevented;
      };
      return [
        fire(document.body, 0), fire(input, 100), fire(input, 400),
        fire(input, 701), fire(input, 717),
      ];
    });
    assert.deepEqual(prevented, [false, false, false, true, true]);
    assert.equal((await intents(page)).filter(([kind]) => kind === "SET_VOLUME").length, 2);
  });
});

test("touch scrolling still changes volume when scroll mode is none", async () => {
  await withPlayer({}, {
    settings: { ...defaults, "ui.scroll_on_line": "none" },
    sections: { volume: 0.25 },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.hover();
    await expanded(mute, true);
    await page.mouse.move(1, 1);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    const result = await fixture(page, ({ element }) => {
      const input = element.shadowRoot.querySelector('[data-control="volume"]');
      const rect = input.getBoundingClientRect();
      const style = getComputedStyle(input);
      const range = Math.max(1, input.clientWidth
        - Number.parseFloat(style.paddingLeft) - Number.parseFloat(style.paddingRight));
      const event = new WheelEvent("wheel", {
        bubbles: true, cancelable: true, composed: true, deltaX: range / 8,
        clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2,
      });
      Object.defineProperty(event, "timeStamp", { value: performance.now() + 200 });
      Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: false });
      input.dispatchEvent(event);
      return event.defaultPrevented;
    });
    assert.equal(result, true);
    assert.deepEqual((await intents(page)).filter(([kind]) => kind === "SET_VOLUME"), [
      ["SET_VOLUME", { value: 0.125 }],
    ]);
  });
});

test("volume returns to the level at the lift after an uneven glide", async () => {
  await withPlayer({}, {
    settings: { ...defaults, "ui.scroll_on_line": "both" },
    sections: { volume: 0.7 },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.hover();
    await expanded(mute, true);
    await page.mouse.move(1, 1);
    const { lift, moved } = await fixture(page, ({ element }) => {
      const input = element.shadowRoot.querySelector('[data-control="volume"]');
      input.style.width = "96px";
      const rect = input.getBoundingClientRect();
      const style = getComputedStyle(input);
      const range = input.clientWidth - Number.parseFloat(style.paddingLeft) - Number.parseFloat(style.paddingRight);
      const now = performance.now() + 200;
      const finger = Array(12).fill(2);
      const glide = Array.from({ length: 29 }, (_, index) =>
        2 * 0.65 ** Math.floor((index + 1) / 2) * 0.94 ** Math.ceil((index + 1) / 2));
      [...finger, ...glide].forEach((deltaX, index) => {
        const event = new WheelEvent("wheel", {
          bubbles: true, cancelable: true, composed: true, deltaX,
          clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2,
        });
        Object.defineProperty(event, "timeStamp", { value: now + index * 16 });
        Object.defineProperty(event, "momentum", { value: undefined });
        input.dispatchEvent(event);
      });
      return { lift: 0.7 - 24 / range, moved: Number(input.value) };
    });
    assert.ok(lift - moved > 0.05, `moved to ${moved}, lift ${lift}`);
    await page.waitForFunction(([from]) => globalThis.fixture.ui.calls.filter((call) => call[1] === "SET_VOLUME").at(-1)[2].value > from + 0.02, [moved]);
    const rested = (await intents(page)).filter(([kind]) => kind === "SET_VOLUME").at(-1)[1].value;
    assert.ok(rested > lift - 1e-6 && rested - lift < 3 * 2 / 96 + 1e-6, `rested at ${rested}, lift ${lift}`);
  });
});

test("volume ignores the unmarked glide after a finger scroll ends", async () => {
  await withPlayer({}, {
    settings: { ...defaults, "ui.scroll_on_line": "both" },
    sections: { volume: 0.7 },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.hover();
    await expanded(mute, true);
    await page.mouse.move(1, 1);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    const result = await fixture(page, ({ element, ui }) => {
      const input = element.shadowRoot.querySelector('[data-control="volume"]');
      input.style.width = "96px";
      const rect = input.getBoundingClientRect();
      const style = getComputedStyle(input);
      const range = Math.max(1, input.clientWidth
        - Number.parseFloat(style.paddingLeft) - Number.parseFloat(style.paddingRight));
      const now = performance.now() + 200;
      const delta = range * 0.06;
      const tail = Array.from({ length: 10 }, (_, index) => delta * (0.89 ** (index + 1)));
      const deltas = [...Array(5).fill(delta), ...tail, tail.at(-1) * 0.65, -delta];
      const dispatch = (deltaX, index, momentum) => {
        const event = new WheelEvent("wheel", {
          bubbles: true, cancelable: true, composed: true, deltaX,
          clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2,
        });
        Object.defineProperty(event, "timeStamp", { value: now + index * 16 });
        Object.defineProperty(event, "momentum", { value: momentum });
        input.dispatchEvent(event);
        return event.defaultPrevented;
      };
      const prevented = deltas.map((sample, index) => dispatch(sample, index));
      prevented.push(dispatch(-delta, deltas.length, true));
      const values = ui.calls.filter(([operation, kind]) => operation === "dispatch" && kind === "SET_VOLUME")
        .map(([, , change]) => change.value);
      return { prevented, values, touch: element.shadowRoot.querySelector(".root").hasAttribute("data-touch-input") };
    });
    const { prevented, values } = result;
    assert.equal(result.touch, true);
    assert.deepEqual(prevented, Array(18).fill(true));
    assert.equal(values.length, 17);
    const lift = 0.4;
    let expected = 0.7;
    for (const [index, value] of values.slice(0, 11).entries()) {
      expected -= 0.06 * (index < 5 ? 1 : 0.89 ** (index - 4));
      assert.ok(Math.abs(value - expected) < 1e-6, JSON.stringify({ index, value, expected }));
    }
    assert.ok(values.slice(11, -1).every((value) => Math.abs(value - lift) < 1e-6), JSON.stringify({ ...result, lift }));
    assert.ok(Math.abs(values.at(-1) - (lift + 0.06)) < 1e-6);
  });
});

test("an upwards volume near the top edge opens sideways", async () => {
  await withPlayer({}, {
    settings: {
      ...defaults,
      "ui.controls.volume_side": "layout",
    },
  }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await update(page, { layout: upwards });
    await mute.evaluate((node) => {
      const frame = node.getRootNode().querySelector("[part=root]").getBoundingClientRect();
      const button = node.getBoundingClientRect();
      node.style.translate = (frame.left - button.left + 12) + "px " + (frame.top - button.top + 12) + "px";
    });
    await mute.focus();
    const slider = page.getByRole("slider", { name: "Volume" });
    const volume = await slider.boundingBox();
    const button = await mute.boundingBox();
    assert.equal(await slider.getAttribute("aria-orientation"), "horizontal");
    assert.ok(volume.width > 48 && button.y < 48);
  });
});

for (const [name, style] of [["without room above", { translate: true }], ["in a small player", { width: 479 }]]) {
  test(`an upwards volume opens sideways ${name}`, async () => {
    await withPlayer({ reducedMotion: "reduce" }, { settings: defaults }, async (page) => {
      const mute = page.getByRole("button", { name: "Mute" });
      await update(page, { layout: upwards });
      await page.locator("lux-player").evaluate((node, { width }) => {
        if (width !== undefined) node.style.width = `${width}px`;
        else node.style.height = "150px";
      }, style);
      await mute.focus();
      await page.keyboard.press("Shift+Tab");
      await page.keyboard.press("Tab");
      await expanded(mute, true);
      assert.equal(await page.getByRole("slider", { name: "Volume" }).getAttribute("aria-orientation"), "horizontal");
    });
  });
}

test("volume stays in the control band during an ad break", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    const volume = page.getByRole("slider", { name: "Volume" });
    const controls = page.locator("lux-player [part=controls]");
    await mute.hover();
    await expanded(mute, true);
    await fixture(page, ({ ui }) => {
      const { ad } = ui.section("modes");
      ui.update({ modes: { ad: { ...ad, active: true, phase: "playing" } } });
    });
    assert.equal(await mute.getAttribute("aria-expanded"), null);
    assert.equal(await volume.getAttribute("aria-orientation"), null);
    const bar = await controls.boundingBox();
    const slider = await volume.boundingBox();
    assert.ok(slider.y >= bar.y && slider.y + slider.height <= bar.y + bar.height);
    await volume.click();
    assert.ok((await intents(page)).some(([kind]) => kind === "SET_VOLUME"));
  });
});

test("controls come from the controls section and follow its state", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const names = () => page.evaluate(() => [...globalThis.fixture.element.shadowRoot.querySelectorAll(".leading [data-control], .trailing [data-control]")]
      .filter((node) => !node.closest("[hidden]")).map((node) => node.getAttribute("data-control")));
    assert.deepEqual(await names(), ["play_pause", "mute", "volume", "settings", "pip", "fullscreen"]);
    assert.equal(await page.locator("lux-player [part~=settings-button]").getAttribute("aria-haspopup"), "menu");
    assert.equal(await page.locator("lux-player [part~=settings-button]").getAttribute("aria-expanded"), "false");
    assert.equal(await page.getByRole("button", { name: "Mute" }).getAttribute("aria-pressed"), "false");
    await update(page, { controlsOverrides: { playing: true, muted: true, volume: 0 } });
    await page.getByRole("button", { name: "Pause" }).waitFor();
    assert.equal(await page.getByRole("button", { name: "Mute" }).getAttribute("aria-pressed"), "true");
    assert.equal(await page.getByRole("slider", { name: "Volume" }).getAttribute("aria-valuetext"), "0%");
    assert.equal(await page.getByRole("slider", { name: "Volume" }).inputValue(), "0");
    await page.getByRole("button", { name: "Full screen" }).click();
    await page.getByRole("button", { name: "Mute" }).click();
    await page.locator("lux-player [part~=settings-button]").click();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 6 }], ["ACTIVATE", { argument: 3 }], ["ACTIVATE", { argument: 5 }]]);
    await page.getByRole("slider", { name: "Volume" }).evaluate((node) => {
      node.value = "0.4";
      node.dispatchEvent(new Event("input", { bubbles: true }));
    });
    assert.deepEqual((await intents(page)).at(-1), ["SET_VOLUME", { value: 0.4 }]);
  });
});

test("a custom control is shown with its label and activates through ACTIVATE_CUSTOM", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate(async () => {
      const { controlsSection } = await import("/fake-ui.mjs");
      const section = controlsSection();
      section.items.push({
        control_id: 64, name: "share", kind: "custom", role: "button", slot: "trailing", visible: true, enabled: true,
        focusable: true, pressed: null, expanded: null, label_key: "control.share", icon_token: "icon.custom",
      });
      globalThis.fixture.ui.update({ controls: section });
    });
    const share = page.locator("lux-player [data-control=share]");
    assert.equal(await share.getAttribute("aria-label"), "control.share");
    assert.equal(await share.textContent(), "control.share");
    assert.equal(await share.isVisible(), true);
    await share.click();
    assert.deepEqual(await intents(page), [["ACTIVATE_CUSTOM", { argument: 64 }]]);
  });
});

test("the element registers a video effect and says why it refuses one", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    assert.deepEqual(await fixture(page, ({ element }) => {
      const fragment = "#version 300 es\nprecision highp float;\nout vec4 colour;\nvoid main() { colour = vec4(1.0); }";
      const effect = { name: "cat.lux.effect.glow", fragment, parameters: [{ name: "strength", value: 0.5 }] };
      return [
        element.registerVideoEffect(effect),
        element.registerVideoEffect({ ...effect, blur: true }),
        element.registerVideoEffect({ ...effect, name: "glow" }),
        element.registerVideoEffect({ ...effect, parameters: [{ name: "strength" }, { name: "strength" }] }),
        element.registerVideoEffect({ ...effect, passes: 2 }),
        element.registerVideoEffect({ ...effect, fragment: "" }),
        element.registerVideoEffect(null),
      ];
    }), ["registered", "registered", "invalid_name", "invalid_parameters", "unsupported_passes", "missing_shader",
      "invalid_name"]);
  });
});

test("a control registered on the element reaches every UI and draws its slotted content", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    assert.equal(await fixture(page, ({ element }) => element.registerControl({ name: "share", labelKey: "control.share", slot: "trailing" })), 64);
    await fixture(page, ({ element }) => { element.updateControl("share", { pressed: true }); element.updateControl("share", { enabled: false }); });
    assert.equal(await fixture(page, ({ element }) => {
      try { element.registerControl({ name: "share" }); return "registered"; } catch (error) { return error.name; }
    }), "TypeError");
    assert.equal(await fixture(page, ({ element }) => {
      try { element.updateControl("missing", { visible: false }); return "updated"; } catch (error) { return error.name; }
    }), "TypeError");
    assert.deepEqual(await fixture(page, ({ ui }) => ui.calls.filter((call) => call[0] === "register" || call[0] === "update")), [
      ["register", "share"], ["update", "share", { pressed: true }], ["update", "share", { enabled: false }],
    ]);
    await page.evaluate(async () => {
      const { controlsSection } = await import("/fake-ui.mjs");
      const drawn = document.createElement("span");
      drawn.slot = "control-share";
      drawn.textContent = "Share it";
      globalThis.fixture.element.append(drawn);
      const section = controlsSection();
      section.items.push({
        control_id: 64, name: "share", kind: "custom", role: "button", slot: "trailing", visible: true, enabled: true,
        focusable: true, pressed: true, expanded: null, label_key: "control.share", icon_token: "icon.custom",
      });
      globalThis.fixture.ui.update({ controls: section });
    });
    const share = page.locator("lux-player [data-control=share]");
    assert.equal(await share.getAttribute("aria-label"), "control.share");
    assert.equal(await share.getAttribute("aria-pressed"), "true");
    assert.deepEqual(await fixture(page, ({ element }) => element.shadowRoot.querySelector("[data-control=share] slot").assignedNodes().map((node) => node.textContent)), ["Share it"]);
    assert.equal(await page.getByText("Share it").isVisible(), true);
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector("[data-control=share] .label").hidden), true);
    await share.click();
    assert.deepEqual(await intents(page), [["ACTIVATE_CUSTOM", { argument: 64 }]]);
    await fixture(page, ({ element, player }) => { element.detachPlayer(); element.player = player; });
    assert.deepEqual(await fixture(page, () => globalThis.fixture.ui.calls.filter((call) => call[0] === "register" || call[0] === "update")), [
      ["register", "share"], ["update", "share", { pressed: true, enabled: false }],
    ]);
  });
});

test("either split clock label cycles and a clock without a cycle is inert", async () => {
  const pageErrors = [];
  await withPlayer({}, { pageErrors, settings: defaults, state: playing, sections: { position: 20_000_000 } }, async (page) => {
    await fixture(page, async ({ ui }) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.layout = { active: true, ad_band: [], regions: [{ region: "bottom", rows: [[
        { item: "time_primary" }, { item: "progress" }, { item: "time_secondary" },
      ]] }] };
      ui.sections.progress = { time_mode: "split_total", time_toggle: true };
      ui.pendingChanged |= (1 << LuxUiViewSection.LAYOUT) | (1 << LuxUiViewSection.PROGRESS);
      ui.emitFrame();
    });
    assert.deepEqual(pageErrors, []);
    const primary = page.locator('lux-player [part="time"]');
    const secondary = page.locator("lux-player [part~=time-secondary]");
    assert.equal(await primary.textContent(), "0:20");
    assert.equal(await secondary.textContent(), "1:40");
    await clearCalls(page);
    await primary.click();
    await secondary.press("Enter");
    assert.deepEqual(await intents(page), [["CYCLE_TIME_MODE", {}], ["CYCLE_TIME_MODE", {}]]);
    await fixture(page, async ({ ui }) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.progress = { time_mode: "split_remaining", time_toggle: false };
      ui.pendingChanged |= 1 << LuxUiViewSection.PROGRESS;
      ui.emitFrame();
    });
    assert.equal(await secondary.getAttribute("role"), null);
    await clearCalls(page);
    await secondary.click();
    assert.deepEqual(await intents(page), []);
  });
});

test("the seek bar draws the sections and sends clicks and drags as intents", async () => {
  const sections = { position: 20_000_000, fraction: 0.2, elapsed: 20, total: 100, buffered: [[0, 50_000_000]] };
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing, sections }, async (page) => {
    await fixture(page, ({ element }) => { element.cueMarkers = [10, 30, 500]; });
    const seek = page.getByRole("slider", { name: "Seek" });
    assert.equal(await seek.evaluate((node) => node.max), "1");
    assert.equal(await seek.evaluate((node) => Number(node.value).toFixed(2)), "0.20");
    assert.equal(await seek.getAttribute("aria-valuetext"), "20 seconds of 100 seconds");
    assert.equal(await page.locator("lux-player [part=seekbar-buffered]").count(), 1);
    assert.equal(await page.locator("lux-player [part=seekbar-marker]").count(), 2);
    assert.equal(await page.locator("lux-player [part=seekbar-played]").evaluate((node) => node.style.width), "20%");
    assert.equal(await text(page, "[part=time]"), "0:20 / 1:40");

    const box = await page.locator("lux-player [part=seekbar]").boundingBox();
    const at = (fraction) => box.x + box.width * fraction;
    const y = box.y + box.height / 2;
    await page.mouse.click(at(0.64), y);
    let sent = await intents(page);
    assert.equal(sent.length, 1);
    assert.equal(sent[0][0], "SEEK_TO_FRACTION");
    assert.ok(Math.abs(sent[0][1].value - 0.64) < 0.02, JSON.stringify(sent));

    await clearCalls(page);
    await page.mouse.move(at(0.25), y);
    await page.mouse.down();
    await page.mouse.move(at(0.4), y);
    await page.mouse.move(at(0.5), y);
    await page.mouse.up();
    sent = await intents(page);
    assert.deepEqual(sent.map(([kind]) => kind), ["SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_MOVE", "SCRUB_END"]);
    assert.ok(Math.abs(sent[0][1].value - 0.25) < 0.02);
    assert.ok(Math.abs(sent[2][1].value - 0.5) < 0.02);

    await update(page, { seek_bar: { scrub: { fraction: 0.5, position_us: 50_000_000 } } });
    assert.equal(await page.locator("lux-player [part=seekbar-played]").evaluate((node) => node.style.width), "50%");
    assert.equal(await text(page, "[part=time]"), "0:50 / 1:40");
  });
});

test("a seek drag ends and keeps its value when the pointer is cancelled or loses capture", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const seekbar = page.locator("lux-player [part=seekbar]");
    const box = await seekbar.boundingBox();
    const y = box.y + box.height / 2;
    await seekbar.evaluate((node) => {
      node.addEventListener("pointerdown", ({ pointerId }) => {
        node.dataset.testPointerId = String(pointerId);
      }, { once: true });
    });
    await page.mouse.move(box.x + 10, y);
    await page.mouse.down();
    await page.mouse.move(box.x + 60, y);
    const pointerId = Number(await seekbar.getAttribute("data-test-pointer-id"));
    assert.ok(pointerId > 0);
    await seekbar.dispatchEvent("pointercancel", { pointerId: pointerId + 1 });
    assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SCRUB_BEGIN", "SCRUB_MOVE"]);
    await seekbar.dispatchEvent("pointercancel", { pointerId });
    assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_END"]);
    await page.mouse.up();

    await clearCalls(page);
    await page.mouse.down();
    await page.mouse.move(box.x + 100, y);
    await seekbar.evaluate((node, id) => node.releasePointerCapture(id), pointerId);
    await page.mouse.move(box.x + 120, y);
    await page.mouse.up();
    assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_END"]);
  });
});

test("a seek drag ends by every way its release can go missing", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const seekbar = page.locator("lux-player [part=seekbar]");
    const box = await seekbar.boundingBox();
    const y = box.y + box.height / 2;
    const kinds = async () => (await intents(page)).map(([kind]) => kind);
    const endings = {
      "a move without the button": () => page.evaluate((point) => window.dispatchEvent(
        new PointerEvent("pointermove", { pointerType: "mouse", pointerId: 1, buttons: 0, clientX: point, bubbles: true })), box.x + 200),
      "a lost window": () => page.evaluate(() => window.dispatchEvent(new FocusEvent("blur"))),
      "a hidden page": () => page.evaluate(() => window.dispatchEvent(new Event("pagehide"))),
      "a menu": () => page.evaluate(() => window.dispatchEvent(new MouseEvent("contextmenu"))),
    };
    for (const [name, end] of Object.entries(endings)) {
      await clearCalls(page);
      await page.mouse.move(box.x + 10, y);
      await page.mouse.down();
      await page.mouse.move(box.x + 60, y);
      await page.evaluate(() => document.activeElement?.blur());
      assert.deepEqual(await kinds(), ["SCRUB_BEGIN", "SCRUB_MOVE"], name);
      await end();
      assert.deepEqual(await kinds(), ["SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_END"], name);
      await page.mouse.move(box.x + 140, y);
      await page.mouse.up();
      assert.deepEqual(await kinds(), ["SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_END"], name);
    }
    await clearCalls(page);
    await page.mouse.move(box.x + box.width / 4, y);
    await page.mouse.down();
    await page.evaluate(() => window.dispatchEvent(new FocusEvent("blur")));
    await page.mouse.up();
    const [[kind, options]] = await intents(page);
    assert.equal(kind, "SEEK_TO_FRACTION");
    assert.ok(Math.abs(options.value - .25) < .01, `${options.value}`);
  });
});

test("a held finger that a touch screen reports as a mouse keeps its drag through the menu request", async () => {
  await withTouchedSeekBar(async (page) => {
    await fixture(page, ({ element }) => {
      const seekbar = element.shadowRoot.querySelector("[part=seekbar]");
      const rect = seekbar.getBoundingClientRect();
      seekbar.dispatchEvent(new PointerEvent("pointerdown", {
        bubbles: true, composed: true, pointerId: 11, pointerType: "mouse", isPrimary: true, button: 0, buttons: 1,
        clientX: rect.left + rect.width * 0.25, clientY: rect.top + rect.height / 2,
      }));
      window.dispatchEvent(new MouseEvent("contextmenu"));
    });
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25"]);
    await page.evaluate(() => window.dispatchEvent(new FocusEvent("blur")));
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_END"]);
  });
});

test("the seek line shows where you point and glides to where you press", async () => {
  const progress = { rest_height_px: 4, awake_height_px: 8, wake: "hover", rest: "line", knob: "always" };
  await withPlayer({}, {
    settings: defaults,
    state: { ...playing, playbackRate: 0, paused: true },
  }, async (page) => {
    await fixture(page, async ({ ui }, section) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.progress = section;
      ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiViewSection.PROGRESS } }));
    }, progress);
    await update(page, { seek_bar: { playhead: { position_us: 20_000_000, anchor_us: 0, rate: 0 } } });
    const seekbar = page.locator("lux-player [part=seekbar]");
    const box = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const y = box.y + box.height / 2;
    const drawn = () => seekbar.evaluate((node) => {
      const width = node.querySelector(".track").getBoundingClientRect().width;
      const share = (selector) => node.querySelector(selector).getBoundingClientRect().width / width;
      const hover = getComputedStyle(node.querySelector(".seek-hover"));
      return {
        played: share(".played"), soft: share(".seek-hover"), opacity: hover.opacity,
        knob: Number.parseFloat(node.style.getPropertyValue("--seek-position")) / 100,
        colour: hover.backgroundColor,
        line: getComputedStyle(node.querySelector(".played")).backgroundColor,
      };
    });
    const near = (actual, expected, label) => assert.ok(Math.abs(actual - expected) < .012, `${label}: ${actual} is not ${expected}`);
    await page.clock.install();
    await page.clock.pauseAt(Date.now() + 10_000);
    await page.mouse.move(box.x + box.width * .7, y);
    await page.clock.runFor(500);
    let line = await drawn();
    assert.equal(line.opacity, "0.5");
    assert.equal(line.colour, line.line);
    near(line.soft, .7, "soft ahead");
    near(line.played, .2, "solid stays at the dot");
    near(line.knob, .2, "the dot stays");
    await page.mouse.move(box.x + box.width * .05, y);
    await page.clock.runFor(20);
    line = await drawn();
    near(line.soft, .2, "soft reaches the dot");
    near(line.played, .05, "solid to the pointer");
    near(line.knob, .2, "the dot still stays");
    await page.mouse.down();
    await page.clock.runFor(60);
    line = await drawn();
    assert.ok(line.knob < .19 && line.knob > .06, `gliding: ${line.knob}`);
    await page.clock.runFor(300);
    near((await drawn()).knob, .05, "landed under the pointer");
    await page.mouse.up();
    near((await drawn()).knob, .05, "no step back on release");
    await page.clock.runFor(60);
    near((await drawn()).knob, .05, "nor before the new position arrives");
    await update(page, { seek_bar: { playhead: { position_us: 5_000_000, anchor_us: 0, rate: 0 } } });
    await page.clock.runFor(300);
    near((await drawn()).knob, .05, "stays where the engine put it");
    await page.mouse.move(box.x + box.width / 2, box.y - 200);
    await page.clock.runFor(500);
    assert.equal((await drawn()).opacity, "0");
  });
});

test("disconnecting the player cancels an active seek drag", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const box = await page.locator("lux-player [part=seekbar]").boundingBox();
    const y = box.y + box.height / 2;
    await page.mouse.move(box.x + 10, y);
    await page.mouse.down();
    await page.mouse.move(box.x + 60, y);
    await fixture(page, ({ element }) => { element.remove(); });
    await page.mouse.up();
    await fixture(page, ({ element }) => { document.body.append(element); });
    await page.mouse.move(box.x + 10, y);
    await page.mouse.down();
    await page.mouse.move(box.x + 60, y);
    await page.mouse.up();
    assert.deepEqual((await intents(page)).map(([kind]) => kind), [
      "SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_CANCEL",
      "SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_END",
    ]);
  });
});

const scrollSeekBar = (page, steps, at = 0.25) => fixture(page, ({ element }, { steps: list, at: start }) => {
  const shadow = element.shadowRoot;
  const rect = shadow.querySelector("[part=seekbar-track]").getBoundingClientRect();
  const now = performance.now();
  return list.map(({ x = 0, pixels = 0, y = 0, mode = 0, at = start, offsetX = 0, offsetY, momentum, inverted, time }) => {
    const clientX = rect.left + rect.width * at + offsetX;
    const clientY = offsetY === undefined ? rect.top + rect.height / 2 : rect.top + offsetY;
    const event = new WheelEvent("wheel", {
      bubbles: true, cancelable: true, composed: true, deltaX: x * rect.width + pixels, deltaY: y, deltaMode: mode, clientX, clientY,
    });
    Object.defineProperty(event, "momentum", { value: momentum === "unsupported" ? undefined : momentum === true });
    if (inverted !== undefined) {
      Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: inverted });
    }
    if (time !== undefined) {
      Object.defineProperty(event, "timeStamp", { value: now + time });
    }
    shadow.elementFromPoint(clientX, clientY)?.dispatchEvent(event);
    return event.defaultPrevented;
  });
}, { steps, at });
const restCursorOnSeekBar = async (page, at) => {
  const box = await page.locator("lux-player [part=seekbar]").boundingBox();
  await page.mouse.move(box.x + box.width * at, box.y + box.height / 2);
  await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
};
const restCursorAwayFromSeekBar = async (page) => {
  await page.mouse.move(1, 1);
  await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
};
const scrubbed = async (page) => (await intents(page)).map(([kind, options]) => kind === "SCRUB_BEGIN" || kind === "SCRUB_MOVE"
  ? `${kind} ${options.value.toFixed(2)}` : kind);
const scrubPosition = async (page) => (await intents(page)).findLast(([kind]) => kind === "SCRUB_BEGIN" || kind === "SCRUB_MOVE")?.[1].value;
const seekTrackWidth = async (page) => (await page.locator("lux-player [part=seekbar-track]").boundingBox()).width;
const scrubEnded = (page) => page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[1] === "SCRUB_END"));
const withSeekBar = (body, config = {}) => withPlayer({}, {
  settings: defaults, state: playing, sections: { position: 20_000_000, fraction: 0.2, elapsed: 20, total: 100 }, ...config,
}, body);
const withTouchedSeekBar = (body, config) => withSeekBar(async (page) => {
  await restCursorAwayFromSeekBar(page);
  await clearCalls(page);
  await body(page);
}, config);

test("an absolute finger press reported as mouse scrubs on contact and stays touch through its click", async () => {
  await withTouchedSeekBar(async (page) => {
    await page.emulateMedia({ reducedMotion: "reduce" });
    const types = await fixture(page, ({ element }) => {
      const root = element.shadowRoot.querySelector(".root");
      const seekbar = root.querySelector("[part=seekbar]");
      const rect = seekbar.getBoundingClientRect();
      const fire = (type, at, offsetY = 0) => seekbar.dispatchEvent(new PointerEvent(type, {
        bubbles: true, composed: true, pointerId: 11, pointerType: "mouse", isPrimary: true,
        clientX: rect.left + rect.width * at, clientY: rect.top + rect.height / 2 + offsetY,
        button: 0, buttons: type === "pointerdown" || type === "pointermove" ? 1 : 0, detail: 1,
      }));
      fire("pointerdown", 0.25);
      const onContact = {
        touch: root.hasAttribute("data-touch-input"),
        scrubbing: seekbar.hasAttribute("data-finger-scrub"),
        contact: seekbar.hasAttribute("data-touch-contact"),
        played: seekbar.querySelector("[part=seekbar-played]").style.width,
      };
      fire("pointermove", 0.25, -60);
      fire("pointermove", 0.55, -60);
      fire("pointerup", 0.55, -60);
      fire("click", 0.55, -60);
      return {
        onContact, touch: root.hasAttribute("data-touch-input"),
        scrubbing: seekbar.hasAttribute("data-finger-scrub"),
        contact: seekbar.hasAttribute("data-touch-contact"),
      };
    });
    assert.deepEqual(types, {
      onContact: { touch: true, scrubbing: true, contact: true, played: "25%" },
      touch: true, scrubbing: false, contact: false,
    });
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.25", "SCRUB_MOVE 0.55", "SCRUB_END"]);
  });
});

test("a mouse click immediately after moving to the seek bar still seeks on release", async () => {
  await withTouchedSeekBar(async (page) => {
    const box = await page.locator("lux-player [part=seekbar]").boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.down();
    assert.deepEqual(await scrubbed(page), []);
    await page.mouse.up();
    assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SEEK_TO_FRACTION"]);
  });
});

for (const mode of ["both", "seek", "volume", "none"]) {
  test(`a finger scroll seeks from the point touched with scroll mode ${mode}`, async () => {
    await withTouchedSeekBar(async (page) => {
      const prevented = await scrollSeekBar(page, [
        { x: -0.1 }, { x: -0.1 }, { x: -0.1 },
        { x: -0.2, momentum: true }, { x: -0.1, momentum: true },
      ]);
      assert.deepEqual(prevented, [true, true, true, true, true]);
      assert.deepEqual(await scrubbed(page), [
        "SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_MOVE 0.45", "SCRUB_MOVE 0.55", "SCRUB_END",
      ]);

      await clearCalls(page);
      await scrollSeekBar(page, [{ x: 0.1 }, { x: 0.05, momentum: true }], 0.8);
      assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.80", "SCRUB_MOVE 0.70", "SCRUB_END"]);
    }, { settings: { ...defaults, "ui.scroll_on_line": mode } });
  });
}

for (const regular of [true, false]) {
  test(`without momentum a finger flick settles at lift after ${regular ? "regular" : "uneven"} decay`, async () => {
    await withTouchedSeekBar(async (page) => {
      const finger = [20, -10, 18, -8, 8];
      const glide = Array.from({ length: 29 }, (_, index) => {
        const count = index + 1;
        const decay = regular ? 0.89 ** count : 0.65 ** Math.floor(count / 2) * 0.94 ** Math.ceil(count / 2);
        return 8 * decay;
      });
      const lift = 0.25 + finger.reduce((sum, step) => sum + step, 0) / await seekTrackWidth(page);
      const steps = [...finger, ...glide].map((step, index) => ({
        pixels: -step, momentum: "unsupported", time: index * 16,
      }));
      assert.ok((await scrollSeekBar(page, steps)).every(Boolean));
      const moving = await scrubPosition(page);
      if (regular) {
        assert.ok(Math.abs(moving - lift) < 0.02, `live position ${moving}, lift ${lift}`);
      } else {
        assert.ok(moving - lift > 0.02, `live position ${moving}, lift ${lift}`);
      }
      await scrubEnded(page);
      const resting = await scrubPosition(page);
      assert.ok(Math.abs(resting - lift) < 0.02, `resting position ${resting}, lift ${lift}`);
      assert.equal((await scrubbed(page)).filter((call) => call === "SCRUB_END").length, 1);
    });
  });
}

test("without momentum a braking finger keeps every step and can pause and continue", async () => {
  await withTouchedSeekBar(async (page) => {
    const steps = [0.05, 0.045, 0.04, 0.035, 0.03, 0.025, 0.02, 0.015, 0.01]
      .map((step, index) => ({ x: -step, momentum: "unsupported", time: index * 16 }));
    await scrollSeekBar(page, steps);
    await scrubEnded(page);
    const moves = (await intents(page)).filter(([kind]) => kind === "SCRUB_MOVE");
    let expected = 0.25;
    for (const [index, step] of steps.entries()) {
      expected -= step.x;
      assert.ok(Math.abs(moves[index][1].value - expected) < 0.001, `step ${index} at ${moves[index][1].value}`);
    }

    await clearCalls(page);
    await scrollSeekBar(page, [{ x: -0.06, offsetX: 1, momentum: "unsupported" }]);
    await scrubEnded(page);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.52", "SCRUB_MOVE 0.58", "SCRUB_END"]);
  });
});

test("without momentum renewed finger movement takes control after a steady decay", async () => {
  await withTouchedSeekBar(async (page) => {
    const steps = [12, ...Array.from({ length: 8 }, (_, index) => 12 * 0.89 ** (index + 1)), 20];
    await scrollSeekBar(page, steps.map((step, index) => ({
      pixels: -step, momentum: "unsupported", time: index * 16,
    })));
    const width = await seekTrackWidth(page);
    const intentsSent = await intents(page);
    const moves = intentsSent.filter(([kind]) => kind === "SCRUB_MOVE");
    assert.ok(moves.some(([, move], index) => index > 0 && move.value < moves[index - 1][1].value));
    assert.ok(Math.abs(await scrubPosition(page) - (0.25 + 32 / width)) < 0.001);
  });
});

test("without momentum a finger can reverse repeatedly or reverse out of a glide", async () => {
  await withTouchedSeekBar(async (page) => {
    const reversals = Array.from({ length: 10 }, (_, index) => 20 * (-0.9) ** index);
    const steps = [...reversals, 12, ...Array.from({ length: 8 }, (_, index) => 12 * 0.89 ** (index + 1)), -4, -4];
    await scrollSeekBar(page, steps.map((step, index) => ({
      pixels: -step, momentum: "unsupported", time: index * 16,
    })));
    const width = await seekTrackWidth(page);
    const moves = (await intents(page)).filter(([kind]) => kind === "SCRUB_MOVE");
    let position = 0.25;
    for (const [index, step] of reversals.entries()) {
      position += step / width;
      assert.ok(Math.abs(moves[index][1].value - position) < 0.001);
    }
    assert.ok(Math.abs(await scrubPosition(page) - (position + 4 / width)) < 0.001);
  });
});

test("a finger that rests for a while carries on from where it was", async () => {
  await withSeekBar(async (page) => {
    await page.clock.install();
    await restCursorAwayFromSeekBar(page);
    await page.clock.pauseAt(Date.now() + 10_000);
    await scrollSeekBar(page, [{ x: -0.2 }]);
    await page.clock.runFor(419);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.45"]);
    await page.clock.runFor(17);
    assert.equal((await scrubbed(page)).at(-1), "SCRUB_END");
    await page.clock.runFor(1000);
    await clearCalls(page);
    await scrollSeekBar(page, [{ x: -0.1 }]);
    await page.clock.runFor(1500);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.45", "SCRUB_MOVE 0.55", "SCRUB_END"]);
    await clearCalls(page);
    await scrollSeekBar(page, [{ x: -0.1 }, { x: 0, momentum: true }]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END"]);
  });
});

test("a trackpad scroll cannot resume a finger scrub with scroll seeking off", async () => {
  await withTouchedSeekBar(async (page) => {
    await scrollSeekBar(page, [{ x: -0.2 }]);
    await scrubEnded(page);
    await restCursorOnSeekBar(page, 0.25);
    await clearCalls(page);

    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }]), [false]);
    assert.deepEqual(await scrubbed(page), []);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
});

test("a trackpad scroll starts at the playhead when it follows a finger", async () => {
  await withTouchedSeekBar(async (page) => {
    assert.deepEqual(await scrollSeekBar(page, [{}, { momentum: true }]), [true, true]);
    await fixture(page, ({ element }) => {
      const line = element.shadowRoot.querySelector("[part=seekbar-track]").getBoundingClientRect();
      const move = new PointerEvent("pointermove", {
        bubbles: true, pointerType: "mouse",
        clientX: line.left + line.width * 0.6, clientY: line.top + line.height / 2,
      });
      Object.defineProperty(move, "movementX", { value: 20 });
      document.body.dispatchEvent(move);
    });
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1, inverted: true }], 0.6), [true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35"]);
  });
});

test("a vertical page scroll across the seek bar neither seeks nor stops the page", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.25);
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [{ y: 2 }, { y: 30 }, { x: -0.2, y: 1 }]), [false, false, false]);
    assert.deepEqual(await scrubbed(page), []);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
  await withSeekBar(async (page) => {
    assert.deepEqual(await scrollSeekBar(page, [{ y: 2 }, { y: 40 }, { x: -0.2 }]), [false, false, false]);
    assert.deepEqual(await scrubbed(page), []);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
});

for (const start of [{}, { y: 10 }, { x: -0.016, y: 20 }]) {
  const description = start.x ? "a diagonal start" : start.y ? "a vertical start" : "stationary contact";
  test(`a finger owns the seek drag from ${description} through a turn outside the grab area`, async () => {
    await withSeekBar(async (page) => {
      await page.clock.install();
      await restCursorAwayFromSeekBar(page);
      await page.clock.pauseAt(Date.now() + 10_000);
      const seekbar = page.locator("lux-player [part=seekbar]");
      const track = page.locator("lux-player [part=seekbar-track]");
      const played = page.locator("lux-player [part=seekbar-played]");
      const tooltip = page.locator("lux-player .scrub-time");
      const restingHeight = (await track.boundingBox()).height;
      assert.deepEqual(await scrollSeekBar(page, [start]), [true]);
      await page.clock.runFor(200);
      assert.equal((await scrubbed(page))[0], "SCRUB_BEGIN 0.25");
      const expected = 0.25 - (start.x ?? 0);
      assert.ok(Math.abs(await scrubPosition(page) - expected) < 0.001);
      assert.ok(Math.abs(await played.evaluate((node) => parseFloat(node.style.width)) - 100 * expected) < 0.1);
      assert.equal(await tooltip.textContent(), start.x ? "0:27" : "0:25");
      assert.equal(await tooltip.isVisible(), true);
      assert.ok(await seekbar.getAttribute("data-finger-scrub") !== null);
      assert.ok((await track.boundingBox()).height > restingHeight);
      assert.deepEqual(await scrollSeekBar(page, [
        { x: -0.15 }, { y: 50, offsetY: -45 }, { x: -0.15, y: 40, offsetY: -60 },
        { x: -0.3, momentum: true, offsetY: -60 }, { y: 30, momentum: true, offsetY: -60 },
      ]), [true, true, true, true, true]);
      const calls = await scrubbed(page);
      assert.equal(calls.at(-2), start.x ? "SCRUB_MOVE 0.57" : "SCRUB_MOVE 0.55");
      assert.equal(calls.at(-1), "SCRUB_END");
      assert.equal(calls.filter((call) => call.startsWith("SCRUB_BEGIN")).length, 1);
      assert.equal(await seekbar.getAttribute("data-finger-scrub"), null);
      await tooltip.waitFor({ state: "hidden", timeout: 1000 });
      assert.equal((await track.boundingBox()).height, restingHeight);
    });
  });
}

test("a finger can start within the seek track margins on all four sides", async () => {
  await withTouchedSeekBar(async (page) => {
    const track = page.locator("lux-player [part=seekbar-track]");
    await track.evaluate((node) => { node.closest("[part=seekbar]").style.marginInline = "24px"; });
    const height = (await track.boundingBox()).height;
    const cases = [
      [{ offsetY: -29 }, { offsetY: -31 }, 0.25],
      [{ offsetY: height + 17 }, { offsetY: height + 19 }, 0.25],
      [{ at: 0, offsetX: -11 }, { at: 0, offsetX: -13 }, 0],
      [{ at: 1, offsetX: 11 }, { at: 1, offsetX: 13 }, 1],
    ];
    for (const [inside, outside, position] of cases) {
      await clearCalls(page);
      assert.deepEqual(await scrollSeekBar(page, [{ ...outside, y: 5 }]), [false]);
      assert.deepEqual(await scrubbed(page), []);
      assert.deepEqual(await scrollSeekBar(page, [{ ...inside, y: 5 }, { ...inside, momentum: true }]), [true, true]);
      assert.equal((await scrubbed(page))[0], `SCRUB_BEGIN ${position.toFixed(2)}`);
      assert.equal((await scrubbed(page)).at(-1), "SCRUB_END");
    }
  });
});

const seekGrabPoint = (track, at, side, distance) => ({
  x: track.x + track.width * at + (side === "start" ? -distance : side === "end" ? distance : 0),
  y: side === "above" ? track.y - distance : side === "below" ? track.y + track.height + distance : track.y + track.height / 2,
});

const withTouchScreen = (body) => withPlayer({ hasTouch: true }, {
  settings: defaults, state: playing, sections: { position: 20_000_000, fraction: 0.2, elapsed: 20, total: 100 },
}, async (page) => {
  const track = page.locator("lux-player [part=seekbar-track]");
  await track.evaluate((node) => { node.closest("[part=seekbar]").style.marginInline = "24px"; });
  await clearCalls(page);
  await body(page, await track.boundingBox());
});

test("a real touch can start within the seek track margins on all four sides", async () => {
  await withTouchScreen(async (page, track) => {
    const cases = [
      [0.25, "above", 29, 31, "0.25"],
      [0.25, "below", 17, 19, "0.25"],
      [0, "start", 11, 13, "0.00"],
      [1, "end", 11, 13, "1.00"],
    ];
    for (const [at, side, inside, outside, position] of cases) {
      await clearCalls(page);
      const missed = seekGrabPoint(track, at, side, outside);
      await page.touchscreen.tap(missed.x, missed.y);
      assert.ok(!(await scrubbed(page)).some((entry) => entry.startsWith("SCRUB") || entry.startsWith("SEEK")), `${side} ${outside}`);
      await clearCalls(page);
      const taken = seekGrabPoint(track, at, side, inside);
      await page.touchscreen.tap(taken.x, taken.y);
      assert.deepEqual(await scrubbed(page), [`SCRUB_BEGIN ${position}`, "SCRUB_END"], `${side} ${inside}`);
    }
  });
});

test("a real finger that lands above the bar keeps the drag and the page", { skip: browserName !== "chromium" }, async () => {
  await withTouchScreen(async (page, track) => {
    await page.evaluate(() => {
      document.body.style.minHeight = "4000px";
      scrollTo(0, 200);
    });
    const box = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const start = seekGrabPoint(box, 0.25, "above", 26);
    const session = await page.context().newCDPSession(page);
    try {
      const touch = (type, points) => session.send("Input.dispatchTouchEvent", { type, touchPoints: points });
      await touch("touchStart", [start]);
      for (const step of [1, 2, 3, 4]) {
        await touch("touchMove", [{ x: start.x, y: start.y - 30 * step }]);
      }
      await touch("touchMove", [{ x: start.x + track.width / 4, y: start.y - 120 }]);
      await touch("touchEnd", []);
      await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    } finally {
      await session.detach();
    }
    const sent = await scrubbed(page);
    assert.equal(sent[0], "SCRUB_BEGIN 0.25");
    assert.equal(sent.at(-2), "SCRUB_MOVE 0.50");
    assert.equal(sent.at(-1), "SCRUB_END");
    assert.equal(await page.evaluate(() => scrollY), 200);
  });
});

test("controls beside the seek bar and hidden controls keep their own touches", async () => {
  await withTouchScreen(async (page) => {
    const track = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const button = await fixture(page, ({ element }) => {
      const node = element.shadowRoot.querySelector('[data-control="play_pause"]');
      const bar = element.shadowRoot.querySelector("[part=seekbar-track]").getBoundingClientRect();
      const from = node.getBoundingClientRect();
      Object.assign(node.style, {
        position: "relative", zIndex: "9", left: `${bar.left + 40 - from.left}px`, top: `${bar.top - 28 - from.top}px`,
      });
      const to = node.getBoundingClientRect();
      return { x: to.left + to.width / 2, y: to.top + to.height / 2 };
    });
    assert.ok(button.y > track.y - 30 && button.y < track.y);
    await page.touchscreen.tap(button.x, button.y);
    assert.ok(!(await scrubbed(page)).some((entry) => entry.startsWith("SCRUB") || entry.startsWith("SEEK")));
    await update(page, { modes: { chrome_visible: false } });
    assert.equal(await page.locator("lux-player .root").getAttribute("data-controls"), "hidden");
    await clearCalls(page);
    await page.touchscreen.tap(track.x + track.width / 2, track.y - 24);
    assert.ok(!(await scrubbed(page)).some((entry) => entry.startsWith("SCRUB") || entry.startsWith("SEEK")));
  });
});

test("a finger press reported as mouse beside the bar seeks on contact and a parked cursor does not", { skip: browserName !== "chromium" }, async () => {
  await withTouchedSeekBar(async (page) => {
    const track = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const start = seekGrabPoint(track, 0.25, "above", 26);
    const session = await page.context().newCDPSession(page);
    const mouse = (type, point, buttons) => session.send("Input.dispatchMouseEvent", {
      type, x: point.x, y: point.y, button: "left", buttons, clickCount: 1,
    });
    const frame = () => page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    try {
      const end = { x: start.x + track.width / 4, y: start.y - 60 };
      await mouse("mousePressed", start, 1);
      await frame();
      assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25"]);
      await mouse("mouseMoved", end, 1);
      await mouse("mouseReleased", end, 0);
      await frame();
      assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.50", "SCRUB_END"]);
      await page.mouse.move(start.x, start.y);
      await frame();
      await clearCalls(page);
      await page.mouse.down();
      await page.mouse.up();
      assert.ok(!(await scrubbed(page)).some((call) => call.startsWith("SCRUB") || call.startsWith("SEEK_TO")));
    } finally {
      await session.detach();
    }
  });
});

test("a real finger beside the bar keeps the drag through turns, flicks, slow stops and pauses", { skip: browserName !== "chromium" }, async () => {
  const paths = {
    "diagonal start": [[0.05, -40], [0.1, -80], [0.25, -90]],
    "turn": [[0.2, 0], [0.4, 0], [0.1, 60], [0.25, 60]],
    "flick": [[0.5, -10], [0.25, -20]],
    "slow stop": [[0.15, 0], [0.22, 0], [0.245, 0], [0.249, 0], [0.25, 0]],
  };
  await withTouchScreen(async (page, track) => {
    const session = await page.context().newCDPSession(page);
    const touch = (type, points) => session.send("Input.dispatchTouchEvent", { type, touchPoints: points });
    const frame = () => page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    try {
      for (const [name, path] of Object.entries(paths)) {
        await clearCalls(page);
        const start = seekGrabPoint(track, 0.25, "below", 12);
        await touch("touchStart", [start]);
        await frame();
        assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25"], name);
        for (const [across, down] of path) {
          await touch("touchMove", [{ x: start.x + track.width * across, y: start.y + down }]);
          await frame();
        }
        await touch("touchEnd", []);
        await frame();
        const sent = await scrubbed(page);
        assert.equal(sent.at(-2), "SCRUB_MOVE 0.50", name);
        assert.equal(sent.at(-1), "SCRUB_END", name);
        assert.equal(sent.filter((call) => call.startsWith("SCRUB_BEGIN")).length, 1, name);
        assert.equal(sent.filter((call) => call === "SCRUB_END").length, 1, name);
      }
    } finally {
      await session.detach();
    }
  });
});

test("a touch beside the seek bar is left alone behind a menu, an ad, a card or a minimal player", async () => {
  await withTouchScreen(async (page, track) => {
    const point = seekGrabPoint(track, 0.25, "above", 24);
    const arrange = {
      "menu": (root) => { root.querySelector(".menu").hidden = false; },
      "ad": (root) => { root.querySelector(".root").setAttribute("data-ad", ""); },
      "minimal": (root) => { root.querySelector(".root").setAttribute("data-width-minimal", ""); },
      "card": (root) => {
        const card = root.ownerDocument.createElement("div");
        card.id = "card";
        card.style.cssText = "position:absolute;inset:0;z-index:99";
        root.querySelector(".root").append(card);
      },
    };
    const restore = {
      "menu": (root) => { root.querySelector(".menu").hidden = true; },
      "ad": (root) => { root.querySelector(".root").removeAttribute("data-ad"); },
      "minimal": (root) => { root.querySelector(".root").removeAttribute("data-width-minimal"); },
      "card": (root) => { root.querySelector("#card").remove(); },
    };
    const root = await page.evaluateHandle(() => globalThis.fixture.element.shadowRoot);
    try {
      for (const name of Object.keys(arrange)) {
        await root.evaluate(arrange[name]);
        await clearCalls(page);
        await page.touchscreen.tap(point.x, point.y);
        assert.ok(!(await scrubbed(page)).some((call) => call.startsWith("SCRUB") || call.startsWith("SEEK_TO")), name);
        await root.evaluate(restore[name]);
      }
    } finally {
      await root.dispose();
    }
    await update(page, { modes: { chrome_visible: true } });
    await clearCalls(page);
    await page.touchscreen.tap(point.x, point.y);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_END"]);
  });
});

test("pointing at the seek bar shows the time there 14 px above the line, kept 60 px from each end", async () => {
  await withSeekBar(async (page) => {
    await fixture(page, async ({ ui }) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.progress = {
        rest_height_px: 4, awake_height_px: 8, wake: "hover", rest: "line", knob: "awake",
      };
      ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiViewSection.PROGRESS } }));
    });
    await page.emulateMedia({ reducedMotion: "reduce" });
    const label = page.locator("lux-player .scrub-time");
    const seekbar = page.locator("lux-player [part=seekbar]");
    const track = page.locator("lux-player [part=seekbar-track]");
    await restCursorOnSeekBar(page, 0.5);
    await label.waitFor({ state: "visible", timeout: 1000 });
    assert.equal(await label.textContent(), "0:50");
    const style = await label.evaluate((node) => {
      const css = getComputedStyle(node);
      return { size: css.fontSize, background: css.backgroundColor, events: css.pointerEvents, shadow: css.textShadow };
    });
    assert.equal(style.size, "12px");
    assert.equal(style.background, "rgba(0, 0, 0, 0)");
    assert.equal(style.events, "none");
    assert.match(style.shadow, /rgb\(0, 0, 0\) 0px 1px 3px/);
    const bar = await seekbar.boundingBox();
    const placed = async () => {
      await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
      const box = await label.boundingBox();
      const line = await track.boundingBox();
      return { centre: box.x + box.width / 2, gap: line.y - (box.y + box.height) };
    };
    const middle = await placed();
    assert.ok(Math.abs(middle.centre - (bar.x + bar.width / 2)) < 1);
    assert.ok(Math.abs(middle.gap - 14) < 1);
    await restCursorOnSeekBar(page, 0.01);
    assert.ok(Math.abs((await placed()).centre - (bar.x + 60)) < 1);
    await restCursorOnSeekBar(page, 0.99);
    assert.ok(Math.abs((await placed()).centre - (bar.x + bar.width - 60)) < 1);
    await restCursorAwayFromSeekBar(page);
    await label.waitFor({ state: "hidden", timeout: 1000 });
  });
});

for (const rtl of [false, true]) {
  test(`a CSS-scaled player places the seek preview in ${rtl ? "right-to-left" : "left-to-right"} layout`, async () => {
    const scales = rtl ? [.78] : [.5, .78, 1];
    for (const scale of scales) {
      await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
        if (rtl) {
          await fixture(page, ({ element }, factor) => {
            const host = document.createElement("div");
            host.style.transformOrigin = "top left";
            host.style.transform = `scale(${factor})`;
            element.before(host);
            host.append(element);
          }, scale);
          await update(page, { modes: { control_bar_rtl: true } });
        } else {
          await scalePlayer(page, scale);
        }
        await fixture(page, async ({ ui }) => {
          const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
          ui.sections.progress = { rest_height_px: 4, awake_height_px: 8, wake: "hover", rest: "line", knob: "awake" };
          ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiViewSection.PROGRESS } }));
        });
        const seekbar = page.locator("lux-player [part=seekbar]");
        const track = page.locator("lux-player [part=seekbar-track]");
        const label = page.locator("lux-player .scrub-time");
        const bar = await seekbar.boundingBox();
        assert.ok(bar.width / scale > 600);
        for (const fraction of [.1, .5, .9, .01, .99]) {
          await restCursorOnSeekBar(page, fraction);
          const preview = await label.boundingBox();
          const line = await track.boundingBox();
          const expected = Math.min(bar.width - 60 * scale, Math.max(60 * scale, bar.width * fraction));
          assert.ok(preview !== null, `${scale} at ${fraction}`);
          const centre = preview.x + preview.width / 2;
          const gap = (line.y - preview.y - preview.height) / scale;
          assert.ok(Math.abs(centre - bar.x - expected) < 1, `${scale} at ${fraction}: ${centre - bar.x}`);
          assert.ok(Math.abs(gap - 14) < .1, `${scale} at ${fraction}: ${gap}`);
          const seconds = Math.round(100 * (rtl ? 1 - fraction : fraction));
          assert.equal(await label.textContent(), `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, "0")}`);
        }
      });
    }
  });
}

test("a single chapter spanning the film names the seek preview without a cut", async () => {
  await withSeekBar(async (page) => {
    await fixture(page, async ({ ui }) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.progress = {
        rest_height_px: 4, awake_height_px: 8, wake: "hover", rest: "line", knob: "awake", segments: "chapters",
      };
      ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiViewSection.PROGRESS } }));
    });
    await update(page, { seek_bar: { chapters: [{ start_us: 0, end_us: 100_000_000, title: "The whole film" }] } });
    await page.emulateMedia({ reducedMotion: "reduce" });
    await restCursorOnSeekBar(page, 0.5);
    const preview = page.locator("lux-player .scrub-time");
    const chapter = preview.locator(".scrub-chapter");
    await chapter.waitFor({ state: "visible" });
    assert.equal(await chapter.textContent(), "The whole film");
    assert.equal(await preview.locator(".scrub-clock").textContent(), "0:50");
    assert.equal(await page.locator("lux-player [part=seekbar]").getAttribute("data-chapter-gaps"), null);
  });
});

test("a finger wheel scrub wakes a themed track immediately and clears parked mouse hover on lift", async () => {
  await withSeekBar(async (page) => {
    await fixture(page, async ({ ui }) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.progress = {
        rest_height_px: 4, awake_height_px: 8, wake: "hover", rest: "line", knob: "awake",
      };
      ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiViewSection.PROGRESS } }));
    });
    await page.emulateMedia({ reducedMotion: "reduce" });
    await restCursorOnSeekBar(page, 0.5);
    const seekbar = page.locator("lux-player [part=seekbar]");
    const track = page.locator("lux-player [part=seekbar-track]");
    assert.notEqual(await seekbar.getAttribute("data-hover"), null);
    assert.equal((await track.boundingBox()).height, 8);
    assert.deepEqual(await scrollSeekBar(page, [{}]), [true]);
    assert.equal(await seekbar.getAttribute("data-hover"), null);
    assert.equal((await track.boundingBox()).height, 11);
    assert.equal(await text(page, ".scrub-time"), "0:25");
    await restCursorOnSeekBar(page, 0.6);
    assert.equal(await seekbar.getAttribute("data-hover"), null);
    assert.deepEqual(await scrollSeekBar(page, [{ momentum: true }]), [true]);
    assert.equal((await track.boundingBox()).height, 4);
    assert.equal(await page.locator("lux-player .scrub-time").isVisible(), false);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_END"]);
  });
});

for (const preparation of ["tab return", "tap without travel", "stationary move after a tap", "trackpad already seeking", "an older event timestamp"]) {
  test(`Mac seek contact follows the finger after ${preparation}`, async () => {
    await withSeekBar(async (page) => {
      if (preparation === "trackpad already seeking") {
        await restCursorOnSeekBar(page, .25);
        assert.deepEqual(await scrollSeekBar(page, [{ pixels: -12 }]), [true]);
        assert.equal((await scrubbed(page))[0], "SCRUB_BEGIN 0.20");
      } else if (preparation !== "tap without travel") {
        await restCursorAwayFromSeekBar(page);
      }
      if (preparation === "tab return") {
        await page.evaluate(() => {
          try {
            for (const hidden of [true, false]) {
              Object.defineProperty(document, "hidden", { configurable: true, value: hidden });
              document.dispatchEvent(new Event("visibilitychange"));
            }
          } finally {
            delete document.hidden;
          }
        });
      }
      if (preparation.includes("tap")) {
        await fixture(page, ({ element }, afterTap) => {
          const shadow = element.shadowRoot;
          const rect = shadow.querySelector("[part=seekbar-track]").getBoundingClientRect();
          const x = rect.left + rect.width * .72;
          const y = rect.top - 32;
          const target = shadow.elementFromPoint(x, y);
          const data = { bubbles: true, composed: true, pointerType: "mouse", pointerId: 1,
            isPrimary: true, clientX: x, clientY: y };
          target.dispatchEvent(new PointerEvent("pointerdown", { ...data, buttons: 1 }));
          target.dispatchEvent(new PointerEvent("pointerup", data));
          target.dispatchEvent(new PointerEvent("click", { ...data, detail: 1 }));
          if (afterTap) {
            const lineY = rect.top + rect.height / 2;
            shadow.elementFromPoint(x, lineY).dispatchEvent(new PointerEvent("pointermove", { ...data, clientY: lineY }));
          }
        }, preparation === "stationary move after a tap");
      }
      await clearCalls(page);
      const time = preparation === "an older event timestamp" ? -100 : 20;
      assert.deepEqual(await scrollSeekBar(page, [{ y: 8, time }], .72), [true]);
      assert.deepEqual((await scrubbed(page)).filter((call) => call.startsWith("SCRUB_BEGIN")), ["SCRUB_BEGIN 0.72"]);
      assert.notEqual(await page.locator("lux-player [part=seekbar]").getAttribute("data-finger-scrub"), null);
    });
  });
}

test("Mac seek contact uses the touch-sized track and keeps the drawn head under the finger", async () => {
  await withTouchedSeekBar(async (page) => {
    await scalePlayer(page, .78);
    await fixture(page, async ({ element, ui }) => {
      const { LuxUiViewSection } = await import("/web/lux_ui.mjs");
      ui.sections.progress = { rest_height_px: 4, awake_height_px: 8, wake: "hover", rest: "line", knob: "awake" };
      ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiViewSection.PROGRESS } }));
      const style = document.createElement("style");
      style.textContent = ".root[data-touch-input] .seekbar { margin-inline: 35px; }";
      element.shadowRoot.append(style);
    });
    await update(page, { modes: { control_bar_rtl: true } });
    const track = page.locator("lux-player [part=seekbar-track]");
    const before = await track.boundingBox();
    const contact = before.x + before.width * .72;
    assert.deepEqual(await scrollSeekBar(page, [{ y: 8 }], .72), [true]);
    const during = await track.boundingBox();
    assert.ok(during.width < before.width);
    const knob = page.locator("lux-player [part=seekbar-knob]");
    const check = async (x) => {
      const dot = await knob.boundingBox();
      assert.ok(Math.abs(dot.x + dot.width / 2 - x) <= 1, `drawn at ${dot.x + dot.width / 2}, expected ${x}`);
    };
    await check(contact);
    await update(page, { seek_bar: { playhead: { position_us: 4_000_000, anchor_us: 0, rate: 0 } } });
    await check(contact);
    const offset = contact - during.x - during.width * .72;
    await scrollSeekBar(page, [{ pixels: -17, offsetX: offset }], .72);
    await check(contact + 17);
    await fixture(page, async ({ element }) => {
      const line = element.shadowRoot.querySelector(".seek-line");
      line.style.insetInline = "9% 11%";
      await new Promise((resolveFrame) => requestAnimationFrame(resolveFrame));
      await new Promise((resolveFrame) => requestAnimationFrame(resolveFrame));
    });
    await check(contact + 17);
  });
});

test("a native wheel contact on a fresh page seeks where it landed", {
  skip: browserName !== "chromium" && "Requires Chromium wheel event injection",
}, async () => {
  await withSeekBar(async (page) => {
    const track = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const session = await page.context().newCDPSession(page);
    try {
      await session.send("Input.dispatchMouseEvent", {
        type: "mouseWheel", x: track.x + track.width * .72, y: track.y + track.height / 2,
        deltaX: 0, deltaY: 40,
      });
      await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[1] === "SCRUB_BEGIN"));
      assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.72"]);
    } finally {
      await session.detach();
    }
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
});

test("a scroll before the mouse has been seen stays with the page when line scrolling is off", async () => {
  await withSeekBar(async (page) => {
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }, { x: -0.1 }]), [false, false]);
    assert.deepEqual(await scrubbed(page), []);
    await fixture(page, ({ player }) => { player.settings["ui.scroll_on_line"] = "seek"; });
    assert.deepEqual(await scrollSeekBar(page, [
      { x: -0.1, inverted: true, time: 301 }, { x: 0, momentum: true, time: 317 },
    ]), [true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.20", "SCRUB_MOVE 0.30", "SCRUB_END"]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
});

test("mouse wheel notches seek one step on the line when enabled", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.7);
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [
      { y: 1, mode: 1, inverted: false },
      { y: -3, mode: 1, inverted: false },
      { y: 120, inverted: true },
      { y: -120, inverted: true },
      { y: 100, inverted: true, momentum: true },
    ], 0.7), [true, true, true, true, false]);
    assert.deepEqual(await intents(page), [
      ["SEEK_STEPS", { argument: -1 }],
      ["SEEK_STEPS", { argument: 1 }],
      ["SEEK_STEPS", { argument: 1 }],
      ["SEEK_STEPS", { argument: -1 }],
    ]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "seek" } });
});

test("disabled mouse wheel notches remain page scrolls", async () => {
  for (const mode of ["volume", "none"]) {
    await withSeekBar(async (page) => {
      await restCursorOnSeekBar(page, 0.7);
      await clearCalls(page);
      assert.deepEqual(await scrollSeekBar(page, [{ y: 1, mode: 1, inverted: false }], 0.7), [false]);
      assert.deepEqual(await intents(page), []);
    }, { settings: { ...defaults, "ui.scroll_on_line": mode } });
  }
});

test("mouse wheel notches do not take over a page scroll until it pauses", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.7);
    await clearCalls(page);
    const prevented = await fixture(page, ({ element }) => {
      const bar = element.shadowRoot.querySelector("[part=seekbar]");
      const track = element.shadowRoot.querySelector("[part=seekbar-track]").getBoundingClientRect();
      const x = track.left + track.width * 0.7;
      const y = track.top + track.height / 2;
      const now = performance.now();
      const fire = (target, time) => {
        const event = new WheelEvent("wheel", { bubbles: true, composed: true, cancelable: true, deltaY: 3, deltaMode: 1, clientX: x, clientY: y });
        Object.defineProperty(event, "timeStamp", { value: now + time });
        Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: false });
        target.dispatchEvent(event);
        return event.defaultPrevented;
      };
      return [fire(document.body, 0), fire(bar, 100), fire(bar, 400), fire(bar, 701), fire(bar, 717)];
    });
    assert.deepEqual(prevented, [false, false, false, true, true]);
    assert.deepEqual(await intents(page), [
      ["SEEK_STEPS", { argument: -1 }],
      ["SEEK_STEPS", { argument: -1 }],
    ]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "seek" } });
});

test("the mouse position stays known across visibility changes and resets on reconnect", async () => {
  await withTouchedSeekBar(async (page) => {
    await page.evaluate(() => { document.dispatchEvent(new Event("visibilitychange")); });
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }, { momentum: true }]), [true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END"]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
  await withTouchedSeekBar(async (page) => {
    await fixture(page, ({ element }) => { element.remove(); document.body.append(element); });
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }]), [false]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
});

test("momentum left over from a scroll elsewhere never starts a drag", async () => {
  await withSeekBar(async (page) => {
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.2, momentum: true }]), [false]);
    assert.deepEqual(await scrubbed(page), []);
  });
});

test("page scrolling past the seek bar stays with the page until a 300 ms pause", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.7);
    await clearCalls(page);
    const prevented = await fixture(page, ({ element }) => {
      const rect = element.shadowRoot.querySelector("[part=seekbar-track]").getBoundingClientRect();
      const x = rect.left + rect.width * 0.7;
      const y = rect.top + rect.height / 2;
      const now = performance.now();
      const fire = (target, time) => {
        const event = new WheelEvent("wheel", { bubbles: true, composed: true, cancelable: true, deltaX: 40, clientX: x, clientY: y });
        Object.defineProperty(event, "timeStamp", { value: now + time });
        Object.defineProperty(event, "webkitDirectionInvertedFromDevice", { value: false });
        target.dispatchEvent(event);
        return event.defaultPrevented;
      };
      const bar = element.shadowRoot.elementFromPoint(x, y);
      return [fire(document.body, 0), fire(bar, 100), fire(bar, 400), fire(bar, 701), fire(bar, 717)];
    });
    assert.deepEqual(prevented, [false, false, false, true, true]);
    assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SCRUB_BEGIN", "SCRUB_MOVE", "SCRUB_MOVE"]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "seek" } });
});

test("a finger can start seeking without waiting for a preceding page scroll", async () => {
  await withTouchedSeekBar(async (page) => {
    await fixture(page, () => {
      document.body.dispatchEvent(new WheelEvent("wheel", { bubbles: true, deltaY: 10 }));
    });
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }, { momentum: true }]), [true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END"]);
  });
});

test("a Mac finger scroll that starts on the picture passes the seek bar", async () => {
  await withTouchedSeekBar(async (page) => {
    await fixture(page, ({ element }) => {
      const surface = element.shadowRoot.querySelector(".surface");
      const rect = surface.getBoundingClientRect();
      const wheel = new WheelEvent("wheel", {
        bubbles: true, composed: true, cancelable: true,
        clientX: rect.left + rect.width / 2, clientY: rect.top + rect.height / 2, deltaY: 20,
      });
      surface.dispatchEvent(wheel);
    });
    assert.deepEqual(await scrollSeekBar(page, [
      { y: 12, time: 50 }, { y: 8, time: 70, momentum: true }, { y: 12, time: 390 },
    ]), [false, false, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25"]);
  });
});

test("a page scroll and its momentum pass through after a completed finger scrub", async () => {
  await withTouchedSeekBar(async (page) => {
    const prevented = await scrollSeekBar(page, [
      { x: -0.1, time: 0 }, { x: -0.1, momentum: true, time: 16 },
      { y: 20, offsetY: -70, time: 32 }, { y: 12, offsetY: -70, momentum: true, time: 48 },
    ]);
    assert.deepEqual(prevented, [true, true, false, false]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END"]);
  });
});

test("a horizontal trackpad scroll over the seek bar seeks by default", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.7);
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [
      { x: 0.1, inverted: false }, { x: 0.1, inverted: false }, { x: 0.1, inverted: false, momentum: true },
    ], 0.7), [true, true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.20", "SCRUB_MOVE 0.30", "SCRUB_MOVE 0.40", "SCRUB_END"]);
  });
});

test("a vertical trackpad scroll within 14 px of the seek line scrubs by default", async () => {
  await withSeekBar(async (page) => {
    const track = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const x = track.x + track.width * 0.7;
    const y = track.y + track.height + 13;
    await page.mouse.move(x, y);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [
      { y: -60, offsetY: track.height + 13, inverted: false },
      { y: -30, offsetY: track.height + 13, inverted: false, momentum: true },
    ], 0.7), [true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.20", "SCRUB_MOVE 0.30", "SCRUB_END"]);
  });
});

test("a vertical trackpad scroll more than 14 px from the seek line stays with the page", async () => {
  await withSeekBar(async (page) => {
    const track = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const x = track.x + track.width * 0.7;
    const y = track.y + track.height + 15;
    await page.mouse.move(x, y);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [
      { y: -60, offsetY: track.height + 15, inverted: false },
    ], 0.7), [false]);
    assert.deepEqual(await intents(page), []);
  });
});

test("a native sideways wheel over the seek bar seeks by default", async () => {
  await withSeekBar(async (page) => {
    await fixture(page, ({ element }) => {
      document.body.style.minWidth = "200vw";
      element.shadowRoot.addEventListener("wheel", (event) => {
        globalThis.seekWheelNatural = event.webkitDirectionInvertedFromDevice ?? /^Mac/.test(navigator.platform);
      }, { capture: true, once: true });
    });
    await restCursorOnSeekBar(page, 0.7);
    await clearCalls(page);
    const width = await seekTrackWidth(page);
    const delta = Math.round(width / 10);
    await page.mouse.wheel(delta, 0);
    await scrubEnded(page);
    const natural = await page.evaluate(() => globalThis.seekWheelNatural);
    assert.equal(typeof natural, "boolean");
    const expected = 0.2 + (natural ? -delta : delta) / width;
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.20", `SCRUB_MOVE ${expected.toFixed(2)}`, "SCRUB_END"]);
  });
});

test("a native sideways wheel over newly enabled controls scrolls the page", async () => {
  await withSeekBar(async (page) => {
    const box = await page.locator("lux-player [part=seekbar]").boundingBox();
    await fixture(page, ({ element }) => {
      document.body.style.minWidth = "200vw";
      element.style.pointerEvents = "none";
    });
    await page.mouse.move(box.x + box.width * 0.5, box.y + box.height / 2);
    await clearCalls(page);
    await fixture(page, ({ element }) => { element.style.pointerEvents = ""; });
    await page.mouse.wheel(120, 0);
    await page.waitForFunction(() => window.scrollX > 0 || globalThis.fixture.ui.calls.some((call) => call[1] === "SCRUB_BEGIN"));
    assert.deepEqual(await scrubbed(page), []);
  }, { settings: { ...defaults, "ui.scroll_on_line": "none" } });
});

test("an enabled horizontal trackpad scroll seeks from the playhead until disabled", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.7);
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [{ x: 0.1, inverted: false }, { x: 0, momentum: true }], 0.7), [true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.20", "SCRUB_MOVE 0.30", "SCRUB_END"]);

    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1, inverted: true }], 0.7), [true]);
    await fixture(page, ({ player }) => { player.settings["ui.scroll_on_line"] = "none"; });
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1, inverted: true }, { x: 0, momentum: true }], 0.7), [false, false]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.20", "SCRUB_MOVE 0.30", "SCRUB_END"]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "both" } });
});

test("a finger can seek immediately after disabling trackpad scrolling", async () => {
  await withSeekBar(async (page) => {
    await restCursorOnSeekBar(page, 0.7);
    await scrollSeekBar(page, [{ x: 0.1, inverted: false }, { x: 0, momentum: true }], 0.7);
    await fixture(page, ({ player }) => { player.settings["ui.scroll_on_line"] = "none"; });
    await clearCalls(page);

    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }, { x: 0, momentum: true }], 0.25), [true, true]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END"]);
  }, { settings: { ...defaults, "ui.scroll_on_line": "both" } });
});

test("a finger scroll follows the finger on a mirrored seek bar", async () => {
  await withTouchedSeekBar(async (page) => {
    await update(page, { modes: { control_bar_rtl: true } });
    await clearCalls(page);
    await scrollSeekBar(page, [{ x: -0.1 }, { x: 0, momentum: true }]);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.75", "SCRUB_MOVE 0.65", "SCRUB_END"]);
  }, { attributes: "controls lang=\"ar\"" });
});

test("a press ends a scroll drag and disconnecting the player cancels one", async () => {
  await withTouchedSeekBar(async (page) => {
    await scrollSeekBar(page, [{ x: -0.1 }]);
    await page.locator("lux-player [part=seekbar]").evaluate((node) => {
      node.dispatchEvent(new PointerEvent("pointerdown", { bubbles: true, composed: true, button: 2, pointerId: 7 }));
    });
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END"]);

    await clearCalls(page);
    await scrollSeekBar(page, [{ x: -0.1 }], 0.5);
    await fixture(page, ({ element }) => { element.remove(); });
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.50", "SCRUB_MOVE 0.60", "SCRUB_CANCEL"]);
  });
});

const touchLineContext = { viewport: { width: 760, height: 640 }, hasTouch: true, reducedMotion: "reduce" };
const touchLinePlayer = {
  settings: defaults,
  state: playing,
  sections: { volume: 0.25 },
  init: () => {
    const matchMedia = window.matchMedia.bind(window);
    window.matchMedia = (query) => query === "(any-pointer: fine)"
      ? Object.assign(new EventTarget(), { matches: true })
      : matchMedia(query);
  },
};

for (const line of ["seek", "volume"]) {
  test(`native touch holds a single finger on the ${line} line`, async (t) => {
    await withPlayer(touchLineContext, touchLinePlayer, async (page) => {
      const seek = line === "seek";
      const mute = page.getByRole("button", { name: "Mute" });
      const target = page.locator(seek ? ".seekbar" : "input.volume");
      const active = seek ? "data-touch-contact" : "data-volume-drag";
      const contact = seek ? target : target.locator("..");
      const track = page.locator(seek ? "[part=seekbar-track]" : ".volume-track");
      const action = seek ? "SCRUB_MOVE" : "SET_VOLUME";
      const actions = async () => (await intents(page)).filter(([kind]) => kind === action);
      const openVolume = async () => {
        if (await mute.getAttribute("aria-expanded") !== "true") await mute.tap();
        assert.equal(await mute.getAttribute("aria-expanded"), "true");
        assert.equal(await mute.evaluate((button) => getComputedStyle(button).touchAction), "none");
      };
      const at = async (fraction, id = 1) => {
        const box = await track.boundingBox();
        return { id, x: Math.round(box.x + box.width * fraction), y: Math.round(box.y + box.height / 2) };
      };
      await fixture(page, ({ element }) => {
        globalThis.lineInput = { ids: [], released: [], menus: [], contacts: [] };
        const root = element.shadowRoot;
        root.addEventListener("pointerdown", (event) => {
          if (event.isTrusted && event.pointerType === "touch") {
            globalThis.lineInput.ids.push(event.pointerId);
            globalThis.lineInput.contacts.push(event.composedPath()[0].closest(".seekbar, input.volume") !== null);
          }
        }, true);
        root.addEventListener("pointerup", (event) => {
          if (event.isTrusted && event.pointerType === "touch") globalThis.lineInput.released.push(event.pointerId);
        }, true);
        window.addEventListener("contextmenu", (event) => globalThis.lineInput.menus.push(event), true);
      });
      if (!seek) await openVolume();
      await clearCalls(page);
      const tap = await at(0.4);
      await page.touchscreen.tap(tap.x, tap.y);
      assert.equal(await page.evaluate(() => globalThis.lineInput.contacts.at(-1)), true);
      assert.equal(await contact.getAttribute(active), null);
      const tapped = (await intents(page)).map(([kind]) => kind);
      assert.ok(tapped.includes(seek ? "SCRUB_END" : "SET_VOLUME"), JSON.stringify(tapped));
      assert.ok(tapped.every((kind) => kind.startsWith("SCRUB_") || kind === "SET_VOLUME"), JSON.stringify(tapped));

      if (browserName !== "chromium") {
        t.diagnostic(`${browserName} supplies native taps through Playwright. Held contacts, multiple contacts and cancellation use Chromium CDP.`);
        return;
      }

      const session = await page.context().newCDPSession(page);
      const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
      const picture = { id: 1, x: 300, y: 130 };
      try {
        await clearCalls(page);
        await touch("touchStart", picture);
        await touch("touchStart", picture, await at(0.7, 2));
        await touch("touchMove", picture, await at(0.8, 2));
        assert.equal(await contact.getAttribute(active), null);
        assert.deepEqual(await intents(page), []);
        await touch("touchEnd");

        if (!seek) {
          const box = await mute.boundingBox();
          const speaker = { id: 1, x: Math.round(box.x + box.width / 2), y: Math.round(box.y + box.height / 2) };
          const other = { ...picture, id: 2 };
          await clearCalls(page);
          await touch("touchStart", speaker);
          await touch("touchStart", speaker, other);
          await touch("touchMove", { ...speaker, x: speaker.x + 60 }, other);
          assert.equal(await contact.getAttribute(active), null);
          await touch("touchEnd");
          assert.ok((await intents(page)).every(([kind]) => kind !== "SET_VOLUME" && kind !== "ACTIVATE"));
        }
        if (!seek) await openVolume();
        await clearCalls(page);
        const first = await at(0.35);
        const second = { ...picture, id: 2 };
        await touch("touchStart", first);
        await touch("touchMove", await at(0.5));
        assert.equal(await contact.getAttribute(active), "");
        await page.waitForTimeout(700);
        const held = await page.evaluate(() => {
          const emitted = globalThis.lineInput.menus.at(-1);
          if (emitted !== undefined) return emitted.defaultPrevented;
          const menu = new MouseEvent("contextmenu", { bubbles: true, cancelable: true });
          document.body.dispatchEvent(menu);
          return menu.defaultPrevented;
        });
        assert.ok(held);
        assert.equal(await contact.getAttribute(active), "");
        const beforeSecond = (await actions()).length;
        await touch("touchStart", await at(0.5), second);
        const movedSecond = { ...second, x: second.x + 70 };
        await touch("touchMove", await at(0.5), movedSecond);
        await touch("touchEnd", movedSecond);
        assert.ok(await page.evaluate(() => globalThis.lineInput.released.at(-1) === globalThis.lineInput.ids.at(-1)));
        assert.equal((await actions()).length, beforeSecond);
        assert.equal(await contact.getAttribute(active), "");
        await touch("touchMove", await at(0.78));
        assert.ok(Math.abs((await actions()).at(-1)[1].value - 0.78) < 0.035);
        await touch("touchEnd");
        assert.equal(await contact.getAttribute(active), null);
        assert.equal((await intents(page)).filter(([kind]) => kind === "SCRUB_END").length, seek ? 1 : 0);

        for (const ending of ["outside", "cancel", "hidden", "capture"]) {
          if (!seek) await openVolume();
          await clearCalls(page);
          await touch("touchStart", await at(0.4));
          await touch("touchMove", await at(0.55));
          assert.equal(await contact.getAttribute(active), "", ending);
          if (ending === "outside") {
            await touch("touchMove", { id: 1, x: 700, y: 160 });
            await touch("touchEnd");
          } else if (ending === "cancel") {
            await touch("touchCancel");
          } else if (ending === "hidden") {
            await page.evaluate(() => {
              Object.defineProperty(document, "hidden", { configurable: true, value: true });
              document.dispatchEvent(new Event("visibilitychange"));
              delete document.hidden;
            });
          } else {
            await target.evaluate((node, isSeek) => {
              const pointerId = globalThis.lineInput.ids.at(-1);
              if (isSeek) {
                node.querySelector(".track").dispatchEvent(new PointerEvent("lostpointercapture", {
                  bubbles: true, composed: true, pointerId, pointerType: "touch",
                }));
              }
            }, seek);
            assert.equal(await contact.getAttribute(active), "");
            await target.evaluate((node) => node.releasePointerCapture(globalThis.lineInput.ids.at(-1)));
            await touch("touchMove", await at(0.6));
          }
          assert.equal(await contact.getAttribute(active), null, ending);
          if (seek) assert.equal(await target.getAttribute("data-finger-scrub"), null, ending);
          const before = (await actions()).length;
          if (ending === "hidden" || ending === "capture") {
            await touch("touchMove", await at(0.7));
            await touch("touchEnd");
          }
          assert.equal((await actions()).length, before, ending);
          const sent = (await intents(page)).map(([kind]) => kind);
          assert.equal(sent.filter((kind) => kind === "SCRUB_END").length, seek ? 1 : 0, ending);
          assert.ok(sent.every((kind) => kind.startsWith("SCRUB_") || kind === "SET_VOLUME"), JSON.stringify(sent));
        }
      } finally {
        await session.detach();
      }
    });
  });
}

test("a native tap beside the volume slider only closes it on the seek line, button and picture", async () => {
  await withPlayer(touchLineContext, touchLinePlayer, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    for (const selector of ["[part=seekbar-track]", 'button[data-control="play_pause"]', ".surface"]) {
      await mute.tap();
      assert.equal(await mute.getAttribute("aria-expanded"), "true");
      const box = await page.locator(`lux-player ${selector}`).first().boundingBox();
      await clearCalls(page);
      await page.touchscreen.tap(Math.round(box.x + box.width * 0.55), Math.round(box.y + box.height / 2));
      assert.equal(await mute.getAttribute("aria-expanded"), "false", selector);
      assert.deepEqual(await intents(page), [], selector);
    }
  });
});

test("line drags stay inside a player in a scrolling carousel", {
  skip: browserName !== "chromium" && "Requires Chromium touch drag injection",
}, async () => {
  await withPlayer(touchLineContext, touchLinePlayer, async (page) => {
    await fixture(page, ({ element }) => {
      const carousel = document.createElement("div");
      const next = document.createElement("div");
      Object.assign(carousel.style, { display: "flex", width: "640px", overflowX: "auto" });
      Object.assign(next.style, { flex: "0 0 640px" });
      element.style.flex = "0 0 640px";
      element.before(carousel);
      carousel.append(element, next);
      document.body.style.minHeight = "220vh";
      globalThis.carousel = carousel;
      globalThis.pageMoves = [];
      for (const owner of [carousel, window]) {
        for (const type of ["pointerdown", "pointermove", "pointerup", "touchstart", "touchmove", "touchend", "wheel"]) {
          owner.addEventListener(type, () => globalThis.pageMoves.push(type));
        }
      }
    });
    const mute = page.getByRole("button", { name: "Mute" });
    const session = await page.context().newCDPSession(page);
    const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
    const scroll = () => page.evaluate(() => [window.scrollY, globalThis.carousel.scrollLeft]);
    try {
      for (const selector of ["[part=seekbar-track]", ".volume-track"]) {
        if (selector === ".volume-track") await mute.tap();
        const box = await page.locator(`lux-player ${selector}`).boundingBox();
        const start = { x: Math.round(box.x + box.width * 0.4), y: Math.round(box.y + box.height / 2) };
        await page.evaluate(() => { globalThis.pageMoves = []; });
        await clearCalls(page);
        await touch("touchStart", start);
        await touch("touchMove", { x: start.x - 55, y: start.y - 85 });
        assert.ok((await intents(page)).some(([kind]) => kind === (selector === ".volume-track" ? "SET_VOLUME" : "SCRUB_MOVE")));
        await page.mouse.move(start.x, 150);
        await page.mouse.wheel(140, 180);
        await touch("touchEnd");
        assert.deepEqual(await page.evaluate(() => globalThis.pageMoves), [], selector);
        assert.deepEqual(await scroll(), [0, 0], selector);
      }
      await page.evaluate(() => { globalThis.pageMoves = []; });
      await touch("touchStart", { x: 340, y: 240 });
      for (const y of [215, 180, 145, 110]) {
        await touch("touchMove", { x: 340, y });
      }
      await touch("touchEnd");
      await page.waitForFunction(() => window.scrollY > 0);
      assert.ok((await page.evaluate(() => globalThis.pageMoves)).includes("touchmove"));
    } finally {
      await session.detach();
    }
  });
});

test("a phone seek follows native touch from contact through a vertical turn, pause and lift", {
  skip: browserName !== "chromium" && "Requires Chromium touch event injection",
}, async () => {
  await withPlayer({
    viewport: { width: 360, height: 800 }, isMobile: true, hasTouch: true,
  }, { settings: defaults, state: playing }, async (page) => {
    await page.clock.install();
    const box = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const point = (fraction, offsetY = 0) => ({
      x: Math.round(box.x + box.width * fraction), y: Math.round(box.y + box.height / 2 + offsetY),
    });
    const session = await page.context().newCDPSession(page);
    const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
    const waitForPosition = (position) => page.waitForFunction((expected) => {
      const last = globalThis.fixture.ui.calls.findLast((call) => call[1] === "SCRUB_MOVE");
      return last !== undefined && Math.abs(last[2].value - expected) < 0.01;
    }, position, { timeout: 3000 });
    try {
      await touch("touchStart", point(0.25));
      assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25"]);

      await touch("touchMove", point(0.25, -55));
      assert.ok(Math.abs(await scrubPosition(page) - 0.25) < 0.01);
      await touch("touchMove", point(0.55, -65));
      await waitForPosition(0.55);
      await page.clock.fastForward(500);
      assert.ok(!(await scrubbed(page)).includes("SCRUB_END"));
      await touch("touchMove", point(0.68, -65));
      await touch("touchMove", point(0.73, -65));
      await touch("touchMove", point(0.75, -65));
      await waitForPosition(0.75);
      await touch("touchEnd");
      assert.equal((await scrubbed(page)).at(-1), "SCRUB_END");
      assert.ok(Math.abs(await scrubPosition(page) - 0.75) < 0.01);
    } finally {
      await session.detach();
    }
  });
});

test("touch on a fine-pointer laptop scrubs and commits at the last held position", async () => {
  await withPlayer({ reducedMotion: "reduce", hasTouch: true }, {
    settings: defaults,
    state: playing,
    init: () => {
      const matchMedia = window.matchMedia.bind(window);
      window.matchMedia = (query) => query === "(any-pointer: fine)"
        ? Object.assign(new EventTarget(), { matches: true })
        : matchMedia(query);
    },
  }, async (page) => {
    const { sent, layoutBeforeDrag, layoutDuringDrag, touchDensity } = await fixture(page, ({ element, ui }) => {
      const root = element.shadowRoot.querySelector(".root");
      const layoutBeforeDrag = root.dataset.layout;
      const seekbar = root.querySelector("[part=seekbar]");
      const rect = seekbar.getBoundingClientRect();
      const seek = (kind, fraction, buttons, offsetY = 0) => seekbar.dispatchEvent(new PointerEvent(kind, {
        bubbles: true, composed: true, pointerId: 11, pointerType: "touch", isPrimary: true,
        clientX: rect.left + rect.width * fraction, clientY: rect.top + rect.height / 2 + offsetY, button: 0, buttons,
      }));
      seek("pointerdown", 0.25, 1);
      seek("pointermove", 0.25, 1, -40);
      seek("pointermove", 0.5, 1, -50);
      root.dispatchEvent(new PointerEvent("click", { bubbles: true, pointerType: "touch", detail: 1 }));
      const layoutDuringDrag = root.dataset.layout;
      const touchDensity = root.hasAttribute("data-touch-density");
      seek("pointerup", 0.75, 0, -50);
      const dispatches = ui.calls.filter(([kind]) => kind === "dispatch");
      const sent = dispatches.filter(([, kind, options], index) => kind !== "SCRUB_MOVE"
        || options.value !== dispatches[index - 1]?.[2].value);
      return { sent, layoutBeforeDrag, layoutDuringDrag, touchDensity };
    });
    assert.equal(layoutBeforeDrag, "desktop");
    assert.equal(layoutDuringDrag, "mobile");
    assert.equal(touchDensity, true);
    assert.deepEqual(sent, [
      ["dispatch", "USE_INPUT", { argument: 1 }],
      ["dispatch", "SCRUB_BEGIN", { value: 0.25 }],
      ["dispatch", "SCRUB_MOVE", { value: 0.5 }],
      ["dispatch", "SCRUB_END", {}],
    ]);

    await update(page, { seek_bar: { scrub: null, playhead: { position_us: 50_000_000, anchor_us: 0, rate: 0 } } });
    const played = await page.locator("lux-player [part=seekbar-played]").evaluate((node) => ({
      width: node.style.width,
      animations: node.getAnimations().length,
      transitionDuration: getComputedStyle(node).transitionDuration,
    }));
    assert.deepEqual(played, { width: "50%", animations: 0, transitionDuration: "0s" });
  });
});

test("direct touch finishes a wheel scrub before starting its own", async () => {
  await withTouchedSeekBar(async (page) => {
    await scrollSeekBar(page, [{ x: -0.1 }]);
    await fixture(page, ({ element }) => {
      const seekbar = element.shadowRoot.querySelector("[part=seekbar]");
      const rect = seekbar.getBoundingClientRect();
      for (const [kind, fraction] of [["pointerdown", 0.5], ["pointermove", 0.75], ["pointerup", 0.8]]) {
        seekbar.dispatchEvent(new PointerEvent(kind, {
          bubbles: true, composed: true, pointerId: 11, pointerType: "touch", isPrimary: true,
          clientX: rect.left + rect.width * fraction, clientY: rect.top + rect.height / 2,
        }));
      }
    });
    assert.deepEqual(await scrubbed(page), [
      "SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_END",
      "SCRUB_BEGIN 0.50", "SCRUB_MOVE 0.75", "SCRUB_END",
    ]);
  });
});

test("touch during a mouse seek leaves mouse hover pinned", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const usingTouch = await fixture(page, ({ element }) => {
      const root = element.shadowRoot.querySelector(".root");
      const seekbar = root.querySelector("[part=seekbar]");
      const surface = root.querySelector("[part=surface]");
      const play = root.querySelector('[data-control="play_pause"]');
      const { x, y, width, height } = seekbar.getBoundingClientRect();
      const send = (kind, pointerId, pointerType, target = seekbar) => target.dispatchEvent(new PointerEvent(kind, {
        bubbles: true, composed: true, pointerId, pointerType, isPrimary: true,
        clientX: x + width / 2, clientY: y + height / 2, button: 0, detail: kind === "click" ? 1 : 0,
      }));
      send("pointermove", 11, "mouse");
      send("pointerdown", 11, "mouse");
      send("pointermove", 13, "pen", surface);
      send("pointerdown", 12, "touch", surface);
      const touchDuringSeek = root.hasAttribute("data-touch-input");
      send("pointerup", 12, "touch", surface);
      send("click", 12, "touch", surface);
      send("pointerdown", 12, "touch", play);
      send("pointerup", 12, "touch", play);
      send("click", 12, "touch", play);
      send("pointerup", 11, "mouse");
      return touchDuringSeek;
    });
    assert.equal(usingTouch, false);
    assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SEEK_TO_FRACTION"]);
    const sent = (await rawIntents(page)).map(([kind]) => kind);
    assert.ok(sent.includes("POINTER_ENTERED"));
    assert.ok(!sent.includes("POINTER_LEFT"));
  });
});

test("releasing a second pointer after a seek does not activate Play", {
  skip: browserName !== "chromium" && "Requires Chromium touch event injection",
}, async () => {
  await withPlayer({ hasTouch: true }, { settings: defaults, state: playing }, async (page) => {
    const seek = await page.locator("lux-player [part=seekbar]").boundingBox();
    const play = await page.locator('lux-player [data-control="play_pause"]').boundingBox();
    const session = await page.context().newCDPSession(page);
    try {
      await page.mouse.move(seek.x + seek.width / 2, seek.y + seek.height / 2);
      await page.mouse.down();
      await session.send("Input.dispatchTouchEvent", {
        type: "touchStart",
        touchPoints: [{ x: play.x + play.width / 2, y: play.y + play.height / 2 }],
      });
      await page.mouse.up();
      await session.send("Input.dispatchTouchEvent", { type: "touchEnd", touchPoints: [] });
      assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SEEK_TO_FRACTION"]);
      await page.locator('lux-player [data-control="play_pause"]').click();
      assert.deepEqual((await intents(page)).map(([kind]) => kind), ["SEEK_TO_FRACTION", "ACTIVATE"]);
    } finally {
      await session.detach();
    }
  });
});

test("a native touch tap seeks on contact and commits once on lift", async () => {
  await withPlayer({ hasTouch: true }, { settings: defaults, state: playing }, async (page) => {
    const box = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    await page.touchscreen.tap(box.x + box.width * 0.5, box.y + box.height / 2);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.50", "SCRUB_END"]);
  });
});

test("touch and fine pointers switch laptop chrome and clear stale hover", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const report = await fixture(page, async ({ element, ui }) => {
      const { LuxUiThemeSection } = await import("/web/lux_ui.mjs");
      const root = element.shadowRoot.querySelector(".root");
      const surface = root.querySelector("[part=surface]");
      const play = root.querySelector('[data-control="play_pause"]');
      const densities = [];
      ui.reportContexts = ({ density }) => {
        densities.push(density);
        ui.sections.theme_tokens = {
          tokens: { "target.minimum": { type: "dimension", value: density === "tablet" ? 52 : 44 } },
        };
        ui.dispatchEvent(new CustomEvent("frame", { detail: { changed: 1 << LuxUiThemeSection.THEME_TOKENS } }));
      };
      const mode = async () => {
        await new Promise((resolveFrame) => requestAnimationFrame(() => requestAnimationFrame(resolveFrame)));
        return [root.dataset.layout, play.getBoundingClientRect().height];
      };
      const send = (target, kind, pointerType) => {
        target.dispatchEvent(new PointerEvent(kind, {
          bubbles: true, composed: true, pointerId: 11, pointerType, isPrimary: true, detail: 1, button: 0,
        }));
      };
      const tap = (target, pointerType) => {
        send(target, "pointerdown", pointerType);
        send(target, "pointerup", pointerType);
        target.dispatchEvent(new MouseEvent("click", { bubbles: true, composed: true, detail: 1 }));
      };
      send(play, "pointermove", "mouse");
      const desktop = await mode();
      tap(surface, "touch");
      const firstTouch = await mode();
      tap(play, "pen");
      const pen = await mode();
      tap(surface, "mouse");
      tap(play, "touch");
      const lastTouch = await mode();
      return { densities, desktop, firstTouch, pen, lastTouch };
    });
    assert.deepEqual(report, {
      densities: ["tablet", "desktop", "tablet"],
      desktop: ["desktop", 44],
      firstTouch: ["mobile", 52],
      pen: ["desktop", 44],
      lastTouch: ["mobile", 52],
    });
    assert.deepEqual(await intents(page), [
      ["TOGGLE_CONTROLS", {}], ["ACTIVATE", { argument: 1 }],
      ["TOGGLE_PLAY", {}], ["ACTIVATE", { argument: 1 }],
    ]);
    assert.deepEqual((await rawIntents(page)).map(([kind]) => kind).filter((kind) => kind !== "POINTER_ACTIVITY" && kind !== "USE_INPUT"), [
      "POINTER_ENTERED", "POINTER_LEFT", "TOGGLE_CONTROLS",
      "ACTIVATE", "POINTER_ENTERED", "TOGGLE_PLAY", "POINTER_LEFT", "ACTIVATE",
    ]);
  });
});

test("a live stream behind the edge shows the distance and a go-to-live badge that activates", async () => {
  const sections = {
    live: true, atLiveEdge: false, windowStart: 70_000_000, position: 95_400_000, duration: 100_000_000,
    liveOffset: -4_600_000,
    seekText: { key: "value.live", args: { behind_s: 5 } },
  };
  await withPlayer({}, { settings: defaults, state: { duration: Number.POSITIVE_INFINITY }, sections }, async (page) => {
    assert.equal(await text(page, "[part=time]"), "-0:05");
    await fixture(page, ({ element }) => { element.cueMarkers = [80]; });
    assert.equal(await page.locator("lux-player [part=seekbar-marker]").count(), 0);
    assert.equal(await page.getByRole("slider", { name: "Seek" }).getAttribute("aria-valuetext"), "Live, 5 seconds behind");
    const badge = page.getByRole("button", { name: "Go to live" });
    assert.equal(await badge.getAttribute("data-live-edge"), "false");
    assert.equal(await badge.textContent(), "LIVE");
    await page.keyboard.press("Tab");
    await badge.focus();
    const colours = await badge.locator(".label").evaluate((label) => {
      const style = getComputedStyle(label);
      return [style.backgroundColor, style.color, getComputedStyle(label, "::before").backgroundColor];
    });
    assert.deepEqual(colours, ["rgb(255, 255, 255)", "rgb(12, 16, 32)", "rgb(12, 16, 32)"]);
    await clearCalls(page);
    await badge.click();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 8 }]]);
  });
});

test("a live stream at the edge shows a LIVE badge and no distance", async () => {
  const sections = { live: true, atLiveEdge: true, windowStart: 70_000_000, position: 95_000_000, duration: 100_000_000 };
  await withPlayer({}, { settings: defaults, state: { duration: Number.POSITIVE_INFINITY }, sections }, async (page) => {
    assert.equal(await text(page, "[part=time]"), "");
    const badge = page.getByRole("button", { name: "LIVE" });
    assert.equal(await badge.getAttribute("data-live-edge"), "true");
    assert.equal(await badge.textContent(), "LIVE");
    await badge.focus();
    await page.keyboard.press("Enter");
    assert.deepEqual((await intents(page)).at(-1), ["ACTIVATE", { argument: 8 }]);
  });
});

test("on-demand media has no live badge", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    assert.equal(await page.locator("lux-player [part~=live-button]").evaluate((node) => node.hidden), true);
  });
});

test("a growing live event shows elapsed duration at the edge and shrinks the fill while behind", async () => {
  const sections = {
    live: true, atLiveEdge: true, position: 115_000_000, duration: 120_000_000, liveOffset: 120_000_000,
    phase: "playing", playing: true,
  };
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: { duration: Number.POSITIVE_INFINITY }, sections }, async (page) => {
    const fill = () => page.locator("lux-player [part=seekbar-played]").evaluate((node) => node.style.width);
    assert.equal(await text(page, "[part=time]"), "2:00");
    assert.equal(await fill(), "100%");
    await fixture(page, ({ ui }) => { ui.clock = 0; });
    await update(page, {
      controlsOverrides: { live: true, playing: true },
      seek_bar: { at_live_edge: false, live_offset_us: -30_000_000, playhead: { position_us: 90_000_000, rate: 1, anchor_us: 0 } },
    });
    assert.equal(await text(page, "[part=time]"), "-0:30");
    assert.equal(await fill(), "75%");
    await fixture(page, ({ ui }) => {
      ui.clock = 10_000_000;
      ui.update({ seek_bar: { window_us: [0, 160_000_000], live_offset_us: -70_000_000 } });
    });
    assert.equal(await text(page, "[part=time]"), "-1:00");
    assert.equal(await fill(), "62.5%");
  });
});

test("a live stream with insufficient rewind keeps only the LIVE badge and can go live by touch", async () => {
  const sections = { live: true, atLiveEdge: true, duration: 29_000_000, position: 29_000_000, showSeek: false };
  await withPlayer({ hasTouch: true }, { settings: defaults, state: { duration: Number.POSITIVE_INFINITY }, sections }, async (page) => {
    const slider = page.getByRole("slider", { name: "Seek" });
    assert.equal(await slider.count(), 0);
    assert.equal(await text(page, "[part=time]"), "");
    assert.equal(await page.getByRole("button", { name: "LIVE" }).isVisible(), true);
    await update(page, {
      controlsOverrides: { live: true, showSeek: false },
      seek_bar: { at_live_edge: false, playhead: { position_us: 20_000_000, rate: 0, anchor_us: 0 } },
    });
    assert.equal(await slider.count(), 0);
    assert.equal(await text(page, "[part=time]"), "");
    await page.getByRole("button", { name: "Go to live" }).tap();
    assert.deepEqual((await intents(page)).at(-1), ["ACTIVATE", { argument: 8 }]);
    await update(page, {
      controlsOverrides: { live: true },
      seek_bar: { window_us: [0, 30_000_000], live_offset_us: -10_000_000 },
    });
    assert.equal(await slider.isVisible(), true);
    assert.equal(await text(page, "[part=time]"), "-0:10");
  });
});

test("the seek bar moves every animation frame while playing without reading a section, and holds still when paused", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing, sections: { rate: 1, phase: "playing", position: 0 } }, async (page) => {
    await fixture(page, ({ ui }) => { ui.clock = null; });
    await update(page, { seek_bar: { playhead: { position_us: 0, rate: 1, anchor_us: await page.evaluate(() => performance.now() * 1000) } } });
    const frames = () => page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    const width = () => page.locator("lux-player [part=seekbar-played]").evaluate((node) => Number.parseFloat(node.style.width));
    const reads = await fixture(page, ({ ui }) => ui.sectionReads);
    const first = await width();
    await frames();
    const second = await width();
    await frames();
    const third = await width();
    assert.ok(second > first, `${first} ${second}`);
    assert.ok(third > second, `${second} ${third}`);
    assert.equal(await fixture(page, ({ ui }) => ui.sectionReads), reads);
    await update(page, { seek_bar: { playhead: { position_us: 5_000_000, rate: 0, anchor_us: 0 } } });
    await frames();
    const held = await width();
    await frames();
    await frames();
    assert.equal(await width(), held);
    assert.equal(held, 5);
  });
});

test("keys go through the shared map when shortcuts are on and unhandled keys keep their default", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ ui }) => {
      ui.handledKeys.delete("m");
      globalThis.prevented = [];
      document.addEventListener("keydown", (event) => globalThis.prevented.push([event.key, event.defaultPrevented]));
    });
    await page.locator("lux-player [part=root]").focus();
    for (const key of ["ArrowRight", "ArrowDown", "Space", "k", "m", "q"]) {
      await page.keyboard.press(key);
    }
    assert.deepEqual(await keys(page), ["ArrowRight", "ArrowDown", "Space", "k", "m", "q"]);
    assert.deepEqual(await page.evaluate(() => globalThis.prevented), [
      ["ArrowRight", true], ["ArrowDown", true], [" ", true], ["k", true], ["m", false], ["q", false],
    ]);
    assert.deepEqual(await intents(page), []);
  });
});

test("modifier keys are not passed to the machine", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("Control+l");
    await page.keyboard.press("Meta+k");
    await page.keyboard.press("Alt+ArrowLeft");
    assert.deepEqual(await keys(page), []);
  });
});

test("Space and Enter on a focused control press it once and do not reach the shortcut map", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.getByRole("button", { name: "Play" }).focus();
    await clearCalls(page);
    await page.keyboard.press("Space");
    await page.keyboard.press("Enter");
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 1 }], ["ACTIVATE", { argument: 1 }]]);
    assert.deepEqual(await keys(page), []);
  });
});

test("unavailable fullscreen respects the desktop ad shortcut policy", async () => {
  await withPlayer({}, {
    settings: { ...defaults, "ui.spatial_navigation": "off" },
    state: playing,
    init: () => {
      Object.defineProperty(document, "fullscreenEnabled", { value: false });
      Object.defineProperty(document, "webkitFullscreenEnabled", { value: false });
      Object.defineProperty(HTMLVideoElement.prototype, "webkitEnterFullscreen", { value: undefined });
    },
  }, async (page) => {
    await page.evaluate(() => {
      const { ui } = globalThis.fixture;
      const controls = ui.section("controls");
      const skip = controls.items.find(({ name }) => name === "skip_ad");
      Object.assign(skip, { visible: true, enabled: true, focusable: true });
      const modes = ui.section("modes");
      ui.update({ controls, modes: { ...modes, ad: { ...modes.ad, active: true, skip: "available" } }, focus: {
        target: "volume", restore: "volume", edges: [
          { id: "volume", right: "skip_ad" },
          { id: "skip_ad", left: "volume" },
        ],
      } });
    });
    const volume = page.getByRole("slider", { name: "Volume" });
    await volume.and(page.locator(":focus")).waitFor();
    await page.locator("lux-player [data-control=fullscreen]").waitFor({ state: "hidden" });
    await clearCalls(page);
    await page.keyboard.press("ArrowRight");
    assert.deepEqual(await keys(page), ["ArrowRight"]);
    assert.deepEqual(await intents(page), []);
  });
});

test("Learn more shows its label during an ad and is activated by pointer and keyboard", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    assert.equal(await page.locator("lux-player [data-control=ad_learn_more]").isVisible(), false);
    await page.evaluate(() => {
      const { ui } = globalThis.fixture;
      const controls = ui.section("controls");
      const learnMore = controls.items.find(({ name }) => name === "ad_learn_more");
      Object.assign(learnMore, { visible: true, enabled: true, focusable: true });
      const modes = ui.section("modes");
      ui.update({ controls, modes: { ...modes, ad: { ...modes.ad, active: true } } });
    });
    const learnMore = page.getByRole("button", { name: "Learn more" });
    await learnMore.waitFor();
    assert.equal(await learnMore.getAttribute("part"), "button ad-learn-more-button");
    assert.equal((await learnMore.textContent()).trim(), "Learn more");
    await clearCalls(page);
    await learnMore.click();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 9 }]]);
    await learnMore.focus();
    await clearCalls(page);
    await page.keyboard.press("Enter");
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 9 }]]);
  });
});

test("disabling keyboard shortcuts leaves native control keys working", async () => {
  await withPlayer({}, { settings: { ...defaults, "ui.keyboard_shortcuts.enabled": false }, state: playing }, async (page) => {
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("ArrowRight");
    await page.keyboard.press("m");
    await page.keyboard.press("k");
    assert.deepEqual(await keys(page), []);
    assert.deepEqual(await intents(page), []);
    await page.getByRole("button", { name: "Play" }).focus();
    await clearCalls(page);
    await page.keyboard.press("Space");
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 1 }]]);
    await page.getByRole("slider", { name: "Seek" }).focus();
    await clearCalls(page);
    await page.keyboard.press("ArrowRight");
    await page.keyboard.press("ArrowLeft");
    await page.keyboard.press("Home");
    await page.keyboard.press("End");
    assert.deepEqual(await intents(page), [
      ["SEEK_STEPS", { argument: 1 }], ["SEEK_STEPS", { argument: -1 }],
      ["SEEK_TO_FRACTION", { value: 0 }], ["SEEK_TO_FRACTION", { value: 1 }],
    ]);
    await page.getByRole("slider", { name: "Volume" }).focus();
    await clearCalls(page);
    await page.keyboard.press("ArrowLeft");
    await page.keyboard.press("ArrowUp");
    assert.deepEqual(await intents(page), [["VOLUME_STEPS", { argument: -1 }], ["VOLUME_STEPS", { argument: 1 }]]);
  });
});

test("on the tv layout the arrow keys navigate and Enter activates even with shortcuts off", async () => {
  await withPlayer({}, { settings: { ...defaults, "ui.spatial_navigation": "on", "ui.keyboard_shortcuts.enabled": false }, state: playing }, async (page) => {
    await page.locator("lux-player [part=root]").focus();
    for (const key of ["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight", "Enter"]) {
      await page.keyboard.press(key);
    }
    assert.deepEqual(await intents(page), [
      ["NAVIGATE", { argument: 0 }], ["NAVIGATE", { argument: 1 }], ["NAVIGATE", { argument: 2 }], ["NAVIGATE", { argument: 3 }],
      ["ACTIVATE_FOCUSED", {}],
    ]);
  });
});

test("DOM focus follows the focus section and a keyboard focus change is reported to the machine", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const active = () => page.evaluate(() => globalThis.fixture.element.shadowRoot.activeElement?.getAttribute("data-control") ?? null);
    await update(page, { focus: { target: "mute" } });
    assert.equal(await active(), "mute");
    await update(page, { focus: { target: "seek_bar" } });
    assert.equal(await active(), "seek_bar");
    assert.deepEqual(await intents(page), []);
    await update(page, { focus: { target: null } });
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("Tab");
    assert.equal(await active(), "seek_bar");
    assert.deepEqual(await intents(page), [["FOCUS_CONTROL", { argument: 2 }]]);
    await page.keyboard.press("Tab");
    assert.equal(await active(), "play_pause");
    assert.deepEqual((await intents(page)).at(-1), ["FOCUS_CONTROL", { argument: 1 }]);
  });
});

test("hidden controls park focus without scrolling and restore the nearest available control", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    const play = page.getByRole("button", { name: "Play", exact: true });
    await play.focus();
    await page.evaluate(() => {
      document.body.style.height = "3000px";
      window.scrollTo(0, 1000);
    });
    await update(page, { modes: { chrome_visible: false } });
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.id), "root");
    assert.equal(await page.evaluate(() => window.scrollY), 1000);
    await page.keyboard.press("ArrowRight");
    assert.equal((await keys(page)).at(-1), "ArrowRight");
    assert.equal((await intents(page)).some(([kind]) => kind === "SHOW_CONTROLS"), false);
    await page.keyboard.press("Enter");
    assert.deepEqual((await intents(page)).at(-1), ["SHOW_CONTROLS", {}]);
    await update(page, { controlsOverrides: { showSeek: false }, modes: { chrome_visible: true } });
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.getAttribute("data-control")), "play_pause");
    await play.focus();
    await update(page, { modes: { chrome_visible: false } });
    await fixture(page, ({ ui }) => {
      const controls = ui.section("controls");
      Object.assign(controls.items.find((item) => item.name === "play_pause"), { visible: false, enabled: false });
      ui.update({ controls });
    });
    await page.keyboard.press("Enter");
    await update(page, { modes: { chrome_visible: true } });
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.getAttribute("data-control")), "mute");
    assert.notEqual(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.id), "root");
  });
});

test("hiding and waking controls do not take focus from outside the player", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    await page.getByRole("button", { name: "Play", exact: true }).focus();
    await update(page, { modes: { chrome_visible: false } });
    await page.evaluate(() => {
      const outside = document.createElement("button");
      outside.id = "outside";
      document.body.append(outside);
      outside.focus();
    });
    await update(page, { modes: { chrome_visible: true }, focus: { target: "mute" } });
    assert.equal(await page.evaluate(() => document.activeElement.id), "outside");
    await update(page, { modes: { chrome_visible: false }, focus: { target: "play_pause" } });
    assert.equal(await page.evaluate(() => document.activeElement.id), "outside");
    await page.keyboard.press("ArrowDown");
    assert.equal(await page.evaluate(() => document.activeElement.id), "outside");
  });
});

test("a remote wake reports its input and a later control focus cancels the parked focus", async () => {
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: { ...defaults, "ui.spatial_navigation": "on" }, state: playing,
  }, async (page) => {
    await page.getByRole("button", { name: "Play", exact: true }).focus();
    await update(page, { modes: { chrome_visible: false } });
    await clearCalls(page);
    await page.keyboard.press("ArrowRight");
    assert.ok((await rawIntents(page)).some(([kind]) => kind === "USE_INPUT"));
    await update(page, { modes: { chrome_visible: true } });
    await update(page, { modes: { chrome_visible: false } });
    await update(page, { modes: { chrome_visible: true } });
    await page.getByRole("button", { name: "Mute", exact: true }).focus();
    await clearCalls(page);
    await page.keyboard.press("ArrowRight");
    assert.deepEqual(await keys(page), ["ArrowRight"]);
  });
});

test("a mouse click focuses a control without telling the machine", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.getByRole("button", { name: "Mute" }).click();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
  });
});

test("the video fit from the modes section sets how the picture fills the player box", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const fitOf = () => page.evaluate(() => {
      const root = globalThis.fixture.element.shadowRoot;
      return {
        attribute: root.querySelector(".root").getAttribute("data-fit"),
        video: getComputedStyle(root.querySelector("video")).objectFit,
        canvas: getComputedStyle(root.querySelector("canvas")).objectFit,
      };
    });
    assert.deepEqual(await fitOf(), { attribute: "contain", video: "contain", canvas: "contain" });
    await update(page, { modes: { video_fit: "cover" } });
    assert.deepEqual(await fitOf(), { attribute: "cover", video: "cover", canvas: "cover" });
    await update(page, { modes: { video_fit: "stretch" } });
    assert.deepEqual(await fitOf(), { attribute: "stretch", video: "fill", canvas: "fill" });
    await update(page, { modes: { video_fit: "contain" } });
    assert.deepEqual(await fitOf(), { attribute: "contain", video: "contain", canvas: "contain" });
  });
});

test("the video fill from the modes section paints the box behind the picture", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const fillOf = () => page.evaluate(() => {
      const root = globalThis.fixture.element.shadowRoot.querySelector(".root");
      return {
        property: root.style.getPropertyValue("--lux-video-fill"),
        background: getComputedStyle(root).backgroundColor,
      };
    });
    await update(page, { modes: { video_fill_color: "#336699", video_fill_mode: "solid" } });
    assert.deepEqual(await fillOf(), { property: "#336699", background: "rgb(51, 102, 153)" });
    await update(page, { modes: { video_fill_color: "{player.video.backdrop}" } });
    assert.equal((await fillOf()).property, "var(--lux-player-video-backdrop)");
    await update(page, { modes: { video_fill_color: "not a colour" } });
    assert.equal((await fillOf()).property, "");
  });
});

test("Tab goes to the machine only while the chrome is hidden", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await update(page, { modes: { chrome_visible: false } });
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("Tab");
    assert.deepEqual(await keys(page), ["Tab"]);
    await update(page, { modes: { chrome_visible: true } });
    await clearCalls(page);
    await page.keyboard.press("Tab");
    assert.deepEqual(await keys(page), []);
  });
});

test("changing a token custom property restyles the player without a reload", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const button = page.getByRole("button", { name: "Play" });
    const read = () => button.evaluate((node) => getComputedStyle(node).backgroundColor);
    const before = await read();
    await page.evaluate(() => document.documentElement.style.setProperty("--lux-player-button-background", "rgb(255, 0, 0)"));
    assert.equal(await read(), "rgb(255, 0, 0)");
    assert.notEqual(before, "rgb(255, 0, 0)");
    await page.evaluate(() => document.documentElement.style.setProperty("--lux-player-seekbar-played", "rgb(0, 255, 0)"));
    assert.equal(await page.locator("lux-player [part=seekbar-played]").evaluate((node) => getComputedStyle(node).backgroundColor), "rgb(0, 255, 0)");
    await page.evaluate(() => document.documentElement.style.removeProperty("--lux-player-button-background"));
    assert.equal(await read(), before);
  });
});

test("the minimum target token resizes the play button without a reload", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const button = page.getByRole("button", { name: "Play" });
    const size = () => button.evaluate((node) => {
      const { width, height } = node.getBoundingClientRect();
      return { width, height };
    });
    const before = await size();
    await page.evaluate(() => document.documentElement.style.setProperty("--lux-target-minimum", "64px"));
    assert.deepEqual(await size(), { width: 64, height: 64 });
    assert.notEqual(before.width, 64);
    assert.notEqual(before.height, 64);
    await page.evaluate(() => document.documentElement.style.removeProperty("--lux-target-minimum"));
    assert.deepEqual(await size(), before);
  });
});

test("part selectors from the page style the player", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.addStyleTag({ content: "lux-player::part(play-button) { border-top-width: 7px; border-top-style: solid; }" });
    assert.equal(await page.getByRole("button", { name: "Play" }).evaluate((node) => getComputedStyle(node).borderTopWidth), "7px");
  });
});

test("slotted overlays render above the surface", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate(() => {
      const badge = document.createElement("div");
      badge.slot = "overlay";
      badge.id = "badge";
      badge.textContent = "Sponsored";
      globalThis.fixture.element.append(badge);
    });
    assert.equal(await page.locator("#badge").isVisible(), true);
  });
});

test("every control has an accessible name and the player is a labelled group", async () => {
  await withPlayer({}, { settings: defaults, state: { ...playing, tracks: [] } }, async (page) => {
    await fixture(page, ({ player }) => {
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 0 }];
      player.emit("loadedmetadata");
    });
    const names = await page.evaluate(() => {
      const root = globalThis.fixture.element.shadowRoot;
      return [...root.querySelectorAll("button, input")].filter((node) => !node.hidden && node.getClientRects().length > 0)
        .map((node) => node.getAttribute("aria-label"));
    });
    assert.ok(names.length >= 7);
    assert.ok(names.every((name) => typeof name === "string" && name.length > 0), JSON.stringify(names));
    const snapshot = await page.locator("lux-player").ariaSnapshot();
    assert.match(snapshot, /group "Media player"/);
    assert.match(snapshot, /button "Play"/);
    assert.match(snapshot, /slider "Seek"/);
    assert.match(snapshot, /slider "Volume"/);
  });
});

test("announcements are spoken once, politely or assertively", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await update(page, { announcements: { queue: [{ sequence: 1, key: "announce.play", args: {}, politeness: "polite" }] } });
    assert.equal(await page.locator("lux-player .sr-only[aria-live=polite]").textContent(), "Playing");
    await fixture(page, ({ element }) => { element.shadowRoot.querySelector(".sr-only[aria-live=polite]").textContent = "spoken"; });
    await update(page, { announcements: { queue: [{ sequence: 1, key: "announce.play", args: {}, politeness: "polite" }] } });
    assert.equal(await page.locator("lux-player .sr-only[aria-live=polite]").textContent(), "spoken");
    await update(page, { announcements: { queue: [{ sequence: 2, key: "announce.error", args: { code: 4001 }, politeness: "assertive" }] } });
    assert.equal(await page.locator("lux-player [aria-live=assertive]").textContent(), "Playback error 4001");
    assert.equal(await page.locator("lux-player .sr-only[aria-live=polite]").textContent(), "spoken");
  });
});

async function setPlayerWidth(page, width, tier) {
  await fixture(page, ({ element }, value) => { element.style.width = `${value}px`; }, width);
  await page.waitForFunction((name) => {
    const root = globalThis.fixture.element.shadowRoot.querySelector("[part=root]");
    const widths = ["compact", "small", "narrow", "minimal"];
    return widths.findLast((width) => root.hasAttribute(`data-width-${width}`)) === name;
  }, tier);
}

test("player width removes controls at each strict threshold and keeps a thin progress line", async () => {
  await withPlayer({}, { settings: defaults, state: playing, sections: { position: 20_000_000 }, init: streamVideo }, async (page) => {
    const player = page.locator("lux-player");
    const bar = player.locator("[part=controls]");
    const pip = player.locator("[part~=pip-button]");
    const volume = player.getByRole("slider", { name: "Volume" });
    const play = player.getByRole("button", { name: "Play" });
    const full = player.getByRole("button", { name: "Full screen" });
    for (const [width, tier] of [[620, undefined], [619, "compact"], [480, "compact"], [479, "small"],
      [340, "small"], [339, "narrow"], [240, "narrow"], [239, "minimal"], [200, "minimal"], [620, undefined]]) {
      await setPlayerWidth(page, width, tier);
      assert.equal(await pip.isVisible(), width >= 620);
      assert.equal(await volume.isVisible(), width >= 340);
      assert.equal(await player.getByRole("button", { name: "Settings" }).isVisible(), width >= 240);
      assert.equal(await player.getByRole("slider", { name: "Seek" }).isVisible(), width >= 240);
      assert.equal(await full.isVisible(), true);
      assert.equal(await play.isVisible(), true);
      const time = player.locator("[part=time]");
      assert.equal(await time.isVisible(), width >= 340);
      assert.equal(await time.textContent(), width >= 480 ? "0:20 / 1:40" : "0:20");
      const { height } = await player.locator("[part=seekbar-track]").boundingBox();
      if (width < 240) {
        assert.equal(height, 3);
        assert.equal(await bar.getByRole("button", { name: "Play" }).count(), 0);
      }
    }
    await setPlayerWidth(page, 619, "compact");
    await update(page, { focus: { target: "settings", edges: [
      { id: "settings", up: null, down: null, left: null, right: "pip" },
      { id: "pip", up: null, down: null, left: "settings", right: "fullscreen" },
    ] } });
    await page.keyboard.press("ArrowRight");
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.getAttribute("data-control")), "fullscreen");
  });
});

test("entering the minimal width cancels a finger scrub before hiding the seek control", async () => {
  await withTouchedSeekBar(async (page) => {
    const seekbar = page.locator("lux-player [part=seekbar]");
    const { x, y, width, height } = await seekbar.boundingBox();
    const pointer = {
      pointerId: 7, pointerType: "touch", isPrimary: true, button: 0,
      clientX: x + width * 0.25, clientY: y + height / 2,
    };
    await seekbar.dispatchEvent("pointerdown", pointer);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25"]);
    await setPlayerWidth(page, 239, "minimal");
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_CANCEL"]);
    assert.equal(await seekbar.getAttribute("data-finger-scrub"), null);
    await seekbar.dispatchEvent("pointerup", pointer);
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_CANCEL"]);
  });
});

test("the minimal width cancels wheel scrubbing and leaves the progress strip passive", async () => {
  await withTouchedSeekBar(async (page) => {
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }]), [true]);
    await setPlayerWidth(page, 239, "minimal");
    assert.deepEqual(await scrubbed(page), ["SCRUB_BEGIN 0.25", "SCRUB_MOVE 0.35", "SCRUB_CANCEL"]);
    await clearCalls(page);
    assert.deepEqual(await scrollSeekBar(page, [{ x: -0.1 }, { momentum: true }]), [false, false]);
    assert.deepEqual(await scrubbed(page), []);
  });
});

test("settings retain focus through compact resizing and can activate moved controls", async () => {
  await withPlayer({}, { settings: defaults, state: playing, init: streamVideo }, async (page) => {
    const root = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        { id: "speed", label_key: "menu.speed", kind: "submenu", selected: false, children: [] },
      ],
    };
    await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
    const active = () => fixture(page, ({ element }) => element.shadowRoot.activeElement?.textContent);
    assert.equal(await active(), "Speed");
    await setPlayerWidth(page, 480, "compact");
    const menu = page.locator("lux-player [part=menu]");
    const outer = await page.locator("lux-player [part=root]").boundingBox();
    const floating = await menu.boundingBox();
    assert.ok(floating.y >= outer.y && floating.y + floating.height <= outer.y + outer.height);
    assert.equal(floating.width, 286);
    assert.equal(outer.x + outer.width - floating.x - floating.width, 16);
    assert.equal(outer.y + outer.height - floating.y - floating.height, 10);
    const close = page.getByRole("button", { name: "Close" });
    const floatingClose = await close.boundingBox();
    assert.equal(floating.x + floating.width - floatingClose.x - floatingClose.width, 14);
    assert.equal(floatingClose.y - floating.y, 14);
    assert.ok(floatingClose.width >= 44 && floatingClose.height >= 44);
    assert.equal(await active(), "Speed");
    await page.keyboard.press("Tab");
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.getAttribute("aria-label")), "Close");
    await page.keyboard.press("Tab");
    assert.equal(await active(), "Speed");
    await setPlayerWidth(page, 479, "small");
    const box = await menu.boundingBox();
    const playerBox = await page.locator("lux-player [part=root]").boundingBox();
    assert.deepEqual(box, playerBox);
    assert.equal(await active(), "Speed");
    await page.keyboard.press("Tab");
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.getAttribute("aria-label")), "Close");
    await page.keyboard.press("Tab");
    assert.equal(await active(), "Speed");
    await page.keyboard.press("ArrowDown");
    assert.equal(await active(), "Picture in picture");
    await clearCalls(page);
    await page.keyboard.press("Enter");
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 10 }]]);
    await setPlayerWidth(page, 339, "narrow");
    assert.equal(await active(), "Picture in picture");
    await page.keyboard.press("ArrowDown");
    assert.equal(await active(), "Mute");
    await setPlayerWidth(page, 239, "minimal");
    assert.equal(await active(), "Mute");
    assert.equal(await close.isVisible(), true);
    const mute = await page.getByRole("menuitemcheckbox", { name: "Mute" }).boundingBox();
    const minimal = await menu.boundingBox();
    assert.ok(mute.y >= minimal.y && mute.y + mute.height <= minimal.y + minimal.height, JSON.stringify({ mute, minimal }));
    await clearCalls(page);
    await page.keyboard.press("Space");
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 3 }]]);
    await clearCalls(page);
    await close.click();
    assert.deepEqual(await intents(page), [["OPEN_MENU", {}]]);
    await setPlayerWidth(page, 620);
    assert.equal(await active(), "Speed");
    assert.equal(await page.getByRole("menuitemcheckbox").count(), 0);
  });
});

test("the controls match their compact layout goldens on either side of each width", { skip: browserName !== "chromium" }, async () => {
  const context = { reducedMotion: "reduce", colorScheme: "dark", deviceScaleFactor: 1 };
  const sections = { position: 20_000_000, buffered: [[0, 50_000_000]], volume: 0.4 };
  await withPlayer(context, { settings: defaults, state: playing, sections, init: streamVideo }, async (page) => {
    for (const [width, tier] of [[620, undefined], [619, "compact"], [480, "compact"], [479, "small"],
      [340, "small"], [339, "narrow"], [240, "narrow"], [239, "minimal"]]) {
      await setPlayerWidth(page, width, tier);
      await fixture(page, ({ element }, value) => { element.style.height = `${value * 9 / 16}px`; }, width);
      const file = resolve(repositoryRoot, `test/web/ui_width/${width}.png`);
      await compareControlScreenshot(page, file, process.env.LUX_UPDATE_WIDTH_GOLDENS === "1");
    }
  });
});

test("compact seek feedback scales on both sides and clears the statistics overlay", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, async (state) => {
      const { ThemeStage } = await import("/web/theme_stage.mjs");
      const root = state.element.shadowRoot.querySelector("[part=root]");
      state.seekStage = new ThemeStage({
        document, root, icon: () => ({
          view_box: [0, 0, 24, 24],
          nodes: [{ element: "svg", parent: null }, { element: "circle", parent: 0, attributes: { cx: "12", cy: "12", r: "8" } }],
        }),
      });
    });
    const feedback = page.locator("lux-player .seek-feedback");
    for (const [width, tier, size, centre, depth] of [[619, "compact", 62, 0.20, 0.50], [479, "small", 56, 0.20, 0.41],
      [339, "narrow", 40, 0.20, 0.41], [239, "minimal", 40, 0.17, 0.46]]) {
      await setPlayerWidth(page, width, tier);
      const player = await page.locator("lux-player [part=root]").boundingBox();
      for (const mirrored of [true, false]) {
        await fixture(page, ({ seekStage }, back) => {
          seekStage.release("seek");
          seekStage.targets("seek", { mirrored: back }, "icon");
        }, mirrored);
        const box = await feedback.boundingBox();
        assert.equal(box.width, size);
        assert.equal(box.height, size);
        assert.ok(Math.abs(box.x + size / 2 - player.x - width * (mirrored ? centre : 1 - centre)) < 1);
        assert.ok(Math.abs(box.y + size / 2 - player.y - player.height * depth) < 1);
      }
    }
    await setPlayerWidth(page, 479, "small");
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    assert.equal(await feedback.isHidden(), true);
    const statistics = page.locator("lux-player [part=stats]");
    await statistics.focus();
    await setPlayerWidth(page, 239, "minimal");
    assert.equal(await statistics.isHidden(), true);
    assert.equal(await feedback.isVisible(), true);
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement?.dataset.control), "play_pause");
    await setPlayerWidth(page, 479, "small");
    assert.equal(await statistics.isVisible(), true);
  });
});

test("the settings menu renders the menu section with nested levels and sends picks", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const root = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        {
          id: "audio", label_key: "menu.audio", kind: "submenu", selected: false, children: [
            { id: "audio:1", label_key: "menu.literal", label_args: { text: "English" }, kind: "choice", selected: true, children: [] },
            { id: "audio:2", label_key: "menu.literal", label_args: { text: "Deutsch" }, kind: "choice", selected: false, children: [] },
          ],
        },
        {
          id: "quality", label_key: "menu.quality", kind: "submenu", selected: false, children: [
            { id: "quality:auto", label_key: "menu.quality.auto", kind: "choice", selected: true, children: [] },
          ],
        },
        { id: "captions", label_key: "menu.literal", label_args: { text: "Captions" }, kind: "toggle", selected: true, children: [] },
      ],
    };
    assert.equal(await page.getByRole("menu").count(), 0);
    await update(page, { menu: { open: true, path: [], highlighted: 1, root }, controlsOverrides: { menuOpen: true } });
    assert.equal(await page.getByRole("menu").count(), 1);
    assert.equal(await page.getByRole("menu").getAttribute("aria-label"), "Settings");
    assert.deepEqual(await page.getByRole("menuitem").allTextContents(), ["Audio", "Quality"]);
    assert.equal(await page.getByRole("menuitemcheckbox", { name: "Captions" }).getAttribute("aria-checked"), "true");
    assert.equal(await page.getByRole("menuitem", { name: "Audio" }).getAttribute("aria-haspopup"), "menu");
    assert.equal(await page.locator("lux-player [part~=settings-button]").getAttribute("aria-expanded"), "true");
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement.textContent), "Quality");
    await page.getByRole("menuitem", { name: "Audio" }).click();
    assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 0 }]);

    await update(page, { menu: { open: true, path: [0], highlighted: 0, root } });
    assert.deepEqual(await page.getByRole("menuitemradio").allTextContents(), ["English", "Deutsch"]);
    assert.equal(await page.getByRole("menuitemradio", { name: "English" }).getAttribute("aria-checked"), "true");
    assert.equal(await page.getByRole("menuitemradio", { name: "Deutsch" }).getAttribute("aria-checked"), "false");
    assert.equal(await page.getByRole("menu").getAttribute("aria-label"), "Audio");
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement.textContent), "English");
    await page.getByRole("menuitemradio", { name: "Deutsch" }).click();
    assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 1 }]);
    await page.getByRole("button", { name: /Audio/ }).click();
    assert.deepEqual((await intents(page)).at(-1), ["MENU_BACK", {}]);

    await update(page, { focus: { target: "settings" }, menu: { open: false, path: [], highlighted: 0, root } });
    assert.equal(await page.getByRole("menu").count(), 0);
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.activeElement.getAttribute("data-control")), "settings");
  });
});

test("a menu label with an unknown key falls back to the key", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const root = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        { id: "x", label_key: "menu.unknown_entry", kind: "choice", selected: false, children: [] },
      ],
    };
    await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
    assert.deepEqual(await page.getByRole("menuitemradio").allTextContents(), ["menu.unknown_entry"]);
  });
});

test("a click on the surface closes an open menu instead of toggling playback", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const root = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        { id: "quality", label_key: "menu.quality", kind: "submenu", selected: false, children: [] },
      ],
    };
    await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
    await page.locator("lux-player [part=surface]").click({ position: { x: 20, y: 20 } });
    assert.deepEqual(await intents(page), [["BACK", {}]]);
  });
});

test("captions and speed choices come from the shared settings menu", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const root = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        {
          id: "captions", label_key: "menu.captions", kind: "submenu", selected: false, children: [
            { id: "captions:off", label_key: "menu.captions.off", kind: "choice", selected: true, children: [] },
            { id: "captions:track:en", label_key: "menu.literal", label_args: { text: "English" }, kind: "choice", selected: false, children: [] },
          ],
        },
        {
          id: "speed", label_key: "menu.speed", kind: "submenu", selected: false, children: [
            { id: "speed:1", label_key: "menu.speed.normal", kind: "choice", selected: true, children: [] },
            { id: "speed:1.5", label_key: "menu.literal", label_args: { text: "1.5×" }, kind: "choice", selected: false, children: [] },
          ],
        },
      ],
    };
    assert.equal(await page.locator("[part~=captions-button], [part~=speed-button], [part~=chrome-menu]").count(), 0);

    await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
    assert.deepEqual(await page.getByRole("menuitem").allTextContents(), ["Captions", "Speed"]);
    await page.getByRole("menuitem", { name: "Captions" }).click();
    assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 0 }]);

    await update(page, { menu: { open: true, path: [0], highlighted: 0, root } });
    assert.equal(await page.getByRole("menuitemradio", { name: "Off" }).getAttribute("aria-checked"), "true");
    await fixture(page, ({ element }) => { element.labels = { captions: "Subtitles", captionsOff: "None", speed: "Playback speed" }; });
    assert.equal(await page.getByRole("menu", { name: "Subtitles" }).count(), 1);
    assert.equal(await page.getByRole("menuitemradio", { name: "None" }).getAttribute("aria-checked"), "true");
    await page.getByRole("menuitemradio", { name: "English" }).click();
    assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 1 }]);

    await update(page, { menu: { open: true, path: [1], highlighted: 0, root } });
    assert.equal(await page.getByRole("menu", { name: "Playback speed" }).count(), 1);
    assert.equal(await page.getByRole("menuitemradio", { name: "Normal" }).getAttribute("aria-checked"), "true");
    await page.getByRole("menuitemradio", { name: "1.5×" }).press("Space");
    assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 1 }]);
    assert.equal(await fixture(page, ({ player }) => player.playbackRate), 1);

    await fixture(page, ({ element }) => { element.labels = {}; });
    await update(page, { menu: { open: true, path: [0], highlighted: 0, root } });
    assert.equal(await page.getByRole("menu", { name: "Captions" }).count(), 1);
    await fixture(page, ({ element }) => { element.lang = "ru"; });
    assert.equal(await page.getByRole("menu", { name: "Субтитры" }).count(), 1);
    await fixture(page, ({ element }) => { element.labels = { captions: "Captions" }; });
    assert.equal(await page.getByRole("menu", { name: "Captions" }).count(), 1);
  });
});

test("the caption shortcut goes to the shared UI without changing track mode locally", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ player }) => {
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 0 }];
      player.emit("loadedmetadata");
    });
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("c");
    await page.keyboard.press("Shift+C");
    assert.deepEqual(await keys(page), ["c", "Shift", "c"]);
    assert.equal(await fixture(page, ({ player }) => player.tracks[0].mode), 0);
  });
});

const captionDocument = {
  version: 1, showing: 1, safe_area: { inset_percent: 0 }, avoid_controls: true,
  preferences: {
    enabled: null, font_family: null, font_size_scale: null, text_color: null, text_opacity: null,
    background_color: null, background_opacity: null, window_color: null, window_opacity: null,
    edge_style: null, position_offset_percent: null,
  },
  cues: [{
    id: "1", start_us: 0, end_us: 5000000, region: null, writing_mode: "horizontal", direction: "ltr",
    text_align: "centre", placement: "flow",
    box: {
      horizontal: { from: "start", anchor: "centre", unit: "percent", offset: 50, extent: 100 },
      vertical: { from: "end", anchor: "end", unit: "lines", offset: 0, extent: null },
    },
    fade_in_us: 0, fade_out_us: 0, font_size_basis_height: 0, ruby: null,
    runs: [{
      text: "Hello", voice: "", language: "", classes: [], bold: false, italic: false, underline: false,
      font_family: null, font_size: 0, colour: null,
    }],
  }],
  bitmap_cues: [],
};

test("the finger seek preview stays clear of captions and hides them in a narrow player", {
  skip: browserName !== "chromium" && "Requires Chromium touch event injection",
}, async () => {
  await withPlayer({ viewport: { width: 800, height: 450 }, hasTouch: true }, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate((document) => {
      globalThis.fixture.element.captionsFactory = () => ({
        take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
        read: () => document,
      });
    }, captionDocument);
    await fixture(page, ({ element, player }) => {
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
      player.emit("loadedmetadata");
    });
    await update(page, { menu: {}, modes: { chrome_visible: true } });
    await page.locator("lux-player [data-caption-cue]").waitFor({ state: "attached" });
    const box = await page.locator("lux-player [part=seekbar-track]").boundingBox();
    const point = (fraction) => ({
      x: Math.round(box.x + box.width * fraction), y: Math.round(box.y + box.height / 2),
    });
    const session = await page.context().newCDPSession(page);
    const touch = (type, ...touchPoints) => session.send("Input.dispatchTouchEvent", { type, touchPoints });
    const measureGap = () => page.evaluate(() => {
      const root = globalThis.fixture.element.shadowRoot;
      const cue = root.querySelector("[data-caption-cue]").getBoundingClientRect();
      const preview = root.querySelector(".scrub-time").getBoundingClientRect();
      return Math.max(cue.left - preview.right, preview.left - cue.right, cue.top - preview.bottom, preview.top - cue.bottom);
    });
    try {
      await touch("touchStart", { id: 1, ...point(0.25) });
      await touch("touchMove", { id: 1, ...point(0.65) });
      assert.ok(await measureGap() >= 5, "caption and time preview stay at least 5 px apart");
      await fixture(page, ({ element }) => { element.style.width = "360px"; });
      await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=root]").hasAttribute("data-width-small"));
      assert.equal(await page.locator("lux-player [part=captions]").evaluate((node) => getComputedStyle(node).visibility), "hidden");
      await touch("touchEnd");
    } finally {
      await session.detach();
    }
  });
});

test("a control bar that paints no surface still occupies the bounds of its controls", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate((document) => {
      globalThis.fixture.element.captionsFactory = () => ({
        take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
        read: () => document,
      });
    }, captionDocument);
    await fixture(page, ({ element, player }) => {
      const bar = element.shadowRoot.querySelector("[part=controls]");
      bar.style.setProperty("background", "transparent");
      bar.style.setProperty("padding", "0");
      const mute = bar.querySelector("[data-control=mute]");
      const centre = bar.getBoundingClientRect().left + bar.clientWidth / 2;
      const button = mute.getBoundingClientRect();
      mute.style.translate = (centre - button.left - button.width / 2) + "px";
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
      player.emit("loadedmetadata");
    });
    await update(page, { menu: {}, modes: { chrome_visible: true } });
    await page.locator("lux-player [data-caption-cue]").waitFor({ state: "attached" });
    const measure = () => fixture(page, ({ element }) => {
      const root = element.shadowRoot;
      const frame = root.querySelector("[part=captions]").getBoundingClientRect();
      const cue = root.querySelector("[data-caption-cue]").getBoundingClientRect();
      const controls = [...root.querySelectorAll("[part=controls] :is(button, .seekbar, .volume:not([data-volume-popup]), .time)")]
        .map((node) => node.getBoundingClientRect()).filter((box) => box.width > 0 && box.height > 0);
      const home = { left: (frame.left + frame.right - cue.width) / 2, right: (frame.left + frame.right + cue.width) / 2,
        top: frame.bottom - cue.height, bottom: frame.bottom };
      const row = controls.filter((box) => box.bottom > home.top && box.top < home.bottom)
        .sort((a, b) => a.left - b.left);
      return {
        covered: row.some((box) => box.right > home.left && box.left < home.right),
        gap: Math.max(...row.slice(1).map((box, index) => box.left - row[index].right)),
        width: cue.width,
        top: Math.min(...controls.map((box) => box.top)),
        bottom: cue.bottom,
        shift: (cue.left + cue.right - frame.left - frame.right) / 2,
      };
    });
    const start = await measure();
    assert.ok(start.covered, "a control covers the caption's own place");
    assert.ok(start.gap > start.width, "the caption would fit between two controls of the row");
    await page.waitForFunction(() => {
      const root = globalThis.fixture.element.shadowRoot;
      const tops = [...root.querySelectorAll("[part=controls] :is(button, .seekbar, .volume:not([data-volume-popup]), .time)")]
        .map((node) => node.getBoundingClientRect()).filter((box) => box.width > 0 && box.height > 0)
        .map((box) => box.top);
      return root.querySelector("[data-caption-cue]").getBoundingClientRect().bottom <= Math.min(...tops) + 0.5;
    });
    const settled = await measure();
    assert.ok(Math.abs(settled.shift) < 0.5, `the caption moved ${settled.shift}px sideways`);
  });
});

test("the captions layer paints cues only while a text track is showing and keeps them clear of the controls", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate((document) => {
      const calls = { take: 0, read: 0 };
      globalThis.captionCalls = calls;
      globalThis.fixture.element.captionsFactory = () => ({
        take: () => {
          calls.take += 1;
          return { changed: true, version: 1, showing: 1, cueCount: 1 };
        },
        read: () => {
          calls.read += 1;
          return document;
        },
      });
    }, captionDocument);
    await fixture(page, ({ player }) => {
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 0 }];
      player.emit("loadedmetadata");
    });
    const cue = page.locator("lux-player [data-caption-cue]");
    assert.equal(await cue.count(), 0);
    assert.deepEqual(await page.evaluate(() => globalThis.captionCalls), { take: 0, read: 0 });
    await fixture(page, ({ player }) => { player.tracks[0].mode = 2; });
    await update(page, { menu: {} });
    await cue.waitFor({ state: "attached" });
    assert.equal(await cue.textContent(), "Hello");
    const geometry = () => page.evaluate(() => {
      const root = globalThis.fixture.element.shadowRoot;
      return {
        cue: root.querySelector("[data-caption-cue]").getBoundingClientRect().bottom,
        controls: root.querySelector("[part=controls]").getBoundingClientRect().top,
        layer: root.querySelector("[part=captions]").getBoundingClientRect().bottom,
      };
    });
    await update(page, { modes: { chrome_visible: true } });
    await page.waitForFunction(() => {
      const root = globalThis.fixture.element.shadowRoot;
      return root.querySelector("[data-caption-cue]").getBoundingClientRect().bottom <=
        root.querySelector("[part=controls]").getBoundingClientRect().top + 1;
    });
    const raised = await geometry();
    assert.ok(raised.cue <= raised.controls + 1);
    await update(page, { modes: { chrome_visible: false } });
    await fixture(page, ({ element }) => { element.style.width = "480px"; });
    await page.waitForFunction((previousBottom) => {
      const root = globalThis.fixture.element.shadowRoot;
      const cue = root.querySelector("[data-caption-cue]").getBoundingClientRect().bottom;
      const frame = root.querySelector("[part=captions]").getBoundingClientRect();
      return frame.bottom < previousBottom && Math.abs(cue - frame.bottom) < 0.02;
    }, raised.layer);
    const resting = await fixture(page, ({ element }) => {
      const root = element.shadowRoot;
      const frame = root.querySelector("[part=captions]").getBoundingClientRect();
      const cue = root.querySelector("[data-caption-cue]").getBoundingClientRect();
      const overlay = document.createElement("div");
      overlay.slot = "overlay";
      Object.assign(overlay.style, { position: "absolute", inset: "0" });
      const empty = document.createElement("div");
      Object.assign(empty.style, { position: "absolute", inset: "0", backgroundColor: "rgb(255 0 0 / 0)" });
      const button = document.createElement("button");
      button.textContent = "i";
      Object.assign(button.style, { position: "absolute", appearance: "none", background: "none", border: "0",
        padding: "0", textAlign: "center", width: "36px", left: `${cue.right - frame.left - 4}px`,
        top: `${cue.top - frame.top}px`, height: `${cue.height}px` });
      overlay.append(empty, button);
      element.append(overlay);
      return { x: cue.x, y: cue.y };
    });
    await page.waitForFunction(({ x, y }) => {
      const cue = globalThis.fixture.element.shadowRoot.querySelector("[data-caption-cue]").getBoundingClientRect();
      return Math.abs(cue.x - (x - 4)) < 0.1 && Math.abs(cue.y - y) < 0.1;
    }, resting);
    await fixture(page, ({ player }) => { player.tracks[0].mode = 0; });
    await update(page, { menu: {} });
    await cue.waitFor({ state: "detached" });
    const idle = await page.evaluate(() => ({ ...globalThis.captionCalls }));
    await page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    assert.deepEqual(await page.evaluate(() => ({ ...globalThis.captionCalls })), idle);
  });
});

test("picture-in-picture suspension and detaching the player stop the captions layer", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate((document) => {
      globalThis.fixture.element.captionsFactory = () => ({
        take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
        read: () => document,
      });
    }, captionDocument);
    await fixture(page, ({ player }) => {
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
      player.emit("loadedmetadata");
    });
    const cue = page.locator("lux-player [data-caption-cue]");
    await cue.waitFor({ state: "attached" });
    await update(page, { modes: { pip: { suspended: true, held: false, restore: "inline", captions_mirrored: false } } });
    await cue.waitFor({ state: "detached" });
    await update(page, { modes: { pip: { suspended: false, held: false, restore: "inline", captions_mirrored: false } } });
    await cue.waitFor({ state: "attached" });
    assert.equal(await fixture(page, ({ element }) => element.captionLayer !== null), true);
    await fixture(page, ({ element }) => { element.detachPlayer(); });
    assert.equal(await fixture(page, ({ element }) => element.captionLayer), null);
    assert.equal(await cue.count(), 0);
  });
});

test("caption mirroring effects drive one native track on the video and only while enabled", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate((document) => {
      globalThis.fixture.element.captionsFactory = () => ({
        take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
        read: () => document,
      });
    }, { ...captionDocument, cues: captionDocument.cues.map((cue) => ({ ...cue, track: 0 })) });
    await fixture(page, ({ player }) => {
      player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
      player.emit("loadedmetadata");
    });
    const state = () => page.evaluate(() => {
      const video = globalThis.fixture.element.shadowRoot.querySelector("video");
      return [...video.textTracks].map((track) => ({
        mode: track.mode,
        kind: track.kind,
        cues: [...(track.cues ?? [])].map((cue) => [cue.id, cue.startTime, cue.endTime, cue.text]),
      }));
    });
    assert.deepEqual(await state(), []);
    await fixture(page, ({ ui }) => { ui.emitEffect({ kind: 5, sequence: 1, presentation: 0, enabled: true, text: "" }); });
    assert.deepEqual(await state(), [{ mode: "showing", kind: "captions", cues: [["0:1", 0, 5, "Hello"]] }]);
    await fixture(page, ({ ui }) => { ui.emitEffect({ kind: 5, sequence: 2, presentation: 0, enabled: false, text: "" }); });
    assert.deepEqual(await state(), [{ mode: "disabled", kind: "captions", cues: [] }]);
    await fixture(page, ({ ui }) => { ui.emitEffect({ kind: 5, sequence: 3, presentation: 0, enabled: true, text: "" }); });
    assert.deepEqual(await state(), [{ mode: "showing", kind: "captions", cues: [["0:1", 0, 5, "Hello"]] }]);
    await fixture(page, ({ element }) => { element.detachPlayer(); });
    assert.deepEqual(await state(), [{ mode: "disabled", kind: "captions", cues: [] }]);
  });
});

const playbackReport = {
  session: "7f3a91c2", version: "1.0.0", startup: 0.84, stalls: 2, stalledTime: 3.2, switches: 4, dropped: 3,
  presented: 1853, chosen: false,
  video: { width: 1920, height: 1080, fps: 29.97, range: "HDR10", codec: "AV1", codecString: "av01.0.08M.10" },
  audio: { language: "en", codec: "AAC", codecString: "mp4a.40.2" },
  points: [{ age: 0.2, buffer: 28.4, bandwidth: 14200000, quality: 8000000, dropped: 1, latency: null, stalled: false },
    { age: 10.2, buffer: 0, bandwidth: null, quality: 8000000, dropped: 0, latency: null, stalled: true }],
};

async function withReport(options, body, extra = {}) {
  await withPlayer(options, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ element, player }, { report, patch }) => {
      const calls = [];
      element.detachPlayer();
      player.reportCalls = calls;
      player.setPlaybackReportEnabled = (enabled) => { calls.push(enabled); };
      player.getPlaybackReport = () => report;
      player.audioTracks = [{ enabled: true, label: "Original" }];
      Object.assign(player, patch);
      element.attachPlayer(player);
      globalThis.copied = [];
      Object.defineProperty(globalThis.navigator, "clipboard", {
        configurable: true, value: { writeText: async (text) => { globalThis.copied.push(text); } },
      });
    }, { report: playbackReport, patch: extra });
    await body(page);
  });
}

const panelRows = (page) => fixture(page, ({ element }) => [...element.shadowRoot.querySelectorAll("[part=stats] dt")]
  .map((term) => [term.textContent, term.nextElementSibling.textContent]));

async function copiedText(page) {
  await page.locator("lux-player [part~=stats-copy-button]").click();
  return page.evaluate(() => globalThis.copied.at(-1));
}

test("the statistics overlay shows the designed rows and graphs and copies integrator extras", async () => {
  await withReport({}, async (page) => {
    assert.equal(await page.locator("lux-player [part=stats]").isVisible(), false);
    assert.equal(await page.locator("lux-player [part~=stats-button]").count(), 0);
    assert.deepEqual(await fixture(page, ({ player }) => player.reportCalls), [true]);
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await fixture(page, ({ element }) => { element.statsExtras = { "WASM variant": "single" }; });
    assert.deepEqual(await panelRows(page), [
      ["Video", "1920 × 1080, 29.97 fps"],
      ["Quality", "Auto, limited by player size"],
      ["Codec", "AV1, HDR10 (av01.0.08M.10)"],
      ["Audio", "Original, AAC"],
      ["Stalls", "2, 3.2 s"],
      ["Quality changes", "4"],
      ["Dropped", "3 of 1,856 frames"],
      ["Decoder", "–"],
      ["Time to start", "0.8 s"],
      ["Lux", "1.0.0, 7f3a91c2"],
    ]);
    const panel = page.locator("lux-player [part=stats]");
    assert.equal(await panel.locator(".stats-plot").count(), 3);
    assert.equal(await panel.locator(".stats-label").first().innerText(), "Buffer\n28.4 s\nStall");
    assert.equal(await panel.locator(".stats-stall").count(), 1);
    assert.equal(await panel.locator(".stats-bar").count(), 1);
    const plot = await panel.locator(".stats-plot").first().boundingBox();
    assert.deepEqual([Math.round(plot.width), Math.round(plot.height)], [232, 38]);
    await page.mouse.move(plot.x + plot.width * (50 / 60), plot.y + plot.height / 2);
    assert.equal(await panel.locator(".stats-axis").innerText(), "-60 s\n-10 s\nnow");
    assert.equal(await panel.locator(".stats-label").first().innerText(), "Buffer\n0.0 s\nStall");
    await page.mouse.move(2, 2);
    assert.equal(await panel.locator(".stats-graphs").getAttribute("data-reading"), null);
    const copied = await copiedText(page);
    for (const line of [/^Video: 1920 × 1080, 29\.97 fps$/m, /^Network: 14\.2 Mbit\/s$/m, /^Buffer: 28\.4 s ahead$/m,
      /^Display: 1280×720$/m, /^Capped at: 720p \(display\)$/m, /^WASM variant: single$/m]) {
      assert.match(copied, line);
    }
    await page.locator("lux-player [part~=stats-close-button]").click();
    assert.equal(await panel.isVisible(), false);
    assert.equal(await fixture(page, ({ element }) => element.statsVisible), false);
  });
});

test("an upright phone keeps the graphs below the numbers", async () => {
  await withReport({ viewport: { width: 430, height: 760 } }, async (page) => {
    await fixture(page, ({ element }) => {
      element.style.width = "390px";
      element.style.height = "693px";
      element.statsVisible = true;
    });
    const panel = page.locator("lux-player [part=stats]");
    await panel.waitFor();
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=root]")
      .hasAttribute("data-width-small"));
    const root = await page.locator("lux-player [part=root]").boundingBox();
    const box = await panel.boundingBox();
    assert.deepEqual([box.x - root.x, box.y - root.y, box.width].map(Math.round), [10, 10, 370]);
    const plots = await panel.locator(".stats-plot").evaluateAll((nodes) => nodes.map((node) => {
      const { width, height } = node.getBoundingClientRect();
      return [Math.round(width), Math.round(height)];
    }));
    assert.deepEqual(plots, [[322, 26], [322, 26], [322, 26]]);
    const labels = (await panelRows(page)).map(([label]) => label);
    assert.deepEqual(labels.filter((label) => ["Network", "Buffer"].includes(label)), []);
    const controls = page.locator("lux-player .controls");
    assert.equal(await controls.isVisible(), true);
    assert.ok(box.y + box.height <= (await controls.boundingBox()).y);
  });
});

test("a player under 480 wide fills itself with the numbers and drops the graphs", async () => {
  await withReport({ viewport: { width: 400, height: 225 } }, async (page) => {
    await fixture(page, ({ element }) => { element.style.width = "400px"; element.statsVisible = true; });
    const panel = page.locator("lux-player [part=stats]");
    await panel.waitFor();
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("[part=root]")
      .hasAttribute("data-width-small"));
    const root = await page.locator("lux-player [part=root]").boundingBox();
    const box = await panel.boundingBox();
    assert.deepEqual([box.x, box.y, box.width, box.height].map(Math.round),
      [root.x, root.y, root.width, root.height].map(Math.round));
    assert.equal(await panel.locator(".stats-graphs").isVisible(), false);
    const labels = (await panelRows(page)).map(([label]) => label);
    assert.deepEqual(labels.filter((label) => ["Network", "Buffer"].includes(label)), ["Network", "Buffer"]);
    assert.equal(await page.locator("lux-player .controls").isVisible(), false);
    await page.locator("lux-player [part~=stats-close-button]").click();
    assert.equal(await panel.isVisible(), false);
  });
});

test("the statistics buttons take the size and place the design gives them", async () => {
  for (const [width, height, expected] of [
    [960, 540, { close: [22, 22, 8, 8], copy: [22, 22, 8, 42] }],
    [400, 225, { close: [22, 22, 14, 12], copy: [22, 22, 14, 48] }],
  ]) {
    await withReport({ viewport: { width, height } }, async (page) => {
      await fixture(page, ({ element }, [wide, tall]) => {
        element.style.width = `${wide}px`;
        element.style.height = `${tall}px`;
        element.statsVisible = true;
      }, [width, height]);
      await page.waitForFunction((small) => globalThis.fixture.element.shadowRoot.querySelector("[part=root]")
        .hasAttribute("data-width-small") === small, width < 480);
      const placed = await fixture(page, ({ element }) => {
        const edge = element.shadowRoot.querySelector("[part=stats]").getBoundingClientRect();
        return Object.fromEntries(["close", "copy"].map((name) => {
          const box = element.shadowRoot.querySelector(`[part~=stats-${name}-button]`).getBoundingClientRect();
          return [name, [box.width, box.height, edge.right - box.right, box.top - edge.top].map(Math.round)];
        }));
      });
      assert.deepEqual(placed, expected, `${width}`);
    });
  }
});

test("with statistics turned off the player collects nothing", async () => {
  await withReport({}, async (page) => {
    assert.deepEqual(await fixture(page, ({ player }) => player.reportCalls), [true]);
    await fixture(page, ({ element, player }) => {
      player.settings["ui.statistics.enabled"] = false;
      element.statsVisible = true;
    });
    assert.deepEqual(await fixture(page, ({ player }) => player.reportCalls), [true, false]);
    assert.equal(await page.locator("lux-player [part=stats]").isVisible(), false);
  });
});

test("the copied statistics hold the decoding probes the player reports", async () => {
  await withReport({}, async (page) => {
    const probeLines = async () => (await copiedText(page)).split("\n").filter((line) => /decoding|^Décodage/.test(line));
    const show = (probes) => fixture(page, ({ element, player }, next) => {
      Object.defineProperty(player, "decodingProbes", { configurable: true, get: () => next });
      element.statsExtras = {};
    }, probes);
    const video = { type: "video", contentType: "video/mp4; codecs=\"avc1.640028\"", supported: true, smooth: true, powerEfficient: false };
    const aac = { type: "audio", contentType: "audio/mp4; codecs=\"mp4a.40.2\"", supported: true, smooth: true, powerEfficient: true };
    const eac3 = { type: "audio", contentType: "audio/mp4; codecs=\"ec-3\"", supported: false, smooth: false, powerEfficient: false };
    const decoder = async () => (await panelRows(page)).find(([label]) => label === "Decoder")[1];
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    assert.deepEqual(await probeLines(), []);
    await show([video, aac]);
    assert.equal(await decoder(), "Software");
    assert.deepEqual(await probeLines(), [
      "Video decoding: supported, smooth, not power efficient",
      "Audio decoding: supported, smooth, power efficient",
    ]);
    await show([{ ...video, smooth: false, powerEfficient: true }, eac3]);
    assert.equal(await decoder(), "Hardware");
    assert.deepEqual(await probeLines(), [
      "Video decoding: supported, not smooth, power efficient",
      "Audio decoding: not supported",
    ]);
    await show([video, aac, eac3]);
    assert.deepEqual(await probeLines(), [
      "Video decoding: supported, smooth, not power efficient",
      "Audio decoding: audio/mp4; codecs=\"mp4a.40.2\": supported, smooth, power efficient",
      "Audio decoding: audio/mp4; codecs=\"ec-3\": not supported",
    ]);
    await show([]);
    assert.deepEqual(await probeLines(), []);
    await fixture(page, ({ element, player }) => {
      Object.defineProperty(player, "decodingProbes", {
        configurable: true,
        get: () => {
          throw new Error("disposed");
        },
      });
      element.statsExtras = {};
    });
    assert.deepEqual(await probeLines(), []);
    await fixture(page, ({ element }) => {
      element.labels = { videoDecoding: "Décodage vidéo", decodingSupported: "pris en charge" };
    });
    await show([video]);
    assert.deepEqual(await probeLines(), ["Décodage vidéo: pris en charge, smooth, not power efficient"]);
  });
});

test("loading and buffering are spoken the same with reduced motion", async () => {
  await withPlayer({ reducedMotion: "no-preference" }, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ ui }) => {
      ui.reportContexts = (contexts) => ui.calls.push(["contexts", contexts.motion]);
    });
    const listen = async (first) => {
      await fixture(page, ({ element }) => {
        for (const region of element.shadowRoot.querySelectorAll("[aria-live]")) region.textContent = "";
      });
      const heard = [];
      const steps = [["loading", true], ["playing", false], ["buffering", true], ["playing", false]];
      for (const [index, [phase, spinner]] of steps.entries()) {
        const queue = index === 1 ? [{ sequence: first, key: "announce.play", args: {}, politeness: "polite" }] : [];
        await update(page, { modes: { phase, spinner }, announcements: { queue } });
        const indicator = page.locator("lux-player [part=spinner]");
        heard.push({
          tree: await page.locator("lux-player").ariaSnapshot(),
          indicated: await indicator.isVisible(),
          busy: await indicator.getAttribute("aria-busy"),
          polite: await text(page, ".sr-only[aria-live=polite]"),
          assertive: await text(page, "[aria-live=assertive]"),
        });
      }
      return heard;
    };
    const full = await listen(1);
    await page.emulateMedia({ reducedMotion: "reduce" });
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "contexts" && call[1] === "reduced"));
    const reduced = await listen(2);
    assert.deepEqual(full.map((step) => [step.indicated, step.busy]), [[true, "true"], [false, "false"], [true, "true"], [false, "false"]]);
    assert.equal(full[1].polite, "Playing");
    assert.deepEqual(reduced, full);
  });
});

test("the error panel defers until the ad controls leave", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const panel = page.locator("lux-player [part=error]");
    const skip = page.locator("lux-player [data-control=skip_ad]");
    await fixture(page, ({ ui }) => {
      const controls = ui.section("controls");
      const skipControl = controls.items.find(({ name }) => name === "skip_ad");
      Object.assign(skipControl, { visible: true, enabled: true, focusable: true });
      const modes = ui.section("modes");
      ui.update({ controls, modes: { ...modes, ad: { ...modes.ad, owner: "ui", active: true, skip: "available" } } });
    });
    await skip.waitFor({ state: "visible" });
    const error = { code: 1001, retryable: true };
    await update(page, { modes: { phase: "error", error } });
    assert.equal(await panel.isVisible(), false);
    assert.equal(await skip.isVisible(), true);
    await update(page, { modes: { phase: "error", error, ad: { active: false } } });
    assert.equal(await panel.isVisible(), true);
  });
});

test("the spinner and the error panel come from the modes section", async () => {
  await withPlayer({ viewport: { width: 402, height: 874 }, reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    const spinner = page.locator("lux-player [part=spinner]");
    const panel = page.locator("lux-player [part=error]");
    await update(page, { modes: { phase: "buffering", spinner: false } });
    assert.equal(await spinner.isVisible(), false);
    await update(page, { modes: { phase: "buffering", spinner: true } });
    assert.equal(await spinner.isVisible(), true);
    await update(page, { modes: { phase: "playing", spinner: false } });
    assert.equal(await spinner.isVisible(), false);
    assert.equal(await panel.isVisible(), false);
    await fixture(page, ({ player, element, ui }) => {
      globalThis.errorActions = [];
      const bar = ui.section("seek_bar");
      ui.update({ seek_bar: { ...bar, playhead: { ...bar.playhead, position_us: player.currentTime * 1e6 } } });
      player.load = () => {
        globalThis.errorActions.push("load");
        player.currentTime = 0;
      };
      player.setCurrentTime = (seconds) => { player.currentTime = seconds; };
      player.play = async () => { globalThis.errorActions.push(["play", player.currentTime]); };
      Object.defineProperty(navigator, "clipboard", {
        value: { writeText: async (text) => { globalThis.errorActions.push(text); } },
      });
      element.shadowRoot.querySelector("[data-control=play_pause]").focus();
    });
    const privateMessage = "https://example.test/private/video.mp4?token=secret";
    await update(page, { modes: { phase: "error", error: { code: 1001, retryable: true, message: privateMessage } } });
    assert.equal(await panel.getByRole("heading").textContent(), "Can’t connect");
    assert.match(await panel.innerText(), /Check your connection, then try again\./);
    assert.doesNotMatch(await panel.innerText(), /example|private|token|secret/);
    const retry = panel.getByRole("button", { name: "Try again" });
    assert.equal(await retry.evaluate((node) => node.matches(":focus")), true);
    const retryBox = await retry.boundingBox();
    await page.mouse.click(retryBox.x + retryBox.width / 2, retryBox.y + retryBox.height - 2);
    await panel.getByRole("button", { name: "LUX-1001, copy" }).click();
    assert.deepEqual(await page.evaluate(() => globalThis.errorActions), ["load", ["play", playing.currentTime], "LUX-1001"]);
    assert.equal(await panel.getByRole("button", { name: "LUX-1001, copy" }).textContent(), "Copied");
    await panel.locator("button.error-code").filter({ hasText: /^LUX-1001$/ }).waitFor();
    await fixture(page, ({ player, ui }) => {
      player.settings["live.dvr.enabled"] = false;
      const bar = ui.section("seek_bar");
      ui.update({ seek_bar: { ...bar, live: true, duration_known: false } });
    });
    await retry.click();
    assert.deepEqual(await page.evaluate(() => globalThis.errorActions.slice(-2)), ["load", ["play", 0]]);
    await fixture(page, ({ player }) => { player.settings["live.dvr.enabled"] = true; });
    await retry.click();
    assert.deepEqual(await page.evaluate(() => globalThis.errorActions.slice(-2)), ["load", ["play", playing.currentTime]]);
    await retry.focus();
    for (const [code, title] of [
      [1010, "The service is busy"], [1006, "This video isn’t available"],
      [1002, "You can’t watch this video"], [5001, "This video is protected"],
      [4001, "This device can’t play this video"], [3001, "This video is damaged"],
      [8003, "Something went wrong"], [4003, "Something went wrong"], [9999, "Something went wrong"],
    ]) {
      await update(page, { modes: { phase: "error", error: { code, retryable: false } } });
      assert.equal(await panel.getByRole("heading").textContent(), title);
      assert.equal(await panel.getByRole("button", { name: `LUX-${code}, copy` }).isVisible(), true);
      assert.equal(await panel.getByRole("button", { name: `LUX-${code}, copy` }).evaluate((node) => node.matches(":focus")), true);
      assert.equal(await retry.count(), 0);
    }
    await update(page, { modes: { phase: "idle", error: null } });
    assert.equal(await panel.isVisible(), false);
  });
});

for (const viewport of [{ width: 402, height: 874 }, { width: 1280, height: 800 }]) {
  for (const theme of ["default", "site dark", "site light"]) {
    test(`the error panel is readable at ${viewport.width}px with the ${theme} theme`, async () => {
      const colorScheme = theme === "site dark" ? "dark" : "light";
      await withPlayer({ viewport, colorScheme }, { settings: defaults, state: playing }, async (page) => {
        if (theme !== "default") {
          await page.addStyleTag({ url: `${origin}/site.css` });
          await page.addStyleTag({ url: `${origin}/home.css` });
          await fixture(page, ({ element }, light) => {
            document.documentElement.classList.toggle("light", light);
            document.body.classList.add("home");
            const stage = document.createElement("section");
            stage.className = "stage wrap";
            const frame = document.createElement("div");
            frame.className = "frame";
            const screen = document.createElement("div");
            screen.className = "screen";
            frame.append(screen);
            stage.append(frame);
            document.body.append(stage);
            element.id = "player";
            element.removeAttribute("style");
            screen.append(element);
          }, theme === "site light");
        }
        const controls = page.locator("lux-player [part=controls]");
        const panel = page.getByRole("alert");
        assert.equal(await controls.isVisible(), true);
        await update(page, { modes: { phase: "error", error: { code: 4001, retryable: false } } });
        assert.equal(await controls.isVisible(), false);
        assert.match(await panel.innerText(), /This device can’t play this video/);
        const { background, text } = await panel.evaluate((error) => {
          const canvas = document.createElement("canvas");
          const context = canvas.getContext("2d");
          const rgba = (colour) => {
            context.clearRect(0, 0, 1, 1);
            context.fillStyle = colour;
            context.fillRect(0, 0, 1, 1);
            return Array.from(context.getImageData(0, 0, 1, 1).data, (value) => value / 255);
          };
          const bounds = error.getBoundingClientRect();
          return {
            background: rgba(getComputedStyle(error).backgroundColor),
            text: [...error.querySelectorAll(".error-title, .error-message, .error-code:not([hidden])")].map((node) => {
              const box = node.getBoundingClientRect();
              const topmost = error.getRootNode().elementFromPoint(box.x + box.width / 2, box.y + box.height / 2);
              const contained = box.left >= bounds.left && box.right <= bounds.right &&
                box.top >= bounds.top && box.bottom <= bounds.bottom;
              const style = getComputedStyle(node);
              return { colour: rgba(style.color), opacity: Number(style.opacity), contained, unoccluded: node.contains(topmost) };
            }),
          };
        });
        const lightestBackdrop = background.slice(0, 3).map((channel) =>
          channel * background[3] + 1 - background[3]);
        assert.equal(text.length, 3);
        for (const { colour, opacity, contained, unoccluded } of text) {
          assert.equal(contained, true);
          assert.equal(unoccluded, true);
          const alpha = colour[3] * opacity;
          const ratio = contrastRatio([...colour.slice(0, 3), alpha], lightestBackdrop);
          assert.ok(ratio >= 4.5, `contrast ${ratio.toFixed(2)}:1 is below 4.5:1`);
        }
        await update(page, { modes: { phase: "paused", error: null } });
        assert.equal(await panel.isVisible(), false);
        assert.equal(await controls.isVisible(), true);
      });
    });
  }
}

test("an engine fault shows the error panel and survives a stale modes section", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const panel = page.locator("lux-player [part=error]");
    const controls = page.locator("lux-player [part=controls]");
    assert.equal(await panel.isVisible(), false);
    assert.equal(await controls.isVisible(), true);
    await fixture(page, ({ player }) => {
      player.faulted = true;
      player.dispatchEvent(new CustomEvent("error", {
        detail: { type: "error", sequence: 0n, currentTime: NaN, duration: NaN, error: { code: 3, luxCode: 8003 } }
      }));
    });
    assert.match(await panel.innerText(), /Something went wrong/);
    assert.equal(await controls.isVisible(), false);
    await update(page, { modes: { phase: "playing", chrome_visible: true, spinner: true, error: null } });
    assert.match(await panel.innerText(), /Something went wrong/);
    assert.equal(await controls.isVisible(), false);
    assert.equal(await page.locator("lux-player [part=spinner]").isVisible(), false);
  });
});

test("chrome visibility, picture-in-picture suspension and the ad band come from the modes section", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const controls = page.locator("lux-player [part=controls]");
    const hidden = () => page.evaluate(() => getComputedStyle(globalThis.fixture.element.shadowRoot.querySelector("[part=controls]")).visibility === "hidden");
    await update(page, { modes: { chrome_visible: false } });
    await page.waitForFunction(() => getComputedStyle(globalThis.fixture.element.shadowRoot.querySelector("[part=controls]")).visibility === "hidden");
    assert.equal(await controls.isVisible(), false);
    await update(page, { modes: { chrome_visible: true } });
    assert.equal(await hidden(), false);
    await update(page, { modes: { pip: { suspended: true, held: false, restore: "inline", captions_mirrored: false } } });
    await page.waitForFunction(() => getComputedStyle(globalThis.fixture.element.shadowRoot.querySelector("[part=controls]")).visibility === "hidden");
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector(".root").hasAttribute("data-pip-suspended")), true);
    await update(page, { modes: { pip: { suspended: false, held: false, restore: "inline", captions_mirrored: false } } });
    assert.equal(await hidden(), false);
    const ad = { active: true, owner: "ui", skip: "waiting", phase: "playing", provider_owns_skip: false, show_countdown: true, show_pod_position: true, countdown_seconds: 3, pod_index: 1, pod_size: 2 };
    await update(page, { modes: { ad } });
    assert.match(await text(page, "[part=ad-band]"), /Ad 1 of 2\s*Skip in 3 seconds/);
    await update(page, { modes: { ad: { ...ad, active: false } } });
    assert.equal(await page.locator("lux-player [part=ad-band]").isVisible(), false);
  });
});

test("no timer is created for any interface behaviour", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate(() => {
      globalThis.timers = [];
      for (const name of ["setTimeout", "setInterval"]) {
        const original = globalThis[name];
        globalThis[name] = (...args) => {
          globalThis.timers.push(name);
          return original(...args);
        };
      }
    });
    await page.locator("lux-player [part=root]").hover();
    await page.mouse.move(30, 30);
    await page.mouse.move(60, 60);
    await page.getByRole("button", { name: "Play" }).click();
    await page.keyboard.press("ArrowRight");
    await update(page, { modes: { chrome_visible: false } });
    await update(page, { modes: { chrome_visible: true, spinner: true } });
    await fixture(page, ({ player }) => { player.emit("timeupdate"); player.emit("pause"); });
    assert.deepEqual(await page.evaluate(() => globalThis.timers), []);
  });
});

test("the shared UI hears about each change of the input", async () => {
  await withPlayer({ hasTouch: true }, { settings: defaults, state: playing }, async (page) => {
    const used = async () => (await rawIntents(page)).filter(([kind]) => kind === "USE_INPUT").map(([, { argument }]) => argument);
    const surface = page.locator("lux-player [part=surface]");
    await surface.hover({ position: { x: 20, y: 20 } });
    await surface.hover({ position: { x: 40, y: 30 } });
    assert.deepEqual(await used(), [0]);
    await clearCalls(page);
    await surface.tap({ position: { x: 60, y: 40 } });
    const kinds = (await rawIntents(page)).map(([kind]) => kind);
    assert.ok(kinds.indexOf("USE_INPUT") < kinds.indexOf("TOGGLE_CONTROLS"), JSON.stringify(kinds));
    assert.deepEqual(await used(), [1]);
    await page.waitForTimeout(100);
    await surface.hover({ position: { x: 90, y: 50 } });
    assert.deepEqual(await used(), [1, 0]);
  });
});

test("pointer input over the player sends activity and pins the controls", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.locator("lux-player [part=surface]").hover({ position: { x: 20, y: 20 } });
    assert.ok((await rawIntents(page)).some(([kind]) => kind === "POINTER_ACTIVITY"));
    await clearCalls(page);
    await page.getByRole("button", { name: "Play" }).hover();
    const sent = (await rawIntents(page)).map(([kind]) => kind);
    assert.ok(sent.includes("POINTER_ENTERED"), JSON.stringify(sent));
    await clearCalls(page);
    await page.locator("lux-player [part=surface]").hover({ position: { x: 20, y: 20 } });
    assert.ok((await rawIntents(page)).some(([kind]) => kind === "POINTER_LEFT"));
  });
});

test("leaving the player has its own pointer signal from picture, button and seek line", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const surface = page.locator("lux-player [part=surface]");
    const button = page.getByRole("button", { name: "Play" });
    const seek = page.locator("lux-player [part=seekbar]");
    for (const target of [surface, button, seek]) {
      await target.hover();
      await clearCalls(page);
      await page.mouse.move(1, 1);
      const sent = (await rawIntents(page)).map(([kind]) => kind);
      assert.ok(sent.includes("POINTER_LEFT_PLAYER"), JSON.stringify(sent));
      await clearCalls(page);
      await surface.hover({ position: { x: 20, y: 20 } });
      assert.ok((await rawIntents(page)).some(([kind]) => kind === "POINTER_ENTERED_PLAYER"));
    }
    await page.getByRole("button", { name: "Mute" }).hover();
    await page.getByRole("slider", { name: "Volume" }).hover();
    await clearCalls(page);
    await page.mouse.move(1, 1);
    assert.ok((await rawIntents(page)).some(([kind]) => kind === "POINTER_LEFT_PLAYER"));
  });
});

test("a mouse seek released outside reports the player boundary after the drag", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const seek = await page.locator("lux-player [part=seekbar]").boundingBox();
    await page.mouse.move(seek.x + seek.width / 2, seek.y + seek.height / 2);
    await page.mouse.down();
    await page.mouse.move(1, 1);
    await clearCalls(page);
    await page.mouse.up();
    const sent = (await rawIntents(page)).map(([kind]) => kind);
    assert.ok(sent.includes("POINTER_LEFT_PLAYER"), JSON.stringify(sent));
    assert.ok(sent.includes("SCRUB_END") || sent.includes("SEEK_TO_FRACTION"), JSON.stringify(sent));
  });
});

test("a mouse volume drag reports leaving only after release outside", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const mute = page.getByRole("button", { name: "Mute" });
    await mute.hover();
    await expanded(mute, true);
    const volume = page.getByRole("slider", { name: "Volume" });
    const box = await volume.boundingBox();
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.down();
    await clearCalls(page);
    await page.mouse.move(1, 1);
    assert.ok(!(await rawIntents(page)).some(([kind]) => kind === "POINTER_LEFT_PLAYER"));
    await page.mouse.up();
    assert.ok((await rawIntents(page)).some(([kind]) => kind === "POINTER_LEFT_PLAYER"));
  });
});

test("a captured drag that returns to the player does not report a leave", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const seek = await page.locator("lux-player [part=seekbar]").boundingBox();
    const point = [seek.x + seek.width / 2, seek.y + seek.height / 2];
    await page.mouse.move(...point);
    await page.mouse.down();
    await clearCalls(page);
    await page.mouse.move(1, 1);
    await page.mouse.move(...point);
    await page.mouse.up();
    assert.ok(!(await rawIntents(page)).some(([kind]) => kind === "POINTER_LEFT_PLAYER"));
  });
});

test("the cursor hides with the controls and returns on mouse movement or leaving", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    const surface = page.locator("lux-player [part=surface]");
    const root = page.locator("lux-player [part=root]");
    const cursor = () => surface.evaluate((node) => getComputedStyle(node).cursor);
    await surface.hover({ position: { x: 20, y: 20 } });
    await update(page, { modes: { chrome_visible: false } });
    assert.equal(await cursor(), "none");
    await update(page, { modes: { notice: { code: 3001, sequence: 1 } } });
    const notice = page.locator("lux-player [part=notice]");
    assert.notEqual(await notice.evaluate((node) => getComputedStyle(node).cursor), "none");
    assert.notEqual(await page.locator("lux-player [part=notice-close]").evaluate((node) => getComputedStyle(node).cursor), "none");
    await update(page, { modes: { notice: null } });
    await update(page, { modes: { chrome_visible: true } });
    assert.equal(await cursor(), "none");
    await surface.hover({ position: { x: 40, y: 30 } });
    assert.notEqual(await cursor(), "none");
    await update(page, { modes: { chrome_visible: false } });
    await page.mouse.move(1, 1);
    assert.equal(await root.getAttribute("data-cursor-hidden"), null);
    await update(page, { modes: { chrome_visible: true } });
    await update(page, { modes: { chrome_visible: false } });
    await page.evaluate(() => window.dispatchEvent(new Event("blur")));
    assert.equal(await root.getAttribute("data-cursor-hidden"), null);
    await update(page, { modes: { chrome_visible: true } });
    await update(page, { modes: { chrome_visible: false } });
    await page.locator("lux-player").evaluate((element) => element.remove());
    assert.equal(await root.count(), 0);
  });
});

test("a click on the surface toggles playback with a fine pointer and the controls on a touch device", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.locator("lux-player [part=surface]").click({ position: { x: 20, y: 20 } });
    assert.ok((await intents(page)).some(([kind]) => kind === "TOGGLE_PLAY"));
  });
  await withPlayer({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true }, { settings: defaults, state: playing }, async (page) => {
    await page.evaluate(() => document.documentElement.setAttribute("data-lux-density", "phone"));
    const play = page.getByRole("button", { name: "Play" });
    await play.tap();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 1 }]]);
    await clearCalls(page);
    await page.locator("lux-player [part=surface]").tap({ position: { x: 12, y: 12 } });
    assert.deepEqual(await intents(page), [["TOGGLE_CONTROLS", {}]]);
    const box = await play.boundingBox();
    assert.ok(box.width >= 47.9 && box.height >= 47.9, JSON.stringify(box));
  });
});

for (const [device, pointer, width, height, setting, input, expected] of [
  ["phone", "coarse", 390, 844, ["phone"], "touch", -1],
  ["tablet", "coarse", 820, 1180, ["tablet"], "touch", -1],
  ["tablet with phone-only setting", "coarse", 820, 1180, ["phone"], "touch", null],
  ["desktop", "fine", 1440, 900, ["desktop"], "mouse", -1],
  ["TV", "none", 1920, 1080, ["tv"], "mouse", -1],
  ["touchscreen laptop with default settings", "fine", 1440, 900, undefined, "touch", -1],
  ["touchscreen laptop using its mouse", "fine", 1440, 900, undefined, "mouse", null],
  ["coarse-primary laptop using its mouse", "hybrid", 1440, 900, ["desktop"], "mouse", -1],
  ["coarse-primary laptop using touch", "hybrid", 1440, 900, ["tablet"], "touch", -1],
  ["phone with seeking disabled", "coarse", 390, 844, [], "touch", null],
]) {
  test(`surface double tap uses the configured device classes on a ${device}`, async () => {
    await withPlayer({}, {
      settings: { ...defaults, "ui.double_tap_seek.devices": setting },
      state: playing,
    }, async (page) => {
      await page.evaluate(({ pointer, width, height }) => {
        const matchMedia = window.matchMedia.bind(window);
        window.matchMedia = (query) => {
          if (query === "(pointer: coarse)") {
            return Object.assign(new EventTarget(), { matches: pointer === "coarse" || pointer === "hybrid" });
          }
          if (query === "(any-pointer: fine)") {
            return Object.assign(new EventTarget(), { matches: pointer === "fine" || pointer === "hybrid" });
          }
          if (query === "(any-pointer: none)") {
            return Object.assign(new EventTarget(), { matches: pointer === "none" });
          }
          return matchMedia(query);
        };
        Object.defineProperties(screen, { width: { value: width }, height: { value: height } });
        const { element, player } = globalThis.fixture;
        element.player = null;
        element.player = player;
      }, { pointer, width, height });
      await page.evaluate((pointerType) => {
        const surface = globalThis.fixture.element.shadowRoot.querySelector("[part=surface]");
        const rect = surface.getBoundingClientRect();
        for (const timeStamp of [100, 200]) {
          const tap = new PointerEvent("click", {
            bubbles: true, pointerType, detail: 1, clientX: rect.x + 16, clientY: rect.y + 16,
          });
          Object.defineProperty(tap, "timeStamp", { value: timeStamp });
          surface.dispatchEvent(tap);
        }
      }, input);
      assert.deepEqual((await intents(page)).filter(([kind]) => kind === "SEEK_STEPS"),
        expected === null ? [] : [["SEEK_STEPS", input === "touch"
          ? { argument: expected, value: 1 } : { argument: expected }]]);
    });
  });
}

test("touchscreen double tap on the right seeks forward with real pointer events", async () => {
  await withPlayer({ viewport: { width: 390, height: 844 }, hasTouch: true }, { settings: defaults, state: playing }, async (page) => {
    const node = page.locator("lux-player [part=surface]");
    await node.evaluate((surface) => {
      globalThis.surfaceEvents = [];
      for (const kind of ["pointerup", "touchend", "click"]) {
        surface.addEventListener(kind, (event) => globalThis.surfaceEvents.push({
          kind, pointerType: event.pointerType, detail: event.detail, time: event.timeStamp,
        }));
      }
    });
    const surface = await node.boundingBox();
    await page.touchscreen.tap(surface.x + surface.width * 0.75, surface.y + 24);
    await page.touchscreen.tap(surface.x + surface.width * 0.75, surface.y + 24);
    assert.deepEqual(await intents(page), [["TOGGLE_CONTROLS", {}], ["SEEK_STEPS", { argument: 1, value: 1 }]],
      JSON.stringify(await page.evaluate(() => globalThis.surfaceEvents)));
  });
});

test("touch skips use the outer 35 percent and send the visibility from the first tap", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing, sections: { phase: "playing" } }, async (page) => {
    const tap = (fraction, timeStamp) => fixture(page, ({ element }, point) => {
      const surface = element.shadowRoot.querySelector(".surface");
      const rect = surface.getBoundingClientRect();
      const event = new PointerEvent("click", {
        bubbles: true, pointerType: "touch", detail: 1,
        clientX: rect.left + point.fraction * rect.width, clientY: rect.top + 24,
      });
      Object.defineProperty(event, "timeStamp", { value: point.timeStamp });
      surface.dispatchEvent(event);
    }, { fraction, timeStamp });
    let time = 100;
    for (const [fraction, step, visible] of [
      [.34, -1, false], [.35, 0, true], [.5, 0, false], [.65, 0, true], [.66, 1, true],
    ]) {
      await update(page, { modes: { chrome_visible: visible } });
      await clearCalls(page);
      await tap(fraction, time);
      await update(page, { modes: { chrome_visible: !visible } });
      await tap(fraction, time + 319);
      assert.deepEqual(await intents(page), [
        ["TOGGLE_CONTROLS", {}],
        step === 0 ? ["TOGGLE_CONTROLS", {}] : ["SEEK_STEPS", { argument: step, value: visible ? 1 : -1 }],
      ]);
      time += 1000;
    }
  });
});

for (const eventType of ["loadstart", "emptied"]) {
  test(`surface seeking starts a new tap pair after ${eventType}`, async () => {
    await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
      await fixture(page, ({ element, player }, type) => {
        const surface = element.shadowRoot.querySelector("[part=surface]");
        const rect = surface.getBoundingClientRect();
        const tap = (timeStamp) => {
          const event = new PointerEvent("click", {
            bubbles: true, pointerType: "touch", detail: 1, clientX: rect.x + 16, clientY: rect.y + 16,
          });
          Object.defineProperty(event, "timeStamp", { value: timeStamp });
          surface.dispatchEvent(event);
        };
        tap(100);
        player.emit(type);
        tap(200);
        tap(250);
      }, eventType);
      assert.deepEqual(await intents(page), [
        ["TOGGLE_CONTROLS", {}], ["TOGGLE_CONTROLS", {}], ["SEEK_STEPS", { argument: -1, value: 1 }],
      ]);
    });
  });
}

test("surface seeking drops a tap pair when a press is cancelled or settings change", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await page.locator("lux-player [part=surface]").evaluate((surface) => {
      const rect = surface.getBoundingClientRect();
      const tap = (timeStamp) => {
        const event = new PointerEvent("click", {
          bubbles: true, pointerType: "touch", detail: 1, clientX: rect.x + 16, clientY: rect.y + 16,
        });
        Object.defineProperty(event, "timeStamp", { value: timeStamp });
        surface.dispatchEvent(event);
      };
      tap(100);
      surface.dispatchEvent(new PointerEvent("pointercancel", { bubbles: true, pointerType: "touch" }));
      tap(200);
      globalThis.fixture.player.settings["ui.double_tap_seek.devices"] = [];
      tap(250);
    });
    assert.deepEqual(await intents(page), Array.from({ length: 3 }, () => ["TOGGLE_CONTROLS", {}]));
  });
});

test("a presentation request enters fullscreen from the gesture and the change is reported", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ element }) => {
      globalThis.effects = [];
      element.addEventListener("uieffect", (event) => globalThis.effects.push(event.detail.kind));
    });
    await page.getByRole("button", { name: "Full screen" }).evaluate((node) => {
      node.addEventListener("click", () => globalThis.fixture.ui.emitEffect({ kind: 0, sequence: 1, presentation: 1, enabled: false, text: "" }), { once: true });
    });
    await page.getByRole("button", { name: "Full screen" }).click();
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "FULLSCREEN"));
    assert.deepEqual(await page.evaluate(() => globalThis.effects), [0]);
    await fixture(page, ({ ui }) => { ui.emitEffect({ kind: 0, sequence: 2, presentation: 0, enabled: false, text: "" }); });
    await page.waitForFunction(() => document.fullscreenElement === null);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "INLINE"));
  });
});

test("a presentation request that the browser refuses reports the unchanged mode and other effects are forwarded", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ element }) => {
      globalThis.effects = [];
      element.requestFullscreen = () => Promise.reject(new Error("denied"));
      element.addEventListener("uieffect", (event) => globalThis.effects.push(event.detail));
    });
    await fixture(page, ({ ui }) => {
      ui.emitEffect({ kind: 0, sequence: 1, presentation: 1, enabled: false, text: "" });
      ui.emitEffect({ kind: 2, sequence: 2, presentation: 0, enabled: false, text: "share" });
    });
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation"));
    assert.deepEqual(await fixture(page, ({ ui }) => ui.calls.filter((call) => call[0] === "presentation")), [["presentation", "INLINE"]]);
    assert.deepEqual((await page.evaluate(() => globalThis.effects)).map((effect) => [effect.kind, effect.text]), [[0, ""], [2, "share"]]);
  });
});

test("the player locale follows the lang attribute and mirrors right-to-left languages", async () => {
  await withPlayer({}, { settings: defaults, attributes: "src=\"https://media.example/a.m3u8\" controls lang=\"ru\"", state: playing }, async (page) => {
    const label = await page.locator("lux-player [part~=play-button]").getAttribute("aria-label");
    const expected = await page.evaluate(async () => (await import("/web/generated/ui_strings.mjs")).uiStrings["control.play"].ru);
    assert.equal(label, expected);
    assert.notEqual(label, "Play");
    await fixture(page, ({ element }) => { element.setAttribute("lang", "ar-XB"); });
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector("[part=root]").getAttribute("dir")), "rtl");
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element.shadowRoot.querySelector("[part=bar]")).direction), "rtl");
    assert.match(await page.locator("lux-player [part~=play-button]").getAttribute("aria-label"), /^\[.*\]$/);
  });
});

test("changing the player language updates controls, an open menu and its announcement during playback", async () => {
  await withPlayer({}, {
    settings: defaults,
    attributes: "src=\"https://media.example/a.m3u8\" controls lang=\"en\"",
    state: playing,
  }, async (page) => {
    const root = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        {
          id: "captions", label_key: "menu.captions", kind: "submenu", selected: false, children: [
            { id: "captions:off", label_key: "menu.captions.off", kind: "choice", selected: true, children: [] },
          ],
        },
      ],
    };
    await update(page, {
      menu: { open: true, path: [], highlighted: 0, root },
      announcements: { queue: [{ sequence: 1, key: "announce.pause", args: {}, politeness: "polite" }] },
    });

    const expected = (key, locale) => page.evaluate(async ({ stringKey, language }) => {
      const { uiStrings } = await import("/web/generated/ui_strings.mjs");
      return uiStrings[stringKey][language];
    }, { stringKey: key, language: locale });
    const assertLocale = async (locale) => {
      for (const [control, key] of [
        ["play_pause", "control.play"],
        ["mute", "control.mute"],
        ["volume", "control.volume"],
        ["settings", "control.settings"],
        ["fullscreen", "control.fullscreen"],
      ]) {
        assert.equal(
          await page.locator(`lux-player [data-control="${control}"]`).getAttribute("aria-label"),
          await expected(key, locale),
        );
      }
      assert.equal(
        await page.getByRole("menuitem", { name: await expected("menu.captions", locale) }).count(),
        1,
      );
      assert.equal(
        await page.locator('lux-player [role=status][aria-live="polite"]').textContent(),
        await expected("announce.pause", locale),
      );
    };

    await assertLocale("en");
    for (const locale of ["es", "ca"]) {
      await fixture(page, ({ element }, language) => element.setAttribute("lang", language), locale);
      await assertLocale(locale);
    }

    await fixture(page, ({ element }) => element.setAttribute("lang", "ar-XB"));
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector("[part=root]").getAttribute("dir")), "rtl");
    await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
    await assertLocale("ar-XB");

    await fixture(page, ({ element }) => element.setAttribute("lang", "en"));
    assert.equal(await fixture(page, ({ element }) => element.shadowRoot.querySelector("[part=root]").getAttribute("dir")), "ltr");
    await update(page, { menu: { open: true, path: [], highlighted: 0, root } });
    await assertLocale("en");
    assert.equal(await fixture(page, ({ player }) => player.currentTime), playing.currentTime);
    assert.equal(await fixture(page, ({ player }) => player.src), "https://media.example/a.m3u8");
  });
});

async function compareControlScreenshot(page, file, updateGolden = process.env.LUX_UPDATE_RTL_GOLDENS === "1") {
  const actual = await page.locator("lux-player").screenshot({ animations: "disabled" });
  if (updateGolden) {
    await writeFile(file, actual);
    return;
  }
  const expected = await readFile(file);
  const changedFraction = await page.evaluate(async ([reference, capture]) => {
    async function pixels(encoded) {
      const image = new Image();
      image.src = `data:image/png;base64,${encoded}`;
      await image.decode();
      const canvas = document.createElement("canvas");
      canvas.width = image.width;
      canvas.height = image.height;
      const context = canvas.getContext("2d");
      context.drawImage(image, 0, 0);
      return context.getImageData(0, 0, canvas.width, canvas.height);
    }
    const [before, after] = await Promise.all([pixels(reference), pixels(capture)]);
    if (before.width !== after.width || before.height !== after.height) {
      return 1;
    }
    let changed = 0;
    for (let i = 0; i < before.data.length; i += 4) {
      if ([0, 1, 2].some((c) => Math.abs(before.data[i + c] - after.data[i + c]) > 40)) {
        changed++;
      }
    }
    return changed / (before.width * before.height);
  }, [expected.toString("base64"), actual.toString("base64")]);
  assert.ok(changedFraction < 0.03, `${file}: ${(changedFraction * 100).toFixed(2)}% changed pixels`);
}

for (const [language, trackLabel] of [["ar", "العربية"], ["he", "עברית"]]) {
  test(`the ${language} player paints and seeks from the selected end of the control bar`, async () => {
    const sections = { position: 25_000_000, buffered: [[35_000_000, 65_000_000]], volume: 0.4 };
    const attributes = `controls lang="${language}"`;
    await withPlayer({ reducedMotion: "reduce", colorScheme: "light", deviceScaleFactor: 1 }, { sections, attributes, settings: { "ui.pip.enabled": false } }, async (page) => {
      assert.equal(await fixture(page, ({ ui }) => ui.options.rtl), true);
      await fixture(page, ({ element }) => { element.cueMarkers = [75]; });
      await page.evaluate(() => {
        const { ui } = globalThis.fixture;
        const controls = structuredClone(ui.sections.controls);
        Object.assign(controls.items.find(({ name }) => name === "skip_ad"), { visible: true, enabled: true });
        ui.update({ controls });
      });
      const track = page.locator("[part=seekbar-track]");
      const bar = page.locator("[part=bar]");
      const seek = page.locator("[part=seek]");
      const root = { id: "captions", kind: "submenu", children: [
        { id: language, kind: "choice", label_key: "menu.literal", label_args: { text: trackLabel }, selected: true, children: [] },
      ] };
      for (const mirror of [true, false]) {
        await update(page, { modes: { control_bar_rtl: mirror }, menu: { open: true, path: [], highlighted: 0, root } });
        assert.equal(await bar.evaluate((node) => getComputedStyle(node).direction), mirror ? "rtl" : "ltr");
        const menu = page.getByRole("menuitemradio", { name: trackLabel });
        assert.equal(await menu.evaluate((node) => getComputedStyle(node).direction), "rtl");
        const play = await page.locator("[part~=play-button]").boundingBox();
        const settings = await page.locator("[part~=settings-button]").boundingBox();
        assert.equal(play.x > settings.x, mirror);
        const panel = await page.locator("[part=menu]").boundingBox();
        assert.equal(panel.x < play.x, mirror);
        const box = await track.boundingBox();
        for (const [part, start, end] of [["played", 0, 0.25], ["buffered", 0.35, 0.65], ["marker", 0.75, 0.75]]) {
          const drawn = await page.locator(`[part=seekbar-${part}]`).boundingBox();
          const offset = mirror ? box.x + box.width - drawn.x - drawn.width : drawn.x - box.x;
          assert.ok(Math.abs(offset / box.width - start) < 0.005, part);
          if (part !== "marker") {
            assert.ok(Math.abs(drawn.width / box.width - (end - start)) < 0.005, part);
          }
        }
        if (browserName === "chromium") {
          const file = resolve(repositoryRoot, `test/web/ui_rtl/${language}-${mirror ? "mirror" : "menus-only"}.png`);
          await compareControlScreenshot(page, file);
        }
        const iconTransform = (control) => page.locator(`[data-control=${control}] .icon`).evaluate((node) => getComputedStyle(node).transform);
        assert.equal(await iconTransform("play_pause"), "none");
        assert.equal(await iconTransform("skip_ad"), "none");
        await update(page, { menu: { open: false } });
        await clearCalls(page);
        await page.mouse.click(box.x + 0.8 * box.width, box.y + box.height / 2);
        const [[kind, { value }]] = await intents(page);
        assert.equal(kind, "SEEK_TO_FRACTION");
        assert.ok(Math.abs(value - (mirror ? 0.2 : 0.8)) < 0.01);
        await fixture(page, ({ ui }) => { ui.handledKeys.delete("ArrowRight"); });
        await seek.press("ArrowRight");
        assert.deepEqual((await intents(page)).at(-1), ["SEEK_STEPS", { argument: mirror ? -1 : 1 }]);
      }
    });
  });
}

test("replacing the UI factory recreates the UI and detaching stops event handling", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ element, ui }) => {
      globalThis.fixture.first = ui;
      element.uiFactory = (target, options) => (globalThis.fixture.ui = new (globalThis.fixture.ui.constructor)(target, options));
    });
    assert.equal(await page.evaluate(() => globalThis.fixture.first.disposed), true);
    assert.equal(await page.evaluate(() => globalThis.fixture.ui !== globalThis.fixture.first), true);
    assert.equal(await page.getByRole("button", { name: "Play" }).count(), 1);
    await fixture(page, ({ element, player }) => {
      globalThis.seen = 0;
      element.addEventListener("pause", () => { globalThis.seen += 1; });
      element.detachPlayer();
      player.emit("pause");
    });
    assert.equal(await page.evaluate(() => globalThis.seen), 0);
    assert.equal(await fixture(page, ({ element }) => element.player), null);
  });
});

const iphone = {
  viewport: { width: 390, height: 844 },
  deviceScaleFactor: 3,
  isMobile: true,
  hasTouch: true,
  userAgent: "Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Mobile/15E148 Safari/604.1",
};

const iphoneSafari = () => {
  Object.defineProperty(Document.prototype, "fullscreenEnabled", { get: () => false, configurable: true });
  Object.defineProperty(Document.prototype, "webkitFullscreenEnabled", { get: () => false, configurable: true });
  HTMLVideoElement.prototype.webkitEnterFullscreen = function webkitEnterFullscreen() {};
  delete ScreenOrientation.prototype.lock;
};

const noFullscreen = () => {
  Object.defineProperty(Document.prototype, "fullscreenEnabled", { get: () => false, configurable: true });
  Object.defineProperty(Document.prototype, "webkitFullscreenEnabled", { get: () => false, configurable: true });
  delete HTMLVideoElement.prototype.webkitEnterFullscreen;
};

const setVideoDimensions = (page, width, height) => fixture(page, ({ element }, size) => {
  const video = element.videoElement;
  Object.defineProperty(video, "videoWidth", { get: () => size.width, configurable: true });
  Object.defineProperty(video, "videoHeight", { get: () => size.height, configurable: true });
  video.dispatchEvent(new Event("resize"));
}, { width, height });

const orientationLock = () => {
  window.orientationCalls = [];
  Object.defineProperty(screen.orientation, "lock", {
    value: (type) => {
      window.orientationCalls.push(["lock", type]);
      return Promise.resolve();
    },
    configurable: true,
  });
  Object.defineProperty(screen.orientation, "unlock", {
    value: () => {
      window.orientationCalls.push(["unlock"]);
    },
    configurable: true,
  });
};

const emitPresentation = (page, presentation, sequence) => fixture(page, ({ ui }, effect) => {
  ui.emitEffect(effect);
}, { kind: 0, sequence, presentation, enabled: false, text: "" });
const reported = (page) => fixture(page, ({ ui }) => ui.calls.filter((call) => call[0] === "presentation").map((call) => call[1]));
const recordResizes = (page) => fixture(page, ({ element }) => {
  globalThis.resizes = [];
  element.addEventListener("presentationresize", (event) => globalThis.resizes.push(event.detail));
});
const viewportSize = (page) => page.evaluate(() => ({ width: window.innerWidth, height: window.innerHeight }));
const fullscreenDialog = (page) => page.locator("lux-player .frame dialog");
const setSafeInsets = (page, insets) => fixture(page, ({ element }, values) => {
  for (const shadow of [element.shadowRoot, element.shadowRoot.querySelector(".frame").shadowRoot]) {
    for (const sheet of shadow.adoptedStyleSheets) {
      sheet.replaceSync([...sheet.cssRules].map((rule) => rule.cssText).join("\n")
        .replace(/env\(safe-area-inset-(top|right|bottom|left)\)/g, (_, side) => `${values[side]}px`));
    }
  }
}, insets);

test("element fullscreen is the automatic mode in a browser that has the API and raises one resize per transition", async () => {
  await withPlayer({ viewport: { width: 800, height: 600 } }, { settings: defaults, state: playing }, async (page) => {
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "element");
    await recordResizes(page);
    await page.getByRole("button", { name: "Full screen" }).evaluate((node) => {
      node.addEventListener("click", () => globalThis.fixture.ui.emitEffect({ kind: 0, sequence: 1, presentation: 1, enabled: false, text: "" }), { once: true });
    });
    await page.getByRole("button", { name: "Full screen" }).click();
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    await page.waitForFunction(() => globalThis.resizes.length === 1);
    const entered = (await page.evaluate(() => globalThis.resizes))[0];
    assert.equal(entered.presentation, "fullscreen");
    assert.equal(entered.fullscreenMode, "element");
    assert.deepEqual([entered.width, entered.height], [800, 600]);
    const controls = await page.locator("lux-player [part=controls]").boundingBox();
    assert.ok(controls.y + controls.height <= 600 && controls.y + controls.height > 500, JSON.stringify(controls));
    assert.equal(await page.locator("lux-player [part=controls]").isVisible(), true);
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => document.fullscreenElement === null);
    await page.waitForFunction(() => globalThis.resizes.length === 2);
    assert.equal((await page.evaluate(() => globalThis.resizes))[1].presentation, "inline");
    assert.equal((await page.evaluate(() => globalThis.resizes))[1].width, 640);
    assert.deepEqual(await reported(page), ["FULLSCREEN", "INLINE"]);
  });
});

test("pseudo-fullscreen covers the viewport in the top layer, keeps the controls and restores the page on exit", async () => {
  const config = { settings: { ...defaults, "ui.fullscreen.mode": "pseudo" }, state: playing };
  await withPlayer({ viewport: { width: 700, height: 500 } }, config, async (page) => {
    await page.addStyleTag({ content: "lux-player::part(frame) { --frame-probe: styled; }" });
    await page.evaluate(() => {
      document.documentElement.style.overflow = "scroll";
    });
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "pseudo");
    assert.equal(await page.getByRole("dialog").count(), 0);
    const frameStyled = (node) => getComputedStyle(node).getPropertyValue("--frame-probe").trim();
    const frame = page.locator("lux-player .frame");
    assert.equal(await frame.evaluate(frameStyled), "styled");
    const opener = page.getByRole("button", { name: "Full screen" });
    await opener.focus();
    await recordResizes(page);
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => globalThis.resizes.length === 1);
    assert.deepEqual(await reported(page), ["FULLSCREEN"]);
    assert.equal(await fullscreenDialog(page).evaluate((node) => node.matches(":modal")), true);
    assert.equal(await frame.evaluate(frameStyled), "");
    assert.equal(await fullscreenDialog(page).evaluate(frameStyled), "styled");
    const label = await fixture(page, ({ element }) => element.shadowRoot.querySelector('[part="root"]').getAttribute("aria-label"));
    assert.ok(label);
    assert.equal(await page.getByRole("dialog", { name: label, exact: true }).count(), 1);
    assert.equal(await page.evaluate(() => document.documentElement.style.overflow), "hidden");
    assert.deepEqual(await fullscreenDialog(page).boundingBox(), { x: 0, y: 0, ...(await viewportSize(page)) });
    const resize = (await page.evaluate(() => globalThis.resizes))[0];
    assert.deepEqual([resize.presentation, resize.fullscreenMode, resize.width, resize.height], ["fullscreen", "pseudo", 700, 500]);
    const controls = await page.locator("lux-player [part=controls]").boundingBox();
    assert.ok(controls.y + controls.height <= 500 && controls.y > 250, JSON.stringify(controls));
    assert.equal(await page.locator("lux-player [part=controls]").isVisible(), true);
    assert.equal(await page.evaluate(() => document.fullscreenElement), null);
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => globalThis.resizes.length === 2);
    assert.equal(await fullscreenDialog(page).evaluate((node) => node.open), false);
    assert.equal(await page.evaluate(() => document.documentElement.style.overflow), "scroll");
    assert.equal((await page.evaluate(() => globalThis.resizes))[1].width, 640);
    assert.equal(await opener.evaluate((button) => button.getRootNode().activeElement === button), true);
    assert.deepEqual(await reported(page), ["FULLSCREEN", "INLINE"]);
    assert.equal(await page.getByRole("dialog").count(), 0);
  });
});

test("Escape closes the pseudo-fullscreen dialog and restores keyboard focus with player shortcuts off", async () => {
  const config = { settings: { ...defaults, "ui.fullscreen.mode": "pseudo", "ui.keyboard_shortcuts.enabled": false }, state: playing };
  await withPlayer({ viewport: { width: 700, height: 500 } }, config, async (page) => {
    await page.evaluate(() => {
      const button = document.createElement("button");
      button.id = "opener";
      button.textContent = "Open player";
      document.body.prepend(button);
      button.focus();
    });
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "FULLSCREEN"));
    await page.keyboard.press("Tab");
    assert.equal(await page.evaluate(() => {
      document.querySelector("#opener").focus();
      return document.activeElement === globalThis.fixture.element;
    }), true);
    await page.keyboard.press("Escape");
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "INLINE"));
    assert.equal(await fullscreenDialog(page).evaluate((node) => node.open), false);
    assert.equal(await page.evaluate(() => document.documentElement.style.overflow), "");
    assert.equal(await page.evaluate(() => document.activeElement.id), "opener");
  });
});

test("closing pseudo-fullscreen returns focus to a host overlay button", async () => {
  const config = { settings: { ...defaults, "ui.fullscreen.mode": "pseudo" }, state: playing };
  await withPlayer({ viewport: { width: 700, height: 500 } }, config, async (page) => {
    await fixture(page, ({ element }) => {
      const button = document.createElement("button");
      button.slot = "overlay";
      button.textContent = "Open fullscreen";
      element.append(button);
      button.focus();
    });
    await emitPresentation(page, 1, 1);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "INLINE"));
    assert.equal(await page.getByRole("button", { name: "Open fullscreen" })
      .evaluate((button) => button.getRootNode().activeElement === button), true);
  });
});

test("a playback error keeps the exit control reachable in pseudo-fullscreen", async () => {
  const config = { settings: { ...defaults, "ui.fullscreen.mode": "pseudo" }, state: playing };
  await withPlayer({ viewport: { width: 402, height: 874 } }, config, async (page) => {
    await setVideoDimensions(page, 1280, 720);
    await emitPresentation(page, 1, 1);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    assert.equal(await page.locator("lux-player [part=rotate-hint]").isVisible(), true);
    const error = { code: 4001, retryable: false };
    await update(page, { modes: { phase: "error", error, presentation: "fullscreen", chrome_visible: true } });
    assert.equal(await page.getByRole("alert").isVisible(), true);
    assert.equal(await page.locator("lux-player [part=rotate-hint]").isHidden(), true);
    await page.getByRole("button", { name: "Leave full screen" }).click();
    await fullscreenDialog(page).waitFor({ state: "hidden" });
    assert.equal(await page.getByRole("button", { name: "Leave full screen" }).count(), 0);
    await update(page, { modes: { phase: "error", error, presentation: "inline", chrome_visible: true } });
    await page.locator("lux-player [part=controls]").waitFor({ state: "hidden" });
  });
});

test("the TV error panel gives Retry first focus and keeps fullscreen exit reachable", async () => {
  const settings = { ...defaults, "ui.fullscreen.mode": "pseudo", "ui.spatial_navigation": "on" };
  await withPlayer({ viewport: { width: 700, height: 500 } }, { settings, state: playing, sections: { layout: "tv" } }, async (page) => {
    await emitPresentation(page, 1, 1);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    const error = { code: 1001, retryable: true };
    await update(page, { modes: { phase: "error", error, presentation: "fullscreen" } });
    const panel = page.getByRole("alert");
    const retry = panel.getByRole("button", { name: "Try again" });
    assert.equal(await retry.evaluate((button) => button.matches(":focus")), true);
    const focusedBackground = await retry.evaluate((button) => getComputedStyle(button).backgroundColor);
    assert.equal(await panel.locator("span.error-code").textContent(), "LUX-1001");
    assert.equal(await panel.getByRole("button", { name: "LUX-1001, copy" }).count(), 0);
    await page.keyboard.press("ArrowDown");
    const exit = panel.getByRole("button", { name: "Leave full screen" });
    assert.equal(await exit.evaluate((button) => button.matches(":focus")), true);
    assert.equal(await exit.evaluate((button) => getComputedStyle(button).backgroundColor), focusedBackground);
    assert.notEqual(await retry.evaluate((button) => getComputedStyle(button).backgroundColor), focusedBackground);
    await page.keyboard.press("Enter");
    await fullscreenDialog(page).waitFor({ state: "hidden" });
  });
});

test("the playing video keeps its state while the player enters and leaves pseudo-fullscreen", async () => {
  const config = { settings: { ...defaults, "ui.fullscreen.mode": "pseudo" }, state: playing };
  await withPlayer({ viewport: { width: 700, height: 500 } }, config, async (page) => {
    await fixture(page, ({ element }) => {
      globalThis.removed = 0;
      element.videoElement.addEventListener("emptied", () => { globalThis.removed += 1; });
      element.videoElement.setAttribute("data-keep", "yes");
    });
    await emitPresentation(page, 1, 1);
    await emitPresentation(page, 0, 2);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.isConnected && element.videoElement.getAttribute("data-keep")), "yes");
    assert.equal(await page.evaluate(() => globalThis.removed), 0);
  });
});

test("an upright iPhone turns a wide player sideways in page fullscreen until the phone turns", async () => {
  const settings = { ...defaults, "ui.fullscreen.mode": "pseudo" };
  await withPlayer({ ...iphone, reducedMotion: "reduce" }, { settings, state: playing, init: iphoneSafari }, async (page) => {
    await setVideoDimensions(page, 1280, 720);
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "pseudo");
    await emitPresentation(page, 1, 1);
    const root = page.locator("lux-player .root");
    const turned = page.locator("lux-player .root[data-turned]");
    const hint = page.locator("lux-player [part=rotate-hint]");
    await turned.waitFor();
    assert.deepEqual(await root.boundingBox(), { x: 0, y: 0, width: 390, height: 844 });
    assert.deepEqual(await root.evaluate((node) => [node.clientWidth, node.clientHeight, node.getAnimations().length]), [844, 390, 0]);
    assert.equal(await hint.isHidden(), true);
    const caption = await fixture(page, ({ element }) => {
      const node = document.createElement("span");
      node.slot = "captions";
      node.textContent = "Caption";
      node.style.cssText = "display:block;width:60px;height:12px";
      element.append(node);
      const { width, height } = node.getBoundingClientRect();
      return { width, height };
    });
    assert.deepEqual(caption, { width: 12, height: 60 });
    await page.setViewportSize({ width: 844, height: 390 });
    await turned.waitFor({ state: "detached" });
    assert.deepEqual(await root.boundingBox(), { x: 0, y: 0, width: 844, height: 390 });
    await page.setViewportSize({ width: 390, height: 844 });
    await turned.waitFor();
    await setVideoDimensions(page, 720, 1280);
    await turned.waitFor({ state: "detached" });
    assert.equal(await hint.isHidden(), true);
  });
});

test("the rotate hint text can be replaced when the player stays upright", async () => {
  await withPlayer(iphone, { settings: { ...defaults, "ui.fullscreen.mode": "pseudo" }, state: playing, init: iphoneSafari }, async (page) => {
    await fixture(page, ({ element }) => { element.labels = { rotateHint: "Turn the phone" }; });
    await setVideoDimensions(page, 720, 720);
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "FULLSCREEN"));
    assert.equal(await page.locator("lux-player [part=rotate-hint]").textContent(), "Turn the phone");
  });
});

test("the page fullscreen player grows and turns for 280 ms in both directions", async () => {
  const settings = { ...defaults, "ui.fullscreen.mode": "pseudo" };
  await withPlayer(iphone, { settings, state: playing, init: iphoneSafari }, async (page) => {
    await setVideoDimensions(page, 1280, 720);
    const animations = await fixture(page, async ({ element }) => {
      const root = element.shadowRoot.querySelector(".root");
      const capture = async (change) => {
        await change();
        const animation = root.getAnimations().find(({ effect }) => effect.getKeyframes().some((frame) => frame.rotate));
        const frames = animation.effect.getKeyframes();
        const result = [animation.effect.getTiming().duration, ...frames.map((frame) => frame.rotate)];
        animation.finish();
        return result;
      };
      return [
        await capture(() => element.requestFullscreen()),
        await capture(() => element.exitFullscreen()),
      ];
    });
    assert.deepEqual(animations, [[280, "0deg", "90deg"], [280, "90deg", "0deg"]]);
  });
});

test("a CSS-scaled player keeps seek coordinates through the fullscreen turn", async () => {
  const settings = { ...defaults, "ui.fullscreen.mode": "pseudo" };
  await withPlayer(iphone, { settings, state: playing, init: iphoneSafari, sections: { phase: "playing" } }, async (page) => {
    await scalePlayer(page, .78);
    await setVideoDimensions(page, 1280, 720);
    const samples = await fixture(page, async ({ element, ui }) => {
      const root = element.shadowRoot.querySelector(".root");
      const dialog = element.shadowRoot.querySelector(".frame").shadowRoot.querySelector("dialog");
      dialog.style.transformOrigin = "top left";
      dialog.style.transform = "scale(.78)";
      await element.requestFullscreen();
      const turn = root.getAnimations().find(({ effect }) => effect.getKeyframes().some(({ rotate }) => rotate));
      turn.pause();
      await turn.ready;
      const line = root.querySelector("[part=seekbar]");
      const seek = (fraction) => {
        const box = line.getBoundingClientRect();
        const style = getComputedStyle(root);
        const angle = parseFloat(style.rotate) * Math.PI / 180;
        const offset = (fraction - .5) * line.offsetWidth * .78 * (parseFloat(style.scale) || 1);
        const point = {
          clientX: box.left + box.width / 2 + Math.cos(angle) * offset,
          clientY: box.top + box.height / 2 + Math.sin(angle) * offset,
        };
        for (const type of ["pointerdown", "pointerup"]) {
          line.dispatchEvent(new PointerEvent(type, {
            ...point, bubbles: true, composed: true, pointerType: "touch", pointerId: 7, isPrimary: true, button: 0,
          }));
        }
        return ui.calls.findLast(([, kind]) => kind === "SCRUB_BEGIN")?.[2].value;
      };
      turn.currentTime = 55;
      const duringTurn = seek(.2);
      turn.finish();
      const afterTurn = seek(.8);
      const before = root.getBoundingClientRect();
      await element.exitFullscreen();
      const back = root.getAnimations().find(({ effect }) => effect.getKeyframes().some(({ rotate }) => rotate));
      back.pause();
      await back.ready;
      back.currentTime = 0;
      const start = root.getBoundingClientRect();
      return {
        duringTurn, afterTurn,
        centreShift: Math.hypot(start.left + start.width / 2 - before.left - before.width / 2,
          start.top + start.height / 2 - before.top - before.height / 2),
        longEdgeShift: start.height - before.height,
      };
    });
    assert.ok(Math.abs(samples.duringTurn - .2) < .01, JSON.stringify(samples));
    assert.ok(Math.abs(samples.afterTurn - .8) < .01, JSON.stringify(samples));
    assert.ok(samples.centreShift < .1, JSON.stringify(samples));
    assert.ok(Math.abs(samples.longEdgeShift) < .1, JSON.stringify(samples));
  });
});

test("sideways fullscreen keeps an ad container upright and its own button reachable", async () => {
  const settings = { ...defaults, "ui.fullscreen.mode": "pseudo" };
  await withPlayer({ ...iphone, reducedMotion: "reduce" }, { settings, state: playing, init: iphoneSafari }, async (page) => {
    await setVideoDimensions(page, 1280, 720);
    await emitPresentation(page, 1, 1);
    const turned = page.locator("lux-player .root[data-turned]");
    await turned.waitFor();
    await startAdBreak(page);
    await fixture(page, ({ element }) => {
      element.reportAdEvent({ type: "adbreakstart", providerRendersUi: true, providerOwnsSkip: true });
      const button = document.createElement("button");
      button.textContent = "Ad provider control";
      button.onclick = () => { button.textContent = "Ad control pressed"; };
      element.adContainer.append(button);
    });
    await turned.waitFor({ state: "detached" });
    await page.getByRole("button", { name: "Ad provider control" }).click();
    assert.equal(await page.getByRole("button", { name: "Ad control pressed" }).count(), 1);
    await fixture(page, ({ element }) => {
      element.adContainer.replaceChildren();
      element.adContainer.removeAttribute("data-active");
      element.reportAdEvent({ type: "adbreakend" });
    });
    await update(page, { modes: { ad: { ...adMode, active: false } } });
    await turned.waitFor();
  });
});

test("sideways fullscreen uses the turned axes for touch scrubbing, the wheel and double taps", async () => {
  const settings = { ...defaults, "ui.fullscreen.mode": "pseudo" };
  await withPlayer({ ...iphone, reducedMotion: "reduce" }, { settings, state: playing, init: iphoneSafari, sections: { phase: "playing" } }, async (page) => {
    await setVideoDimensions(page, 1280, 720);
    await emitPresentation(page, 1, 1);
    await update(page, { modes: { presentation: "fullscreen" } });
    await page.locator("lux-player .root[data-turned]").waitFor();
    await clearCalls(page);
    const track = page.locator("lux-player [part=seekbar-track]");
    const consumed = await track.evaluate((line) => {
      const box = line.getBoundingClientRect();
      const point = (fraction) => ({ clientX: box.left + box.width / 2, clientY: box.top + box.height * fraction });
      for (const [type, fraction] of [["pointerdown", .2], ["pointermove", .8], ["pointerup", .8]]) {
        line.dispatchEvent(new PointerEvent(type, {
          ...point(fraction), bubbles: true, composed: true, pointerType: "touch", pointerId: 7, isPrimary: true, button: 0,
        }));
      }
      const wheel = new WheelEvent("wheel", {
        ...point(.5), bubbles: true, composed: true, cancelable: true, deltaMode: 1, deltaY: -3,
      });
      Object.defineProperty(wheel, "webkitDirectionInvertedFromDevice", { value: false });
      line.dispatchEvent(wheel);
      return wheel.defaultPrevented;
    });
    assert.equal(consumed, true);
    const calls = await intents(page);
    assert.equal(calls.find(([kind]) => kind === "SCRUB_BEGIN")[1].value.toFixed(2), "0.20");
    assert.equal(calls.find(([kind]) => kind === "SCRUB_MOVE")[1].value.toFixed(2), "0.80");
    assert.deepEqual(calls.at(-1), ["SEEK_STEPS", { argument: -1 }]);
    await clearCalls(page);
    await page.locator("lux-player .surface").evaluate((surface) => {
      const box = surface.getBoundingClientRect();
      for (let index = 0; index < 2; index += 1) {
        surface.dispatchEvent(new PointerEvent("click", {
          bubbles: true, detail: 1, pointerType: "touch", clientX: box.left + box.width / 2, clientY: box.top + box.height * .8,
        }));
      }
    });
    assert.deepEqual(await intents(page), [["TOGGLE_CONTROLS", {}], ["SEEK_STEPS", { argument: 1, value: 1 }]]);
    const menu = {
      id: "", label_key: "", kind: "choice", selected: false, children: [
        { id: "speed", label_key: "menu.speed", kind: "submenu", selected: false, children: [] },
      ],
    };
    await update(page, { menu: { open: true, path: [], highlighted: 0, root: menu } });
    await page.getByRole("menuitem", { name: "Speed" }).click();
    assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 0 }]);
  });
});

const recordNativeRequests = (page) => fixture(page, ({ element }) => {
  const video = element.videoElement;
  globalThis.nativeRequests = [];
  Object.defineProperty(video, "webkitSupportsFullscreen", { configurable: true, value: true });
  video.webkitEnterFullscreen = () => globalThis.nativeRequests.push("enter");
  video.webkitExitFullscreen = () => globalThis.nativeRequests.push("exit");
});

const confirmNativeFullscreen = (page, entered) => fixture(page, ({ element }, active) => {
  const video = element.videoElement;
  Object.defineProperty(video, "webkitDisplayingFullscreen", { configurable: true, value: active });
  video.dispatchEvent(new Event(active ? "webkitbeginfullscreen" : "webkitendfullscreen"));
}, entered);

const fullscreenState = (page) => fixture(page, ({ element }) => ({
  mode: element.fullscreenMode,
  dialog: element.shadowRoot.querySelector(".frame").shadowRoot.querySelector("dialog").matches(":modal"),
  requests: globalThis.nativeRequests,
}));

test("iPhone auto enters native video fullscreen synchronously from the fullscreen button", async () => {
  await withPlayer(iphone, { settings: defaults, state: playing, init: iphoneSafari }, async (page) => {
    await recordNativeRequests(page);
    const button = page.getByRole("button", { name: "Full screen" });
    await button.evaluate((node) => {
      node.addEventListener("click", () => globalThis.fixture.ui.emitEffect({
        kind: 0, sequence: 1, presentation: 1, enabled: false, text: "",
      }), { once: true });
    });
    await button.click();
    assert.deepEqual(await fixture(page, () => globalThis.nativeRequests), ["enter"]);
    await confirmNativeFullscreen(page, true);
    assert.deepEqual(await fullscreenState(page), { mode: "native-video", dialog: false, requests: ["enter"] });
    await confirmNativeFullscreen(page, false);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root").dataset.presentation === "inline");
  });
});

test("iPhone auto hands native fullscreen to the client-side ad dialog and waits for native restoration", async () => {
  await withPlayer(iphone, { settings: defaults, state: playing, init: iphoneSafari }, async (page) => {
    await recordNativeRequests(page);
    await emitPresentation(page, 1, 1);
    await confirmNativeFullscreen(page, true);
    assert.deepEqual(await fullscreenState(page), { mode: "native-video", dialog: false, requests: ["enter"] });
    await fixture(page, ({ element }) => element.reportAdEvent({ type: "adbreakstart" }));
    assert.deepEqual(await fullscreenState(page), { mode: "native-video", dialog: false, requests: ["enter", "exit"] });
    await confirmNativeFullscreen(page, false);
    assert.deepEqual(await fullscreenState(page), { mode: "pseudo", dialog: true, requests: ["enter", "exit"] });
    await fixture(page, ({ element }) => element.reportAdEvent({ type: "adbreakend" }));
    assert.deepEqual(await fullscreenState(page), { mode: "pseudo", dialog: true, requests: ["enter", "exit", "enter"] });
    await confirmNativeFullscreen(page, true);
    assert.deepEqual(await fullscreenState(page), { mode: "native-video", dialog: false, requests: ["enter", "exit", "enter"] });
  });
});

test("iPhone auto keeps the dialog opened by the viewer during a client-side ad", async () => {
  await withPlayer(iphone, { settings: defaults, state: playing, init: iphoneSafari }, async (page) => {
    await recordNativeRequests(page);
    await fixture(page, ({ element }) => element.reportAdEvent({ type: "adbreakstart" }));
    await emitPresentation(page, 1, 1);
    await fixture(page, ({ element }) => element.reportAdEvent({ type: "adbreakend" }));
    assert.deepEqual(await fullscreenState(page), { mode: "pseudo", dialog: true, requests: [] });
  });
});

test("IMA DAI stream break events preserve native video fullscreen", async () => {
  await withPlayer(iphone, { settings: defaults, state: playing, init: iphoneSafari }, async (page) => {
    await recordNativeRequests(page);
    await emitPresentation(page, 1, 1);
    await confirmNativeFullscreen(page, true);
    const modes = await fixture(page, async ({ element }) => {
      const { LuxImaDaiStream } = await import("/web/lux_ima_dai.mjs");
      const types = { AD_BREAK_STARTED: "adBreakStarted", AD_BREAK_ENDED: "adBreakEnded" };
      class StreamManager {
        addEventListener(events, listener) { this.emit = listener; }
      }
      const stream = new LuxImaDaiStream({
        api: { StreamManager, StreamEvent: { Type: types } },
        videoElement: element.videoElement,
        adUiElement: element.adContainer,
      });
      const observed = [];
      for (const type of ["adbreakstart", "adbreakend"]) {
        stream.addEventListener(type, () => observed.push([type, element.fullscreenMode]));
      }
      stream.streamManager.emit({ type: types.AD_BREAK_STARTED });
      stream.streamManager.emit({ type: types.AD_BREAK_ENDED });
      stream.destroy();
      return observed;
    });
    assert.deepEqual(modes, [["adbreakstart", "native-video"], ["adbreakend", "native-video"]]);
    assert.deepEqual(await fullscreenState(page), { mode: "native-video", dialog: false, requests: ["enter"] });
  });
});

test("the fullscreen control is hidden where no fullscreen exists", async () => {
  await withPlayer({}, { settings: defaults, state: playing, init: noFullscreen }, async (page) => {
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), null);
    assert.equal(await page.locator("lux-player [part~=fullscreen-button]").count(), 1);
    assert.equal(await page.locator("lux-player [part~=fullscreen-button]").isHidden(), true);
    await assert.rejects(page.evaluate(() => globalThis.fixture.element.requestFullscreen()), /Fullscreen is not available/);
  });
});

const portraitOrientationLock = () => {
  window.orientationCalls = [];
  Object.defineProperty(screen.orientation, "lock", {
    value: (type) => {
      window.orientationCalls.push(["lock", type]);
      return Promise.resolve();
    },
    configurable: true,
  });
  Object.defineProperty(screen.orientation, "unlock", {
    value: () => {
      window.orientationCalls.push(["unlock"]);
    },
    configurable: true,
  });
  Object.defineProperty(HTMLVideoElement.prototype, "videoWidth", { get: () => 720, configurable: true });
  Object.defineProperty(HTMLVideoElement.prototype, "videoHeight", { get: () => 1280, configurable: true });
};

async function enterAndLeaveFullscreen(page, expectedCalls) {
  await emitPresentation(page, 1, 1);
  await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
  await page.waitForFunction((count) => globalThis.orientationCalls.length === count, expectedCalls);
  const entered = await page.evaluate(() => [...globalThis.orientationCalls]);
  await emitPresentation(page, 0, 2);
  await page.waitForFunction(() => document.fullscreenElement === null);
  return entered;
}

test("a phone locks a wide video to landscape by default and unlocks on exit", async () => {
  const config = { settings: defaults, state: playing, init: orientationLock };
  await withPlayer(iphone, config, async (page) => {
    await setVideoDimensions(page, 1280, 720);
    assert.deepEqual(await enterAndLeaveFullscreen(page, 1), [["lock", "landscape"]]);
    await page.waitForFunction(() => globalThis.orientationCalls.length === 2);
    assert.deepEqual(await page.evaluate(() => globalThis.orientationCalls), [["lock", "landscape"], ["unlock"]]);
  });
});

test("a phone locks a portrait video upright by default", async () => {
  const config = { settings: defaults, state: playing, init: portraitOrientationLock };
  await withPlayer(iphone, config, async (page) => {
    assert.deepEqual(await enterAndLeaveFullscreen(page, 1), [["lock", "portrait"]]);
  });
});

test("a phone is left alone under the none setting and a desktop is never locked", async () => {
  const none = { settings: { ...defaults, "ui.fullscreen.lock_orientation": "none" }, state: playing, init: orientationLock };
  await withPlayer(iphone, none, async (page) => {
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => document.fullscreenElement === null);
    assert.deepEqual(await page.evaluate(() => globalThis.orientationCalls), []);
  });
  const desktop = { settings: { ...defaults, "ui.fullscreen.lock_orientation": "landscape" }, state: playing, init: orientationLock };
  await withPlayer({ viewport: { width: 800, height: 600 } }, desktop, async (page) => {
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => document.fullscreenElement === null);
    assert.deepEqual(await page.evaluate(() => globalThis.orientationCalls), []);
  });
});

const fullscreenSlides = {
  ...defaults,
  "ui.fullscreen.mode": "pseudo",
  "ui.fullscreen.lock_orientation": "none",
  "ui.fullscreen.swipe_gesture": true,
};

const fullscreenIntents = async (page) => (await intents(page)).filter(([kind]) => kind === "TOGGLE_FULLSCREEN");

const scrollPicture = (page, steps, selector = ".surface") => fixture(page, ({ element }, options) => {
  const target = element.shadowRoot.querySelector(options.selector);
  const rect = target.getBoundingClientRect();
  return options.steps.map(({ x = 0, y = 0, momentum = false }) => {
    const event = new WheelEvent("wheel", {
      bubbles: true, composed: true, cancelable: true, clientX: rect.left + rect.width / 2,
      clientY: rect.top + rect.height / 3, deltaX: x, deltaY: y,
    });
    Object.defineProperty(event, "momentum", { value: momentum === "unsupported" ? undefined : momentum });
    Object.defineProperty(event, "timeStamp", { value: performance.now() });
    target.dispatchEvent(event);
    return event.defaultPrevented;
  });
}, { steps, selector });

test("a Mac finger scroll releases the fullscreen slide on momentum and uses page fullscreen", async () => {
  await withPlayer({}, { settings: { ...fullscreenSlides, "ui.fullscreen.mode": "auto" }, state: playing }, async (page) => {
    await refuseFullscreen(page);
    await page.mouse.move(1, 1);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    await fixture(page, ({ ui }) => {
      const dispatch = ui.dispatch.bind(ui);
      ui.dispatch = (kind, options) => {
        dispatch(kind, options);
        if (kind === "TOGGLE_FULLSCREEN") {
          ui.emitEffect({ kind: 0, sequence: 1, presentation: 1, enabled: false, text: "" });
        }
      };
    });
    await clearCalls(page);
    assert.deepEqual(await scrollPicture(page, [{ y: 20 }, { y: 55 }, { y: 40, momentum: true }]), [true, true, true]);
    assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    assert.equal(await page.evaluate(() => document.fullscreenElement), null);
  });
});

test("a Mac finger scroll ends after inactivity and does not count explicit momentum", async () => {
  await withPlayer({}, { settings: fullscreenSlides, state: playing }, async (page) => {
    await page.clock.install();
    await page.mouse.move(1, 1);
    await page.clock.fastForward(30);
    await clearCalls(page);
    assert.deepEqual(await scrollPicture(page, [{ y: 45 }, { y: 50, momentum: true }]), [true, true]);
    assert.deepEqual(await fullscreenIntents(page), []);
    await page.clock.fastForward(200);
    assert.deepEqual(await scrollPicture(page, [{ y: 80, momentum: "unsupported" }]), [true]);
    await page.clock.fastForward(420);
    assert.equal((await fullscreenIntents(page)).length, 1);
  });
});

test("a Mac finger scroll ignores an inferred glide and leaves other directions to the page", async () => {
  await withPlayer({}, { settings: fullscreenSlides, state: playing }, async (page) => {
    await page.clock.install();
    await page.mouse.move(1, 1);
    await page.clock.fastForward(30);
    await clearCalls(page);
    assert.deepEqual(await scrollPicture(page, [{ y: -25 }, { y: -80 }]), [false, false]);
    await page.clock.fastForward(200);
    const decay = [20, 10, 9, 8.1, 7.29, 6.56, 5.9, 5.31, 4.78, 4.3];
    await scrollPicture(page, decay.map((y) => ({ y, momentum: "unsupported" })));
    assert.deepEqual(await fullscreenIntents(page), []);
    await page.clock.fastForward(200);
    await scrollPicture(page, [60, 10, 9, 8.1, 7.29, 6.56, 5.9, 5.31, 4.78, 4.3]
      .map((y) => ({ y, momentum: "unsupported" })));
    assert.deepEqual(await fullscreenIntents(page), []);
  });
});

test("Mac scroll slides disarm on reversal and exclude controls and a trackpad", async () => {
  await withPlayer({}, { settings: fullscreenSlides, state: playing }, async (page) => {
    await page.clock.install();
    const surface = await page.locator("lux-player").evaluate((element) => {
      const rect = element.shadowRoot.querySelector(".surface").getBoundingClientRect();
      return { x: rect.left + rect.width / 2, y: rect.top + rect.height / 3 };
    });
    await page.mouse.move(surface.x, surface.y);
    await page.clock.fastForward(30);
    await clearCalls(page);
    assert.deepEqual(await scrollPicture(page, [{ y: 80 }, { momentum: true }]), [false, false]);
    await page.mouse.move(1, 1);
    await page.clock.fastForward(30);
    await scrollPicture(page, [{ y: 80 }, { y: -30 }, { momentum: true }]);
    assert.deepEqual(await fullscreenIntents(page), []);
    await page.clock.fastForward(200);
    await scrollPicture(page, [{ y: 90 }, { momentum: true }], ".seekbar");
    assert.deepEqual(await fullscreenIntents(page), []);
  });
});

test("a Mac scroll slide leaves fullscreen", async () => {
  await withPlayer({}, { settings: fullscreenSlides, state: playing }, async (page) => {
    await emitPresentation(page, 1, 1);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    await page.mouse.move(1, 1);
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    await clearCalls(page);
    assert.deepEqual(await scrollPicture(page, [{ y: -72 }, { momentum: true }]), [true, true]);
    assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
  });
});

async function slideOnPicture(page, {
  start = [140, 110], moves = [[0, -3], [0, -18], [0, -55], [0, -96]],
  selector = ".surface", cancel = false, secondFinger = false, sampleFrames = false,
} = {}) {
  return fixture(page, async ({ element }, options) => {
    const shadow = element.shadowRoot;
    const picture = shadow.querySelector(".picture");
    const target = shadow.querySelector(options.selector);
    const root = shadow.querySelector(".root");
    const [x, y] = options.start;
    const fire = (type, dx, dy, pointerId = 7) => target.dispatchEvent(new PointerEvent(type, {
      pointerId, pointerType: "touch", isPrimary: pointerId === 7, clientX: x + dx, clientY: y + dy,
      bubbles: true, composed: true,
    }));
    const frame = () => new Promise((resolve) => requestAnimationFrame(resolve));
    const sample = () => ({
      y: new DOMMatrixReadOnly(getComputedStyle(picture).transform).m42,
      height: picture.getBoundingClientRect().height,
      frame: root.getBoundingClientRect().toJSON(),
    });
    const baseline = options.sampleFrames ? sample() : null;
    const frames = [];
    fire("pointerdown", 0, 0);
    for (const [dx, dy] of options.moves) {
      fire("pointermove", dx, dy);
      if (options.sampleFrames) {
        await frame();
        frames.push(sample());
      }
    }
    if (options.secondFinger) {
      fire("pointerdown", 0, 0, 8);
    }
    fire(options.cancel ? "pointercancel" : "pointerup", ...options.moves.at(-1));
    const released = options.sampleFrames ? sample() : null;
    return { baseline, frames, released };
  }, { start, moves, selector, cancel, secondFinger, sampleFrames });
}

test("fullscreen slide enters on release going up and leaves on release going down", async () => {
  await withPlayer(iphone, { settings: fullscreenSlides, state: playing }, async (page) => {
    await clearCalls(page);
    await slideOnPicture(page);
    assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
    await emitPresentation(page, 1, 1);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    await clearCalls(page);
    const start = [140, 300];
    await slideOnPicture(page, { start });
    await slideOnPicture(page, { start: [140, 12], moves: [[0, 30], [0, 100]] });
    await slideOnPicture(page, { start: [140, 832], moves: [[0, 30], [0, 100]] });
    assert.deepEqual(await fullscreenIntents(page), []);
    await slideOnPicture(page, { start, moves: [[0, 20], [0, 72], [0, 54]] });
    assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
  });
});

test("changing the slide setting while playing immediately attaches and removes the touch listener", async () => {
  const key = "ui.fullscreen.swipe_gesture";
  const settings = { ...fullscreenSlides, [key]: false };
  await withPlayer(iphone, { settings, state: playing, sections: { phase: "playing" } }, async (page) => {
    const result = await fixture(page, ({ element, player, ui }, key) => {
      const surface = element.shadowRoot.querySelector(".surface");
      const set = (enabled) => {
        player.settings[key] = enabled;
        ui.dispatchEvent(new CustomEvent("fullscreensettingchange", { detail: key }));
      };
      const pointer = (type, y) => surface.dispatchEvent(new PointerEvent(type, {
        bubbles: true, composed: true, pointerType: "touch", pointerId: 7, isPrimary: true, clientX: 140, clientY: y,
      }));
      const consumeTouch = () => {
        const event = new Event("touchmove", { bubbles: true, composed: true, cancelable: true });
        Object.defineProperty(event, "touches", { value: [{ clientX: 140, clientY: 20 }] });
        surface.dispatchEvent(event);
        return event.defaultPrevented;
      };
      pointer("pointerdown", 110);
      const initially = consumeTouch();
      pointer("pointerup", 20);
      set(true);
      pointer("pointerdown", 110);
      const enabled = consumeTouch();
      pointer("pointermove", 20);
      set(false);
      const disabled = consumeTouch();
      pointer("pointerup", 20);
      const fullscreenAfterCancellation = ui.intents("TOGGLE_FULLSCREEN").length;
      set(true);
      pointer("pointerdown", 110);
      pointer("pointermove", 20);
      pointer("pointerup", 20);
      return { initially, enabled, disabled, fullscreenAfterCancellation, fullscreenAfterRelease: ui.intents("TOGGLE_FULLSCREEN").length };
    }, key);
    assert.deepEqual(result, {
      initially: false, enabled: true, disabled: false, fullscreenAfterCancellation: 0, fullscreenAfterRelease: 1,
    });
  });
});

test("fullscreen slide animates the pseudo-fullscreen transition in both directions", async () => {
  await withPlayer(iphone, { settings: fullscreenSlides, state: playing }, async (page) => {
    await setSafeInsets(page, { top: 47, right: 13, bottom: 34, left: 21 });
    await fixture(page, ({ ui }) => {
      const dispatch = ui.dispatch.bind(ui);
      let sequence = 0;
      ui.dispatch = (kind, options) => {
        dispatch(kind, options);
        if (kind === "TOGGLE_FULLSCREEN") {
          sequence += 1;
          ui.emitEffect({ kind: 0, sequence, presentation: sequence % 2, enabled: false, text: "" });
        }
      };
    });
    const transition = (page) => fixture(page, ({ element }) => {
      const root = element.shadowRoot.querySelector(".root");
      const animation = root.getAnimations().find(({ effect }) => effect.getKeyframes().some(({ transform }) => transform));
      if (!animation) return null;
      const { duration, easing } = animation.effect.getTiming();
      animation.pause();
      animation.currentTime = 0;
      const initial = root.getBoundingClientRect().toJSON();
      animation.finish();
      const final = root.getBoundingClientRect().toJSON();
      return { duration, easing, initial, final };
    });
    const raised = await slideOnPicture(page, { sampleFrames: true });
    assert.ok(raised.frames.at(-1).y < 0);
    assert.equal(raised.released.y, raised.frames.at(-1).y);
    const enter = await transition(page);
    assert.equal(enter?.duration, 280);
    assert.equal(enter.easing, "cubic-bezier(0.25, 0.9, 0.3, 1)");
    assert.ok(enter.initial.height < enter.final.height);
    for (const [key, value] of Object.entries({ x: 21, y: 47, width: 356, height: 763 })) {
      assert.ok(Math.abs(enter.final[key] - value) < 1, `safe ${key}`);
    }
    assert.equal(await fullscreenDialog(page).evaluate((dialog) => dialog.open), true);
    const lowered = await slideOnPicture(page, { start: [140, 300], moves: [[0, 20], [0, 100]], sampleFrames: true });
    assert.ok(lowered.frames.at(-1).y > 0);
    assert.equal(lowered.released.y, lowered.frames.at(-1).y);
    const leave = await transition(page);
    assert.equal(leave?.duration, 280);
    assert.equal(leave.easing, enter.easing);
    for (const key of ["x", "y", "width", "height"]) {
      assert.ok(Math.abs(leave.initial[key] - enter.final[key]) < 1, `fullscreen ${key}`);
      assert.ok(Math.abs(leave.final[key] - enter.initial[key]) < 1, `inline ${key}`);
    }
    assert.equal(await fullscreenDialog(page).evaluate((dialog) => dialog.open), false);
  });
});

const refuseFullscreen = (page) => page.evaluate(() => {
  globalThis.fullscreenRequests = 0;
  const refuse = () => {
    globalThis.fullscreenRequests += 1;
    return Promise.reject(new TypeError("Cannot request fullscreen without transient activation"));
  };
  Object.defineProperty(Document.prototype, "fullscreenEnabled", { get: () => true, configurable: true });
  Element.prototype.requestFullscreen = refuse;
  Element.prototype.webkitRequestFullscreen = refuse;
});
const followFullscreenIntents = (page) => fixture(page, ({ ui }) => {
  const dispatch = ui.dispatch.bind(ui);
  let sequence = 0;
  ui.dispatch = (kind, options) => {
    dispatch(kind, options);
    if (kind === "TOGGLE_FULLSCREEN") {
      sequence += 1;
      ui.emitEffect({ kind: 0, sequence, presentation: sequence % 2, enabled: false, text: "" });
    }
  };
});

for (const reducedMotion of ["no-preference", "reduce"]) {
  test(`page fullscreen keeps unequal safe areas through turning and ads (${reducedMotion})`, async () => {
    const settings = { ...defaults, "ui.fullscreen.mode": "pseudo" };
    await withPlayer({ ...iphone, reducedMotion }, { settings, state: playing, init: iphoneSafari }, async (page) => {
      const insets = { top: 47, right: 13, bottom: 34, left: 21 };
      await setSafeInsets(page, insets);
      await page.locator("lux-player").evaluate((element) => { element.dir = "rtl"; });
      await setVideoDimensions(page, 1280, 720);
      const root = page.locator("lux-player .root");
      const safe = (width, height) => ({
        x: insets.left, y: insets.top,
        width: width - insets.left - insets.right, height: height - insets.top - insets.bottom,
      });
      const settle = () => root.evaluate((node) => {
        for (const animation of node.getAnimations()) animation.finish();
      });
      const check = async (width, height, turned) => {
        await settle();
        assert.equal(await root.getAttribute("data-turned") !== null, turned);
        assert.deepEqual(await root.boundingBox(), safe(width, height));
        if (turned) {
          assert.deepEqual(await root.evaluate((node) => [".controls", ".captions", ".menu", ".stats"].map((selector) => {
            const style = getComputedStyle(node.querySelector(selector));
            return [style.marginLeft, style.marginRight, style.marginBottom];
          })), Array.from({ length: 4 }, () => ["0px", "0px", "0px"]));
        }
      };
      await emitPresentation(page, 1, 1);
      await check(390, 844, true);
      await startAdBreak(page);
      await check(390, 844, false);
      await fixture(page, ({ element }) => {
        element.adContainer.removeAttribute("data-active");
        element.reportAdEvent({ type: "adbreakend" });
      });
      await update(page, { modes: { ad: { ...adMode, active: false } } });
      await check(390, 844, true);
      await page.setViewportSize({ width: 844, height: 390 });
      await page.locator("lux-player .root[data-turned]").waitFor({ state: "detached" });
      await check(844, 390, false);
      await page.setViewportSize({ width: 390, height: 844 });
      await page.locator("lux-player .root[data-turned]").waitFor();
      await check(390, 844, true);
      await emitPresentation(page, 0, 2);
      await settle();
    });
  });
}

for (const method of ["button", "slide"]) {
  test(`a turned page fullscreen ${method} starts and ends at the safe and inline boxes`, async () => {
    const settings = { ...fullscreenSlides, "ui.fullscreen.lock_orientation": "landscape" };
    await withPlayer(iphone, { settings, state: playing, init: iphoneSafari, sections: { phase: "playing" } }, async (page) => {
      await setSafeInsets(page, { top: 47, right: 13, bottom: 34, left: 21 });
      await setVideoDimensions(page, 1280, 720);
      if (method === "slide") await followFullscreenIntents(page);
      const root = page.locator("lux-player .root");
      const inline = await root.boundingBox();
      const safe = { x: 21, y: 47, width: 356, height: 763 };
      const capture = () => root.evaluate((node) => {
        const animation = node.getAnimations().find(({ effect }) => effect.getKeyframes().some(({ rotate }) => rotate));
        animation.pause();
        animation.currentTime = 0;
        const start = node.getBoundingClientRect().toJSON();
        animation.finish();
        return { start, end: node.getBoundingClientRect().toJSON() };
      });
      const compare = (actual, expected) => {
        for (const key of ["x", "y", "width", "height"]) {
          assert.ok(Math.abs(actual[key] - expected[key]) < 1, `${method} ${key}: ${actual[key]} versus ${expected[key]}`);
        }
      };
      if (method === "slide") await slideOnPicture(page);
      else await fixture(page, ({ element }) => element.requestFullscreen());
      const enter = await capture();
      compare(enter.start, inline);
      compare(enter.end, safe);
      if (method === "slide") await slideOnPicture(page, { start: [180, 300], moves: [[-20, 0], [-100, 0]] });
      else await fixture(page, ({ element }) => element.exitFullscreen());
      const leave = await capture();
      compare(leave.start, safe);
      compare(leave.end, inline);
    });
  });
}

test("a reduced-motion fullscreen slide goes directly between the inline and turned safe boxes", async () => {
  const settings = { ...fullscreenSlides, "ui.fullscreen.lock_orientation": "landscape" };
  await withPlayer({ ...iphone, reducedMotion: "reduce" }, { settings, state: playing, init: iphoneSafari, sections: { phase: "playing" } }, async (page) => {
    await setSafeInsets(page, { top: 47, right: 13, bottom: 34, left: 21 });
    await setVideoDimensions(page, 1280, 720);
    await followFullscreenIntents(page);
    const root = page.locator("lux-player .root");
    const inline = await root.boundingBox();
    await slideOnPicture(page);
    assert.deepEqual(await root.boundingBox(), { x: 21, y: 47, width: 356, height: 763 });
    assert.equal(await root.evaluate((node) => node.getAnimations().length), 0);
    await slideOnPicture(page, { start: [180, 300], moves: [[-20, 0], [-100, 0]] });
    assert.deepEqual(await root.boundingBox(), inline);
    assert.equal(await root.evaluate((node) => node.getAnimations().length), 0);
  });
});

for (const reducedMotion of ["no-preference", "reduce"]) {
  test(`a tablet fills the page when a slide may not open real fullscreen (${reducedMotion})`, async () => {
    const settings = { ...fullscreenSlides, "ui.fullscreen.mode": "auto" };
    await withPlayer({ ...ipad, reducedMotion }, { settings, state: playing }, async (page) => {
      await refuseFullscreen(page);
      await followFullscreenIntents(page);
      const errors = [];
      page.on("pageerror", (error) => errors.push(error.message));
      await clearCalls(page);
      await slideOnPicture(page);
      await fullscreenDialog(page).waitFor({ state: "visible" });
      assert.equal(await page.evaluate(() => globalThis.fullscreenRequests), 1);
      assert.equal(await page.evaluate(() => document.fullscreenElement), null);
      assert.equal((await reported(page)).at(-1), "FULLSCREEN");
      assert.equal(await page.locator("lux-player .error").isVisible(), false);
      await slideOnPicture(page, { start: [140, 300], moves: [[0, 20], [0, 100]] });
      await fullscreenDialog(page).waitFor({ state: "hidden" });
      assert.equal((await fullscreenIntents(page)).length, 2);
      assert.deepEqual(errors, []);
    });
  });
}

test("a fullscreen slide ends quietly when the browser closes fullscreen before the finger lifts", async () => {
  const settings = { ...fullscreenSlides, "ui.fullscreen.mode": "auto" };
  await withPlayer(ipad, { settings, state: playing }, async (page) => {
    await fixture(page, ({ element }) => {
      let active = element;
      for (const name of ["fullscreenElement", "webkitFullscreenElement"]) {
        Object.defineProperty(document, name, { configurable: true, get: () => active });
      }
      globalThis.closeFullscreen = () => {
        active = null;
        document.dispatchEvent(new Event("fullscreenchange"));
      };
      document.dispatchEvent(new Event("fullscreenchange"));
    });
    assert.equal((await reported(page)).at(-1), "FULLSCREEN");
    await clearCalls(page);
    await fixture(page, ({ element }) => {
      const target = element.shadowRoot.querySelector(".surface");
      const fire = (type, y) => target.dispatchEvent(new PointerEvent(type, {
        pointerId: 7, pointerType: "touch", isPrimary: true, clientX: 140, clientY: 200 + y, bubbles: true, composed: true,
      }));
      fire("pointerdown", 0);
      for (const y of [3, 20, 60, 100]) fire("pointermove", y);
      globalThis.closeFullscreen();
      fire("pointermove", 110);
      fire("pointerup", 110);
    });
    assert.deepEqual(await fullscreenIntents(page), []);
    assert.equal((await reported(page)).at(-1), "INLINE");
    await page.waitForFunction(() => {
      const shadow = globalThis.fixture.element.shadowRoot;
      return shadow.querySelector(".picture").style.transform === ""
        && !shadow.querySelector(".root").hasAttribute("data-sliding");
    });
  });
});

test("fullscreen slide rejects short, sideways, reversed, cancelled and multitouch gestures", async () => {
  await withPlayer(iphone, { settings: fullscreenSlides, state: playing }, async (page) => {
    await clearCalls(page);
    await slideOnPicture(page, { moves: [[0, -10], [0, -71]] });
    await slideOnPicture(page, { moves: [[20, -8], [20, -120]] });
    await slideOnPicture(page, { moves: [[0, -20], [0, -80], [0, -51]] });
    await slideOnPicture(page, { cancel: true });
    await slideOnPicture(page, { secondFinger: true });
    assert.deepEqual(await fullscreenIntents(page), []);
  });
});

test("fullscreen slide leaves overlays and playback controls alone", async () => {
  await withPlayer(iphone, { settings: fullscreenSlides, state: playing }, async (page) => {
    await clearCalls(page);
    for (const selector of [".seekbar", ".controls button", ".menu", ".stats", ".error", ".ad-container"]) {
      const preview = await slideOnPicture(page, { selector, sampleFrames: true });
      assert.ok(preview.frames.every(({ y }) => y === 0), selector);
      assert.deepEqual(await fullscreenIntents(page), [], selector);
    }
    await update(page, { modes: { phase: "error", error: { code: 4001, retryable: false } } });
    await slideOnPicture(page);
    assert.deepEqual(await fullscreenIntents(page), []);
    for (const phase of ["idle", "loading", "ended"]) {
      await update(page, { modes: { phase, error: null } });
      await slideOnPicture(page);
      assert.deepEqual(await fullscreenIntents(page), [], phase);
    }
    await update(page, { modes: { phase: "playing", error: null, ad: { active: true, owner: "ui", skip: "not_skippable", phase: "playing",
      provider_owns_skip: false, show_countdown: false, show_pod_position: false, countdown_seconds: 0, pod_index: 0, pod_size: 0 } } });
    await slideOnPicture(page);
    assert.deepEqual(await fullscreenIntents(page), []);
  });
});

test("fullscreen slide follows a steady finger smoothly inside the frame and springs back", async () => {
  await withPlayer(iphone, { settings: fullscreenSlides, state: playing }, async (page) => {
    await clearCalls(page);
    const moves = Array.from({ length: 26 }, (_, index) => [0, -index * 4]);
    const preview = await slideOnPicture(page, { moves, cancel: true, sampleFrames: true });
    assert.equal(preview.baseline.y, 0);
    assert.ok(preview.frames.slice(0, 4).every(({ y }) => y === 0));
    assert.ok(preview.frames.at(-1).y < -30);
    let previous = 0;
    for (const { y, height, frame } of preview.frames) {
      assert.ok(y <= previous + 0.01 && previous - y <= 8, `${previous} to ${y}`);
      assert.equal(height, preview.baseline.height);
      assert.deepEqual(frame, preview.baseline.frame);
      previous = y;
    }
    await page.waitForFunction(() => {
      const picture = globalThis.fixture.element.shadowRoot.querySelector(".picture");
      return new DOMMatrixReadOnly(getComputedStyle(picture).transform).m42 === 0;
    });
    assert.deepEqual(await fullscreenIntents(page), []);
  });
});

test("fullscreen slide enters and leaves with a stationary picture under reduced motion", async () => {
  const device = { ...iphone, reducedMotion: "reduce" };
  await withPlayer(device, { settings: fullscreenSlides, state: playing }, async (page) => {
    await clearCalls(page);
    const enter = await slideOnPicture(page, { sampleFrames: true });
    assert.ok(enter.frames.every(({ y }) => y === 0));
    assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
    await emitPresentation(page, 1, 1);
    await fullscreenDialog(page).waitFor({ state: "visible" });
    await clearCalls(page);
    const leave = await slideOnPicture(page, { start: [140, 300], moves: [[0, 20], [0, 100]], sampleFrames: true });
    assert.ok(leave.frames.every(({ y }) => y === 0));
    assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
  });
});

test("fullscreen slide preserves page scrolling when disabled or moving the other way", { skip: browserName !== "chromium" }, async () => {
  for (const [settings, sign, scrolls] of [
    [defaults, -1, true],
    [fullscreenSlides, 1, true],
    [fullscreenSlides, -1, false],
  ]) {
    await withPlayer(iphone, { settings, state: playing }, async (page) => {
      await update(page, { modes: { chrome_visible: false } });
      await page.addStyleTag({ content: "body { min-height: 2000px; padding-top: 160px; }" });
      await page.evaluate(() => scrollTo(0, 100));
      const surface = page.locator("lux-player .surface");
      const box = await surface.boundingBox();
      const x = Math.round(box.x + box.width * 0.25);
      const y = Math.round(box.y + box.height * 0.20);
      const session = await page.context().newCDPSession(page);
      const touch = (type, offset) => session.send("Input.dispatchTouchEvent", {
        type, touchPoints: type === "touchEnd" ? [] : [{ x, y: y + offset, id: 0 }],
      });
      await clearCalls(page);
      await touch("touchStart", 0);
      for (const distance of [5, 12, 20, 32, 50, 72, 96]) {
        await touch("touchMove", sign * distance);
      }
      await touch("touchEnd", 0);
      if (scrolls) {
        await page.waitForFunction((direction) => (scrollY - 100) * direction > 20, -sign, { timeout: 3000 });
        assert.deepEqual(await fullscreenIntents(page), []);
      } else {
        assert.equal(await page.evaluate(() => scrollY), 100);
        assert.deepEqual(await fullscreenIntents(page), [["TOGGLE_FULLSCREEN", {}]]);
      }
    });
  }
});

const streamVideo = () => {
  const attach = () => {
    const canvas = document.createElement("canvas");
    canvas.width = 64;
    canvas.height = 48;
    canvas.getContext("2d").fillRect(0, 0, 32, 24);
    return canvas.captureStream(5);
  };
  window.streamForVideo = attach;
};

async function playStream(page) {
  await fixture(page, ({ element }) => {
    const { videoElement } = element;
    videoElement.muted = true;
    videoElement.srcObject = window.streamForVideo();
    globalThis.streamPlayback = { playing: false, error: null };
    videoElement.play().then(() => {
      globalThis.streamPlayback.playing = true;
    }, (error) => {
      globalThis.streamPlayback.error = error.message;
    });
  });
  await page.waitForFunction(() => globalThis.streamPlayback.error !== null
    || (globalThis.streamPlayback.playing && globalThis.fixture.element.videoElement.readyState >= 2));
  assert.equal(await page.evaluate(() => globalThis.streamPlayback.error), null);
}

test("the picture-in-picture button enters and leaves picture-in-picture on the video and suspends nothing it should not", async () => {
  await withPlayer({}, { settings: defaults, state: playing, init: streamVideo }, async (page) => {
    await playStream(page);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.disablePictureInPicture), false);
    const button = page.locator("lux-player [part~=pip-button]");
    assert.equal(await button.isVisible(), true);
    assert.equal(await button.getAttribute("aria-label"), "Picture in picture");
    assert.equal(await button.getAttribute("aria-pressed"), "false");
    await clearCalls(page);
    await button.click();
    assert.deepEqual(await intents(page), [["ACTIVATE", { argument: 10 }]]);
    await emitPresentation(page, 2, 1);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.pictureInPictureElement === globalThis.fixture.element.videoElement);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "PICTURE_IN_PICTURE"));
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.pictureInPictureElement === null);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.filter((call) => call[0] === "presentation").at(-1)[1] === "INLINE");
  });
});

test("picture-in-picture entered from fullscreen is reported once and a fullscreen request leaves it first", async () => {
  await withPlayer({ viewport: { width: 800, height: 600 } }, { settings: defaults, state: playing, init: streamVideo }, async (page) => {
    await playStream(page);
    await emitPresentation(page, 2, 1);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.pictureInPictureElement !== null);
    await emitPresentation(page, 1, 2);
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.pictureInPictureElement === null);
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    assert.equal((await reported(page)).at(-1), "FULLSCREEN");
  });
});

test("the picture-in-picture label an application sets replaces the catalogue one", async () => {
  await withPlayer({}, { settings: defaults, state: playing, init: streamVideo }, async (page) => {
    await fixture(page, ({ element }) => { element.labels = { pictureInPicture: "Float" }; });
    assert.equal(await page.locator("lux-player [part~=pip-button]").getAttribute("aria-label"), "Float");
  });
});

test("the picture-in-picture button is hidden when the setting turns it off or the browser lacks the API", async () => {
  await withPlayer({}, { settings: { ...defaults, "ui.pip.enabled": false }, state: playing, init: streamVideo }, async (page) => {
    assert.equal(await page.locator("lux-player [part~=pip-button]").isHidden(), true);
    assert.equal(await fixture(page, ({ element }) => element.videoElement.disablePictureInPicture), true);
  });
  const unsupported = () => {
    Object.defineProperty(Document.prototype, "pictureInPictureEnabled", { get: () => false, configurable: true });
  };
  await withPlayer({}, { settings: defaults, state: playing, init: unsupported }, async (page) => {
    assert.equal(await page.locator("lux-player [part~=pip-button]").isHidden(), true);
  });
});

test("a picture-in-picture request the browser refuses reports the unchanged mode", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await fixture(page, ({ element }) => {
      element.videoElement.requestPictureInPicture = () => Promise.reject(new DOMException("no", "NotAllowedError"));
    });
    await emitPresentation(page, 2, 1);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation"));
    assert.deepEqual(await reported(page), ["INLINE"]);
  });
});

test("automatic picture-in-picture sends background intents and registers the media session action", async () => {
  const init = () => {
    window.sessionHandlers = new Map();
    Object.defineProperty(navigator.mediaSession, "setActionHandler", {
      value: (name, handler) => window.sessionHandlers.set(name, handler),
      configurable: true,
    });
  };
  await withPlayer({}, { settings: { ...defaults, "ui.pip.auto_enter": true }, state: playing, init }, async (page) => {
    assert.equal(await page.evaluate(() => typeof window.sessionHandlers.get("enterpictureinpicture")), "function");
    await clearCalls(page);
    await page.evaluate(() => {
      Object.defineProperty(document, "visibilityState", { value: "hidden", configurable: true });
      document.dispatchEvent(new Event("visibilitychange"));
      Object.defineProperty(document, "visibilityState", { value: "visible", configurable: true });
      document.dispatchEvent(new Event("visibilitychange"));
      window.sessionHandlers.get("enterpictureinpicture")();
    });
    assert.deepEqual(await intents(page), [["APP_BACKGROUNDED", {}], ["APP_FOREGROUNDED", {}], ["ENTER_PIP", {}]]);
    await fixture(page, ({ element }) => { element.detachPlayer(); });
    assert.equal(await page.evaluate(() => window.sessionHandlers.get("enterpictureinpicture")), null);
  });
});

test("removing the player from the page while in pseudo-fullscreen restores the page", async () => {
  const config = { settings: { ...defaults, "ui.fullscreen.mode": "pseudo" }, state: playing };
  await withPlayer({ viewport: { width: 700, height: 500 } }, config, async (page) => {
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "FULLSCREEN"));
    await fixture(page, ({ element }) => { element.remove(); });
    assert.equal(await page.evaluate(() => document.documentElement.style.overflow), "");
    assert.equal((await reported(page)).at(-1), "INLINE");
  });
});

test("ui.motion.reduce decides whether the controls fade, whatever the system preference", async () => {
  const motion = (page) => fixture(page, ({ element }) => element.shadowRoot.querySelector(".root").getAttribute("data-motion"));
  const transition = (page) => fixture(page, ({ element }) => getComputedStyle(element.shadowRoot.querySelector(".controls")).transitionProperty);
  await withPlayer({ reducedMotion: "no-preference" }, { settings: { ...defaults, "ui.motion.reduce": "always" }, state: playing }, async (page) => {
    assert.equal(await motion(page), "reduced");
    assert.equal(await transition(page), "none");
    await fixture(page, ({ player }) => { player.settings["ui.motion.reduce"] = "platform"; });
    await update(page, { modes: { chrome_visible: false } });
    assert.equal(await motion(page), null);
    assert.notEqual(await transition(page), "none");
  });
  await withPlayer({ reducedMotion: "reduce" }, { settings: { ...defaults, "ui.motion.reduce": "never" }, state: playing }, async (page) => {
    assert.equal(await motion(page), "full");
    assert.notEqual(await transition(page), "none");
  });
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    assert.equal(await motion(page), null);
    assert.equal(await transition(page), "none");
  });
});

const fontFace = (name, url) => `@font-face { font-family: "${name}"; src: url("${url}"); }`;
const useFont = (page, css) => page.addStyleTag({ content: css });
const timeWidth = (page) => page.locator("lux-player .time").evaluate((node) => {
  const range = document.createRange();
  range.selectNodeContents(node);
  return range.getBoundingClientRect().width;
});

test("the player text uses the font of the host page with the default token", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await useFont(page, `${fontFace("Host Inter", "/inter.ttf")} body { font-family: "Host Inter", serif; }`);
    await page.evaluate(() => document.fonts.ready);
    const families = await page.evaluate(() => {
      const element = document.querySelector("lux-player");
      const time = element.shadowRoot.querySelector(".time");
      return [getComputedStyle(document.body).fontFamily, getComputedStyle(element).fontFamily, getComputedStyle(time).fontFamily];
    });
    assert.equal(families[1], families[0]);
    assert.equal(families[2], families[0]);
    assert.match(families[2], /Host Inter/);
  });
});

test("a font resize updates the clock after ResizeObserver delivery", async () => {
  const errors = [];
  await withPlayer({}, {
    settings: defaults,
    state: playing,
    pageErrors: errors,
    init: () => {
      const NativeResizeObserver = globalThis.ResizeObserver;
      const clockResize = { deliveries: 0, writes: 0 };
      globalThis.clockResize = clockResize;
      globalThis.ResizeObserver = class extends NativeResizeObserver {
        constructor(callback) {
          super((entries, observer) => {
            const probe = entries.find(({ target }) => target.matches(".time-probe"));
            const time = probe?.target.getRootNode().querySelector(".time");
            const before = time?.firstChild;
            callback(entries, observer);
            if (time) {
              clockResize.deliveries += 1;
              if (time.firstChild !== before) clockResize.writes += 1;
            }
          });
        }
      };
    },
  }, async (page) => {
    await useFont(page, [
      fontFace("Tabular Clock", "/inter.ttf"),
      fontFace("Proportional Clock", "/inter-without-tnum.ttf"),
      'body { font-family: "Tabular Clock", serif; }',
    ].join("\n"));
    const deliveries = await fixture(page, async ({ element }) => {
      await document.fonts.load('16px "Tabular Clock"');
      await document.fonts.load('16px "Proportional Clock"');
      await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      globalThis.clockResize.previous = element.shadowRoot.querySelector(".time").firstChild;
      const before = globalThis.clockResize.deliveries;
      document.body.style.fontFamily = '"Proportional Clock", serif';
      return before;
    });
    await page.waitForFunction((before) => {
      const { clockResize, fixture: { element } } = globalThis;
      return clockResize.deliveries > before
        && element.shadowRoot.querySelector(".time").firstChild !== clockResize.previous;
    }, deliveries);
    await page.locator("lux-player .time .digit").first().waitFor();
    assert.equal(await page.evaluate(() => globalThis.clockResize.writes), 0);
    assert.deepEqual(errors, []);
  });
});

for (const [name, url] of [["with", "/inter.ttf"], ["without", "/inter-without-tnum.ttf"]]) {
  test(`the time display keeps its width from 0:00 to 59:59 with a font ${name} tabular figures`, async () => {
    await withPlayer({}, { settings: defaults, state: { ...playing, duration: 3600 }, sections: { duration: 3_600_000_000 } }, async (page) => {
      await useFont(page, `${fontFace("Clock Face", url)} body { font-family: "Clock Face", serif; }`);
      await page.evaluate(() => document.fonts.load('16px "Clock Face"'));
      await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
      const measure = async (seconds) => {
        await update(page, { seek_bar: { playhead: { position_us: seconds * 1_000_000, rate: 0, anchor_us: 0 } } });
        return timeWidth(page);
      };
      const short = new Set();
      for (const seconds of [0, 71, 284, 427, 488, 599]) {
        short.add(Math.round((await measure(seconds)) * 100));
      }
      const long = new Set();
      for (const seconds of [600, 671, 1668, 2706, 3599]) {
        long.add(Math.round((await measure(seconds)) * 100));
      }
      assert.equal(short.size, 1, [...short].join());
      assert.equal(long.size, 1, [...long].join());
    });
  });
}

const ipad = {
  viewport: { width: 1024, height: 768 },
  deviceScaleFactor: 2,
  isMobile: true,
  hasTouch: true,
  userAgent: "Mozilla/5.0 (iPad; CPU OS 18_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Mobile/15E148 Safari/604.1",
};

const pixel = {
  viewport: { width: 412, height: 915 },
  deviceScaleFactor: 2.625,
  isMobile: true,
  hasTouch: true,
  userAgent: "Mozilla/5.0 (Linux; Android 15; Pixel 9) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/141.0.0.0 Mobile Safari/537.36",
};

const creativeColour = [255, 0, 255];
const isCreative = ([red, green, blue]) => red === creativeColour[0] && green === creativeColour[1] && blue === creativeColour[2];
const nextFrames = (page) => page.evaluate(() => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve))));
const placeCreative = (page) => fixture(page, ({ element }, colour) => {
  const node = document.createElement("div");
  node.setAttribute("data-creative", "");
  node.style.cssText = `position:absolute;inset:0;background:rgb(${colour.join(",")})`;
  element.adContainer.append(node);
}, creativeColour);

async function checkAdBreakLayout(page, expected) {
  await nextFrames(page);
  const box = await rects(page);
  const where = JSON.stringify(box);
  assert.equal(box.container.top, box.root.top, where);
  assert.equal(box.container.left, box.root.left, where);
  assert.equal(box.container.right, box.root.right, where);
  assert.ok(box.container.bottom <= box.band.top + 0.5, where);
  assert.ok(box.band.bottom <= box.controls.top + 0.5, where);
  assert.ok(box.controls.bottom <= box.root.bottom + 0.5, where);
  assert.deepEqual([box.root.right - box.root.left, box.root.bottom - box.root.top], expected, where);
  const probe = await fixture(page, async ({ element }) => {
    const { probeAdLayering } = await import("/web/ima_layering_probe.mjs");
    return probeAdLayering({ container: element.adContainer, steps: 8 });
  });
  assert.equal(probe.clear, true, JSON.stringify(probe.obstructions));
  const picture = decodePng(await page.screenshot({ scale: "css" }));
  const inside = (area, fraction) => [Math.round(area.left + (area.right - area.left) * fraction), Math.round(area.top + (area.bottom - area.top) * fraction)];
  for (const fraction of [0.02, 0.5, 0.98]) {
    const [x, y] = inside(box.container, fraction);
    assert.ok(isCreative(picture.pixel(x, y)), `creative at ${x},${y} in ${where}`);
  }
  for (const part of ["band", "controls"]) {
    const [x, y] = inside(box[part], 0.5);
    assert.ok(!isCreative(picture.pixel(x, y)), `${part} at ${x},${y} in ${where}`);
  }
  return box;
}

const refit = (box, fullscreen) => ({ width: Math.round(box.container.right - box.container.left), height: Math.round(box.container.bottom - box.container.top), fullscreen });
const lastRefit = (page) => page.evaluate(() => globalThis.refits.at(-1));

const fullscreenDevices = [
  ["a desktop browser", { viewport: { width: 800, height: 600 } }, undefined, [800, 600], [640, 360]],
  ["an iPad", ipad, undefined, [1024, 768], [640, 360]],
  ["an Android phone", pixel, orientationLock, [412, 915], [396, 222.75]],
];

for (const [name, device, init, full, inline] of fullscreenDevices) {
  test(`an ad break keeps its creative, band and controls visible through fullscreen on ${name}`, { skip: device.isMobile === true && browserName !== "chromium" }, async () => {
    await withPlayer(device, { settings: defaults, state: playing, init: init ?? null }, async (page) => {
      await attachRefitRecorder(page);
      await startAdBreak(page);
      await placeCreative(page);
      const before = await checkAdBreakLayout(page, inline);
      assert.deepEqual(await lastRefit(page), refit(before, false));
      await emitPresentation(page, 1, 1);
      await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
      await page.waitForFunction((size) => globalThis.fixture.element.shadowRoot.querySelector(".root").getBoundingClientRect().width === size, full[0]);
      const entered = await checkAdBreakLayout(page, full);
      assert.deepEqual(await lastRefit(page), refit(entered, true));
      assert.equal(await fixture(page, ({ element }) => element.adContainer.hasAttribute("data-active")), true);
      await emitPresentation(page, 0, 2);
      await page.waitForFunction(() => document.fullscreenElement === null);
      await page.waitForFunction((size) => globalThis.fixture.element.shadowRoot.querySelector(".root").getBoundingClientRect().width === size, inline[0]);
      const left = await checkAdBreakLayout(page, inline);
      assert.deepEqual(await lastRefit(page), refit(left, false));
      await page.evaluate(() => globalThis.fixture.session.destroy());
    });
  });
}

const podPositions = [
  { pod_index: 1, pod_size: 1, skip: "not_skippable" },
  { pod_index: 1, pod_size: 3, skip: "waiting" },
  { pod_index: 2, pod_size: 3, skip: "available" },
  { pod_index: 3, pod_size: 3, skip: "available" },
];

const placeAdControls = (page) => fixture(page, ({ element }) => {
  globalThis.adClicks = [];
  element.adContainer.replaceChildren();
  for (const [name, anchor] of [["skip", "right:0;bottom:0"], ["learn-more", "left:0;top:0"]]) {
    const button = document.createElement("button");
    button.textContent = name;
    button.style.cssText = "position:absolute;width:90px;height:40px;" + anchor;
    button.addEventListener("click", () => globalThis.adClicks.push(name));
    element.adContainer.append(button);
  }
});

const pressAdControl = async (page, device, name) => {
  const box = await page.locator(`lux-player button:text-is("${name}")`).boundingBox();
  const x = box.x + box.width / 2;
  const y = box.y + box.height / 2;
  if (device.hasTouch === true) {
    await page.touchscreen.tap(x, y);
  } else {
    await page.mouse.click(x, y);
  }
};

for (const [name, device, init] of [
  ["a desktop browser", { viewport: { width: 800, height: 600 } }, undefined],
  ["an iPad", ipad, undefined],
  ["an Android phone", pixel, orientationLock],
]) {
  test(`at every pod position the container is clear and Skip and Learn more receive real input on ${name}`, { skip: device.isMobile === true && browserName !== "chromium" && "Requires Chromium touch event injection" }, async () => {
    await withPlayer(device, { settings: defaults, state: playing, init: init ?? null }, async (page) => {
      await startAdBreak(page);
      for (const position of podPositions) {
        await update(page, { modes: { ad: { ...adMode, ...position } } });
        await placeAdControls(page);
        await nextFrames(page);
        const probe = await fixture(page, async ({ element }) => {
          const { probeAdLayering } = await import("/web/ima_layering_probe.mjs");
          return probeAdLayering({ container: element.adContainer, steps: 8 });
        });
        const where = JSON.stringify({ position, obstructions: probe.obstructions });
        assert.equal(probe.clear, true, where);
        for (const control of ["skip", "learn-more"]) {
          await pressAdControl(page, device, control);
        }
        assert.deepEqual(await page.evaluate(() => globalThis.adClicks), ["skip", "learn-more"], where);
      }
    });
  });
}

const showAdControls = (page, skip, owner = "ui") => fixture(page, ({ ui }, { status, owner }) => {
  const controls = ui.section("controls");
  const adControls = ["play_pause", "mute", "volume", "fullscreen"];
  if (owner === "ui") {
    adControls.push("skip_ad", "ad_learn_more");
  }
  for (const item of controls.items) {
    const visible = adControls.includes(item.name);
    const enabled = visible && (item.name !== "skip_ad" || status === "available");
    Object.assign(item, { visible, enabled, focusable: enabled });
  }
  const modes = ui.section("modes");
  ui.update({
    controls,
    modes: { ...modes, ad: { ...modes.ad, owner, provider_owns_skip: owner === "ad", skip: status } },
    focus: { edges: [
      { id: "mute", right: "ad_learn_more" },
      { id: "ad_learn_more", right: "fullscreen" },
    ] },
  });
}, { status: skip, owner });

for (const [input, device] of [["mouse", {}], ["touch", { hasTouch: true }]]) {
  test(`the compact ad band fits waiting and skippable ads with ${input} input`, async () => {
    await withPlayer(device, { settings: defaults, state: playing }, async (page) => {
      await startAdBreak(page);
      await placeCreative(page);
      if (input === "touch") {
        await update(page, { modes: { layout: "mobile" } });
      }
      const player = page.locator("lux-player");
      const band = player.locator("[part=ad-band]");
      const learnMore = player.getByRole("button", { name: "Learn more" });
      const skip = player.getByRole("button", { name: "Skip ad" });
      const volume = player.getByRole("slider", { name: "Volume" });
      for (const [width, tier] of [[620, undefined], [619, "compact"], [480, "compact"], [479, "small"],
        [340, "small"], [339, "narrow"], [240, "narrow"], [239, "minimal"], [200, "minimal"], [620, undefined]]) {
        await showAdControls(page, "waiting");
        await setPlayerWidth(page, width, tier);
        const pod = width >= 620 ? "Ad 1 of 2" : width >= 340 ? "Ad 1/2" : "";
        const countdown = width < 240 ? "Skip in 3" : "Skip in 3 seconds";
        assert.equal(await band.textContent(), pod + countdown);
        assert.equal(await skip.isDisabled(), true);
        assert.equal(await learnMore.isVisible(), width >= 240);
        if (width >= 240) {
          assert.equal(await learnMore.locator(".label").textContent(), width >= 620 ? "Learn more" : "");
        }
        assert.equal(await volume.isVisible(), width >= (input === "touch" ? 480 : 340));
        await showAdControls(page, "available");
        assert.equal(await band.textContent(), pod);
        await skip.click({ trial: true });
        await nextFrames(page);
        const box = await rects(page);
        assert.ok(box.container.top < box.container.bottom, JSON.stringify({ width, box }));
        assert.ok(box.container.bottom <= box.band.top + 0.5, JSON.stringify({ width, box }));
        assert.ok(box.band.bottom <= box.controls.top + 0.5, JSON.stringify({ width, box }));
        for (const control of await player.locator(".controls button:visible, .controls input:visible").all()) {
          const hit = await control.boundingBox();
          assert.ok(hit.width >= 44 && hit.height >= 44 && hit.x >= box.root.left - 0.5
            && hit.x + hit.width <= box.root.right + 0.5 && hit.y + hit.height <= box.root.bottom + 0.5,
          JSON.stringify({ width, name: await control.getAttribute("aria-label"), hit, box }));
        }
      }
    });
  });
}

for (const language of ["es", "ca"]) {
  test(`the compact ad band cuts and overlaps nothing with ${language} strings`, async () => {
    await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
      await startAdBreak(page);
      await placeCreative(page);
      await fixture(page, ({ element }, value) => { element.setAttribute("lang", value); }, language);
      for (const status of ["waiting", "available"]) {
        for (const [width, tier] of [[700, undefined], [620, undefined], [619, "compact"], [480, "compact"], [479, "small"],
          [340, "small"], [339, "narrow"], [240, "narrow"], [239, "minimal"], [200, "minimal"]]) {
          await showAdControls(page, status);
          await setPlayerWidth(page, width, tier);
          await nextFrames(page);
          const found = await fixture(page, ({ element }) => {
            const shadow = element.shadowRoot;
            const host = element.getBoundingClientRect();
            const shown = [...shadow.querySelectorAll(".controls button, .controls input, [part=ad-band] > *")]
              .filter((node) => node.getClientRects().length > 0 && node.getBoundingClientRect().width > 1
                && node.checkVisibility({ opacityProperty: true, visibilityProperty: true }))
              .map((node) => ({ node, name: node.dataset.control ?? node.className, box: node.getBoundingClientRect() }));
            const problems = shown.filter(({ node, box }) => box.left < host.left - 0.5 || box.right > host.right + 0.5
              || box.bottom > host.bottom + 0.5 || node.scrollWidth > node.clientWidth + 1 && node.clientWidth > 0 && !node.matches("input"))
              .map(({ name }) => `cut ${name}`);
            shown.forEach((first, index) => shown.slice(index + 1).forEach((second) => {
              if (!first.node.contains(second.node) && !second.node.contains(first.node)
                && Math.min(first.box.right, second.box.right) - Math.max(first.box.left, second.box.left) > 0.5
                && Math.min(first.box.bottom, second.box.bottom) - Math.max(first.box.top, second.box.top) > 0.5) {
                problems.push(`overlap ${first.name}+${second.name}`);
              }
            }));
            return problems;
          });
          assert.deepEqual(found, [], `${status} at ${width}px`);
        }
      }
    });
  });
}

test("provider ad controls keep receiving input when the ad band compacts", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await startAdBreak(page);
    for (const [width, tier, status] of [[479, "small", "waiting"],
      [340, "small", "waiting"], [339, "narrow", "available"], [300, "narrow", "available"],
      [240, "narrow", "available"], [239, "minimal", "available"]]) {
      await setPlayerWidth(page, width, tier);
      await showAdControls(page, status, "ad");
      await placeAdControls(page);
      await nextFrames(page);
      const probe = await fixture(page, async ({ element }) => {
        const { probeAdLayering } = await import("/web/ima_layering_probe.mjs");
        return probeAdLayering({ container: element.adContainer, steps: 8 });
      });
      assert.equal(probe.clear, true, JSON.stringify({ width, obstructions: probe.obstructions }));
      await pressAdControl(page, {}, "learn-more");
      if (status === "available") {
        await pressAdControl(page, {}, "skip");
      }
      assert.deepEqual(await page.evaluate(() => globalThis.adClicks),
        status === "available" ? ["learn-more", "skip"] : ["learn-more"]);
    }
  });
});

test("a minimal ad player keeps Skip ad and essential transport reachable", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await startAdBreak(page);
    await placeCreative(page);
    await showAdControls(page, "available");
    await setPlayerWidth(page, 240, "narrow");
    const learnMore = page.locator("lux-player [data-control=ad_learn_more]");
    await learnMore.waitFor();
    await learnMore.focus();
    await setPlayerWidth(page, 239, "minimal");
    await learnMore.waitFor({ state: "hidden" });
    assert.equal(await learnMore.isDisabled(), true);
    const player = page.locator("lux-player");
    await player.locator("[data-control=volume]").waitFor({ state: "hidden" });
    await player.locator("[data-control=pip]").waitFor({ state: "hidden" });
    await player.getByRole("button", { name: "Play" }).and(page.locator(":focus")).waitFor();
    await player.getByRole("button", { name: "Mute" }).focus();
    await page.keyboard.press("ArrowRight");
    await player.getByRole("button", { name: "Full screen" }).and(page.locator(":focus")).waitFor();
    await player.getByRole("button", { name: "Skip ad" }).waitFor();
    for (const width of [239, 200]) {
      await setPlayerWidth(page, width, "minimal");
      const bounds = await player.boundingBox();
      for (const name of ["play_pause", "mute", "fullscreen", "skip_ad"]) {
        const control = player.locator(`[data-control=${name}]`);
        const hit = await control.boundingBox();
        assert.ok(hit !== null && hit.x >= bounds.x - 0.5 &&
          hit.x + hit.width <= bounds.x + bounds.width + 0.5 &&
          hit.y >= bounds.y - 0.5 && hit.y + hit.height <= bounds.y + bounds.height + 0.5,
        JSON.stringify({ width, name, bounds, hit }));
      }
      await player.getByRole("button", { name: "Skip ad" }).click({ trial: true });
    }
    await nextFrames(page);
    const box = await rects(page);
    assert.ok(box.container.top < box.container.bottom, JSON.stringify(box));
    assert.ok(box.container.bottom <= box.band.top + 0.5, JSON.stringify(box));
    const probe = await fixture(page, async ({ element }) => {
      const { probeAdLayering } = await import("/web/ima_layering_probe.mjs");
      return probeAdLayering({ container: element.adContainer, steps: 8 });
    });
    assert.equal(probe.clear, true, JSON.stringify(probe.obstructions));
    await setPlayerWidth(page, 240, "narrow");
    await learnMore.waitFor();
    assert.equal(await learnMore.isEnabled(), true);
    await setPlayerWidth(page, 340, "small");
    await player.locator("[data-control=volume]").waitFor();
  });
});

test("an ad break that starts while the player is already fullscreen fills it", async () => {
  await withPlayer({ viewport: { width: 800, height: 600 } }, { settings: defaults, state: playing }, async (page) => {
    await attachRefitRecorder(page);
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => document.fullscreenElement === globalThis.fixture.element);
    await startAdBreak(page);
    await placeCreative(page);
    const box = await checkAdBreakLayout(page, [800, 600]);
    assert.equal(box.container.top, 0);
    await page.evaluate(() => globalThis.fixture.session.destroy());
  });
});

const safeAreas = (page, insets) => page.context().newCDPSession(page).then((session) => session.send("Emulation.setSafeAreaInsetsOverride", { insets }));

test("an ad break in iPhone pseudo-fullscreen stays inside the safe area in portrait and landscape", { skip: browserName !== "chromium" }, async () => {
  await withPlayer(iphone, { settings: defaults, state: playing, init: iphoneSafari }, async (page) => {
    await safeAreas(page, { top: 47, bottom: 34, left: 0, right: 0 });
    await attachRefitRecorder(page);
    await startAdBreak(page);
    await placeCreative(page);
    await emitPresentation(page, 1, 1);
    await page.waitForFunction(() => globalThis.fixture.ui.calls.some((call) => call[0] === "presentation" && call[1] === "FULLSCREEN"));
    assert.equal(await fixture(page, ({ element }) => element.fullscreenMode), "pseudo");
    assert.deepEqual(await fullscreenDialog(page).boundingBox(), { x: 0, y: 0, width: 390, height: 844 });
    await nextFrames(page);
    let box = await rects(page);
    assert.deepEqual([box.root.top, box.root.bottom, box.root.left, box.root.right], [47, 810, 0, 390]);
    await checkAdBreakLayout(page, [390, 763]);
    let picture = decodePng(await page.screenshot({ scale: "css" }));
    for (const y of [2, 30, 46, 811, 830, 842]) {
      assert.ok(!isCreative(picture.pixel(195, y)), `the creative is outside the safe area at y ${y}`);
    }
    assert.deepEqual(await lastRefit(page), refit(box, true));
    await safeAreas(page, { top: 0, bottom: 21, left: 47, right: 47 });
    await page.setViewportSize({ width: 844, height: 390 });
    await page.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".root").getBoundingClientRect().width === 750);
    box = await checkAdBreakLayout(page, [750, 369]);
    assert.deepEqual([box.root.left, box.root.right, box.root.top, box.root.bottom], [47, 797, 0, 369]);
    picture = decodePng(await page.screenshot({ scale: "css" }));
    for (const x of [2, 30, 46, 798, 820, 842]) {
      assert.ok(!isCreative(picture.pixel(x, 100)), `the creative is outside the safe area at x ${x}`);
    }
    assert.equal((await lastRefit(page)).fullscreen, true);
    await emitPresentation(page, 0, 2);
    await page.waitForFunction(() => globalThis.refits.at(-1).fullscreen === false);
    assert.equal(await fullscreenDialog(page).evaluate((node) => node.open), false);
    await page.evaluate(() => globalThis.fixture.session.destroy());
  });
});

const hostBox = (page) => fixture(page, ({ element }) => (({ width, height }) => [Math.round(width), Math.round(height)])(element.getBoundingClientRect()));
const hostRatio = (page) => fixture(page, ({ element }) => getComputedStyle(element).aspectRatio);
const resize = (page, size) => page.evaluate((value) => globalThis.fixture.ui.update({ size: value }), size);
const latched = (width, height) => ({ latched: true, aspect_ratio: { width, height } });
const countTransitions = (page) => fixture(page, ({ element }) => (
  globalThis.fixture.transitions = 0,
  element.addEventListener("transitionrun", (event) => {
    if (event.target === element && event.propertyName === "aspect-ratio") globalThis.fixture.transitions += 1;
  }),
  0
));
const transitions = (page) => page.evaluate(() => globalThis.fixture.transitions);
const settled = (page, ratio) => page.waitForFunction(
  (wanted) => getComputedStyle(globalThis.fixture.element).aspectRatio === wanted, ratio);
const still = { reducedMotion: "reduce" };

test("the host takes the preferred aspect ratio from the size section", async () => {
  const sections = { size: { mode: "fixed", latched: false, aspect_ratio: { width: 4, height: 3 } } };
  await withPlayer(still, { settings: defaults, state: playing, sections }, async (page) => {
    assert.equal(await hostRatio(page), "4 / 3");
    assert.deepEqual(await hostBox(page), [640, 480]);
    for (const [ratio, height] of [[[16, 9], 360], [[1, 1], 640], [[64, 27], 270], [[9, 16], 1138]]) {
      await resize(page, { mode: "dynamic", ...latched(...ratio) });
      assert.equal(await hostRatio(page), `${ratio[0]} / ${ratio[1]}`);
      assert.deepEqual(await hostBox(page), [640, height]);
      const inner = await fixture(page, ({ element }) => [".root", ".surface"].map((selector) =>
        Math.round(element.shadowRoot.querySelector(selector).getBoundingClientRect().height)));
      assert.deepEqual(inner, [height, height]);
    }
  });
});

test("an explicit host size or aspect ratio always wins over the size section", async () => {
  const sections = { size: latched(9, 16) };
  await withPlayer(still, { settings: defaults, state: playing, sections }, async (page) => {
    await fixture(page, ({ element }) => (element.style.width = '400px', element.style.height = '300px', 0));
    assert.deepEqual(await hostBox(page), [400, 300]);
    await resize(page, latched(1, 1));
    assert.deepEqual(await hostBox(page), [400, 300]);
    await fixture(page, ({ element }) => (element.style.width = '', element.style.height = '270px', 0));
    assert.deepEqual(await hostBox(page), [270, 270]);
    await fixture(page, ({ element }) => (element.style.height = '', element.style.width = '640px', element.style.aspectRatio = '', 0));
    await page.addStyleTag({ content: "lux-player { aspect-ratio: 4 / 3; }" });
    await resize(page, latched(9, 16));
    assert.equal(await hostRatio(page), "4 / 3");
    assert.deepEqual(await hostBox(page), [640, 480]);
  });
});

test("a new ratio is one transition of the medium duration", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    assert.equal(await fixture(page, ({ element }) => element.getAnimations().length), 0);
    await countTransitions(page);
    await resize(page, { mode: "dynamic", ...latched(4, 3) });
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element).transitionDuration), "0.2s");
    assert.equal(await fixture(page, ({ element }) => getComputedStyle(element).transitionProperty), "aspect-ratio");
    await settled(page, "4 / 3");
    await resize(page, latched(4, 3));
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    assert.equal(await transitions(page), 1);
  });
});

test("reduced motion applies a new ratio immediately", async () => {
  const cases = [
    [{ reducedMotion: "reduce" }, "platform", 0],
    [{ reducedMotion: "no-preference" }, "always", 0],
    [{ reducedMotion: "reduce" }, "never", 1],
  ];
  for (const [options, preference, expected] of cases) {
    const settings = { ...defaults, "ui.motion.reduce": preference };
    await withPlayer(options, { settings, state: playing }, async (page) => {
      if (preference === "never") {
        await page.evaluate(() => document.documentElement.setAttribute("data-lux-motion", "full"));
      }
      await countTransitions(page);
      await resize(page, latched(4, 3));
      if (expected === 0) {
        assert.deepEqual(await hostBox(page), [640, 480], preference);
      }
      await settled(page, "4 / 3");
      assert.equal(await transitions(page), expected, preference);
    });
  }
});

test("full screen and picture-in-picture leave the host ratio alone", async () => {
  await withPlayer({}, { settings: defaults, state: playing, sections: { size: latched(4, 3) } }, async (page) => {
    await countTransitions(page);
    await resize(page, { active: false, ...latched(1, 1) });
    assert.equal(await hostRatio(page), "4 / 3");
    assert.deepEqual(await hostBox(page), [640, 480]);
    await resize(page, { active: true });
    assert.equal(await hostRatio(page), "1 / 1");
    assert.deepEqual(await hostBox(page), [640, 640]);
    assert.equal(await transitions(page), 0);
  });
});

test("a UI that starts inactive keeps the default shape until the section applies", async () => {
  const sections = { size: { active: false, ...latched(1, 1) } };
  await withPlayer({}, { settings: defaults, state: playing, sections }, async (page) => {
    assert.equal(await hostRatio(page), "auto");
    assert.deepEqual(await hostBox(page), [640, 360]);
    await resize(page, { active: true });
    assert.deepEqual(await hostBox(page), [640, 640]);
  });
});

test("detaching the player restores the default shape", async () => {
  await withPlayer({}, { settings: defaults, state: playing, sections: { size: latched(1, 1) } }, async (page) => {
    assert.deepEqual(await hostBox(page), [640, 640]);
    await fixture(page, ({ element }) => (element.player = null, 0));
    assert.equal(await hostRatio(page), "auto");
    assert.deepEqual(await hostBox(page), [640, 360]);
  });
});

test("the mobile layout keeps its controls inside the preferred shape", async () => {
  const sections = { layout: "mobile", size: latched(4, 3) };
  await withPlayer({}, { settings: defaults, state: playing, sections }, async (page) => {
    assert.deepEqual(await hostBox(page), [640, 480]);
    const controls = await fixture(page, ({ element }) => (() => {
      const host = element.getBoundingClientRect();
      const box = element.shadowRoot.querySelector(".controls").getBoundingClientRect();
      return { inside: box.top >= host.top && box.bottom <= host.bottom + 1, atBottom: Math.abs(box.bottom - host.bottom) <= 1 };
    })());
    assert.deepEqual(controls, { inside: true, atBottom: true });
    await fixture(page, ({ element }) => (element.style.width = '320px', 0));
    await resize(page, latched(32, 9));
    await settled(page, "32 / 9");
    await page.waitForFunction(() => globalThis.fixture.element.getBoundingClientRect().height > 100);
    const narrow = await fixture(page, ({ element }) => (() => {
      const host = element.getBoundingClientRect();
      const bar = element.shadowRoot.querySelector(".controls").getBoundingClientRect();
      return { grew: host.height > 320 * 9 / 32, inside: bar.bottom <= host.bottom + 1, exposed: Math.round(bar.top - host.top) };
    })());
    assert.deepEqual({ ...narrow, exposed: narrow.exposed >= 44 }, { grew: true, inside: true, exposed: true }, JSON.stringify(narrow));
    await fixture(page, ({ element }) => (element.style.height = '100px', 0));
    assert.deepEqual(await hostBox(page), [320, 100]);
    const short = await fixture(page, ({ element }) => (() => {
      const host = element.getBoundingClientRect();
      const heights = [".surface", ".captions"].map((selector) =>
        Math.round(element.shadowRoot.querySelector(selector).getBoundingClientRect().height));
      return { exposed: Math.round(element.shadowRoot.querySelector(".controls").getBoundingClientRect().top - host.top), heights,
        spills: document.elementFromPoint(host.left + 5, host.bottom + 5) === element };
    })());
    assert.deepEqual(short, { exposed: 48, heights: [100, 100], spills: false });
  });
});

test("a short player at the narrowest ratio is never lower than four targets", async () => {
  await withPlayer(still, { settings: defaults, state: playing, sections: { size: latched(32, 9) } }, async (page) => {
    await settled(page, "32 / 9");
    await page.waitForFunction(() => Math.round(globalThis.fixture.element.getBoundingClientRect().height) === 180);
    await setPlayerWidth(page, 320, "narrow");
    assert.deepEqual(await hostBox(page), [320, 176]);
  });
});

test("a sized mobile player gives an ad break the whole 16:9 box", async () => {
  const sections = { layout: "mobile", size: latched(16, 9) };
  await withPlayer(still, { settings: defaults, state: playing, sections }, async (page) => {
    await fixture(page, ({ element }) => (element.style.width = '400px', 0));
    assert.deepEqual(await hostBox(page), [400, 225]);
    await update(page, { modes: { ad: { ...adMode, active: true } } });
    await page.locator("lux-player [part=root][data-ad]").waitFor({ state: "attached" });
    await page.waitForFunction(() => globalThis.fixture.element.adContainer.getBoundingClientRect().height >= 225);
    const ad = await rects(page);
    assert.ok(ad.container.bottom - ad.container.top >= 225, JSON.stringify(ad));
    await update(page, { modes: { ad: { ...adMode, active: false } } });
    assert.deepEqual(await hostBox(page), [400, 225]);
  });
});

const addSkipButton = (page) => fixture(page, ({ element }) => {
  element.adContainer.append(Object.assign(document.createElement("button"), { id: "skip", textContent: "Skip" }));
});
const handFocus = (page, options = {}) => fixture(page, ({ element }, handOptions) => element.handFocusToAd(() => {
  element.shadowRoot.getElementById("skip").focus();
  return true;
}, handOptions), options);
const returnFocus = (page) => fixture(page, ({ element }) => element.returnFocusFromAd());
const focusedIn = (page) => fixture(page, ({ element }) => (element.shadowRoot.activeElement?.id || element.shadowRoot.activeElement?.getAttribute("data-control")) ?? element.shadowRoot.activeElement?.getAttribute("part") ?? document.activeElement?.id);

test("focus moves to the ad for keyboard users and returns to where it was", async () => {
  await withPlayer({}, { settings: defaults, state: playing }, async (page) => {
    await addSkipButton(page);
    assert.equal(await handFocus(page), false);
    assert.equal(await returnFocus(page), false);
    await page.locator("lux-player [data-control=mute]").focus();
    assert.equal(await handFocus(page), true);
    assert.equal(await focusedIn(page), "skip");
    assert.equal(await returnFocus(page), true);
    assert.equal(await focusedIn(page), "mute");
    assert.equal(await returnFocus(page), false);
    await update(page, { focus: { target: "mute" } });
    assert.equal(await handFocus(page), true);
    await update(page, { focus: { target: "mute" } });
    assert.equal(await focusedIn(page), "skip");
    assert.equal(await returnFocus(page), true);
    await page.getByRole("button", { name: "Play" }).click();
    assert.equal(await handFocus(page), false);
    await page.evaluate(() => document.body.append(Object.assign(document.createElement("button"), { id: "outside", textContent: "Outside" })));
    await page.locator("#outside").focus();
    assert.equal(await handFocus(page), false);
    assert.equal(await handFocus(page, { requested: true }), true);
    assert.equal(await focusedIn(page), "skip");
    assert.equal(await returnFocus(page), true);
    assert.equal(await page.evaluate(() => document.activeElement.id), "outside");
    assert.equal(await handFocus(page, { requested: true }), true);
    await page.locator("#outside").focus();
    assert.equal(await returnFocus(page), false);
    assert.equal(await page.evaluate(() => document.activeElement.id), "outside");
  });
});

test("on the tv layout an unfocused page hands focus to the ad and ArrowUp asks for it again", async () => {
  await withPlayer({}, { settings: { ...defaults, "ui.spatial_navigation": "on" }, state: playing }, async (page) => {
    await addSkipButton(page);
    assert.equal(await handFocus(page), true);
    assert.equal(await focusedIn(page), "skip");
    assert.equal(await returnFocus(page), true);
    assert.equal(await focusedIn(page), "root");
    await fixture(page, ({ element }) => {
      globalThis.fixture.requests = 0;
      element.addEventListener("adfocusrequest", (event) => { globalThis.fixture.requests += 1; if (globalThis.fixture.accept) event.preventDefault(); });
    });
    const requests = () => page.evaluate(() => globalThis.fixture.requests);
    await clearCalls(page);
    await page.keyboard.press("ArrowUp");
    assert.equal(await requests(), 0);
    await startAdBreak(page);
    await clearCalls(page);
    await page.keyboard.press("ArrowUp");
    assert.equal(await requests(), 1);
    const unhandled = (await rawIntents(page)).length + (await keys(page)).length;
    assert.ok(unhandled > 0);
    await page.evaluate(() => {
      globalThis.fixture.accept = true;
    });
    await clearCalls(page);
    await page.keyboard.press("ArrowUp");
    assert.equal(await requests(), 2);
    assert.deepEqual(await rawIntents(page), []);
    assert.deepEqual(await keys(page), []);
  });
});

const squares = (page) => fixture(page, ({ element }) => [...element.shadowRoot.querySelectorAll(".statistics-square")]
  .map((square) => square.classList.contains("on") ? "on" : "hint"));
const codeView = (page) => page.locator("lux-player [part=statistics-code]");
const panel = (page) => page.locator("lux-player [part=stats]");
const code = ["ArrowUp", "ArrowRight", "ArrowDown", "ArrowLeft", "ArrowUp"];
const actions = async (page) => (await intents(page)).filter(([kind]) => kind !== "FOCUS_CONTROL");
const settingsCentre = async (page) => {
  const box = await page.locator("lux-player [data-control=settings]").boundingBox();
  return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
};

async function holdSettings(page) {
  const centre = await settingsCentre(page);
  await page.mouse.move(centre.x, centre.y);
  await page.mouse.down();
  await page.clock.runFor(5000);
  await codeView(page).waitFor();
  await page.mouse.up();
}

async function withStatistics(config, body, options = {}) {
  await withPlayer(options, { settings: defaults, state: playing, ...config }, async (page) => {
    await page.clock.install();
    await page.clock.pauseAt(Date.now() + 10_000);
    await clearCalls(page);
    await body(page);
  });
}

test("holding the settings button for five seconds asks for the code and the arrows open statistics", async () => {
  await withStatistics({}, async (page) => {
    const centre = await settingsCentre(page);
    await page.mouse.move(centre.x, centre.y);
    await page.mouse.down();
    const root = page.locator("lux-player [part=root]");
    await page.clock.runFor(599);
    assert.equal(await root.getAttribute("data-statistics-hold"), null);
    await page.clock.runFor(1);
    assert.equal(await root.getAttribute("data-statistics-hold"), "");
    await page.clock.runFor(4400);
    await codeView(page).waitFor();
    await page.mouse.up();
    assert.equal(await root.getAttribute("data-statistics-hold"), null);
    assert.deepEqual(await actions(page), []);
    assert.equal(await codeView(page).getAttribute("aria-label"), "Statistics code");
    assert.equal(await page.locator("lux-player .statistics-swipe").isHidden(), true);
    await page.keyboard.press("ArrowUp");
    await page.keyboard.press("ArrowRight");
    assert.deepEqual(await squares(page), ["on", "on", "hint", "hint", "hint"]);
    for (const key of code.slice(2)) {
      await page.keyboard.press(key);
    }
    assert.equal(await codeView(page).getAttribute("data-result"), "ok");
    await page.clock.runFor(560);
    await panel(page).waitFor();
    assert.equal(await codeView(page).isHidden(), true);
    assert.equal(await fixture(page, ({ element }) => element.statsVisible), true);
    assert.deepEqual(await keys(page), []);
    await page.keyboard.press("Escape");
    assert.equal(await panel(page).isHidden(), true);
  });
});

test("an early release or a drifting mouse leaves the settings button alone", async () => {
  await withStatistics({}, async (page) => {
    const centre = await settingsCentre(page);
    await page.mouse.move(centre.x, centre.y);
    await page.mouse.down();
    await page.clock.runFor(4999);
    await page.mouse.up();
    await page.clock.runFor(10);
    assert.equal(await codeView(page).isHidden(), true);
    assert.equal((await actions(page)).length, 1);
    await clearCalls(page);
    await page.mouse.down();
    await page.mouse.move(centre.x - 30, centre.y);
    await page.clock.runFor(6000);
    assert.equal(await codeView(page).isHidden(), true);
    await page.mouse.up();
  });
});

for (const [reducedMotion, scale] of [["no-preference", 1], ["reduce", 1], ["no-preference", .75], ["reduce", 1.25]]) {
  test(`the statistics code clears the controls and hides captions with ${reducedMotion} motion at scale ${scale}`, async () => {
    await withPlayer({ reducedMotion }, { settings: defaults, state: playing }, async (page) => {
      await page.evaluate((document) => {
        const { element, player } = globalThis.fixture;
        element.style.width = "240px";
        element.style.height = "135px";
        element.captionsFactory = () => ({
          take: () => ({ changed: true, version: 1, showing: 1, cueCount: 1 }),
          read: () => document,
        });
        player.tracks = [{ id: "en", kind: 0, label: "English", language: "en", mode: 2 }];
        player.emit("loadedmetadata");
      }, captionDocument);
      await scalePlayer(page, scale);
      const cue = page.locator("lux-player [data-caption-cue]");
      await cue.waitFor();
      await update(page, { modes: { chrome_visible: false } });
      await page.locator("lux-player [part=root]").focus();
      await page.keyboard.press("Alt+ArrowUp");
      await codeView(page).waitFor();
      assert.equal(await cue.isVisible(), false);
      const measure = () => fixture(page, async ({ element }) => {
        const root = element.shadowRoot.querySelector("[part=root]");
        const shade = root.querySelector(".statistics-code");
        const group = shade.querySelector(".statistics-content");
        const animations = group.getAnimations();
        const durations = animations.map((animation) => animation.effect.getTiming().duration);
        await Promise.allSettled(animations.map((animation) => animation.finished));
        const area = shade.getBoundingClientRect();
        const block = group.getBoundingClientRect();
        const controls = root.querySelector("[part=controls]");
        const visible = [...controls.querySelectorAll(".track, button[data-control], .time:not(:empty)")]
          .filter((node) => node.getClientRects().length > 0 && getComputedStyle(node).visibility === "visible");
        const top = Math.min(...visible.map((node) => node.getBoundingClientRect().top - area.top));
        return {
          durations, height: area.height, width: area.width, blockHeight: block.height,
          centre: block.top + block.height / 2 - area.top, top,
        };
      });
      const hidden = await measure();
      assert.deepEqual([hidden.width, hidden.height], [240 * scale, 135 * scale]);
      assert.ok(Math.abs(hidden.centre - hidden.height / 2) < .1);
      await update(page, { modes: { chrome_visible: true } });
      const shown = await measure();
      assert.ok((shown.top - (shown.height + shown.blockHeight) / 2) / scale < 10);
      assert.ok(Math.abs(shown.centre - shown.top / 2) < 1, JSON.stringify(shown));
      assert.deepEqual(shown.durations, reducedMotion === "reduce" ? [] : [300]);
      await update(page, { modes: { chrome_visible: false } });
      const returned = await measure();
      assert.ok(Math.abs(returned.centre - returned.height / 2) < .1);
      assert.deepEqual(returned.durations, reducedMotion === "reduce" ? [] : [300]);
      await page.keyboard.press("Escape");
      await cue.waitFor();
    });
  });
}

test("a wrong direction shakes the code and clears it, and a tap or Escape leaves", async () => {
  await withStatistics({}, async (page) => {
    await holdSettings(page);
    await page.keyboard.press("ArrowUp");
    await page.keyboard.press("ArrowUp");
    assert.equal(await codeView(page).getAttribute("data-result"), "bad");
    await page.clock.runFor(420);
    assert.equal(await codeView(page).getAttribute("data-result"), "");
    assert.deepEqual(await squares(page), ["hint", "hint", "hint", "hint", "hint"]);
    await page.keyboard.press("Escape");
    assert.equal(await codeView(page).isHidden(), true);
    await holdSettings(page);
    await codeView(page).click({ position: { x: 5, y: 5 } });
    assert.equal(await codeView(page).isHidden(), true);
    assert.equal(await panel(page).isHidden(), true);
    assert.deepEqual(await actions(page), []);
  });
});

test("Alt with the arrows enters the code and a held Enter opens it", async () => {
  await withStatistics({}, async (page) => {
    await page.locator("lux-player [part=root]").focus();
    for (const key of code) {
      await page.keyboard.press(`Alt+${key}`);
    }
    await page.clock.runFor(560);
    await panel(page).waitFor();
    await page.keyboard.press("Alt+ArrowUp");
    assert.equal(await panel(page).isHidden(), true);
    await clearCalls(page);
    const settings = page.locator("lux-player [data-control=settings]");
    await settings.focus();
    await page.keyboard.down("Enter");
    await page.clock.runFor(5000);
    await codeView(page).waitFor();
    await page.keyboard.up("Enter");
    assert.deepEqual(await actions(page), []);
    await page.keyboard.press("Escape");
    await settings.focus();
    await page.keyboard.press("Enter");
    assert.equal((await actions(page)).length, 1);
    await clearCalls(page);
    await settings.focus();
    await page.keyboard.press(" ");
    assert.equal((await actions(page)).length, 1);
  });
});

test("a finger holds the settings button and swipes the code", async () => {
  await withStatistics({}, async (page) => {
    const centre = await settingsCentre(page);
    const settings = page.locator("lux-player [data-control=settings]");
    const finger = { pointerType: "touch", isPrimary: true, pointerId: 7, button: 0 };
    await settings.dispatchEvent("pointerdown", { ...finger, clientX: centre.x, clientY: centre.y });
    await settings.dispatchEvent("pointermove", { ...finger, clientX: centre.x - 40, clientY: centre.y });
    await page.clock.runFor(5000);
    await codeView(page).waitFor();
    await settings.dispatchEvent("pointerup", { ...finger, clientX: centre.x - 40, clientY: centre.y });
    assert.equal(await page.locator("lux-player .statistics-swipe").innerText(), "Swipe");
    for (const [x, y] of [[0, -60], [60, 0], [0, 60], [-60, 0], [0, -60]]) {
      await codeView(page).dispatchEvent("pointerdown", { ...finger, clientX: 200, clientY: 200 });
      await codeView(page).dispatchEvent("pointerup", { ...finger, clientX: 200 + x, clientY: 200 + y });
    }
    await page.clock.runFor(560);
    await panel(page).waitFor();
  }, { hasTouch: true });
});

test("scrolling over the squares enters arrows and never seeks", async () => {
  await withStatistics({}, async (page) => {
    await holdSettings(page);
    await clearCalls(page);
    const cancelled = await fixture(page, ({ element }) => [[0, 60], [-130, 0]].map(([deltaX, deltaY]) => {
      const event = new WheelEvent("wheel", { deltaX, deltaY, bubbles: true, composed: true, cancelable: true });
      element.shadowRoot.querySelector("[part=statistics-code]").dispatchEvent(event);
      return event.defaultPrevented;
    }));
    assert.deepEqual(cancelled, [true, true]);
    assert.deepEqual(await squares(page), ["on", "on", "hint", "hint", "hint"]);
    assert.deepEqual(await actions(page), []);
  });
});

test("a long press that arrives as a right click asks for the arrows by swipe", async () => {
  await withStatistics({}, async (page) => {
    await page.mouse.move(20, 20);
    await page.clock.runFor(1000);
    const centre = await settingsCentre(page);
    const prevented = await fixture(page, ({ element }, { x, y }) => {
      const event = new MouseEvent("contextmenu", {
        button: 2, clientX: x, clientY: y, bubbles: true, composed: true, cancelable: true,
      });
      element.shadowRoot.querySelector("[data-control=settings]").dispatchEvent(event);
      return event.defaultPrevented;
    }, centre);
    assert.equal(prevented, true);
    await codeView(page).waitFor();
    assert.equal(await page.locator("lux-player .statistics-swipe").innerText(), "Swipe");
  });
});

test("the statistics setting removes every way in", async () => {
  await withStatistics({ settings: { ...defaults, "ui.statistics.enabled": false, "qoe.enabled": true } }, async (page) => {
    const centre = await settingsCentre(page);
    await page.mouse.move(centre.x, centre.y);
    await page.mouse.down();
    await page.clock.runFor(6000);
    await page.mouse.up();
    assert.equal(await codeView(page).isHidden(), true);
    assert.equal(await page.locator("lux-player [part=root]").getAttribute("data-statistics"), null);
    assert.notEqual(await page.locator("lux-player [data-control=settings]")
      .evaluate((node) => getComputedStyle(node).touchAction), "none");
    await page.keyboard.press("Alt+ArrowUp");
    assert.equal(await codeView(page).isHidden(), true);
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    assert.equal(await panel(page).isHidden(), true);
  });
});

test("statistics stay available with quality of experience collection off", async () => {
  await withStatistics({ settings: { ...defaults, "qoe.enabled": false } }, async (page) => {
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    await panel(page).waitFor();
  });
});

test("the panel closes, copies every row and is never offered under 240 wide", async () => {
  await withStatistics({}, async (page) => {
    await page.evaluate(() => {
      Object.defineProperty(navigator, "clipboard", {
        configurable: true,
        value: { writeText: async (text) => { globalThis.copied = text; } },
      });
    });
    await fixture(page, ({ element }) => { element.statsVisible = true; });
    const copy = page.locator("lux-player [part~=stats-copy-button]");
    await copy.click();
    await page.waitForFunction(() => globalThis.copied !== undefined);
    const text = await page.evaluate(() => globalThis.copied);
    assert.match(text, /^Dropped: 3$/m);
    assert.match(text, /^Position: .+$/m);
    assert.equal(await copy.getAttribute("aria-label"), "Copied");
    await setPlayerWidth(page, 239, "minimal");
    assert.equal(await panel(page).isHidden(), true);
    await page.locator("lux-player [part=root]").focus();
    await page.keyboard.press("Alt+ArrowUp");
    assert.equal(await codeView(page).isHidden(), true);
  });
});

test("the code squares stay inside a narrow and a portrait player", async () => {
  for (const [width, ratio] of [[240, "16 / 9"], [360, "9 / 16"]]) {
    await withStatistics({}, async (page) => {
      await fixture(page, ({ element }, [wide, aspect]) => {
        element.style.width = `${wide}px`;
        element.style.aspectRatio = aspect;
        element.style.height = aspect === "9 / 16" ? `${wide * 16 / 9}px` : "";
      }, [width, ratio]);
      await page.locator("lux-player [part=root]").focus();
      await page.keyboard.press("Alt+ArrowUp");
      await codeView(page).waitFor();
      const player = await page.locator("lux-player [part=root]").boundingBox();
      for (const square of await page.locator("lux-player .statistics-square").all()) {
        const box = await square.boundingBox();
        assert.ok(box.width > 20 && box.x >= player.x && box.y >= player.y
          && box.x + box.width <= player.x + player.width + 1 && box.y + box.height <= player.y + player.height + 1,
          `${width}: ${JSON.stringify({ box, player })}`);
      }
    });
  }
});

test("the code squares shrink with a small player and keep their size upright", async () => {
  const sizes = [
    [960, 540, 58, 10, 32],
    [400, 225, 38, 6, 22],
    [300, 169, 32, 6, 22],
    [360, 640, 50, 10, 32],
  ];
  for (const [width, height, side, gap, arrow] of sizes) {
    await withStatistics({}, async (page) => {
      await fixture(page, ({ element }, [wide, tall]) => {
        element.style.width = `${wide}px`;
        element.style.height = `${tall}px`;
        element.style.aspectRatio = "auto";
      }, [width, height]);
      await page.locator("lux-player [part=root]").focus();
      await page.keyboard.press("Alt+ArrowUp");
      await codeView(page).waitFor();
      const squares = page.locator("lux-player .statistics-square");
      const measured = await squares.nth(1).evaluate((second) => {
        const first = second.previousElementSibling;
        const size = (node) => ({ left: node.offsetLeft, top: node.offsetTop, width: node.offsetWidth });
        return { first: size(first), second: size(second), arrow: parseFloat(getComputedStyle(second.querySelector(".icon")).width) };
      });
      const upright = height > width;
      const between = upright
        ? measured.second.top - measured.first.top - measured.first.width
        : measured.second.left - measured.first.left - measured.first.width;
      assert.deepEqual([measured.first.width, between, Math.round(measured.arrow)], [side, gap, arrow], `${width}x${height}`);
    });
  }
});

test("a notice names the problem, can be dismissed and leaves the fullscreen controls alone", async () => {
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults, state: playing, sections: { phase: "playing", duration: 600_000_000 },
  }, async (page) => {
    const notice = page.locator("lux-player .notice");
    const announced = page.locator("lux-player .notice-host[aria-live=polite]");
    assert.equal(await notice.isVisible(), false);
    await update(page, { modes: { phase: "playing", notice: { code: 3001, sequence: 1 } } });
    assert.equal(await announced.innerText(), "This video is incomplete. It ends at 10:00.");
    const dismiss = notice.getByRole("button", { name: "Dismiss" });
    const [box, root] = [await notice.boundingBox(), await page.locator("lux-player .root").boundingBox()];
    assert.deepEqual([Math.round(box.x - root.x), Math.round(box.y - root.y)], [16, 16]);
    await dismiss.click();
    assert.deepEqual(await intents(page), [["DISMISS_NOTICE", {}]]);
    await update(page, { modes: { phase: "playing", notice: { code: 6001, sequence: 2 } } });
    assert.equal(await announced.innerText(), "Subtitles can’t be shown.");
    await update(page, { modes: { phase: "playing", notice: null } });
    assert.equal(await notice.isVisible(), false);
  });
});

test("a notice fits small players and offers no button to a remote", async () => {
  await withPlayer({ reducedMotion: "reduce" }, { settings: defaults, state: playing }, async (page) => {
    const notice = page.locator("lux-player .notice");
    await update(page, { modes: { phase: "playing", notice: { code: 8004, sequence: 1 } } });
    for (const [width, button, icon, left] of [[640, true, true, 16], [400, true, true, 8], [320, false, true, 8], [220, false, false, 8]]) {
      await page.locator("lux-player").evaluate((node, value) => { node.style.width = `${value}px`; }, width);
      const [box, root] = [await notice.boundingBox(), await page.locator("lux-player .root").boundingBox()];
      assert.equal(Math.round(box.x - root.x), left, `inset at ${width}`);
      assert.ok(box.x + box.width <= root.x + root.width, `inside at ${width}`);
      assert.equal(await notice.locator("button").isVisible(), button, `button at ${width}`);
      assert.equal(await notice.locator(":scope > .icon, :scope > svg").first().isVisible(), icon, `icon at ${width}`);
    }
    await page.locator("lux-player").evaluate((node) => { node.style.width = "640px"; });
    await update(page, { modes: { phase: "playing", layout: "tv", notice: { code: 8004, sequence: 1 } } });
    assert.equal(await notice.locator("button").isVisible(), false);
  });
});

const themeAnimations = (style) => ({ settings_menu: style, animations: {}, slots: [], reduced_slots: [] });

const cardBoxes = (page) => fixture(page, ({ element }) => {
  const root = element.shadowRoot;
  const player = element.getBoundingClientRect();
  const box = (selector) => {
    const rect = root.querySelector(selector).getBoundingClientRect();
    return {
      left: Math.round(rect.left - player.left), top: Math.round(rect.top - player.top),
      right: Math.round(player.right - rect.right), bottom: Math.round(player.bottom - rect.bottom),
      width: Math.round(rect.width),
    };
  };
  const style = (selector) => getComputedStyle(root.querySelector(selector));
  return {
    body: box(".error-body"), icon: style(".error-symbol").display, align: style(".error-body").textAlign,
    surface: style(".error-body").backgroundColor, retry: style(".error-retry").backgroundColor,
  };
});

async function themedPlayer(style, [width, height], modes, body) {
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults, state: playing, sections: { themeAnimations: themeAnimations(style) },
  }, async (page) => {
    await page.locator("lux-player").evaluate((element, size) => {
      element.style.width = `${size.width}px`;
      element.style.height = `${size.height}px`;
    }, { width, height });
    await update(page, { modes });
    await body(page);
  });
}

test("panel settings place compact commands before Statistics", async () => {
  for (const [size, command, expected] of [
    [[600, 338], "pip", ["Picture in picture", "Statistics"]],
    [[330, 587], "mute", ["Mute", "Statistics"]],
  ]) {
    await themedPlayer("panel", size, {}, async (page) => {
      await page.waitForFunction(({ width }) => {
        const root = document.querySelector("lux-player").shadowRoot.querySelector("[part=root]");
        return root.hasAttribute(width < 480 ? "data-width-narrow" : "data-width-compact");
      }, { width: size[0] });
      if (size[0] < 480) {
        await page.locator("lux-player").evaluate((element) => {
          element.shadowRoot.querySelector("[part=root]").setAttribute("data-upright", "");
        });
      }
      await page.evaluate(async (name) => {
        const { controlsSection } = await import("/fake-ui.mjs");
        const controls = controlsSection({ menuOpen: true });
        const item = controls.items.find((control) => control.name === name);
        Object.assign(item, { visible: true, enabled: true, focusable: true });
        globalThis.fixture.ui.pictureInPictureAvailable = name === "pip";
        globalThis.fixture.ui.update({
          controls,
          menu: {
            open: true, path: [], highlighted: 0,
            root: {
              id: "", label_key: "", kind: "choice", selected: false,
              children: [{
                id: "control:statistics", label_key: "statistics.title",
                kind: "command", selected: false, children: [],
              }],
            },
          },
        });
      }, command);
      const rows = page.locator("lux-player .menu [role^=menuitem]");
      assert.deepEqual(await rows.allTextContents(), expected);
      const focusedRow = () => fixture(page, ({ element }) => element.shadowRoot.activeElement.textContent);
      const statistics = rows.getByText("Statistics", { exact: true });
      assert.equal(await focusedRow(), "Statistics");
      await page.keyboard.press("ArrowUp");
      assert.equal(await focusedRow(), expected[0]);
      await page.keyboard.press("ArrowDown");
      assert.equal(await focusedRow(), "Statistics");
      await page.keyboard.press("Enter");
      assert.deepEqual((await intents(page)).at(-1), ["MENU_PICK", { argument: 0 }]);
      const intentCount = (await intents(page)).length;
      await statistics.click();
      assert.deepEqual((await intents(page)).slice(intentCount), [["MENU_PICK", { argument: 0 }]]);
    });
  }
});

test("TV list plug-in pages keep their usual travel distance", async () => {
  await withPlayer({ reducedMotion: "no-preference" }, {
    settings: defaults, sections: { layout: "tv" },
  }, async (page) => {
    const root = {
      id: "plugin", label_key: "menu.audio", kind: "submenu", selected: false,
      children: [{
        id: "tracks", label_key: "menu.audio", kind: "submenu", selected: false,
        children: [{ id: "track", label_key: "menu.audio", kind: "choice", selected: true, children: [] }],
      }],
    };
    const menu = { open: true, plugin: true, path: [], highlighted: 0, root };
    await update(page, {
      theme_animations: { ...themeAnimations("list"), animations: { "menu.page": {} } }, menu,
    });
    const panel = page.locator('lux-player .menu[data-menu-style="list"][data-plugin]');
    await panel.waitFor();
    await update(page, { menu: { ...menu, path: [0] } });
    await page.locator('lux-player .menu[data-plugin][data-turning]').waitFor();
    const keyframes = await panel.locator("ul").first().evaluate((list) =>
      list.getAnimations().flatMap((animation) => animation.effect.getKeyframes()
        .map((frame) => frame.translate).filter(Boolean).map((value) => Number.parseFloat(value))));
    assert.deepEqual(keyframes, [32]);
  });
});

test("omitting a menu slot leaves its event still while the declared slots move", async () => {
  const entry = (id, selected) => ({ id, kind: "choice", label_key: "menu.audio", selected, children: [] });
  const root = {
    id: "settings", label_key: "control.settings", kind: "submenu", selected: false,
    children: [{ id: "audio", label_key: "menu.audio", kind: "submenu", selected: false,
      children: [entry("first", true), entry("second", false)] }],
  };
  const menu = { open: true, path: [], highlighted: 0, root };
  const slots = ["open", "page", "choice", "close"];
  for (const omitted of [...slots, null]) {
    await withPlayer({ reducedMotion: "no-preference" }, {
      settings: defaults, state: playing,
      init: () => {
        const animate = Element.prototype.animate;
        globalThis.menuAnimations = new WeakSet();
        Element.prototype.animate = function (...args) {
          const animation = animate.apply(this, args);
          if (this.closest(".menu")) {
            globalThis.menuAnimations.add(animation);
            animation.pause();
          }
          return animation;
        };
      },
      sections: { themeAnimations: {
        ...themeAnimations("panel"),
        animations: Object.fromEntries(slots.filter((slot) => slot !== omitted).map((slot) => [`menu.${slot}`, {}])),
      } },
    }, async (page) => {
      const panel = page.locator("lux-player .menu");
      const moving = () => panel.evaluate((node) => node.getAnimations({ subtree: true })
        .some((motion) => globalThis.menuAnimations.has(motion)));
      const settle = () => panel.evaluate(async (node) => {
        for (const motion of node.getAnimations({ subtree: true })) {
          if (globalThis.menuAnimations.has(motion)) motion.finish();
        }
        await new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done)));
      });
      await update(page, { menu });
      assert.equal(await moving(), omitted !== "open", "open");
      await settle();
      const audio = root.children[0];
      await update(page, { menu: { ...menu, path: [0] } });
      assert.equal(await moving(), omitted !== "page", "page");
      if (omitted === null) {
        await page.emulateMedia({ reducedMotion: "reduce" });
        await panel.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
        assert.equal(await panel.getAttribute("data-turning"), null);
        assert.equal(await moving(), false);
      }
      await settle();
      const selected = { ...root, children: [{ ...audio, children: [entry("first", false), entry("second", true)] }] };
      await update(page, { menu: { ...menu, path: [0], root: selected } });
      assert.equal(await moving(), omitted !== "choice" && omitted !== null, "choice");
      await update(page, { menu: { ...menu, open: false } });
      assert.equal(await moving(), omitted !== "close" && omitted !== null, "close");
      await settle();
      if (omitted === null) {
        await update(page, { menu });
        assert.equal(await moving(), false, "reduced open");
        await update(page, { menu: { ...menu, path: [0] } });
        assert.equal(await moving(), false, "reduced page");
      }
    });
  }
});

async function reconnectingPlayer(detailed, [width, height], body) {
  const animations = { ...themeAnimations("panel"), ...(detailed ? { detailed: true } : {}) };
  await withPlayer({ reducedMotion: "reduce" }, {
    settings: defaults, state: playing, sections: { themeAnimations: animations },
  }, async (page) => {
    await page.locator("lux-player").evaluate((element, size) => {
      element.style.width = `${size.width}px`;
      element.style.height = `${size.height}px`;
    }, { width, height });
    await body(page);
  });
}

const rejoining = { phase: "buffering", spinner: true, reconnecting: { attempt: 2, attempts: 3 } };

const reconnectBoxes = (page) => fixture(page, ({ element }) => {
  const root = element.shadowRoot;
  const player = element.getBoundingClientRect();
  return {
    text: Math.round(root.querySelector(".reconnecting").getBoundingClientRect().top - player.top),
    spinner: Math.round(Number.parseFloat(getComputedStyle(root.querySelector(".spinner")).top)),
    shade: getComputedStyle(root.querySelector(".picture")).filter,
  };
});

test("a lost connection dims the picture and says it is reconnecting under the spinner", async () => {
  for (const [width, height, text, spinner, attempt] of [
    [960, 540, 308, 270, true], [400, 225, 127, 99, true], [330, 186, 84, 60, false], [390, 693, 385, 347, true],
  ]) {
    await reconnectingPlayer(true, [width, height], async (page) => {
      const status = page.locator("lux-player .reconnecting");
      assert.equal(await status.isVisible(), false);
      await update(page, { modes: rejoining });
      assert.equal(await status.getAttribute("role"), "status");
      assert.equal(await status.locator(".reconnecting-text").innerText(), "Reconnecting…");
      const detail = status.locator(".reconnecting-attempt");
      assert.equal(await detail.isVisible(), attempt, `${width}x${height}`);
      if (attempt) assert.equal(await detail.innerText(), "Attempt 2 of 3");
      assert.deepEqual(await reconnectBoxes(page), { text, spinner, shade: "brightness(0.62)" }, `${width}x${height}`);
      await update(page, { modes: { phase: "playing", spinner: false, reconnecting: undefined } });
      assert.equal(await status.isVisible(), false);
      assert.equal(await page.locator("lux-player .picture").evaluate((node) => getComputedStyle(node).filter), "none");
    });
  }
});

test("only compact landscape glass bars place the reconnect attempt 7 px after the status", async () => {
  for (const [width, height, glass, expected] of [
    [339, 191, "inset", "none"], [340, 191, "inset", "inline"],
    [400, 225, "awake", "inline"], [600, 338, "inset", "inline"],
    [619, 348, "inset", "inline"], [620, 349, "inset", "block"],
    [390, 693, "inset", "block"], [400, 225, undefined, "block"],
  ]) {
    await reconnectingPlayer(true, [width, height], async (page) => {
      const spacing = { side_px: 18, bottom_px: 14, gap_px: 14, button_gap_px: 16, row_gap_px: 18 };
      const detail = page.locator("lux-player .reconnecting-attempt");
      for (const centrePlay of [undefined, "glass"]) {
        const layout = { active: true, name: "inline", regions: [], spacing, glass, centre_play: centrePlay };
        await update(page, { layout, modes: rejoining });
        const found = await detail.evaluate((node) => {
          const style = getComputedStyle(node);
          const text = node.previousElementSibling.getBoundingClientRect();
          const attempt = node.getBoundingClientRect();
          return {
            display: style.display,
            gap: attempt.left - text.right,
            sameLine: attempt.top < text.bottom && text.top < attempt.bottom,
            themedRing: node.closest(".root").hasAttribute("data-loading-ring"),
          };
        });
        const label = `${width}x${height} ${glass ?? "plain"}, ${centrePlay ?? "fallback"} ring`;
        assert.equal(found.themedRing, centrePlay !== undefined, label);
        assert.equal(found.display, expected, label);
        assert.equal(found.sameLine, expected === "inline", label);
        if (expected === "inline") assert.equal(found.gap, 7, label);
      }
      await update(page, { theme_animations: themeAnimations("panel") });
      assert.equal(await detail.isVisible(), false);
    });
  }
});

test("only a detailed theme shows the attempt and the code of a notice", async () => {
  for (const detailed of [false, true]) {
    await reconnectingPlayer(detailed, [960, 540], async (page) => {
      await update(page, { modes: rejoining });
      assert.equal(await page.locator("lux-player .reconnecting-attempt").isVisible(), detailed);
      await update(page, {
        modes: { phase: "playing", spinner: false, reconnecting: undefined, notice: { code: 4004, sequence: 1 } },
      });
      const code = page.locator("lux-player .notice code");
      assert.equal(await code.isVisible(), detailed);
      if (detailed) assert.equal(await code.innerText(), "LUX-4004");
    });
  }
});

test("a lost and a restored connection are announced as notices without a code", async () => {
  await reconnectingPlayer(true, [960, 540], async (page) => {
    const announced = page.locator("lux-player .notice-host[aria-live=polite]");
    for (const [sequence, kind, text] of [
      [1, "connection_lost", "Connection lost. Playing what is already loaded."],
      [2, "connection_restored", "Connected again."],
    ]) {
      await update(page, { modes: { phase: "playing", notice: { code: 0, sequence, kind } } });
      assert.equal(await announced.innerText(), text);
      assert.equal(await page.locator("lux-player .notice code").isVisible(), false);
    }
  });
});

const failed = { error: { code: 1001, retryable: true } };

test("a theme's menu style chooses the error card of a wide player", async () => {
  await themedPlayer("panel", [960, 540], failed, async (page) => {
    const card = await cardBoxes(page);
    assert.equal(card.body.left, card.body.right);
    assert.equal(card.align, "center");
  });
  await themedPlayer("sheet", [960, 540], failed, async (page) => {
    const card = await cardBoxes(page);
    assert.equal(card.body.left, card.body.right);
    assert.equal(card.surface, "rgba(16, 18, 30, 0.7)");
  });
  await themedPlayer("drawer", [960, 540], failed, async (page) => {
    const card = await cardBoxes(page);
    assert.deepEqual([card.body.right, card.body.top, card.body.bottom, card.body.width], [0, 0, 0, 304]);
    assert.equal(card.align, "start");
  });
  await themedPlayer("list", [960, 540], failed, async (page) => {
    const card = await cardBoxes(page);
    assert.equal(card.body.right, 40);
    assert.equal(card.icon, "none");
    assert.equal(card.retry, "rgba(0, 0, 0, 0)");
  });
});

test("small players centre every themed error and upright ones keep the card", async () => {
  for (const style of ["sheet", "drawer", "list"]) {
    await themedPlayer(style, [400, 225], failed, async (page) => {
      const card = await cardBoxes(page);
      assert.ok(Math.abs(card.body.left - card.body.right) <= 1, style);
      assert.equal(card.surface, "rgba(0, 0, 0, 0)", style);
    });
  }
  await themedPlayer("drawer", [390, 693], failed, async (page) => {
    const card = await cardBoxes(page);
    assert.deepEqual([card.body.left, card.body.right, card.body.bottom], [0, 0, 0]);
  });
});

const errorRow = (label, value, limit = 0) => ({ label_key: `error.detail.${label}`, value, limit });
const busy = (open) => ({
  error: {
    code: 1010, retryable: true,
    details: {
      open,
      rows: [
        errorRow("name", "NetworkServerError"), errorRow("reason", "Server is temporarily unable to serve the request"),
        errorRow("server_reply", "503"), errorRow("server", "cdn.example.com"), errorRow("attempts", "3", 3),
      ],
    },
  },
});

test("the sheet error keeps its glass visible while opening and growing for details", async () => {
  await withPlayer({ reducedMotion: "no-preference", viewport: { width: 1000, height: 600 } }, {
    settings: defaults, state: playing, sections: { themeAnimations: themeAnimations("sheet") },
  }, async (page) => {
    const card = page.locator("lux-player .error-body");
    await fixture(page, ({ element }) => {
      element.style.width = "960px";
      element.style.height = "540px";
      const picture = element.shadowRoot.querySelector(".picture");
      picture.style.background = "repeating-linear-gradient(black 0 4px, white 4px 8px)";
    });
    const sampleGlass = async (time, expectedMotions) => {
      const { opacity, blur, motions, x, y } = await card.evaluate((node, currentTime) => {
        const motions = {};
        for (const motion of node.closest(".error").getAnimations({ subtree: true })) {
          motion.pause();
          motion.currentTime = currentTime;
          const { target } = motion.effect;
          if (target === node || target.classList.contains("error-summary")) {
            motions[target.className] = motion.effect.getTiming().duration;
          }
        }
        const style = getComputedStyle(node);
        const box = node.getBoundingClientRect();
        return {
          opacity: Number(style.opacity), blur: style.backdropFilter || style.webkitBackdropFilter, motions,
          x: Math.round(box.left + 12), y: Math.round(box.top + (box.height - 16) / 2),
        };
      }, time);
      assert.equal(opacity, 1);
      assert.equal(blur, "blur(22px)");
      assert.deepEqual(motions, expectedMotions);
      if (browserName !== "chromium") return;
      const spread = async () => {
        const picture = decodePng(await page.screenshot({ scale: "css" }));
        const values = Array.from({ length: 16 }, (_, index) => picture.pixel(x, y + index)[0]);
        return Math.max(...values) - Math.min(...values);
      };
      const blurred = await spread();
      await card.evaluate((node) => {
        node.style.setProperty("backdrop-filter", "none");
        node.style.setProperty("-webkit-backdrop-filter", "none");
      });
      const sharp = await spread();
      await card.evaluate((node) => {
        node.style.removeProperty("backdrop-filter");
        node.style.removeProperty("-webkit-backdrop-filter");
      });
      assert.ok(sharp >= 20 && blurred < sharp / 4, `backdrop at ${time} ms: ${blurred} blurred, ${sharp} unfiltered`);
    };
    await update(page, { modes: busy(false) });
    await sampleGlass(80, { "error-body": 220, "error-summary": 160 });
    await card.evaluate((node) => {
      for (const motion of node.closest(".error").getAnimations({ subtree: true })) motion.finish();
    });
    await update(page, { modes: busy(true) });
    await sampleGlass(100, { "error-body": 200 });
  });
});

const detailBoxes = (page) => fixture(page, ({ element }) => {
  const root = element.shadowRoot;
  const player = element.getBoundingClientRect();
  const box = (selector) => {
    const rect = root.querySelector(selector).getBoundingClientRect();
    return {
      left: Math.round(rect.left - player.left), top: Math.round(rect.top - player.top),
      right: Math.round(rect.right - player.left), bottom: Math.round(rect.bottom - player.top),
      width: Math.round(rect.width), height: Math.round(rect.height),
    };
  };
  const error = root.querySelector(".error");
  return {
    body: box(".error-body"), rows: box(".error-rows"), title: box(".error-title"),
    overflow: error.scrollHeight - error.clientHeight,
    icon: getComputedStyle(root.querySelector(".error-symbol")).display,
  };
});

test("more details opens from the error card, lists what was recorded and copies it with the code", async () => {
  await themedPlayer("panel", [960, 540], busy(false), async (page) => {
    const more = page.locator("lux-player .error-more");
    const rows = page.locator("lux-player .error-rows");
    const code = page.locator("lux-player button.error-code");
    assert.equal(await more.innerText(), "More details");
    assert.equal(await more.getAttribute("aria-expanded"), "false");
    assert.equal(await rows.isVisible(), false);
    assert.equal(await code.getAttribute("aria-label"), "LUX-1010, copy");
    await more.click();
    assert.deepEqual(await intents(page), [["TOGGLE_ERROR_DETAILS", {}]]);
    await update(page, { modes: busy(true) });
    assert.equal(await more.innerText(), "Hide details");
    assert.equal(await more.getAttribute("aria-expanded"), "true");
    assert.deepEqual((await rows.innerText()).split(/\s*\n\s*|\t/).slice(0, 4),
      ["Error", "NetworkServerError", "Reason", "Server is temporarily unable to serve the request"]);
    assert.equal(await code.getAttribute("aria-label"), "LUX-1010, copy with the details");
    await page.mouse.move(0, 0);
    assert.equal(await more.evaluate((node) => getComputedStyle(node).backgroundColor), "rgba(255, 255, 255, 0.14)");
    await page.evaluate(() => {
      globalThis.copied = [];
      Object.defineProperty(navigator, "clipboard", {
        configurable: true, value: { writeText: async (text) => { globalThis.copied.push(text); } },
      });
    });
    await code.click();
    assert.equal(await page.evaluate(() => globalThis.copied.at(-1)), [
      "LUX-1010", "Error: NetworkServerError", "Reason: Server is temporarily unable to serve the request",
      "Server reply: 503", "Server: cdn.example.com", "Attempts: 3 of 3",
    ].join("\n"));
    await more.focus();
    await page.keyboard.press("Escape");
    assert.deepEqual((await intents(page)).at(-1), ["TOGGLE_ERROR_DETAILS", {}]);
  });
});

test("open error details follow the menu style and the width of the player", async () => {
  for (const style of ["panel", "sheet", "drawer", "list"]) {
    for (const size of [[960, 540], [600, 338], [400, 225], [390, 693]]) {
      await themedPlayer(style, size, busy(true), async (page) => {
        const name = `${style} ${size.join("x")}`;
        const card = await detailBoxes(page);
        const page_ = size[0] < 480;
        assert.ok(card.overflow <= 0, `${name} overflows by ${card.overflow}`);
        assert.ok(card.rows.left >= 0 && card.rows.right <= size[0], name);
        assert.equal(await page.locator("lux-player .error-back").isVisible(), page_, name);
        assert.equal(await page.locator("lux-player .error-title").isVisible(), !page_, name);
        assert.equal(await page.locator("lux-player .error-more").isVisible(), !page_, name);
        if (page_) {
          assert.equal(await page.locator("lux-player .error-back").evaluate((node) => getComputedStyle(node).backgroundColor),
            "rgba(0, 0, 0, 0)", name);
          return;
        }
        assert.equal(card.icon === "none", size[0] < 620 || style === "list", name);
        if (style === "list") {
          assert.ok(card.rows.left > card.title.right, name);
          assert.equal(card.rows.right, size[0] - (size[0] < 620 ? 24 : 40), name);
        } else {
          assert.ok(card.rows.top > card.title.bottom, name);
        }
        if (style === "drawer") assert.equal(card.rows.width, size[0] < 620 ? 268 : 260, name);
        else if (style !== "list") {
          assert.equal(card.rows.width, size[0] < 620 ? 390 : style === "sheet" ? 340 : 330, name);
        }
      });
    }
  }
});

test("error and notice styles override the settings menu independently", async () => {
  await themedPlayer("panel", [960, 540], busy(true), async (page) => {
    const original = await detailBoxes(page);
    assert.ok(original.rows.top > original.title.bottom);
    await update(page, {
      theme_animations: { ...themeAnimations("panel"), error_style: "list", notice_style: "drawer" },
    });
    const list = await detailBoxes(page);
    assert.ok(list.rows.left > list.title.right);
    assert.equal(list.rows.right, 920);
    assert.equal(list.icon, "none");

    await update(page, { modes: { error: null, phase: "playing", notice: { code: 3001, sequence: 1 } } });
    const notice = page.locator("lux-player .notice");
    const player = page.locator("lux-player .root");
    const [drawer, root] = await Promise.all([notice.boundingBox(), player.boundingBox()]);
    assert.deepEqual([Math.round(root.x + root.width - drawer.x - drawer.width), Math.round(drawer.y - root.y)], [0, 20]);

    await update(page, { theme_animations: themeAnimations("panel") });
    const panel = await notice.boundingBox();
    assert.deepEqual([Math.round(panel.x - root.x), Math.round(panel.y - root.y)], [16, 16]);
  });
});

test("a player under 240 px offers no error details", async () => {
  await themedPlayer("panel", [220, 124], busy(true), async (page) => {
    assert.equal(await page.locator("lux-player .error-more").isVisible(), false);
    assert.equal(await page.locator("lux-player .error-details").isVisible(), false);
    assert.equal(await page.locator("lux-player .error-title").isVisible(), true);
  });
});

test("nothing covers a themed error on the smallest player", async () => {
  await themedPlayer("list", [220, 124], failed, async (page) => {
    const retry = page.locator("lux-player .error-retry");
    await retry.click({ trial: true });
    assert.equal(await page.locator("lux-player .minimal-chrome").isVisible(), false);
  });
});

test("a theme's menu style places the notice", async () => {
  const noticed = { notice: { code: 3001, sequence: 1 } };
  const notice = (page) => fixture(page, ({ element }) => {
    const card = element.shadowRoot.querySelector(".notice");
    const rect = card.getBoundingClientRect();
    const player = element.getBoundingClientRect();
    return {
      left: Math.round(rect.left - player.left), right: Math.round(player.right - rect.right),
      top: Math.round(rect.top - player.top),
    };
  });
  await themedPlayer("sheet", [960, 540], noticed, async (page) => {
    const card = await notice(page);
    assert.ok(Math.abs(card.left - card.right) <= 1);
    assert.equal(card.top, 16);
  });
  await themedPlayer("drawer", [960, 540], noticed, async (page) => {
    const card = await notice(page);
    assert.deepEqual([card.right, card.top], [0, 20]);
  });
  await themedPlayer("list", [960, 540], noticed, async (page) => {
    const card = await notice(page);
    assert.deepEqual([card.left, card.top], [36, 24]);
  });
  await themedPlayer("list", [390, 693], noticed, async (page) => {
    const card = await notice(page);
    assert.deepEqual([card.left, card.right, card.top], [18, 18, 18]);
  });
});

test("list notices keep compact landscape insets and preserve portrait actions", async () => {
  const noticed = { notice: { code: 4004, sequence: 1 } };
  const cases = [
    { size: [600, 338], left: 36, top: 24, font: "15px", padding: "4px 0px", actions: true },
    { size: [480, 270], left: 36, top: 24, font: "15px", padding: "4px 0px", actions: true },
    { size: [479, 270], left: 14, right: 14, top: 10, font: "13px", padding: "0px", actions: true },
    { size: [400, 225], left: 14, right: 14, top: 10, font: "13px", padding: "0px", actions: true },
    { size: [340, 191], left: 14, right: 14, top: 10, font: "13px", padding: "0px", actions: true },
    { size: [339, 191], left: 14, right: 14, top: 10, font: "11.5px", padding: "0px", actions: false },
    { size: [239, 134], left: 14, right: 14, top: 10, font: "10.5px", padding: "0px", actions: false },
    { size: [330, 587], left: 18, right: 18, top: 18, font: "15px", padding: "4px 0px", actions: true },
  ];
  for (const { size, left, right, top, font, padding, actions } of cases) {
    await themedPlayer("list", size, noticed, async (page) => {
      await update(page, { theme_animations: { ...themeAnimations("list"), detailed: true }, modes: noticed });
      const player = page.locator("lux-player");
      const notice = player.locator(".notice");
      await notice.waitFor();
      const [card, root] = await Promise.all([notice.boundingBox(), player.boundingBox()]);
      assert.equal(card.x - root.x, left, `${size}: left`);
      assert.equal(card.y - root.y, top, `${size}: top`);
      if (right !== undefined) assert.equal(root.width - (card.x - root.x + card.width), right, `${size}: right`);
      assert.deepEqual(await notice.evaluate((node) => {
        const style = getComputedStyle(node);
        return [style.fontSize, style.padding, style.backgroundColor];
      }), [font, padding, "rgba(0, 0, 0, 0)"], `${size}: style`);
      assert.equal(await notice.locator("code").isVisible(), actions, `${size}: code`);
      const dismiss = notice.getByRole("button", { name: "Dismiss" });
      assert.equal(await dismiss.isVisible(), actions, `${size}: dismiss`);
      if (size[1] > size[0]) {
        await clearCalls(page);
        await dismiss.click();
        assert.deepEqual(await intents(page), [["DISMISS_NOTICE", {}]]);
      }
    });
  }
});

const counting = { countdown_seconds: 5, label_key: "notice.up_next_in" };

async function themedEnding(style, [width, height], options, body) {
  await withPlayer({ reducedMotion: "reduce", ...options.context }, {
    settings: defaults, state: { ...playing, currentTime: 100 },
    sections: { phase: "ended", themeAnimations: themeAnimations(style), upNext: counting, layout: options.layout },
  }, async (page) => {
    await page.locator("lux-player").evaluate((element, size) => {
      element.style.width = `${size.width}px`;
      element.style.height = `${size.height}px`;
      element.nextVideo = { title: "Next film", duration: 754 };
    }, { width, height });
    await page.waitForFunction((size) => {
      const root = globalThis.fixture.element.shadowRoot.querySelector(".root");
      return root.hasAttribute("data-width-small") === size < 480 && root.hasAttribute("data-width-compact") === size < 620;
    }, width);
    await page.locator("lux-player [part=up-next]").waitFor();
    await body(page);
  });
}

const endingBoxes = (page) => fixture(page, ({ element }) => {
  const root = element.shadowRoot;
  const player = element.getBoundingClientRect();
  const box = (selector) => {
    const rect = root.querySelector(selector).getBoundingClientRect();
    return {
      left: Math.round(rect.left - player.left), top: Math.round(rect.top - player.top),
      right: Math.round(player.right - rect.right), bottom: Math.round(player.bottom - rect.bottom),
      width: Math.round(rect.width), height: Math.round(rect.height),
    };
  };
  const style = (selector) => getComputedStyle(root.querySelector(selector));
  return {
    card: box(".up-next"), play: box('[data-control="up_next_play"]'), cancel: box('[data-control="up_next_cancel"]'),
    art: style(".up-next-art").display, ring: style(".up-next-ring > svg").width, title: style(".up-next-title").fontSize,
    surface: style(".up-next").backgroundColor, fill: style('[data-control="up_next_play"]').backgroundColor,
    ink: style('[data-control="up_next_play"]').color, align: style(".up-next").textAlign,
  };
});

test("a theme's menu style draws the Up next card of a wide player", async () => {
  await themedEnding("panel", [960, 540], {}, async (page) => {
    const found = await endingBoxes(page);
    assert.deepEqual([found.card.right, found.card.width, found.ring], [16, 300, "36px"]);
  });
  await themedEnding("sheet", [960, 540], {}, async (page) => {
    const found = await endingBoxes(page);
    assert.deepEqual([found.card.right, found.card.width], [20, 330]);
    assert.equal(found.surface, "rgba(16, 18, 30, 0.66)");
  });
  await themedEnding("drawer", [960, 540], {}, async (page) => {
    const found = await endingBoxes(page);
    assert.deepEqual([found.card.right, found.card.top, found.card.bottom, found.card.width], [0, 0, 0, 304]);
    assert.deepEqual([found.ring, found.play.width], ["52px", 126]);
    await page.locator("lux-player [data-control=up_next_play]").click({ trial: true });
    await page.locator("lux-player [data-control=fullscreen]").click({ trial: true });
  });
  await themedEnding("drawer", [600, 338], {}, async (page) => {
    assert.equal((await endingBoxes(page)).card.width, 236);
  });
  await themedEnding("list", [960, 540], {}, async (page) => {
    const found = await endingBoxes(page);
    assert.deepEqual([found.card.right, found.card.top, found.card.width], [0, 0, 442]);
    assert.deepEqual([found.art, found.align, found.title], ["none", "end", "24px"]);
    assert.equal(found.fill, "rgba(0, 0, 0, 0)");
    assert.equal(found.play.right, 40);
    assert.equal(found.play.left - (960 - found.cancel.right), 20);
    await page.locator("lux-player [data-control=fullscreen]").click({ trial: true });
  });
});

test("a small themed list keeps text buttons and an upright card lies along the bottom", async () => {
  await themedEnding("list", [400, 225], {}, async (page) => {
    const found = await endingBoxes(page);
    assert.equal(found.fill, "rgba(0, 0, 0, 0)");
    assert.equal(found.title, "17px");
  });
  for (const style of ["panel", "sheet", "drawer", "list"]) {
    await themedEnding(style, [600, 900], {}, async (page) => {
      const found = await endingBoxes(page);
      assert.deepEqual([found.card.left, found.card.right], [8, 8], style);
      assert.ok(found.card.top > 450, style);
      assert.equal(found.art === "none", style === "list", style);
    });
  }
  await themedEnding("drawer", [330, 587], {}, async (page) => {
    const found = await endingBoxes(page);
    assert.deepEqual([found.card.left, found.card.width, found.card.height], [8, 314, 140]);
    assert.equal(found.cancel.left, 24);
    assert.ok(found.play.left > 330 - found.cancel.right);
    assert.ok(found.play.width < 100, String(found.play.width));
    const replay = await page.locator("lux-player [data-control=replay_centre]").boundingBox();
    assert.deepEqual([replay.width, replay.height], [72, 72]);
  });
});

test("a television dims Play now until it has focus", async () => {
  for (const style of ["panel", "list"]) {
    await themedEnding(style, [960, 540], { layout: "tv" }, async (page) => {
      await page.locator("lux-player [data-control=up_next_cancel]").focus();
      let found = await endingBoxes(page);
      assert.equal(found.fill, style === "panel" ? "rgba(255, 255, 255, 0.26)" : "rgba(0, 0, 0, 0)", style);
      assert.equal(found.ink, "rgb(255, 255, 255)", style);
      await page.locator("lux-player [data-control=up_next_play]").focus();
      found = await endingBoxes(page);
      assert.deepEqual([found.fill, found.ink], ["rgb(255, 255, 255)", "rgb(12, 16, 32)"], style);
    });
  }
});

test("the Up next card slides in unless motion is reduced", async () => {
  for (const [reducedMotion, expected] of [["no-preference", "lux-up-next-enter"], ["reduce", "none"]]) {
    await themedEnding("panel", [960, 540], { context: { reducedMotion } }, async (page) => {
      const card = page.locator("lux-player [part=up-next]");
      const motion = await card.evaluate((node) => {
        const style = getComputedStyle(node);
        return [style.animationName, style.animationDuration];
      });
      assert.equal(motion[0], expected);
      if (expected !== "none") assert.equal(motion[1], "0.24s");
    });
  }
});

test("play-pause taps undo the first toggle on a side double tap", async () => {
  await withPlayer({ hasTouch: true }, {
    settings: { ...defaults, "ui.touch.picture_tap": "play_pause" },
    state: playing,
    sections: { phase: "playing" },
  }, async (page) => {
    const picture = await page.locator("lux-player .surface").boundingBox();
    const x = picture.x + picture.width * .75;
    const y = picture.y + 24;
    await page.touchscreen.tap(x, y);
    assert.deepEqual(await intents(page), [["TOGGLE_PLAY", {}]]);
    await page.touchscreen.tap(x, y);
    assert.deepEqual(await intents(page), [
      ["TOGGLE_PLAY", {}], ["TOGGLE_PLAY", {}], ["SEEK_STEPS", { argument: 1, value: 1 }],
    ]);
    await clearCalls(page);
    await page.mouse.click(x, y);
    assert.deepEqual(await intents(page), [["TOGGLE_PLAY", {}]]);
  });
});

test("a CSS-scaled player measures the double-tap distance in player coordinates", async () => {
  await withPlayer({ hasTouch: true }, {
    settings: { ...defaults, "ui.touch.picture_tap": "play_pause" },
    state: playing,
    sections: { phase: "playing" },
  }, async (page) => {
    const scale = .64;
    await scalePlayer(page, scale);
    const picture = await page.locator("lux-player .surface").boundingBox();
    const x = picture.x + picture.width * .75;
    const y = picture.y + 24;
    await page.touchscreen.tap(x, y);
    await page.touchscreen.tap(x + 52 * scale, y);
    assert.deepEqual(await intents(page), [["TOGGLE_PLAY", {}], ["TOGGLE_PLAY", {}]]);
    await clearCalls(page);
    await page.touchscreen.tap(x + 52 * scale, y);
    assert.deepEqual(await intents(page), [
      ["TOGGLE_PLAY", {}], ["SEEK_STEPS", { argument: 1, value: 1 }],
    ]);
  });
});

test("touch play placement provides a button while loading and with statistics open", async () => {
  const pageErrors = [];
  await withPlayer({ hasTouch: true, reducedMotion: "reduce" }, {
    pageErrors, settings: defaults, state: playing, sections: { phase: "playing" },
  }, async (page) => {
    const player = page.locator("lux-player");
    const centre = player.locator(".centre-play");
    const bar = player.locator('button[data-control="play_pause"]');
    const pause = player.getByRole("button", { name: "Pause", exact: true });
    const layout = {
      active: true, name: "two_row", centre_play: "bare", ad_band: [], regions: [{ region: "bottom", rows: [
        [{ item: "progress", grow: true, controls: ["seek_bar"] }],
        [{ item: "slot", slot: "leading", controls: ["play_pause", "mute"] },
          { item: "spacer", grow: true },
          { item: "slot", slot: "trailing", controls: ["settings", "fullscreen"] }],
      ] }],
    };
    await update(page, { layout, controlsOverrides: { playing: true } });
    const picture = await player.locator(".surface").boundingBox();
    await page.touchscreen.tap(picture.x + 25, picture.y + 25);
    await update(page, { modes: { spinner: true, phase: "buffering" } });
    assert.equal(await pause.count(), 1);
    assert.equal(await centre.getAttribute("data-loading"), "");
    assert.equal(await bar.isVisible(), false);
    await clearCalls(page);
    await centre.tap();
    assert.deepEqual(await intents(page), [["TOGGLE_PLAY", {}]]);
    await player.evaluate((node) => { node.statsVisible = true; });
    assert.equal(await centre.isVisible(), false);
    assert.equal(await pause.count(), 1);
    assert.equal(await bar.isVisible(), true);
    await setPlayerWidth(page, 300, "narrow");
    assert.equal(await pause.count(), 1);
    await pause.tap({ trial: true });
    await player.evaluate((node) => { node.statsVisible = false; });
    await setPlayerWidth(page, 640, undefined);

    for (const [mode, kind, showCentre, showBar] of [
      ["bar", "bare", false, true],
      ["both", "disc", true, true],
      ["centre", undefined, false, true],
    ]) {
      await fixture(page, ({ player: media }, value) => { media.settings["ui.touch.play_button"] = value; }, mode);
      await update(page, { layout: { ...layout, centre_play: kind }, modes: { spinner: false, phase: "playing" } });
      assert.deepEqual(pageErrors, []);
      assert.equal(await centre.isVisible(), showCentre, mode);
      assert.equal(await bar.isVisible(), showBar, mode);
      assert.equal(await pause.count(), 1);
    }
    await fixture(page, ({ ui }, activeLayout) => {
      ui.update({ layout: activeLayout,
        modes: { ad: { ...ui.section("modes").ad, active: true, phase: "playing" } } });
    }, layout);
    assert.equal(await bar.isVisible(), true);
    assert.equal(await centre.isVisible(), false);
    await fixture(page, ({ element, ui }) => {
      element.nextVideo = { title: "Next film" };
      ui.update({ modes: { ad: { ...ui.section("modes").ad, active: false } } });
    });
    await update(page, {
      modes: { phase: "ended", up_next: counting },
      controlsOverrides: { phase: "ended", upNext: counting },
    });
    assert.equal(await player.locator(".up-next").isVisible(), true);
    assert.equal(await bar.isVisible(), true);
    assert.equal(await centre.isVisible(), false);
    assert.deepEqual(pageErrors, []);
    await setPlayerWidth(page, 960, undefined);
    assert.equal(await player.locator(".up-next").isVisible(), true);
    assert.equal(await player.locator(".replay-overlay button").isVisible(), false);
  });
});

test("touch settings keep focus quiet until a keyboard navigates", async () => {
  await withPlayer({ hasTouch: true, reducedMotion: "reduce" }, {
    settings: defaults, state: playing, sections: { themeAnimations: themeAnimations("list") },
  }, async (page) => {
    const player = page.locator("lux-player");
    const root = player.locator(".root");
    await page.keyboard.press("Tab");
    assert.equal(await root.getAttribute("data-keyboard-focus"), "");
    await player.getByRole("button", { name: "Settings" }).tap();
    const menu = {
      open: true, path: [], highlighted: 0,
      root: {
        id: "", label_key: "", kind: "choice", selected: false,
        children: [{
          id: "quality", label_key: "menu.quality", kind: "submenu", selected: false,
          children: [{ id: "auto", label_key: "menu.quality", kind: "choice", selected: true, children: [] }],
        }],
      },
    };
    await update(page, { menu });
    assert.equal(await root.getAttribute("data-keyboard-focus"), null);
    const row = player.locator(".menu [role^=menuitem]").first();
    await row.focus();
    await page.keyboard.press("ArrowDown");
    assert.equal(await root.getAttribute("data-keyboard-focus"), "");
    assert.equal(await row.evaluate((node) => getComputedStyle(node).backgroundColor), "rgb(255, 255, 255)");
    await fixture(page, ({ player: media, ui }) => {
      media.settings["ui.focus.style"] = "ring";
      ui.update({ modes: {} });
    });
    const ring = await row.evaluate((node) => {
      const style = getComputedStyle(node);
      return [style.outlineWidth, style.outlineStyle];
    });
    assert.deepEqual(ring, ["2px", "solid"]);
    await row.tap();
    assert.equal(await root.getAttribute("data-keyboard-focus"), null);
  });
});

test("paired error actions follow the theme and locale and the main action receives TV focus", async () => {
  for (const direction of ["ltr", "rtl"]) {
    for (const main of ["end", "start"]) {
      await withPlayer({ reducedMotion: "reduce" }, {
        settings: { ...defaults, "ui.spatial_navigation": "on", "ui.controls.main_action": main },
        state: playing, sections: { layout: "tv", themeAnimations: themeAnimations("panel") },
      }, async (page) => {
        const player = page.locator("lux-player");
        await player.evaluate((node, dir) => { node.lang = dir === "rtl" ? "ar-XB" : "en"; }, direction);
        await update(page, { modes: busy(false) });
        const retry = player.getByRole("button", { name: /Try again/i });
        const quiet = player.getByRole("button", { name: /More details/i });
        const mainAtRight = (main === "end") !== (direction === "rtl");
        assert.equal((await retry.boundingBox()).x > (await quiet.boundingBox()).x, mainAtRight);
        assert.equal(await retry.evaluate((node) => node === node.getRootNode().activeElement), true);
        await page.keyboard.press(mainAtRight ? "ArrowLeft" : "ArrowRight");
        assert.equal(await quiet.evaluate((node) => node === node.getRootNode().activeElement), true);
      });
    }
  }
});

test("Up next follows a live change to the main action order", async () => {
  await themedEnding("panel", [960, 540], { layout: "tv" }, async (page) => {
    const main = page.getByRole("button", { name: "Play now", exact: true });
    const quiet = page.getByRole("button", { name: "Cancel", exact: true });
    assert.ok((await main.boundingBox()).x > (await quiet.boundingBox()).x);
    await main.focus();
    await fixture(page, ({ player, ui }) => {
      player.settings["ui.controls.main_action"] = "start";
      ui.update({ modes: {} });
    });
    assert.ok((await main.boundingBox()).x < (await quiet.boundingBox()).x);
    assert.equal(await main.evaluate((node) => node === node.getRootNode().activeElement), true);
  });
});
