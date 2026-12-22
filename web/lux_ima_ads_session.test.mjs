import assert from "node:assert/strict";
import { test } from "node:test";

import { attachImaAds } from "./lux_ima_ads.mjs";
import { createImaAdsSession, IMA_SKIP_CODES } from "./lux_ima_ads_session.mjs";
import { committedOutputFor, observeOutputCommit, reportOutputCommit } from "./output_commit.mjs";

class FakeAds extends EventTarget {
  constructor(options) {
    super();
    this.options = options;
    this.calls = [];
    this.cuePoints = [0, 30];
    this.cueMarkers = [0, 30];
    FakeAds.instances.push(this);
  }

  initialize() {
    this.calls.push("initialize");
  }

  requestAds(description) {
    this.calls.push("request");
    this.description = description;
    const mode = FakeAds.requestMode;
    if (mode === "reject") {
      this.emit("aderror", { providerCode: "1009", message: "no fill" });
      return Promise.reject(Object.assign(new Error("no fill"), { providerCode: "1009" }));
    }
    if (mode === "hold") {
      return new Promise((resolve) => {
        this.resolveRequest = () => {
          this.emit("adsloaded", { cuePoints: [0] });
          resolve({ cuePoints: [0] });
        };
      });
    }
    this.emit("adsloaded", { cuePoints: this.cuePoints });
    return Promise.resolve({ cuePoints: this.cuePoints });
  }

  start() {
    this.calls.push("start");
    return true;
  }

  destroy() {
    this.calls.push("destroy");
  }

  emit(type, detail = {}) {
    this.dispatchEvent(new CustomEvent(type, { detail: { type, ...detail } }));
  }
}
FakeAds.instances = [];
FakeAds.requestMode = "resolve";

function createHarness({
  settings = {}, autoplay = false, muted = false, committed = null, loadOutcome = "resolve", requestMode = "resolve",
} = {}) {
  FakeAds.instances = [];
  FakeAds.requestMode = requestMode;
  const calls = { load: [], bridges: [], destroyedBridges: 0 };
  let release = null;
  const deps = {
    loadImaSdk: (options) => {
      calls.load.push(options);
      if (loadOutcome === "reject") {
        return Promise.reject(Object.assign(new Error("blocked"), { providerCode: "" }));
      }
      if (loadOutcome === "hold") {
        return new Promise((resolve) => {
          release = () => resolve({ sdk: true });
        });
      }
      return Promise.resolve({ sdk: true });
    },
    LuxImaAds: FakeAds,
    bridgeImaAds: (options) => {
      calls.bridges.push(options);
      return { destroy: () => { calls.destroyedBridges += 1; } };
    },
  };
  const target = new EventTarget();
  const player = Object.assign(target, {
    committedOutput: committed,
    autoplay,
    muted,
    paused: true,
    getSetting: (key) => settings[key],
  });
  const attributes = new Set();
  const adContainer = {
    toggleAttribute: (name, force) => (force ? attributes.add(name) : attributes.delete(name)),
    active: () => attributes.has("data-active"),
  };
  const gestureTarget = new EventTarget();
  const element = { player, videoElement: { video: true }, adContainer, cueMarkers: [] };
  const session = createImaAdsSession(deps, {
    element, adTagUrl: "https://ads.example/vast", gestureTarget, scope: { navigator: {} },
  });
  const events = [];
  for (const type of ["aderror", "statechange", "adsloaded"]) {
    session.addEventListener(type, (event) => events.push([type, event.detail]));
  }
  return {
    session, player, element, calls, events, gestureTarget, adContainer,
    commit: (path) => {
      player.committedOutput = path;
      player.dispatchEvent(new CustomEvent("outputcommitted", { detail: { type: "outputcommitted", path } }));
    },
    play: () => {
      player.paused = false;
      player.dispatchEvent(new Event("play"));
    },
    release: () => release(),
    tap: () => gestureTarget.dispatchEvent(new Event("pointerup")),
    errors: () => events.filter(([type]) => type === "aderror").map(([, detail]) => detail),
    states: () => events.filter(([type]) => type === "statechange").map(([, detail]) => detail.state),
  };
}

const settle = () => new Promise((resolve) => setImmediate(resolve));

test("nothing loads until the MSE output commits", async () => {
  const harness = createHarness();
  await settle();
  assert.equal(harness.session.state, "waiting");
  assert.equal(harness.calls.load.length, 0);
  harness.commit("mse");
  await settle();
  assert.equal(harness.calls.load.length, 1);
  assert.equal(harness.session.state, "ready");
});

test("an output that committed before attaching loads at once", async () => {
  const harness = createHarness({ committed: "mse" });
  await settle();
  assert.equal(harness.calls.load.length, 1);
  assert.equal(harness.session.state, "ready");
});

test("a WebCodecs commitment skips the SDK, reports one aderror and leaves content alone", async () => {
  const harness = createHarness();
  harness.commit("webcodecs");
  harness.commit("webcodecs");
  await settle();
  assert.equal(harness.calls.load.length, 0);
  assert.equal(harness.session.state, "skipped");
  assert.deepEqual(harness.errors().map((error) => error.providerCode), [IMA_SKIP_CODES.webcodecs]);
});

test("content that never commits to MSE is skipped once metadata loads", async () => {
  const harness = createHarness();
  harness.player.dispatchEvent(new Event("loadedmetadata"));
  harness.player.dispatchEvent(new Event("playing"));
  await settle();
  assert.equal(harness.calls.load.length, 0);
  assert.equal(harness.errors().length, 1);
  assert.equal(harness.session.state, "skipped");
});

test("metadata after an MSE commitment does not skip", async () => {
  const harness = createHarness();
  harness.commit("mse");
  harness.player.dispatchEvent(new Event("loadedmetadata"));
  await settle();
  assert.equal(harness.session.state, "ready");
  assert.equal(harness.errors().length, 0);
});

test("settings reach the SDK loader and the provider", async () => {
  const harness = createHarness({
    settings: {
      "ads.ima.locale": "es", "ads.ima.ppid": "ppid-1", "ads.ima.debug.enabled": true, "ads.ima.sdk_load_timeout_ms": 8000,
    },
  });
  harness.commit("mse");
  await settle();
  assert.equal(harness.calls.load[0].debug, true);
  assert.equal(harness.calls.load[0].timeoutMs, 8000);
  const [ads] = FakeAds.instances;
  assert.equal(ads.options.locale, "es");
  assert.equal(ads.options.ppid, "ppid-1");
  assert.equal(ads.options.contentPlayback, harness.player);
  assert.deepEqual(ads.options.videoElement, { video: true });
});

test("the load timeout is clamped to its range and defaults to 5000 ms", async () => {
  for (const [value, expected] of [[undefined, 5000], [10, 1000], [999999, 30000], ["x", 5000]]) {
    const harness = createHarness({ settings: { "ads.ima.sdk_load_timeout_ms": value } });
    harness.commit("mse");
    await settle();
    assert.equal(harness.calls.load[0].timeoutMs, expected);
  }
});

test("a blocked SDK reports one aderror and content is untouched", async () => {
  const harness = createHarness({ loadOutcome: "reject" });
  harness.commit("mse");
  await settle();
  assert.equal(harness.session.state, "skipped");
  assert.deepEqual(harness.errors().map((error) => error.providerCode), [IMA_SKIP_CODES.sdk]);
  assert.equal(FakeAds.instances.length, 0);
});

test("a rejected ad request reports the provider code once and destroys the provider", async () => {
  const harness = createHarness({ requestMode: "reject" });
  harness.commit("mse");
  await settle();
  assert.equal(harness.session.state, "skipped");
  assert.deepEqual(harness.errors().map((error) => error.providerCode), ["1009"]);
  assert.equal(FakeAds.instances[0].calls.at(-1), "destroy");
});

test("a tap initialises the container and Play starts the pre-roll", async () => {
  const harness = createHarness();
  harness.commit("mse");
  await settle();
  const [ads] = FakeAds.instances;
  harness.tap();
  assert.deepEqual(ads.calls, ["request", "initialize"]);
  harness.play();
  assert.deepEqual(ads.calls, ["request", "initialize", "start"]);
  assert.equal(harness.session.state, "playing");
  harness.play();
  assert.equal(ads.calls.filter((call) => call === "start").length, 1);
  assert.deepEqual(harness.element.cueMarkers, [0, 30]);
});

test("Play without an earlier tap still initialises before starting", async () => {
  const harness = createHarness();
  harness.commit("mse");
  await settle();
  harness.play();
  assert.deepEqual(FakeAds.instances[0].calls, ["request", "initialize", "start"]);
});

test("a tap while the request is pending initialises and Play after the manager loads starts", async () => {
  const harness = createHarness({ requestMode: "hold" });
  harness.commit("mse");
  await settle();
  const [ads] = FakeAds.instances;
  harness.tap();
  assert.deepEqual(ads.calls, ["request", "initialize"]);
  ads.resolveRequest();
  await settle();
  assert.equal(harness.session.state, "ready");
  harness.play();
  assert.deepEqual(ads.calls, ["request", "initialize", "start"]);
});

test("Play before the SDK has loaded honours Play, skips the pre-roll and reports one aderror", async () => {
  const harness = createHarness({ loadOutcome: "hold" });
  harness.commit("mse");
  await settle();
  assert.equal(harness.session.state, "loading");
  harness.play();
  assert.equal(harness.session.state, "skipped");
  assert.deepEqual(harness.errors().map((error) => error.providerCode), [IMA_SKIP_CODES.firstTap]);
  harness.release();
  await settle();
  assert.equal(FakeAds.instances.length, 0);
  assert.equal(harness.errors().length, 1);
});

test("Play before the output commits, as with preload none, skips the pre-roll", async () => {
  const harness = createHarness();
  harness.play();
  assert.equal(harness.session.state, "skipped");
  assert.deepEqual(harness.errors().map((error) => error.providerCode), [IMA_SKIP_CODES.firstTap]);
  harness.commit("mse");
  await settle();
  assert.equal(harness.calls.load.length, 0);
});

test("Play while the ad request is pending skips the pre-roll and destroys the provider", async () => {
  const harness = createHarness({ requestMode: "hold" });
  harness.commit("mse");
  await settle();
  harness.play();
  assert.equal(harness.session.state, "skipped");
  assert.equal(FakeAds.instances[0].calls.at(-1), "destroy");
  assert.equal(harness.calls.destroyedBridges, 1);
  assert.equal(harness.errors().length, 1);
});

test("autoplay initialises without a tap and starts once playback begins", async () => {
  const harness = createHarness({ autoplay: true, muted: true });
  harness.commit("mse");
  await settle();
  const [ads] = FakeAds.instances;
  assert.deepEqual(ads.calls.slice(0, 2), ["initialize", "request"]);
  assert.equal(ads.description.adWillAutoPlay, true);
  assert.equal(ads.description.adWillPlayMuted, true);
  harness.play();
  assert.ok(ads.calls.includes("start"));
});

test("autoplay that starts before the SDK loads keeps the ads", async () => {
  const harness = createHarness({ autoplay: true, loadOutcome: "hold" });
  harness.commit("mse");
  await settle();
  harness.play();
  assert.equal(harness.session.state, "loading");
  harness.release();
  await settle();
  assert.ok(FakeAds.instances[0].calls.includes("start"));
  assert.equal(harness.errors().length, 0);
});

test("a recent user activation initialises the container when the manager is built", async () => {
  FakeAds.instances = [];
  const harness = createHarness();
  harness.session.destroy();
  const session = createImaAdsSession({
    loadImaSdk: () => Promise.resolve({}),
    LuxImaAds: FakeAds,
    bridgeImaAds: () => ({ destroy() {} }),
  }, {
    player: Object.assign(new EventTarget(), { committedOutput: "mse", autoplay: false, muted: false, paused: true }),
    adContainer: harness.adContainer,
    adTagUrl: "https://ads.example/vast",
    scope: { navigator: { userActivation: { isActive: true } } },
  });
  await settle();
  assert.deepEqual(FakeAds.instances.at(-1).calls.slice(0, 2), ["initialize", "request"]);
  session.destroy();
});

test("provider events are forwarded and the container takes pointer events during a break", async () => {
  const harness = createHarness();
  const seen = [];
  harness.session.addEventListener("adstart", (event) => seen.push(event.detail.adId));
  harness.commit("mse");
  await settle();
  const [ads] = FakeAds.instances;
  ads.emit("adbreakstart", { breakId: "b" });
  assert.equal(harness.adContainer.active(), true);
  ads.emit("adstart", { adId: "ad-9" });
  ads.emit("adbreakend", { breakId: "b" });
  assert.equal(harness.adContainer.active(), false);
  assert.deepEqual(seen, ["ad-9"]);
});

test("a provider error mid-playback is forwarded and does not end the session", async () => {
  const harness = createHarness();
  harness.commit("mse");
  await settle();
  const [ads] = FakeAds.instances;
  ads.emit("adbreakstart", {});
  ads.emit("aderror", { providerCode: "900", message: "late" });
  assert.equal(harness.adContainer.active(), false);
  assert.deepEqual(harness.errors().map((error) => error.providerCode), ["900"]);
  assert.equal(harness.session.state, "ready");
});

test("a new source resets the session for the next load", async () => {
  const harness = createHarness();
  harness.commit("mse");
  await settle();
  const [first] = FakeAds.instances;
  harness.player.committedOutput = null;
  harness.player.dispatchEvent(new Event("emptied"));
  assert.equal(harness.session.state, "waiting");
  assert.ok(first.calls.includes("destroy"));
  assert.equal(harness.calls.destroyedBridges, 1);
  assert.deepEqual(harness.element.cueMarkers, []);
  harness.commit("mse");
  await settle();
  assert.equal(FakeAds.instances.length, 2);
  assert.equal(harness.session.state, "ready");
});

test("a skipped load may report again on the next source", async () => {
  const harness = createHarness();
  harness.commit("webcodecs");
  harness.player.committedOutput = null;
  harness.player.dispatchEvent(new Event("emptied"));
  harness.commit("webcodecs");
  assert.equal(harness.errors().length, 2);
});

test("destroy removes every listener, tears the provider down and ignores late loads", async () => {
  const harness = createHarness({ loadOutcome: "hold" });
  harness.commit("mse");
  await settle();
  harness.session.destroy();
  harness.session.destroy();
  assert.equal(harness.session.state, "destroyed");
  harness.release();
  await settle();
  assert.equal(FakeAds.instances.length, 0);
  harness.commit("webcodecs");
  harness.play();
  assert.equal(harness.errors().length, 0);
  assert.equal(harness.session.state, "destroyed");
});

test("destroy after the provider exists destroys the provider and the bridge", async () => {
  const harness = createHarness();
  harness.commit("mse");
  await settle();
  harness.session.destroy();
  assert.ok(FakeAds.instances[0].calls.includes("destroy"));
  assert.equal(harness.calls.destroyedBridges, 1);
  harness.tap();
  assert.deepEqual(FakeAds.instances[0].calls.filter((call) => call === "initialize"), []);
});

test("an ad tag or ad response, a player and a container are required", () => {
  const deps = { loadImaSdk() {}, LuxImaAds: FakeAds, bridgeImaAds() {} };
  const player = new EventTarget();
  assert.throws(() => createImaAdsSession(deps, { adContainer: {}, adTagUrl: "u" }), /needs a player/);
  assert.throws(() => createImaAdsSession(deps, { player, adTagUrl: "u" }), /needs an ad container/);
  assert.throws(() => createImaAdsSession(deps, { player, adContainer: {} }), /needs an adTagUrl/);
});

test("the output commitment registry tracks, notifies and resets", () => {
  const element = {};
  const seen = [];
  const stop = observeOutputCommit(element, (path) => seen.push(path));
  assert.equal(committedOutputFor(element), null);
  reportOutputCommit(element, "mse");
  reportOutputCommit(element, "mse");
  assert.equal(committedOutputFor(element), "mse");
  reportOutputCommit(element, null);
  reportOutputCommit(element, "webcodecs");
  stop();
  reportOutputCommit(element, "mse");
  assert.deepEqual(seen, ["mse", null, "webcodecs"]);
  assert.equal(committedOutputFor(null), null);
  reportOutputCommit(null, "mse");
  assert.equal(typeof observeOutputCommit(null, () => {}), "function");
});

function createFakeIma() {
  const log = [];
  class Manager {
    constructor() {
      this.listeners = new Map();
    }

    addEventListener(type, listener) {
      this.listeners.set(type, listener);
    }

    removeEventListener(type) {
      this.listeners.delete(type);
    }

    getCuePoints() {
      return [0, -1];
    }

    init() {
      log.push("init");
    }

    start() {
      log.push("start");
      this.listeners.get("contentPauseRequested")?.({ type: "contentPauseRequested" });
    }

    destroy() {
      log.push("manager.destroy");
    }
  }
  class Loader {
    constructor() {
      this.listeners = new Map();
    }

    addEventListener(type, listener) {
      this.listeners.set(type, listener);
    }

    removeEventListener(type) {
      this.listeners.delete(type);
    }

    requestAds() {
      log.push("requestAds");
      this.listeners.get("adsManagerLoaded")({ getAdsManager: () => new Manager() });
    }

    contentComplete() {
      log.push("contentComplete");
    }

    destroy() {
      log.push("loader.destroy");
    }
  }
  const api = {
    settings: {},
    ViewMode: { NORMAL: "normal" },
    AdsManagerLoadedEvent: { Type: { ADS_MANAGER_LOADED: "adsManagerLoaded" } },
    AdErrorEvent: { Type: { AD_ERROR: "adError" } },
    AdEvent: { Type: { CONTENT_PAUSE_REQUESTED: "contentPauseRequested", CONTENT_RESUME_REQUESTED: "contentResumeRequested" } },
    AdsRequest: class {},
    AdDisplayContainer: class {
      initialize() {
        log.push("initialize");
      }

      destroy() {
        log.push("container.destroy");
      }
    },
    AdsLoader: Loader,
  };
  return { api, log };
}

test("attachImaAds drives the real provider and bridge from commitment to pre-roll", async () => {
  const { api, log } = createFakeIma();
  const calls = [];
  const target = new EventTarget();
  const player = Object.assign(target, {
    committedOutput: null,
    autoplay: false,
    muted: false,
    paused: true,
    ended: false,
    currentTime: 0,
    duration: 100,
    getSetting: () => undefined,
    play: () => { calls.push("play"); return Promise.resolve(); },
    pause: () => calls.push("pause"),
    setClientSideAdBreaks: (breaks) => { calls.push(["set", breaks.map((entry) => entry.contentStart)]); return true; },
    reportClientSideAdBreak: (id) => { calls.push(["report", id]); return true; },
    endClientSideAdBreak: () => calls.push("end"),
  });
  const container = { toggleAttribute() {}, clientWidth: 640, clientHeight: 360 };
  const session = attachImaAds({
    player, adContainer: container, videoElement: null, adTagUrl: "https://ads.example/vast", scope: { google: { ima: api } },
  });
  assert.equal(session.state, "waiting");
  player.committedOutput = "mse";
  player.dispatchEvent(new CustomEvent("outputcommitted", { detail: { type: "outputcommitted", path: "mse" } }));
  await settle();
  assert.equal(session.state, "ready");
  assert.deepEqual(calls[0], ["set", [0, Number.POSITIVE_INFINITY]]);
  player.dispatchEvent(new Event("play"));
  assert.equal(session.state, "playing");
  assert.deepEqual(log.filter((entry) => ["initialize", "requestAds", "init", "start"].includes(entry)), ["requestAds", "initialize", "init", "start"]);
  const preRoll = session.bridge.breaks.find((entry) => entry.contentStart === 0);
  assert.deepEqual(calls.at(-1), ["report", preRoll.id]);
  assert.equal(session.bridge.activeBreakId, preRoll.id);
  session.destroy();
  assert.ok(log.includes("manager.destroy"));
  assert.ok(log.includes("loader.destroy"));
});
