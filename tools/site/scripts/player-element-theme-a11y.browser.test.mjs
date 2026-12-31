import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";
import { createRequire } from "node:module";
import { extname, resolve, sep } from "node:path";
import { after, before, test } from "node:test";
import { fileURLToPath, pathToFileURL } from "node:url";

const playwright = process.env.LUX_PLAYWRIGHT_PATH
  ? await import(pathToFileURL(resolve(process.env.LUX_PLAYWRIGHT_PATH)))
  : await import("playwright");

const repositoryRoot = resolve(fileURLToPath(new URL("../../..", import.meta.url)));
const bindingsDirectory = resolve(repositoryRoot, process.env.LUX_WASM_BINDINGS_DIR ?? "build/wasm-release/web");
const skip = process.env.LUX_TEST_WASM_BINDINGS !== "1" && "needs the wasm-release module; set LUX_TEST_WASM_BINDINGS=1";
const stateTimeout = { timeout: 15000 };

const types = new Map([
  [".mjs", "text/javascript"], [".css", "text/css"], [".svg", "image/svg+xml"], [".wasm", "application/wasm"],
  [".m3u8", "application/vnd.apple.mpegurl"], [".mp4", "video/mp4"], [".m4s", "video/iso.segment"], [".vtt", "text/vtt"],
]);
const mediaDirectory = resolve(repositoryRoot, "test/fixtures/web/hls_controls");
const rewindRepeats = 20;

function livePlaylist(text, repeats) {
  const live = text.replace(/^#EXT-X-(?:PLAYLIST-TYPE:VOD|ENDLIST)(?:\r?\n|$)/gmu, "");
  const first = live.indexOf("#EXTINF:");
  if (first < 0) return live;
  const segments = `${live.slice(first).trimEnd()}\n`;
  return live.slice(0, first) + new Array(repeats).fill(segments).join("#EXT-X-DISCONTINUITY\n");
}

const routes = [
  ["/web/", resolve(repositoryRoot, "web")],
  ["/engine/", bindingsDirectory],
  ["/media/", mediaDirectory],
  ["/live/", mediaDirectory],
  ["/rewind/", mediaDirectory],
];

const themeIndex = JSON.parse(readFileSync(resolve(repositoryRoot, "themes/index.json"), "utf8"));
const officialThemes = themeIndex.themes.map(({ id, path }) => {
  const { layouts, settings = {} } = JSON.parse(readFileSync(resolve(repositoryRoot, "themes", path, "theme.json"), "utf8"));
  return {
    id,
    name: path,
    layouts,
    buttonGap: settings["ui.controls.spacing.button_gap_px"],
    rowGap: settings["ui.controls.spacing.row_gap_px"],
  };
});
const contract = JSON.parse(readFileSync(resolve(repositoryRoot, "design/contract/contract.json"), "utf8"));
const targetRanges = contract.dimensionRanges["target.minimum"];
const smallestTarget = 24;
const panelTargets = {
  desktop: { row: 29, header: 32 },
  phone: { row: 42, header: 42 },
  tv: { row: 43.5, header: 48 },
};
const buttonAreas = {
  desktop: { icon: 24, reach: 10, scale: 1 },
  phone: { icon: 24, reach: 12, scale: 1, bottom: 10, buttonGap: 20, rows: 0.75 },
  tv: { icon: 36, reach: 18, scale: 1.5 },
};

const classes = [
  {
    name: "desktop", screen: "desktop", density: "desktop", settings: { "ui.spatial_navigation": "off" },
    context: { viewport: { width: 1000, height: 700 } }, size: { width: "800px", height: "450px" },
  },
  ...[360, 412].map((width) => ({
    name: "mobile", screen: `${width}px phone`, density: "phone", settings: { "ui.spatial_navigation": "off" },
    context: { viewport: { width, height: 780 }, hasTouch: true, isMobile: true }, size: { width: "100%", height: "" },
  })),
  {
    name: "tv", screen: "tv", density: "tv", settings: { "ui.spatial_navigation": "on" },
    context: { viewport: { width: 1280, height: 720 } }, size: { width: "1280px", height: "720px" },
  },
];

function variants(theme) {
  return classes.flatMap((layoutClass) => {
    const names = Object.entries(theme.layouts)
      .filter(([, layout]) => layout.classes.includes(layoutClass.name))
      .map(([name]) => name);
    assert.ok(names.length > 0, `${theme.name} has a ${layoutClass.name} layout`);
    return names.map((layout) => ({
      ...layoutClass,
      theme,
      layout,
      settings: { ...layoutClass.settings, "ui.theme.id": theme.id, [`ui.layout.${layoutClass.name}`]: layout },
    }));
  });
}

let browser;
let server;
let origin;

before(async () => {
  if (skip) {
    return;
  }
  server = createServer(async (request, response) => {
    const path = decodeURIComponent(new URL(request.url, "http://localhost").pathname);
    if (path === "/") {
      response.writeHead(200, { "content-type": "text/html" }).end(
        "<!doctype html><html lang=\"en\"><head><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><title>theme accessibility</title><link rel=\"icon\" href=\"/web/generated/icons/play.svg\"><style>body { margin: 0; }</style></head><body><main><lux-player controls></lux-player><h1>Theme accessibility</h1></main></body></html>");
      return;
    }
    for (const [prefix, target] of routes) {
      if (path.startsWith(prefix)) {
        const file = resolve(target, path.slice(prefix.length));
        if (!file.startsWith(target + sep)) {
          break;
        }
        try {
          const extension = extname(file);
          const body = await readFile(file);
          const payload = (prefix === "/live/" || prefix === "/rewind/") && extension === ".m3u8"
            ? livePlaylist(body.toString("utf8"), prefix === "/rewind/" ? rewindRepeats : 1)
            : body;
          response.writeHead(200, { "content-type": types.get(extension) ?? "application/octet-stream" }).end(payload);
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
  browser = await playwright.chromium.launch();
});

after(async () => {
  try {
    await browser?.close();
  } finally {
    server?.close();
  }
});

async function withPlayer(variant, scheme, body) {
  const context = await browser.newContext({ reducedMotion: "reduce", ...variant.context });
  try {
    const tab = await context.newPage();
    const problems = [];
    tab.on("pageerror", (error) => problems.push(String(error)));
    await tab.goto(`${origin}/`);
    await tab.addScriptTag({ path: createRequire(import.meta.url).resolve("axe-core/axe.min.js") });
    await tab.evaluate(async ({ settings, size, density, scheme: wanted }) => {
      const { defineLuxPlayer } = await import("/web/lux_player_element.mjs");
      const { LuxPlayer } = await import("/web/lux.mjs");
      const { default: create } = await import("/engine/lux_web_bindings.mjs");
      const module = await create();
      const element = document.querySelector("lux-player");
      element.style.display = "block";
      element.style.width = size.width;
      element.style.height = size.height;
      element.setAttribute("data-lux-density", density);
      element.setAttribute("data-lux-scheme", wanted);
      defineLuxPlayer();
      const player = LuxPlayer.create(module, { video: element.videoElement });
      for (const [key, value] of Object.entries(settings)) {
        player.setSetting(key, value);
      }
      element.player = player;
      element.videoElement.muted = true;
      player.src = `${location.origin}/media/master_subtitles.m3u8`;
      globalThis.fixture = { element, player };
    }, { settings: variant.settings, size: variant.size, density: variant.density, scheme });
    await tab.waitForFunction(() => {
      const shadow = globalThis.fixture.element.shadowRoot;
      const seek = shadow.querySelector('[data-control="seek_bar"]');
      return shadow.querySelector(".region") !== null && seek !== null && !seek.disabled;
    });
    await body(tab);
    assert.deepEqual(problems, []);
  } finally {
    await context.close();
  }
}

function inspectTargets(tab, selector) {
  return tab.evaluate((wanted) => {
    const element = globalThis.fixture.element;
    const shadow = element.shadowRoot;
    const minimum = Number.parseFloat(getComputedStyle(element).getPropertyValue("--lux-target-minimum"));
    const panel = shadow.querySelector('.menu[data-menu-style="panel"]');
    const spaced = shadow.querySelector(".root[data-control-spacing]:not([data-ad])");
    const lowest = Number.parseFloat(spaced === null ? 0 : getComputedStyle(spaced).getPropertyValue("--control-button-below"));
    const nodes = [...shadow.querySelectorAll(wanted)]
      .filter((node) => node.getClientRects().length > 0 && getComputedStyle(node).visibility === "visible"
        && !node.matches("[data-volume-popup]:not([data-volume-open])"));
    const openVolume = shadow.querySelector("[data-volume-open]");
    const label = (node) => node.getAttribute("data-control") ?? node.getAttribute("part") ?? node.textContent.trim();
    const targets = nodes.map((node) => {
      if (node.closest(".menu") !== null) {
        node.scrollIntoView({ block: "nearest" });
      }
      const bounds = element.getBoundingClientRect();
      const box = node.getBoundingClientRect();
      const owner = node.matches('[data-control="seek_bar"]') ? node.closest(".seekbar") : node;
      const centre = [box.x + box.width / 2, box.y + box.height / 2];
      const styled = panel?.contains(node) === true;
      const row = node.matches("button") ? node.closest(".controls .row") : null;
      const button = spaced !== null && row !== null;
      const [across, down] = [box.width, box.height].map((side) =>
        (styled || button ? Math.min(side, minimum) : minimum) / 2 - 0.5);
      const hit = (x, y) => owner.contains(shadow.elementFromPoint(x, y));
      const targetAt = (x, y) => [-down, 0, down].every((dy) =>
        [-across, 0, across].every((dx) => hit(x + dx, y + dy)));
      let reachable = hit(...centre);
      if (node === openVolume && node.getAttribute("aria-orientation") === "vertical") {
        reachable = [box.top + minimum / 2, centre[1], box.bottom - minimum / 2]
          .some((y) => targetAt(centre[0], y));
      } else if (node === openVolume || (owner !== node && openVolume !== null)) {
        reachable = [box.left + minimum / 2, centre[0], box.right - minimum / 2]
          .some((x) => targetAt(x, centre[1]));
      }
      return {
        label: label(node),
        part: button ? (node.dataset.control === "live" ? "badge" : "button") : !styled ? null : node.matches(".menu-back") ? "header" : "row",
        below: button ? lowest : 0,
        stacked: button && (row.hasAttribute("data-wrapped")
          || row.previousElementSibling?.querySelector(":scope > .progress:only-child") != null),
        name: (node.getAttribute("aria-label") ?? node.textContent).trim(),
        width: box.width,
        height: box.height,
        inside: box.left >= bounds.left - 0.5 && box.right <= bounds.right + 0.5
          && box.top >= bounds.top - 0.5 && box.bottom <= bounds.bottom + 0.5,
        reachable,
      };
    });
    const popup = openVolume?.getBoundingClientRect();
    const coveredButtons = popup === undefined ? [] : nodes.filter((node) => {
      if (!node.matches("button")) return false;
      const box = node.getBoundingClientRect();
      return popup.left < box.right - 0.5 && popup.right > box.left + 0.5
        && popup.top < box.bottom - 0.5 && popup.bottom > box.top + 0.5;
    }).map(label);
    return { minimum, targets, coveredButtons };
  }, selector);
}

function buttonArea(theme, density, { stacked, below }) {
  const { icon, reach, scale, bottom = reach, buttonGap = theme.buttonGap, rows = 1 } = buttonAreas[density];
  assert.ok(below === reach || below === bottom, `${theme.name}: ${below} px under the icon`);
  const above = stacked ? Math.min(reach, Math.floor(Math.round(theme.rowGap * rows) * scale / 2)) : reach;
  return { width: icon + Math.min(reach * 2, buttonGap * scale), height: above + icon + below };
}

function assertTargets({ minimum, targets, coveredButtons }, { density, theme }, where) {
  assert.ok(minimum >= targetRanges[density].minimum, `${where}: target.minimum is ${minimum}`);
  assert.ok(targets.length > 0, `${where}: has targets`);
  assert.deepEqual(targets.filter((target) => target.name === "").map((target) => target.label), [],
    `${where}: unnamed controls`);
  const size = (target) => `${target.label} ${target.width}x${target.height}`;
  assert.deepEqual(targets.filter((target) => target.part === null
    && (target.width < minimum - 0.5 || target.height < minimum - 0.5)).map(size), [], `${where}: targets under ${minimum}`);
  assert.deepEqual(targets.filter(({ part }) => part === "button" || part === "badge").flatMap((target) => {
    const { width, height } = buttonArea(theme, density, target);
    const wrong = target.part === "badge" ? target.width < width - 0.1 : Math.abs(target.width - width) > 0.1;
    return wrong || Math.abs(target.height - height) > 0.1
      ? [`${size(target)} instead of ${width}x${height}`] : [];
  }), [], `${where}: button areas other than those of the theme`);
  assert.deepEqual(targets.filter((target) => target.part in panelTargets[density]
    && Math.abs(target.height - panelTargets[density][target.part]) > 0.1).map(size), [],
    `${where}: panel sizes other than ${JSON.stringify(panelTargets[density])}`);
  assert.deepEqual(targets.filter((target) => Math.min(target.width, target.height) < smallestTarget).map(size), [],
    `${where}: targets under ${smallestTarget}`);
  assert.deepEqual(targets.filter((target) => !target.inside).map((target) => target.label), [],
    `${where}: controls outside the player`);
  assert.deepEqual(targets.filter((target) => !target.reachable).map((target) => target.label), [],
    `${where}: covered controls`);
  assert.deepEqual(coveredButtons, [], `${where}: buttons overlapped by the volume slider`);
}

async function openSettings(tab, where) {
  await tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector('[data-control="settings"]').click());
  await tab.waitForFunction(() => [...globalThis.fixture.element.shadowRoot.querySelectorAll('.menu [role^="menuitem"]')]
    .some((node) => node.getClientRects().length > 0), null, { timeout: 5000 })
    .catch((error) => assert.fail(`${where}: the settings menu did not open: ${error.message}`));
}

async function forEachSubmenu(tab, where, body) {
  const submenus = await tab.evaluate(() => [...globalThis.fixture.element.shadowRoot
    .querySelectorAll('.menu [aria-haspopup="menu"]')].map((node) => node.dataset.index));
  assert.ok(submenus.length > 0, `${where}: the settings menu has submenus`);
  for (const index of submenus) {
    await tab.evaluate((wanted) => globalThis.fixture.element.shadowRoot
      .querySelector(`.menu [data-index="${wanted}"]`).click(), index);
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".menu .menu-back") !== null,
      null, { timeout: 5000 });
    await body(index);
    await tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector(".menu .menu-back").click());
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".menu .menu-back") === null,
      null, { timeout: 5000 });
  }
}

async function openStats(tab) {
  await tab.evaluate(() => { globalThis.fixture.element.statsVisible = true; });
  await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".stats").getClientRects().length > 0,
    null, { timeout: 5000 });
}

async function enterPseudoFullscreen(tab) {
  await tab.evaluate(() => {
    globalThis.fixture.player.setSetting("ui.fullscreen.mode", "pseudo");
    return globalThis.fixture.element.requestFullscreen();
  });
  await tab.locator("lux-player dialog:modal").waitFor({ state: "visible", timeout: 5000 });
}

async function leaveFullscreen(tab) {
  await tab.evaluate(() => globalThis.fixture.element.exitFullscreen());
  await tab.locator("lux-player dialog").waitFor({ state: "hidden", timeout: 5000 });
}

async function failToLoad(tab) {
  await tab.evaluate(() => {
    globalThis.fixture.player.src = `${location.origin}/media/missing.m3u8`;
  });
  await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector(".error").getClientRects().length > 0,
    null, { timeout: 15000 });
}

async function assertNoViolations(tab, where) {
  assert.deepEqual(await axeViolations(tab), [], where);
}

async function reportAdEvent(tab, event) {
  assert.equal(await tab.evaluate((detail) => globalThis.fixture.element.reportAdEvent(detail), event), true,
    `the player accepted ${event.type}`);
}

async function inspectAdBar(tab) {
  return tab.evaluate(() => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const root = shadow.querySelector(".root");
    const player = root.getBoundingClientRect();
    const creative = shadow.querySelector(".ad-container").getBoundingClientRect();
    const parts = [...shadow.querySelectorAll(".controls button, .controls input, .ad-status, .ad-badge, .ad-progress")]
      .filter((part) => part.getClientRects().length > 0 && part.getBoundingClientRect().width > 0);
    const name = (part) => part.dataset.control ?? part.getAttribute("part") ?? part.className;
    return {
      bar: root.dataset.adBar ?? null,
      creative: creative.height,
      shown: parts.map(name),
      over: parts.filter((part) => part.getBoundingClientRect().top < creative.bottom - 0.5).map(name),
      outside: parts.filter((part) => {
        const box = part.getBoundingClientRect();
        return box.left < player.left - 0.5 || box.right > player.right + 0.5 || box.bottom > player.bottom + 0.5;
      }).map(name),
    };
  });
}

function assertAdBar(bar, where) {
  assert.ok(bar.creative > 0, `${where}: the ad has room`);
  assert.deepEqual(bar.over, [], `${where}: nothing covers the ad`);
  assert.deepEqual(bar.outside, [], `${where}: the ad controls stay inside the player`);
}

async function auditAdBreak(tab, variant, where) {
  const root = tab.locator("lux-player [part=root]");
  const band = tab.locator('lux-player [part="ad-band"]');
  const badge = tab.locator('lux-player [part="ad-badge"]');
  const skipButton = tab.locator('lux-player [data-control="skip_ad"]');
  await reportAdEvent(tab, { type: "adbreakstart" });
  await reportAdEvent(tab, { type: "adstart", podPosition: 1, podSize: 2, skipOffset: 5 });
  await reportAdEvent(tab, { type: "adprogress", currentTime: 1.25 });
  await tab.locator("lux-player [part=root][data-ad]").waitFor({ state: "attached", ...stateTimeout });
  await skipButton.waitFor({ state: "visible", ...stateTimeout });
  const inBar = await root.getAttribute("data-ad-bar") !== null;
  const compact = await root.getAttribute("data-width-compact") !== null
    || (await root.getAttribute("data-ad-fit") ?? "").includes("short");
  await (inBar ? badge : band).getByText(compact ? "Ad 2/2" : "Ad 2 of 2", { exact: true })
    .or(badge.filter({ hasText: compact ? "Ad 2/2" : "Ad 2 of 2" })).first().waitFor({ state: "visible", ...stateTimeout });
  const countdown = inBar
    ? tab.getByRole("button", { name: "Skip in 4 seconds", exact: true })
    : band.getByText("Skip in 4 seconds", { exact: true });
  await countdown.waitFor({ state: "visible", ...stateTimeout });
  assert.ok(await countdown.evaluate((label) => {
    const player = globalThis.fixture.element.getBoundingClientRect();
    const text = label.getBoundingClientRect();
    return text.top >= player.top - 0.5 && text.bottom <= player.bottom + 0.5
      && text.left >= player.left - 0.5 && text.right <= player.right + 0.5;
  }), `${where}: countdown is inside the player`);
  assert.equal(await skipButton.isDisabled(), true, `${where}: skip is unavailable during the countdown`);
  if (inBar) {
    assertAdBar(await inspectAdBar(tab), `${where} ad countdown`);
  }
  await assertNoViolations(tab, `${where} ad countdown`);

  await reportAdEvent(tab, { type: "adskippablestatechange", skippable: true });
  await countdown.waitFor({ state: "hidden", ...stateTimeout });
  await tab.getByRole("button", { name: "Skip ad", exact: true }).and(tab.locator("button:enabled"))
    .waitFor({ state: "visible", ...stateTimeout });
  assertTargets(await inspectTargets(tab, '[data-control="skip_ad"]'), variant, `${where} skip ad`);
  await assertNoViolations(tab, `${where} skippable ad`);

  await reportAdEvent(tab, { type: "adbreakend" });
  await band.waitFor({ state: "hidden", ...stateTimeout });
  await tab.locator("lux-player [part=root]:not([data-ad], [data-ad-bar])").waitFor({ state: "attached", ...stateTimeout });
}

async function auditLive(tab, variant, where) {
  await tab.evaluate(() => {
    globalThis.fixture.player.src = `${location.origin}/live/master_subtitles.m3u8`;
  });
  const badge = tab.locator('lux-player [data-control="live"]');
  await badge.waitFor({ state: "visible", ...stateTimeout });
  assertTargets(await inspectTargets(tab, '[data-control="live"]'), variant, `${where} live`);
  await assertNoViolations(tab, `${where} live`);
  if (variant.name === "mobile" && variant.layout === "inline") await auditLiveRewind(tab, variant, where);
}

async function auditLiveRewind(tab, variant, where) {
  const progress = tab.locator("lux-player .seekbar");
  assert.equal(await progress.isVisible(), false, `${where}: a live stream under 30 s has no progress bar`);
  await tab.evaluate(() => {
    globalThis.fixture.player.src = `${location.origin}/rewind/master_subtitles.m3u8`;
  });
  await progress.waitFor({ state: "visible", ...stateTimeout });
  await tab.locator('lux-player [data-control="live"]').waitFor({ state: "visible", ...stateTimeout });
  const ownRow = await tab.evaluate(() => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const bar = shadow.querySelector(".seekbar").getBoundingClientRect();
    const barControls = ".controls button:not([hidden]), .controls input.volume:not([hidden], [data-volume-popup])";
    const controls = [...shadow.querySelectorAll(barControls)]
      .map((control) => control.getBoundingClientRect()).filter(({ width, height }) => width > 0 && height > 0);
    return bar.width > 0 && bar.height > 0 && controls.length > 0
      && controls.every((control) => control.top >= bar.bottom);
  });
  assert.ok(ownRow, `${where}: live progress takes its own row`);
  assertTargets(await inspectTargets(tab, '[data-control="live"]'), variant, `${where} live rewind`);
  await assertNoViolations(tab, `${where} live rewind`);
}

async function axeViolations(tab) {
  return tab.evaluate(async () => {
    const { violations } = await globalThis.axe.run(document, { resultTypes: ["violations"] });
    return violations.map(({ id, impact, nodes }) =>
      `${id} (${impact}): ${nodes.map((node) => node.target.join(" ")).join(", ")}`);
  });
}

function enabledControls(tab) {
  return tab.evaluate(() => [...globalThis.fixture.element.shadowRoot.querySelectorAll("[data-control]")]
    .filter((node) => !node.disabled && node.getClientRects().length > 0
      && getComputedStyle(node).visibility === "visible")
    .map((node) => node.dataset.control)
    .sort());
}

function settled(tab) {
  return tab.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(() => done()))));
}

function focusNode(tab, name) {
  return tab.evaluate((wanted) => {
    const shadow = globalThis.fixture.element.shadowRoot;
    const node = shadow.querySelector(`[data-control="${wanted}"]`) ?? shadow.querySelector(`button[aria-label="${wanted}"]`);
    node.focus();
  }, name);
}

function focused(tab) {
  return tab.evaluate(() => {
    const node = globalThis.fixture.element.shadowRoot.activeElement;
    const ring = node?.hasAttribute("data-volume-popup") ? node.parentElement : node;
    const style = ring === null ? null : getComputedStyle(ring);
    return {
      control: node?.dataset.control ?? null,
      node: node?.dataset.control ?? node?.getAttribute("aria-label") ?? null,
      ringed: style !== null && style.outlineStyle !== "none" && Number.parseFloat(style.outlineWidth) > 0,
    };
  });
}

async function reachedByTab(tab, expected) {
  await tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector('[part="root"]').focus());
  const reached = new Set();
  const unringed = new Set();
  for (let step = 0; step < expected.length * 2 + 4; step += 1) {
    await tab.keyboard.press("Tab");
    const { control, ringed } = await focused(tab);
    if (control !== null) {
      reached.add(control);
      if (!ringed) {
        unringed.add(control);
      }
    }
  }
  return { reached: [...reached].sort(), unringed: [...unringed] };
}

async function leaveTheEnd(tab) {
  const ended = await tab.evaluate(async () => {
    const player = globalThis.fixture.element;
    if (player.shadowRoot.querySelector("#root").getAttribute("data-phase") !== "ended") {
      return false;
    }
    await player.play();
    player.pause();
    player.currentTime = 0;
    return true;
  });
  if (ended) {
    await tab.waitForFunction(() => globalThis.fixture.element.shadowRoot.querySelector("#root")
      .getAttribute("data-phase") === "paused");
  }
}

async function reachedByArrows(tab) {
  const queue = ["play_pause"];
  const seen = new Set(queue);
  const controls = new Set(queue);
  while (queue.length > 0) {
    const from = queue.shift();
    for (const key of ["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"]) {
      await leaveTheEnd(tab);
      await focusNode(tab, from);
      await settled(tab);
      await tab.keyboard.press(key);
      await settled(tab);
      const { node, control } = await focused(tab);
      if (node !== null && !seen.has(node)) {
        seen.add(node);
        queue.push(node);
        if (control !== null) {
          controls.add(control);
        }
      }
    }
  }
  return [...controls].sort();
}

test("axe inspects the playback controls projected into the modal dialog", { skip }, async () => {
  await withPlayer(variants(officialThemes[0])[0], "dark", async (tab) => {
    await enterPseudoFullscreen(tab);
    assert.ok(await tab.evaluate(async () => {
      const button = globalThis.fixture.element.shadowRoot.querySelector('[data-control="play_pause"]');
      button.removeAttribute("aria-label");
      button.removeAttribute("title");
      button.replaceChildren();
      const { violations } = await globalThis.axe.run(document, { resultTypes: ["violations"], elementRef: true });
      return violations.some(({ id, nodes }) => id === "button-name" && nodes.some(({ element }) => element === button));
    }), "axe reports the unnamed play button inside the open dialog");
  });
});

test("Dawn keeps Skip ad reachable at the minimal width boundary", { skip }, async () => {
  const theme = officialThemes.find(({ name }) => name === "dawn");
  const variant = variants(theme).find(({ screen }) => screen === "desktop");
  await withPlayer(variant, "dark", async (tab) => {
    await reportAdEvent(tab, { type: "adbreakstart" });
    await reportAdEvent(tab, { type: "adstart", podPosition: 0, podSize: 2, skipOffset: 5 });
    await reportAdEvent(tab, { type: "adskippablestatechange", skippable: true });
    const skipButton = tab.getByRole("button", { name: "Skip ad", exact: true });
    for (const width of [240, 239, 200]) {
      await tab.locator("lux-player").evaluate((element, value) => {
        element.style.width = `${value}px`;
        element.style.height = `${Math.round(value * 9 / 16)}px`;
      }, width);
      await skipButton.click({ trial: true, ...stateTimeout });
      const creative = await tab.locator("lux-player [part=ad-container]").boundingBox();
      assert.ok(creative?.height > 0, `the creative at ${width} CSS px has room to render`);
    }
  });
});

test("the ad bar keeps clear of the ad and follows the size of the player", { skip }, async () => {
  for (const name of ["dawn", "comet", "lantern", "laser"]) {
    const variant = variants(officialThemes.find((theme) => theme.name === name)).find(({ screen }) => screen === "desktop");
    await withPlayer(variant, "dark", async (tab) => {
      await reportAdEvent(tab, { type: "adbreakstart" });
      await reportAdEvent(tab, { type: "adstart", podPosition: 0, podSize: 2, skipOffset: 5 });
      await reportAdEvent(tab, { type: "adprogress", currentTime: 1.25 });
      for (const [width, height, volume] of [[960, 540, true], [400, 225, true], [330, 587, false], [300, 169, false], [240, 135, false]]) {
        const where = `${name} at ${width} CSS px`;
        await tab.locator("lux-player").evaluate((element, size) => Object.assign(element.style, size),
          { width: `${width}px`, height: `${height}px` });
        await tab.waitForFunction((expected) => Math.round(globalThis.fixture.element.getBoundingClientRect().width) === expected,
          width);
        await tab.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
        const bar = await inspectAdBar(tab);
        assert.ok(["line", "rows", "edge"].includes(bar.bar), `${where}: one bar`);
        assertAdBar(bar, where);
        assert.ok(bar.shown.includes("skip_ad") && bar.shown.includes("play_pause"), `${where}: ${bar.shown}`);
        assert.equal(bar.shown.includes("mute"), volume, `${where}: volume button`);
        if (width === 960) {
          await tab.locator('lux-player [data-control="mute"]').hover();
          await tab.locator("lux-player input[data-volume-open]").waitFor({ state: "visible", ...stateTimeout });
          const open = await inspectAdBar(tab);
          assertAdBar(open, `${where} with the volume open`);
          await tab.mouse.move(1, 1);
        }
      }
    });
  }
});

for (const theme of officialThemes) {
  for (const variant of variants(theme)) {
    const where = `${theme.name} ${variant.layout} layout on a ${variant.screen}`;

    test(`${where}: controls are named, large enough and reachable`, { skip }, async () => {
      await withPlayer(variant, "dark", async (tab) => {
        assertTargets(await inspectTargets(tab, "[data-control]"), variant, where);

        const expected = await enabledControls(tab);
        assert.ok(expected.includes("play_pause") && expected.includes("settings"), `${where}: ${expected}`);
        const byTab = await reachedByTab(tab, expected);
        assert.deepEqual(byTab.reached, expected, `${where}: Tab order`);
        assert.deepEqual(byTab.unringed, [], `${where}: focus indicator`);
        if (variant.name === "tv") {
          assert.ok(!expected.includes("volume"), `${where}: TV omits the volume slider`);
          assert.deepEqual(await reachedByArrows(tab), expected, `${where}: D-pad reach`);
        } else if (expected.includes("volume")) {
          await tab.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector('[part="root"]').focus());
          const mute = tab.locator('lux-player [data-control="mute"]');
          if (variant.name === "mobile") {
            await mute.tap();
          } else {
            await mute.hover();
          }
          await tab.locator('lux-player [data-volume-open]').waitFor({ state: "visible" });
          const openTargets = await inspectTargets(tab, "[data-control]");
          assert.ok(openTargets.targets.some(({ label }) => label === "volume"), `${where}: open volume slider`);
          assertTargets(openTargets, variant, `${where} with open volume`);
        }

        await openSettings(tab, where);
        assertTargets(await inspectTargets(tab, '.menu [role^="menuitem"]'), variant, `${where} menu`);
        await forEachSubmenu(tab, where, async (index) => {
          assertTargets(await inspectTargets(tab, '.menu [role^="menuitem"], .menu .menu-back'), variant,
            `${where} submenu ${index}`);
        });
      });
    });

    for (const scheme of ["dark", "light"]) {
      test(`${where}: axe finds no violation in the ${scheme} scheme`, { skip }, async () => {
        await withPlayer(variant, scheme, async (tab) => {
          await assertNoViolations(tab, where);
          await openSettings(tab, where);
          await assertNoViolations(tab, `${where} menu`);
          await forEachSubmenu(tab, where, (index) => assertNoViolations(tab, `${where} submenu ${index}`));
        });
      });

      test(`${where}: axe finds no violation in other player states in the ${scheme} scheme`, { skip }, async () => {
        await withPlayer(variant, scheme, async (tab) => {
          await openStats(tab);
          await assertNoViolations(tab, `${where} statistics`);
          await enterPseudoFullscreen(tab);
          await assertNoViolations(tab, `${where} pseudo-fullscreen`);
          await leaveFullscreen(tab);
          await assertNoViolations(tab, `${where} after pseudo-fullscreen`);
          await failToLoad(tab);
          await assertNoViolations(tab, `${where} load error`);
        });
      });

      test(`${where}: live and ad controls pass the audit in the ${scheme} scheme`, { skip }, async () => {
        await withPlayer(variant, scheme, async (tab) => {
          await auditAdBreak(tab, variant, where);
          await auditLive(tab, variant, where);
        });
      });
    }
  }
}
