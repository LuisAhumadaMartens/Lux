const DEFAULT_TIMEOUT_MS = 5000;
const MIN_TIMEOUT_MS = 1000;
const MAX_TIMEOUT_MS = 30000;
const DEFAULT_REDIRECTS = 4;
const MIN_REDIRECTS = 1;
const MAX_REDIRECTS = 10;
const GESTURE_EVENTS = ["pointerdown", "pointerup", "touchend", "click", "keydown"];
const COMMIT_FALLBACK_EVENTS = ["loadedmetadata", "canplay", "playing"];
const FORWARDED_EVENTS = [
  "adsloaded", "adbreakstart", "adbreakend", "adstart", "adprogress", "adquartile", "adclick",
  "adskippablestatechange", "adskip", "adcomplete", "alladscompleted", "adpause", "adresume",
  "admute", "adunmute", "adbuffering",
];

const OMID_MODES = ["limited", "creative", "full"];
const VPAID_MODES = ["disabled", "enabled", "insecure"];
const DEFAULT_VPAID_MODE = "enabled";
const PROBE_TRIGGERS = ["adbreakstart", "adstart"];

export const IMA_SKIP_CODES = Object.freeze({
  webcodecs: "ima_unavailable_on_webcodecs",
  firstTap: "ima_first_tap_unavailable",
  sdk: "ima_sdk_unavailable",
});

function clampInteger(value, { min, max, fallback }) {
  const number = Number(value);
  if (!Number.isFinite(number)) {
    return fallback;
  }
  return Math.min(max, Math.max(min, Math.round(number)));
}

function isFramed(scope) {
  try {
    return scope.self !== scope.top;
  } catch {
    return true;
  }
}

function resolveOmidAccess(requestedValue, scope) {
  const requested = OMID_MODES.includes(requestedValue) ? requestedValue : "limited";
  if (requested === "creative" && !isFramed(scope)) {
    return { requested, applied: "limited", reason: "not_in_iframe" };
  }
  return { requested, applied: requested, reason: "" };
}

function readProviderSettings(player, scope) {
  const vpaid = readSetting(player, "ads.ima.vpaid_mode", DEFAULT_VPAID_MODE);
  const redirects = clampInteger(readSetting(player, "ads.ima.max_redirects", DEFAULT_REDIRECTS),
    { min: MIN_REDIRECTS, max: MAX_REDIRECTS, fallback: DEFAULT_REDIRECTS });
  return {
    locale: String(readSetting(player, "ads.ima.locale", "")) || String(scope.navigator?.language ?? ""),
    ppid: String(readSetting(player, "ads.ima.ppid", "")),
    vpaidMode: VPAID_MODES.includes(vpaid) && vpaid !== DEFAULT_VPAID_MODE ? vpaid : undefined,
    maxRedirects: redirects === DEFAULT_REDIRECTS ? undefined : redirects,
    customPlayback: readSetting(player, "ads.ima.custom_playback.enabled", false) === true,
  };
}

function readSetting(player, key, fallback) {
  try {
    const value = player.getSetting?.(key);
    return value === undefined || value === null ? fallback : value;
  } catch {
    return fallback;
  }
}

export function createImaAdsSession(deps, options) {
  const element = options.element ?? null;
  const player = options.player ?? element?.player ?? null;
  const videoElement = options.videoElement ?? element?.videoElement ?? null;
  const adContainer = options.adContainer ?? element?.adContainer ?? null;
  const scope = options.scope ?? globalThis;
  const gestureTarget = options.gestureTarget ?? element ?? videoElement;
  if (!player || typeof player.addEventListener !== "function") {
    throw new TypeError("attachImaAds needs a player");
  }
  if (!adContainer) {
    throw new TypeError("attachImaAds needs an ad container");
  }
  if (!options.adTagUrl && !options.adsResponse) {
    throw new TypeError("attachImaAds needs an adTagUrl or an adsResponse");
  }

  const target = new EventTarget();
  let state = "waiting";
  let generation = 0;
  let ads = null;
  let bridge = null;
  let initialized = false;
  let started = false;
  let managerLoaded = false;
  let errorReported = false;
  const releasers = [];
  let observer = null;
  let fullscreen = false;
  const probeOptions = options.layoutProbe === true ? {} : (options.layoutProbe || null);

  const emit = (type, detail) => {
    target.dispatchEvent(new CustomEvent(type, { detail: { type, ...detail } }));
  };

  const setState = (next) => {
    if (state === next) {
      return;
    }
    state = next;
    emit("statechange", { state });
  };

  const setBreakActive = (active) => {
    adContainer.toggleAttribute?.("data-active", active);
  };

  const probe = (trigger) => {
    if (probeOptions === null || typeof deps.probeAdLayering !== "function") {
      return;
    }
    const result = deps.probeAdLayering({ container: adContainer, steps: probeOptions.steps });
    if (!result.clear) {
      emit("adlayoutviolation", { trigger, ...result });
    }
  };

  const fit = (trigger) => {
    if (ads?.fit({ fullscreen }) === true) {
      probe(trigger);
    }
  };

  const teardownProvider = () => {
    observer?.disconnect();
    observer = null;
    bridge?.destroy();
    bridge = null;
    ads?.destroy();
    ads = null;
    initialized = false;
    started = false;
    managerLoaded = false;
    setBreakActive(false);
    if (element) {
      element.cueMarkers = [];
    }
  };

  const reportError = (providerCode, message) => {
    if (errorReported) {
      return;
    }
    errorReported = true;
    emit("aderror", { providerCode, message });
  };

  const skip = (providerCode, message) => {
    if (state === "destroyed" || state === "skipped") {
      return;
    }
    generation += 1;
    teardownProvider();
    setState("skipped");
    reportError(providerCode, message);
  };

  const tryInitialize = () => {
    if (!ads || initialized) {
      return;
    }
    try {
      ads.initialize();
      initialized = true;
    } catch {
      initialized = false;
    }
  };

  const tryStart = () => {
    if (!ads || started || !managerLoaded) {
      return;
    }
    tryInitialize();
    if (!initialized) {
      return;
    }
    started = true;
    if (ads.start() === true) {
      setState("playing");
    }
  };

  const userActivated = () => scope.navigator?.userActivation?.isActive === true;

  const onGesture = () => {
    if (ads && (state === "requesting" || state === "ready")) {
      tryInitialize();
    }
  };

  const onPlay = () => {
    if (state === "waiting" || state === "loading") {
      if (player.autoplay !== true) {
        skip(IMA_SKIP_CODES.firstTap, "The first Play started before the IMA display container was ready, so the pre-roll was skipped");
      }
      return;
    }
    if (state === "requesting") {
      if (player.autoplay !== true) {
        skip(IMA_SKIP_CODES.firstTap, "Play started before the ads manager loaded, so the pre-roll was skipped");
      }
      return;
    }
    if (state === "ready") {
      tryStart();
    }
  };

  const onProviderEvent = (event) => {
    emit(event.type, event.detail);
  };

  const run = async (token) => {
    setState("loading");
    const providerSettings = readProviderSettings(player, scope);
    const debug = readSetting(player, "ads.ima.debug.enabled", false) === true;
    const timeoutMs = clampInteger(readSetting(player, "ads.ima.sdk_load_timeout_ms", DEFAULT_TIMEOUT_MS),
      { min: MIN_TIMEOUT_MS, max: MAX_TIMEOUT_MS, fallback: DEFAULT_TIMEOUT_MS });
    let api;
    try {
      api = await deps.loadImaSdk({ document: options.document, scope: options.scope, debug, timeoutMs });
    } catch (error) {
      if (token === generation) {
        skip(error?.providerCode || IMA_SKIP_CODES.sdk, error?.message || "The IMA SDK did not load");
      }
      return;
    }
    if (token !== generation) {
      return;
    }
    try {
      ads = new deps.LuxImaAds({
        api,
        videoElement,
        adContainer,
        contentPlayback: player,
        ...providerSettings,
        playerVersion: options.playerVersion ?? "",
        renderingSettings: options.renderingSettings ?? {},
      });
    } catch (error) {
      skip(error?.providerCode || IMA_SKIP_CODES.sdk, error?.message || "The IMA provider could not be created");
      return;
    }
    const provider = ads;
    for (const type of FORWARDED_EVENTS) {
      provider.addEventListener(type, onProviderEvent);
    }
    for (const type of PROBE_TRIGGERS) {
      provider.addEventListener(type, () => probe(type));
    }
    const ResizeObserverClass = options.ResizeObserver ?? scope.ResizeObserver;
    if (typeof ResizeObserverClass === "function") {
      observer = new ResizeObserverClass(() => fit("resize"));
      observer.observe(adContainer);
    }
    provider.addEventListener("adbreakstart", () => setBreakActive(true));
    provider.addEventListener("adbreakend", () => setBreakActive(false));
    provider.addEventListener("aderror", (event) => {
      setBreakActive(false);
      errorReported = true;
      emit("aderror", { providerCode: event.detail.providerCode, message: event.detail.message });
    });
    provider.addEventListener("adsloaded", () => {
      if (element) {
        element.cueMarkers = provider.cueMarkers;
      }
    });
    bridge = deps.bridgeImaAds({ ads: provider, player });
    setState("requesting");
    if (player.autoplay === true || userActivated()) {
      tryInitialize();
    }
    const omid = resolveOmidAccess(readSetting(player, "ads.ima.omid_access_mode", "limited"), scope);
    emit("omidaccess", omid);
    try {
      await provider.requestAds({
        omidAccessMode: omid.applied,
        adTagUrl: options.adTagUrl,
        adsResponse: options.adsResponse,
        adWillAutoPlay: player.autoplay === true,
        adWillPlayMuted: player.muted === true,
        vastLoadTimeoutMs: options.vastLoadTimeoutMs,
      });
    } catch (error) {
      if (token === generation) {
        skip(error?.providerCode || IMA_SKIP_CODES.sdk, error?.message || "The IMA ad request failed");
      }
      return;
    }
    if (token !== generation) {
      return;
    }
    managerLoaded = true;
    setState("ready");
    if (player.autoplay === true && player.paused !== true) {
      tryStart();
    }
  };

  const evaluate = (path) => {
    if (state !== "waiting") {
      return;
    }
    if (path === "mse") {
      run(generation);
    } else if (path !== null) {
      skip(IMA_SKIP_CODES.webcodecs, "The content plays through WebCodecs, which cannot host IMA, so ads were skipped");
    }
  };

  const onCommitted = (event) => evaluate(event.detail.path);

  const onUncommitted = () => {
    if (state === "waiting" && player.committedOutput === null) {
      skip(IMA_SKIP_CODES.webcodecs, "The content did not commit to MSE, so ads were skipped");
    }
  };

  const onEmptied = () => {
    if (state === "destroyed") {
      return;
    }
    generation += 1;
    teardownProvider();
    errorReported = false;
    state = "waiting";
    emit("statechange", { state });
  };

  const listen = (source, type, handler, flags) => {
    source.addEventListener(type, handler, flags);
    releasers.push(() => source.removeEventListener(type, handler, flags));
  };

  if (typeof element?.addEventListener === "function") {
    listen(element, "presentationresize", (event) => {
      fullscreen = event.detail?.presentation === "fullscreen";
      fit("presentation");
    });
  }
  listen(player, "outputcommitted", onCommitted);
  listen(player, "play", onPlay);
  listen(player, "emptied", onEmptied);
  for (const type of COMMIT_FALLBACK_EVENTS) {
    listen(player, type, onUncommitted);
  }
  if (gestureTarget) {
    for (const type of GESTURE_EVENTS) {
      listen(gestureTarget, type, onGesture, { capture: true, passive: true });
    }
  }
  evaluate(player.committedOutput ?? null);

  return Object.defineProperties(target, {
    state: { get: () => state },
    ads: { get: () => ads },
    bridge: { get: () => bridge },
    destroy: {
      value() {
        if (state === "destroyed") {
          return;
        }
        generation += 1;
        for (const release of releasers.splice(0)) {
          release();
        }
        teardownProvider();
        setState("destroyed");
      },
    },
  });
}
