import assert from "node:assert/strict";

import { browsers, vast, vmap } from "./ad-matrix.mjs";
import { loadFixture } from "./mse-conformance.mjs";

export const safariAdMedia = browsers.webkit.media;
const bridgeFrame = ["lux-player", "iframe[src*='/js/core/bridge']"];
const skipButton = "button.videoAdUiSkipButton";

async function waitForAdEvent(page, type, occurrence = 1) {
  return page.waitForFunction(({ type, occurrence }) => {
    const { events, session } = globalThis.fixture.ima;
    if (events.some((event) => event.type === "aderror")) {
      throw new Error(`IMA reported an error while waiting for ${type} (${session.state}): ${JSON.stringify(events)}`);
    }
    return events.filter((event) => event.type === type)[occurrence - 1];
  }, { type, occurrence });
}

const probeLayering = (page) => page.evaluate(async () => {
  const { probeAdLayering } = await globalThis.luxImportFixtureModule("/web/ima_layering_probe.mjs");
  return probeAdLayering({ container: globalThis.fixture.element.adContainer });
});

async function startAdFixture(page, origin, adResponse) {
  await page.goto(origin);
  await loadFixture(page, {}, safariAdMedia.longContent, 640, "single");
  await page.evaluate(async (adsResponse) => {
    const { attachImaAds } = await globalThis.luxImportFixtureModule("/web/lux_ima_ads.mjs");
    const { element, player } = globalThis.fixture;
    const session = attachImaAds({ element, adsResponse });
    const events = [];
    for (const type of [
      "adbreakstart", "adstart", "adskippablestatechange", "adskip", "adcomplete", "adbreakend", "alladscompleted", "aderror",
    ]) {
      session.addEventListener(type, () => events.push({
        type, time: player.currentTime, paused: player.paused, ended: player.ended,
      }));
    }
    globalThis.fixture.ima = { session, events };
  }, adResponse);
  await page.waitForFunction(() => ["ready", "skipped"].includes(globalThis.fixture.ima.session.state));
  assert.equal(await page.evaluate(() => globalThis.fixture.ima.session.state), "ready");
  await page.clickCentre(["lux-player", "[data-control=play_pause]"]);
}

async function assertClearLayering(page) {
  const clear = await probeLayering(page);
  assert.ok(clear.samples > 0, "The ad container has no area");
  assert.equal(clear.clear, true, JSON.stringify(clear.obstructions));
}

async function waitForContentProgress(page, initialTime) {
  await page.waitForFunction((initialTime) => {
    const { player } = globalThis.fixture;
    return !player.paused && player.currentTime > initialTime + 0.5;
  }, initialTime);
}

export async function checkSafariPreroll(page, origin) {
  const adResponse = vast({
    id: "preroll", media: new URL(safariAdMedia.ad, origin).href, type: safariAdMedia.adType, duration: 8, skipAfter: 2,
  }, origin);
  await startAdFixture(page, origin, adResponse);
  const { time: initialTime } = await waitForAdEvent(page, "adstart");
  await assertClearLayering(page);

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
    skipped: globalThis.fixture.ima.events.some(({ type }) => type === "adskip"),
  })), { maskedClick: true, skipped: false });

  await page.evaluate(() => globalThis.fixture.element.shadowRoot.querySelector("#safari-ad-canary").remove());
  await page.clickFrameCentre(bridgeFrame, skipButton);
  await waitForAdEvent(page, "adskip");
  await waitForAdEvent(page, "adbreakend");
  await waitForContentProgress(page, initialTime);
}

export async function checkSafariScheduledBreaks(page, origin) {
  const media = new URL(safariAdMedia.shortAd, origin).href;
  const shortAd = (id) => ({ id, media, type: safariAdMedia.adType, duration: 2 });
  const adResponse = vmap([{ offset: 3, ad: shortAd("midroll") }, { offset: "end", ad: shortAd("postroll") }], origin);
  await startAdFixture(page, origin, adResponse);

  const midroll = await waitForAdEvent(page, "adstart");
  assert.ok(midroll.paused && !midroll.ended && midroll.time >= 2.5 && midroll.time < 6, JSON.stringify(midroll));
  await assertClearLayering(page);
  const midrollComplete = await waitForAdEvent(page, "adcomplete");
  assert.equal(midrollComplete.time, midroll.time, "Content advanced during the mid-roll");
  await waitForAdEvent(page, "adbreakend");
  await waitForContentProgress(page, midroll.time);

  const postroll = await waitForAdEvent(page, "adstart", 2);
  assert.equal(postroll.ended, true, "The post-roll started before the content ended");
  await assertClearLayering(page);
  await waitForAdEvent(page, "adbreakend", 2);
  await waitForAdEvent(page, "alladscompleted");
  const { ended, events } = await page.evaluate(() => {
    const { ima, player } = globalThis.fixture;
    return { ended: player.ended, events: ima.events.map(({ type }) => type) };
  });
  assert.equal(ended, true, "Content restarted after the post-roll");
  const breakEvents = ["adbreakstart", "adstart", "adcomplete", "adbreakend"];
  assert.deepEqual(events.filter((type) => breakEvents.includes(type)), [...breakEvents, ...breakEvents]);
}
