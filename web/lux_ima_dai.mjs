export const IMA_DAI_SDK_URL = "https://imasdk.googleapis.com/js/sdkloader/ima3_dai.js";

const DEFAULT_TIMEOUT_MS = 5000;
const SKIPPED_BREAK_POLICIES = new Set(["last", "all", "none"]);

export class LuxImaDaiError extends Error {
  constructor(stage, message) {
    super(message);
    this.name = "LuxImaDaiError";
    this.stage = stage;
  }
}

const loads = new WeakMap();

function daiNamespace(scope) {
  return scope?.google?.ima?.dai?.api;
}

export function loadImaDaiSdk({
  document: doc = globalThis.document,
  scope = globalThis,
  url = IMA_DAI_SDK_URL,
  timeoutMs = DEFAULT_TIMEOUT_MS,
} = {}) {
  const present = daiNamespace(scope);
  if (present) {
    return Promise.resolve(present);
  }
  if (!doc) {
    return Promise.reject(new LuxImaDaiError("load", "No document to load the IMA DAI SDK into"));
  }
  const cached = loads.get(doc);
  if (cached) {
    return cached;
  }
  const load = new Promise((resolve, reject) => {
    const script = doc.createElement("script");
    let timer;
    const finish = (error) => {
      scope.clearTimeout(timer);
      script.onload = null;
      script.onerror = null;
      if (error) {
        script.remove();
        loads.delete(doc);
        reject(error);
        return;
      }
      const api = daiNamespace(scope);
      if (api) {
        resolve(api);
      } else {
        loads.delete(doc);
        reject(new LuxImaDaiError("load", "The IMA DAI SDK loaded without google.ima.dai.api"));
      }
    };
    timer = scope.setTimeout(
      () => finish(new LuxImaDaiError("load", `The IMA DAI SDK did not load within ${timeoutMs} ms`)),
      timeoutMs,
    );
    script.onload = () => finish(null);
    script.onerror = () => finish(new LuxImaDaiError("load", "The IMA DAI SDK request failed or was blocked"));
    script.async = true;
    script.src = url;
    doc.head.append(script);
  });
  loads.set(doc, load);
  return load;
}

const REQUEST_KINDS = {
  live: { constructor: "LiveStreamRequest", required: ["assetKey"] },
  vod: { constructor: "VODStreamRequest", required: ["contentSourceId", "videoId"] },
  "pod-live": { constructor: "PodStreamRequest", required: ["networkCode", "customAssetKey"] },
  "pod-vod": { constructor: "PodVodStreamRequest", required: ["networkCode"] },
};

const REQUEST_FIELDS = [
  "assetKey", "contentSourceId", "videoId", "networkCode", "customAssetKey", "format", "apiKey",
  "authToken", "adTagParameters", "streamActivityMonitorId", "omidAccessModeRules",
];

export function createStreamRequest(api, description) {
  const kind = REQUEST_KINDS[description?.kind];
  if (!kind) {
    throw new LuxImaDaiError("request", `Unknown IMA DAI stream kind: ${description?.kind}`);
  }
  for (const field of kind.required) {
    if (description[field] === undefined || description[field] === "") {
      throw new LuxImaDaiError("request", `A ${description.kind} stream request needs ${field}`);
    }
  }
  const Request = api[kind.constructor];
  if (typeof Request !== "function") {
    throw new LuxImaDaiError("request", `The IMA DAI SDK has no ${kind.constructor}`);
  }
  const request = new Request();
  for (const field of REQUEST_FIELDS) {
    if (description[field] !== undefined) {
      request[field] = description[field];
    }
  }
  return request;
}

function normaliseCuePoint(cue) {
  return { start: Number(cue.start), end: Number(cue.end), played: cue.played === true };
}

export class LuxImaDaiStream extends EventTarget {
  #api;
  #manager;
  #events;
  #listener;
  #cuePoints = [];
  #adBreakActive = false;
  #pendingResume = null;
  #pendingRequest = null;
  #playSkippedBreaks;
  #seek;
  #videoElement;
  #metadataPlayer = null;

  constructor({ api, videoElement, adUiElement = null, locale = "", playSkippedBreaks = "last", seek }) {
    super();
    if (!api || typeof api.StreamManager !== "function") {
      throw new LuxImaDaiError("create", "The IMA DAI SDK is not loaded");
    }
    if (!SKIPPED_BREAK_POLICIES.has(playSkippedBreaks)) {
      throw new LuxImaDaiError("create", `Unknown skipped-break policy: ${playSkippedBreaks}`);
    }
    this.#api = api;
    this.#playSkippedBreaks = playSkippedBreaks;
    this.#videoElement = videoElement;
    this.#seek = typeof seek === "function" ? seek : (time) => { videoElement.currentTime = time; };
    let uiSettings;
    if (locale && typeof api.UiSettings === "function") {
      uiSettings = new api.UiSettings();
      uiSettings.setLocale?.(locale);
    }
    this.#manager = uiSettings
      ? new api.StreamManager(videoElement, adUiElement, uiSettings)
      : new api.StreamManager(videoElement, adUiElement);
    const types = api.StreamEvent.Type;
    this.#events = [
      types.LOADED, types.ERROR, types.CUEPOINTS_CHANGED, types.AD_BREAK_STARTED, types.AD_BREAK_ENDED,
    ];
    this.#listener = (event) => this.#onEvent(event);
    this.#manager.addEventListener(this.#events, this.#listener, false);
  }

  get streamManager() {
    return this.#manager;
  }

  get cuePoints() {
    return this.#cuePoints.map((cue) => ({ ...cue }));
  }

  get adBreakActive() {
    return this.#adBreakActive;
  }

  get cueMarkers() {
    return this.#cuePoints.map((cue) => this.contentTimeForStreamTime(cue.start));
  }

  requestStream(description) {
    if (!this.#manager) {
      return Promise.reject(new LuxImaDaiError("request", "The stream has been destroyed"));
    }
    const request = createStreamRequest(this.#api, description);
    this.#pendingRequest?.reject(new LuxImaDaiError("request", "A newer stream request replaced this one"));
    return new Promise((resolve, reject) => {
      this.#pendingRequest = { resolve, reject };
      this.#manager.requestStream(request);
    });
  }

  processMetadata(type, data, timestamp) {
    this.#manager?.processMetadata(type, data, timestamp);
  }

  processTimedMetadata(metadata) {
    if (metadata.kind !== undefined) {
      if (metadata.kind === "id3") {
        const time = Number.isFinite(metadata.startTime) ? metadata.startTime : this.#videoElement?.currentTime ?? 0;
        this.processMetadata("ID3", metadata.payload, time);
      }
      return;
    }
    if (metadata.scheme === "id3") {
      this.processMetadata("ID3", metadata.data, metadata.pts);
    }
  }

  attachTimedMetadata(player) {
    if (!this.#manager) {
      throw new LuxImaDaiError("create", "The stream has been destroyed");
    }
    if (typeof player?.setTimedMetadataListener !== "function") {
      throw new TypeError("player must support setTimedMetadataListener");
    }
    this.detachTimedMetadata();
    player.setTimedMetadataListener((metadata) => this.processTimedMetadata(metadata));
    this.#metadataPlayer = player;
  }

  detachTimedMetadata() {
    const player = this.#metadataPlayer;
    this.#metadataPlayer = null;
    if (player !== null && player.disposed !== true) {
      player.setTimedMetadataListener(null);
    }
  }

  contentTimeForStreamTime(streamTime) {
    return this.#manager ? this.#manager.contentTimeForStreamTime(streamTime) : streamTime;
  }

  streamTimeForContentTime(contentTime) {
    return this.#manager ? this.#manager.streamTimeForContentTime(contentTime) : contentTime;
  }

  previousCuePointForStreamTime(streamTime) {
    const cue = this.#manager?.previousCuePointForStreamTime(streamTime);
    return cue ? normaliseCuePoint(cue) : null;
  }

  planSeek(fromStreamTime, toStreamTime) {
    if (this.#adBreakActive || toStreamTime <= fromStreamTime || this.#playSkippedBreaks === "none") {
      return { seekTo: toStreamTime, breaks: [] };
    }
    let crossed;
    if (this.#playSkippedBreaks === "all") {
      crossed = this.#cuePoints.filter((cue) => !cue.played && cue.start > fromStreamTime && cue.start <= toStreamTime);
    } else {
      const previous = this.previousCuePointForStreamTime(toStreamTime);
      crossed = previous && !previous.played && previous.start > fromStreamTime ? [previous] : [];
    }
    if (crossed.length === 0) {
      return { seekTo: toStreamTime, breaks: [] };
    }
    return { seekTo: crossed[0].start, breaks: crossed, resumeAt: Math.max(toStreamTime, crossed.at(-1).end) };
  }

  seek(fromStreamTime, toStreamTime) {
    const plan = this.planSeek(fromStreamTime, toStreamTime);
    this.#pendingResume = plan.resumeAt === undefined
      ? null
      : { remaining: plan.breaks.slice(1).map((cue) => cue.start), resumeAt: plan.resumeAt };
    this.#seek(plan.seekTo);
    return plan;
  }

  destroy() {
    if (!this.#manager) {
      return;
    }
    this.detachTimedMetadata();
    this.#manager.removeEventListener?.(this.#events, this.#listener, false);
    this.#manager.reset?.();
    this.#pendingRequest?.reject(new LuxImaDaiError("request", "The stream has been destroyed"));
    this.#pendingRequest = null;
    this.#pendingResume = null;
    this.#manager = null;
  }

  #onEvent(event) {
    const types = this.#api.StreamEvent.Type;
    const data = event.getStreamData?.() ?? {};
    switch (event.type) {
      case types.LOADED:
        this.#pendingRequest?.resolve({ url: data.url, streamId: data.streamId ?? "" });
        this.#pendingRequest = null;
        break;
      case types.ERROR: {
        const error = new LuxImaDaiError("stream", data.errorMessage || "The IMA DAI stream request failed");
        if (this.#pendingRequest) {
          this.#pendingRequest.reject(error);
          this.#pendingRequest = null;
        }
        this.dispatchEvent(Object.assign(new Event("error"), { error }));
        break;
      }
      case types.CUEPOINTS_CHANGED:
        this.#cuePoints = (data.cuepoints ?? []).map(normaliseCuePoint).sort((a, b) => a.start - b.start);
        this.dispatchEvent(new Event("cuepointschange"));
        break;
      case types.AD_BREAK_STARTED:
        this.#adBreakActive = true;
        this.dispatchEvent(new Event("adbreakstart"));
        break;
      case types.AD_BREAK_ENDED:
        this.#adBreakActive = false;
        this.dispatchEvent(new Event("adbreakend"));
        this.#continuePendingSeek();
        break;
      default:
        break;
    }
  }

  #continuePendingSeek() {
    const pending = this.#pendingResume;
    if (!pending) {
      return;
    }
    const next = pending.remaining.shift();
    if (next !== undefined) {
      this.#seek(next);
      return;
    }
    this.#pendingResume = null;
    this.#seek(pending.resumeAt);
  }
}
