import assert from "node:assert/strict";

import { browsers, vast } from "./ad-matrix.mjs";
import { loadFixture } from "./mse-conformance.mjs";

export const safariAdMedia = browsers.webkit.media;
const bridgeFrame = ["lux-player", "iframe[src*='/js/core/bridge']"];
const skipButton = "button.videoAdUiSkipButton";

async function waitForAdEvent(page, type) {
  await page.waitForFunction((type) => {
    const { events, session } = globalThis.fixture.ima;
    if (events.includes("aderror")) {
      throw new Error(`IMA reported an error while waiting for ${type} (${session.state})`);
    }
    return events.includes(type);
  }, type);
}

const probeLayering = (page) => page.evaluate(async () => {
  const { probeAdLayering } = await globalThis.luxImportFixtureModule("/web/ima_layering_probe.mjs");
  return probeAdLayering({ container: globalThis.fixture.element.adContainer });
});

export async function checkSafariPreroll(page, origin) {
  await page.goto(origin);
  await loadFixture(page, {}, safariAdMedia.longContent, 640, "single");
  const adResponse = vast({
    id: "preroll", media: new URL(safariAdMedia.ad, origin).href, type: safariAdMedia.adType, duration: 8, skipAfter: 2,
  }, origin);
  await page.evaluate(async (adsResponse) => {
    const { attachImaAds } = await globalThis.luxImportFixtureModule("/web/lux_ima_ads.mjs");
    const { element } = globalThis.fixture;
    const session = attachImaAds({ element, adsResponse });
    const events = [];
    for (const type of ["adstart", "adskippablestatechange", "adskip", "adbreakend", "aderror"]) {
      session.addEventListener(type, () => events.push(type));
    }
    globalThis.fixture.ima = { session, events };
  }, adResponse);
  await page.waitForFunction(() => ["ready", "skipped"].includes(globalThis.fixture.ima.session.state));
  assert.equal(await page.evaluate(() => globalThis.fixture.ima.session.state), "ready");
  await page.clickCentre(["lux-player", "[data-control=play_pause]"]);
  await waitForAdEvent(page, "adstart");
  const initialTime = await page.evaluate(() => globalThis.fixture.player.currentTime);
  const clear = await probeLayering(page);
  assert.ok(clear.samples > 0, "The ad container has no area");
  assert.equal(clear.clear, true, JSON.stringify(clear.obstructions));

  await waitForAdEvent(page, "adskippablestatechange");
  assert.deepEqual(await page.evaluate(() => {
    const { player } = globalThis.fixture;
    return { paused: player.paused, time: player.currentTime };
  }), { paused: true, time: initialTime });

  await page.evaluate(() => {
    const mask = document.createElement("div");
    mask.id = "safari-ad-canary";
    mask.setAttribute("part", "canary");
    mask.style.cssText = "position:absolute;inset:0;z-index:2147483647";
    mask.addEventListener("click", () => { mask.dataset.clicked = ""; });
    globalThis.fixture.element.shadowRoot.querySelector(".root").append(mask);
  });
  const masked = await probeLayering(page);
  assert.equal(masked.clear, false, "The layout probe missed the canary");
  await page.clickFrameCentre(bridgeFrame, skipButton);
  assert.deepEqual(await page.evaluate(() => ({
    maskedClick: globalThis.fixture.element.shadowRoot.querySelector("#safari-ad-canary").hasAttribute("data-clicked"),
    skipped: globalThis.fixture.ima.events.includes("adskip"),
  })), { maskedClick: true, skipped: false });

  await page.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector("#safari-ad-canary").remove());
  await page.clickFrameCentre(bridgeFrame, skipButton);
  await waitForAdEvent(page, "adskip");
  await waitForAdEvent(page, "adbreakend");
  await page.waitForFunction((initialTime) => {
    const { player } = globalThis.fixture;
    return !player.paused && player.currentTime > initialTime + 0.5;
  }, initialTime);
}
