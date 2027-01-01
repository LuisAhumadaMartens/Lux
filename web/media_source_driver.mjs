import { SourceBufferQueue } from "./source_buffer_queue.mjs";

export const OperationOutcome = Object.freeze({
  done: 0,
  quotaExceeded: 1,
  failed: 2,
  aborted: 3,
});

export const ElementErrorKind = Object.freeze({
  decode: 0,
  notSupported: 1,
  playbackNotAllowed: 2,
  sourceClosed: 3,
});

const readyStates = [
  "HAVE_NOTHING",
  "HAVE_METADATA",
  "HAVE_CURRENT_DATA",
  "HAVE_FUTURE_DATA",
  "HAVE_ENOUGH_DATA",
];

const elementEvents = [
  "loadedmetadata",
  "resize",
  "loadeddata",
  "canplay",
  "play",
  "playing",
  "pause",
  "waiting",
  "seeking",
  "seeked",
  "ratechange",
  "timeupdate",
  "progress",
  "ended",
  "error",
];

const maximumDisplayExtent = 0x7fffffff;
const minimumRate = 0.0625;
const maximumRate = 16;
const infinitePosition = Number.POSITIVE_INFINITY;
const bufferedMarginSeconds = 0.5;
const maximumSeekRetries = 4;
const presentedAheadSeconds = 0.05;
const repaintStepSeconds = 0.1;
const repaintConfirmationTicks = 2;
const repaintPatienceTicks = 10;
const positionToleranceSeconds = 0.01;
const mediaSourcePreferences = new Set(["auto", "always", "never"]);

export function selectMediaSourceClass(api, preference) {
  if (!mediaSourcePreferences.has(preference)) {
    throw new TypeError("Unknown Media Source preference");
  }
  const standard = typeof api.MediaSource === "function"
    ? { constructor: api.MediaSource, managed: false }
    : null;
  const managed = typeof api.ManagedMediaSource === "function"
    ? { constructor: api.ManagedMediaSource, managed: true }
    : null;
  const order = preference === "always" ? [managed, standard] : [standard, managed];
  return order.find((candidate) => candidate !== null) ?? null;
}

function spellingsOf(mimeType) {
  const sampleEntry = mimeType.replace('audio/mp4; codecs="opus"', 'audio/mp4; codecs="Opus"');
  return sampleEntry === mimeType ? [mimeType] : [mimeType, sampleEntry];
}

function acceptedSpelling(constructor, mimeType) {
  return spellingsOf(mimeType).find((spelling) => {
    try {
      return constructor.isTypeSupported(spelling) === true;
    } catch {
      return false;
    }
  });
}

export function mediaSourceSupports(api, preference, mimeType) {
  const selected = selectMediaSourceClass(api, preference);
  return selected !== null && acceptedSpelling(selected.constructor, mimeType) !== undefined;
}

export function sourceBufferSupportsChangeType(api, preference) {
  const managed = selectMediaSourceClass(api, preference)?.managed;
  const buffer = managed ? api.ManagedSourceBuffer ?? api.SourceBuffer : api.SourceBuffer;
  return typeof buffer?.prototype?.changeType === "function";
}

const av1Probe = Object.freeze({
  type: "media-source",
  video: Object.freeze({
    contentType: 'video/mp4; codecs="av01.0.04M.08"',
    width: 640,
    height: 360,
    bitrate: 1000000,
    framerate: 30,
  }),
});

const av1Checks = new WeakMap();
const claimCheckLimitMs = 1000;

export function checkMediaSourceClaims(api = globalThis) {
  const capabilities = api.navigator?.mediaCapabilities;
  if (typeof capabilities?.decodingInfo !== "function"
      || !mediaSourceSupports(api, "auto", av1Probe.video.contentType)) {
    return Promise.resolve();
  }
  let check = av1Checks.get(api);
  if (check === undefined) {
    check = { refuted: false };
    const answered = new Promise((resolve) => resolve(capabilities.decodingInfo(av1Probe))).then(
      (answer) => {
        check.refuted = answer?.supported === false;
      },
      () => {},
    );
    check.settled = new Promise((resolve) => {
      const timer = setTimeout(resolve, claimCheckLimitMs);
      answered.then(() => {
        clearTimeout(timer);
        resolve();
      });
    });
    av1Checks.set(api, check);
  }
  return check.settled;
}

export function mediaSourceClaimRefuted(api, mimeType) {
  return mimeType.includes("av01.") && av1Checks.get(api)?.refuted === true;
}

const quarterTurnClips = [
  ['video/mp4; codecs="avc1.42C00A"',
    "AAAAHGZ0eXBpc281AAACAGlzbzVpc282bXA0MQAAAsJtb292AAAAbG12aGQAAAAAAAAAAAAAAAAAAAPoAAAAAAABAAABAAAA"
    + "AAAAAAAAAAAAAQAAAAAAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAC"
    + "AAAB6XRyYWsAAABcdGtoZAAAAAMAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAAAAAD//wAA"
    + "AAAAAAAAAAAAEAAAAAAAAEAAAAAAIAAAABAAAAAAAYVtZGlhAAAAIG1kaGQAAAAAAAAAAAAAAAAAAEAAAAAAAFXEAAAAAAAt"
    + "aGRscgAAAAAAAAAAdmlkZQAAAAAAAAAAAAAAAFZpZGVvSGFuZGxlcgAAAAEwbWluZgAAABR2bWhkAAAAAQAAAAAAAAAAAAAA"
    + "JGRpbmYAAAAcZHJlZgAAAAAAAAABAAAADHVybCAAAAABAAAA8HN0YmwAAACkc3RzZAAAAAAAAAABAAAAlGF2YzEAAAAAAAAA"
    + "AQAAAAAAAAAAAAAAAAAAAAAAIAAQAEgAAABIAAAAAAAAAAEMTGF2YyBsaWJ4MjY0AAAAAAAAAAAAAAAAAAAAAAAAAAAY//8A"
    + "AAAuYXZjQwFCwAr/4QAWZ0LACtkLsBEAAAMAAQAAAwACDxImSAEABWjLg8sgAAAAEHBhc3AAAAABAAAAAQAAABBzdHRzAAAA"
    + "AAAAAAAAAAAQc3RzYwAAAAAAAAAAAAAAFHN0c3oAAAAAAAAAAAAAAAAAAAAQc3RjbwAAAAAAAAAAAAAAKG12ZXgAAAAgdHJl"
    + "eAAAAAAAAAABAAAAAQAAAAAAAAAAAAAAAAAAAD11ZHRhAAAANW1ldGEAAAAAAAAAIWhkbHIAAAAAAAAAAG1kaXJhcHBsAAAA"
    + "AAAAAAAAAAAACGlsc3QAAABobW9vZgAAABBtZmhkAAAAAAAAAAEAAABQdHJhZgAAABx0ZmhkAAIAOAAAAAEAAEAAAAAAEwEB"
    + "AAAAAAAUdGZkdAEAAAAAAAAAAAAAAAAAABh0cnVuAAAABQAAAAEAAABwAgAAAAAAABttZGF0AAAAD2WIhAV///8PRQABQt8n"
    + "gA=="],
  ['video/mp4; codecs="vp09.00.10.08"',
    "AAAAHGZ0eXBpc281AAACAGlzbzVpc282bXA0MQAAArJtb292AAAAbG12aGQAAAAAAAAAAAAAAAAAAAPoAAAAAAABAAABAAAA"
    + "AAAAAAAAAAAAAQAAAAAAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAC"
    + "AAAB2XRyYWsAAABcdGtoZAAAAAMAAAAAAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAAAAAD//wAA"
    + "AAAAAAAAAAAAEAAAAAAAAEAAAAAAIAAAABAAAAAAAXVtZGlhAAAAIG1kaGQAAAAAAAAAAAAAAAAAAEAAAAAAAFXEAAAAAAAt"
    + "aGRscgAAAAAAAAAAdmlkZQAAAAAAAAAAAAAAAFZpZGVvSGFuZGxlcgAAAAEgbWluZgAAABR2bWhkAAAAAQAAAAAAAAAAAAAA"
    + "JGRpbmYAAAAcZHJlZgAAAAAAAAABAAAADHVybCAAAAABAAAA4HN0YmwAAACUc3RzZAAAAAAAAAABAAAAhHZwMDkAAAAAAAAA"
    + "AQAAAAAAAAAAAAAAAAAAAAAAIAAQAEgAAABIAAAAAAAAAAEPTGF2YyBsaWJ2cHgtdnA5AAAAAAAAAAAAAAAAAAAAAAAY//8A"
    + "AAAUdnBjQwEAAAAACoICAgIAAAAAAApmaWVsAQAAAAAQcGFzcAAAAAEAAAABAAAAEHN0dHMAAAAAAAAAAAAAABBzdHNjAAAA"
    + "AAAAAAAAAAAUc3RzegAAAAAAAAAAAAAAAAAAABBzdGNvAAAAAAAAAAAAAAAobXZleAAAACB0cmV4AAAAAAAAAAEAAAABAAAA"
    + "AAAAAAAAAAAAAAAAPXVkdGEAAAA1bWV0YQAAAAAAAAAhaGRscgAAAAAAAAAAbWRpcmFwcGwAAAAAAAAAAAAAAAAIaWxzdAAA"
    + "AGhtb29mAAAAEG1maGQAAAAAAAAAAQAAAFB0cmFmAAAAHHRmaGQAAgA4AAAAAQAAQAAAAAAdAQEAAAAAABR0ZmR0AQAAAAAA"
    + "AAAAAAAAAAAAGHRydW4AAAAFAAAAAQAAAHACAAAAAAAAJW1kYXSCSYNCAAHwAPYAOCQcGEoAADBgAAAiP//9SIyZAA=="],
];

const rotationCapabilities = new WeakMap();

function rotationCapability(document, Source) {
  const initial = { honoursMatrix: null, probe: null };
  if (!document) return initial;
  let bySource = rotationCapabilities.get(document);
  if (!bySource) {
    bySource = new WeakMap();
    rotationCapabilities.set(document, bySource);
  }
  if (!bySource.has(Source)) bySource.set(Source, initial);
  return bySource.get(Source);
}

async function probeRotation(document, api, Source) {
  const clip = quarterTurnClips.find(([mime]) => Source.isTypeSupported(mime));
  if (!clip || !document?.createElement) return null;
  const source = new Source();
  const video = document.createElement("video");
  const url = api.URL.createObjectURL(source);
  let timer;
  try {
    video.muted = true;
    video.playsInline = true;
    video.preload = "auto";
    video.disableRemotePlayback = true;
    return await new Promise((resolve) => {
      timer = api.setTimeout(() => resolve(null), 5000);
      const measure = () => {
        if (video.videoWidth === 16 && video.videoHeight === 32) resolve(true);
        if (video.videoWidth === 32 && video.videoHeight === 16) resolve(false);
      };
      video.onloadedmetadata = measure;
      video.onresize = measure;
      video.onerror = () => resolve(null);
      source.onsourceopen = () => {
        try {
          const buffer = source.addSourceBuffer(clip[0]);
          buffer.onupdateend = () => {
            if (source.readyState === "open") source.endOfStream();
          };
          buffer.onerror = () => resolve(null);
          buffer.appendBuffer(Uint8Array.from(atob(clip[1]), (byte) => byte.charCodeAt(0)));
        } catch {
          resolve(null);
        }
      };
      video.src = url;
      video.load();
    });
  } finally {
    api.clearTimeout(timer);
    video.onloadedmetadata = null;
    video.onresize = null;
    video.onerror = null;
    source.onsourceopen = null;
    video.removeAttribute("src");
    video.load();
    api.URL.revokeObjectURL(url);
  }
}

function sameRotation(left, right) {
  return left.rotation === right.rotation && left.width === right.width && left.height === right.height;
}

function replaceRotationRange(ranges, geometry) {
  const { start, end } = geometry;
  if (!(end > start)) return ranges;
  const replacement = geometry.rotation === undefined ? null : { ...geometry };
  const next = [];
  for (const range of ranges) {
    if (range.end < start || range.start > end) {
      next.push(range);
    } else if (replacement && sameRotation(range, replacement)) {
      replacement.start = Math.min(replacement.start, range.start);
      replacement.end = Math.max(replacement.end, range.end);
    } else {
      if (range.start < start) next.push({ ...range, end: start });
      if (range.end > end) next.push({ ...range, start: end });
    }
  }
  if (replacement) next.push(replacement);
  return next.sort((left, right) => left.start - right.start);
}

function nearestRotationRange(ranges, time) {
  let nearest = null;
  let distance = Infinity;
  for (const range of ranges) {
    const away = Math.max(range.start - time, time - range.end, 0);
    if (away <= distance) {
      nearest = range;
      distance = away;
    }
  }
  return nearest;
}

function rangesOf(buffer) {
  const ranges = [];
  let timeRanges;
  try {
    timeRanges = buffer.buffered;
  } catch {
    return ranges;
  }
  for (let index = 0; index < timeRanges.length; index++) {
    ranges.push([timeRanges.start(index), timeRanges.end(index)]);
  }
  return ranges;
}

function deviceExtent(value, ratio) {
  const scaled = Math.round(value * ratio);
  return Number.isFinite(scaled) ? Math.min(maximumDisplayExtent, Math.max(0, scaled)) : 0;
}

function clampRate(rate) {
  return Math.min(maximumRate, Math.max(minimumRate, rate));
}

function bufferedEnd(buffer) {
  return rangesOf(buffer).at(-1)?.[1] ?? 0;
}

export class MediaSourceController {
  #api;
  #element;
  #rotations = [];
  #rotation = 0;
  #rotationCapability;
  #initialGeometry = null;
  #uniformGeometry = true;
  #hasMetadata = false;
  #probingRotation = false;
  #sink;
  #options;
  #now;
  #mediaSource = null;
  #managed = false;
  #objectUrl = null;
  #alternateSources = [];
  #tracks = new Map();
  #desiredTypes = new Map();
  #epoch = 0;
  #reset = null;
  #pendingSeek = null;
  #assignedSeekTime = null;
  #seekRetries = 0;
  #seekAnnounced = null;
  #watchedPicture = null;
  #frameRequest = null;
  #repaint = null;
  #timestampOffset = 0;
  #timer = null;
  #closed = false;
  #opened = false;
  #buffersReady = false;
  #pending = [];
  #listeners = [];
  #rate = 0;
  #silenced = false;
  #endRequested = false;
  #timeline = null;
  #liveRangeSet = false;
  #resizeObserver = null;
  #displayElement;
  #contentBox = null;
  #pipWindow = null;
  #ratioQuery = null;
  #ratioListener = null;
  #display = { width: 0, height: 0 };

  constructor({ element, sink, api = globalThis, options = {}, now }) {
    if (!element || typeof element.addEventListener !== "function") {
      throw new TypeError("A media element is required");
    }
    this.#element = element;
    this.#sink = sink;
    this.#api = api;
    this.#options = {
      mediaSource: "auto",
      airplayAlternateSource: true,
      alternateSourceUrl: "",
      snapshotIntervalMs: 100,
      ...options,
    };
    this.#now = now ?? (() => api.performance.now());
  }

  get managed() {
    return this.#managed;
  }

  configure(options) {
    this.#options = { ...this.#options, ...options };
  }

  isTypeSupported(mimeType) {
    return mediaSourceSupports(this.#api, this.#options.mediaSource, mimeType);
  }

  supportsChangeType() {
    return sourceBufferSupportsChangeType(this.#api, this.#options.mediaSource);
  }

  open({ epoch, buffers, timestampOffset }) {
    if (this.#opened || this.#closed) {
      throw new Error("The media source is already open");
    }
    this.#opened = true;
    this.#epoch = epoch;
    this.#timestampOffset = timestampOffset;
    const selected = selectMediaSourceClass(this.#api, this.#options.mediaSource);
    if (selected === null) {
      this.#fail(ElementErrorKind.notSupported, "No Media Source implementation");
      return;
    }
    this.#rotationCapability = rotationCapability(this.#element.ownerDocument, selected.constructor);
    this.#managed = selected.managed;
    const mediaSource = new selected.constructor();
    this.#mediaSource = mediaSource;
    this.#listen(mediaSource, "sourceopen", () => this.#onSourceOpen(buffers));
    this.#listen(mediaSource, "sourceclose", () => {
      if (!this.#closed && this.#tracks.size > 0 && !this.#elementFailedToDecode()) {
        this.#fail(ElementErrorKind.sourceClosed, "The media source closed");
      }
    });
    if (this.#managed) {
      this.#listen(mediaSource, "startstreaming", () => this.#sink.streaming(true));
      this.#listen(mediaSource, "endstreaming", () => this.#sink.streaming(false));
    }
    for (const name of elementEvents) {
      this.#listen(this.#element, name, (event) => this.#onElementEvent(event));
    }
    this.#observeDisplay();
    this.#attach(mediaSource);
  }

  append(operation, trackId, bytes, geometry) {
    this.#run(trackId, operation, (queue) => queue.append(bytes), geometry);
  }

  remove(operation, trackId, start, end) {
    this.#run(trackId, operation, (queue) => queue.remove(start, end), { start, end });
  }

  changeType(trackId, mimeType) {
    this.#desiredTypes.set(trackId, mimeType);
    this.#whenReady(trackId, (track) => {
      this.#queueTypeChange(track, mimeType);
    });
  }

  reset(epoch, position) {
    const reset = { epoch, position, types: new Map(this.#desiredTypes) };
    this.#abandonSeekAhead();
    this.#stopWatchingPicture();
    if (position == null) this.#abandonRepaint();
    this.#reset = reset;
    this.#rotations = [];
    this.#pendingSeek = null;
    this.#endRequested = false;
    this.#pending = [];
    if (position == null) {
      this.#epoch = epoch;
      this.#scheduleSnapshot();
    }
    if (this.#buffersReady) {
      this.#finishReset(reset);
    }
  }

  setTimeline(duration, start = null, end = null) {
    this.#timeline = { duration, start, end, applied: false, trimmed: false };
    this.#settle();
  }

  setCurrentTime(position) {
    this.#stopWatchingPicture();
    this.#repaint = null;
    if (this.#pendingSeek !== null) {
      this.#pendingSeek = position;
      this.#seekRetries = 0;
    }
    this.#element.currentTime = position;
    this.#scheduleSnapshot();
  }

  setPlaybackRate(rate) {
    this.#rate = rate;
    if (rate <= 0) {
      this.#element.pause();
      this.#scheduleSnapshot();
      return;
    }
    this.#stopWatchingPicture();
    if (this.#reset === null) this.#abandonRepaint();
    this.#element.playbackRate = clampRate(rate);
    const started = this.#element.play();
    if (started && typeof started.catch === "function") {
      started.catch((error) => {
        if (this.#closed || this.#rate <= 0) {
          return;
        }
        if (error?.name === "NotAllowedError") {
          this.#fail(ElementErrorKind.playbackNotAllowed, error.message ?? "Playback blocked");
        } else if (error?.name !== "AbortError") {
          this.#fail(ElementErrorKind.notSupported, error?.message ?? "Playback failed");
        }
      });
    }
  }

  setPreservesPitch(preservesPitch) {
    this.#element.preservesPitch = preservesPitch;
  }

  setVolume(volume) {
    const silent = volume <= 0;
    if (silent !== this.#silenced) {
      this.#silenced = silent;
      this.#element.muted = silent;
    }
    this.#element.volume = volume;
  }

  endOfStream() {
    this.#endRequested = true;
    this.#settle();
  }

  close() {
    if (this.#closed) {
      return;
    }
    this.#closed = true;
    this.#rotations = [];
    this.#publishRotation(0);
    this.#abandonSeekAhead();
    this.#stopWatchingPicture();
    this.#repaint = null;
    this.#stopTimer();
    this.#resizeObserver?.disconnect();
    this.#resizeObserver = null;
    this.#watchRatio(false);
    this.#pipWindow = null;
    for (const track of this.#tracks.values()) {
      track.queue.dispose();
    }
    this.#tracks.clear();
    this.#pending = [];
    for (const [target, name, listener] of this.#listeners) {
      target.removeEventListener(name, listener);
    }
    this.#listeners = [];
    for (const source of this.#alternateSources) {
      source.remove();
    }
    this.#alternateSources = [];
    if (this.#opened) {
      const element = this.#element;
      try {
        element.pause();
        element.removeAttribute("src");
        element.load();
      } finally {
        if (this.#objectUrl !== null) {
          this.#api.URL.revokeObjectURL(this.#objectUrl);
          this.#objectUrl = null;
        }
      }
    }
  }

  #document() {
    const owner = this.#element.ownerDocument;
    return typeof owner?.addEventListener === "function" ? owner : this.#api.document;
  }

  #observeDisplay() {
    const element = this.#element;
    const document = this.#document();
    const surface = element.parentElement;
    this.#displayElement = element.getRootNode?.().host && element.part?.contains("video") &&
        surface?.part?.contains("surface") ? surface : element;
    const initial = this.#elementBoxFromLayout();
    if (initial !== null) {
      this.#contentBox = initial;
    }
    if (typeof this.#api.ResizeObserver === "function") {
      this.#resizeObserver = new this.#api.ResizeObserver((entries) => this.#onResize(entries));
      try {
        this.#resizeObserver.observe(this.#displayElement, { box: "device-pixel-content-box" });
      } catch {
        this.#resizeObserver.observe(this.#displayElement);
      }
    }
    this.#watchRatio(true);
    if (typeof document?.addEventListener === "function") {
      this.#listen(document, "visibilitychange", () => this.#updateDisplay());
    }
    this.#listen(element, "enterpictureinpicture", (event) => this.#onPictureInPicture(event));
    this.#listen(element, "leavepictureinpicture", () => this.#onPictureInPicture(null));
    this.#display = this.#computeDisplay();
  }

  #elementBoxFromLayout() {
    const { clientWidth, clientHeight } = this.#displayElement;
    if (typeof clientWidth !== "number" || typeof clientHeight !== "number") {
      return null;
    }
    return { width: clientWidth, height: clientHeight, device: false };
  }

  #onResize(entries) {
    if (this.#closed) {
      return;
    }
    const entry = entries[entries.length - 1];
    if (!entry) {
      return;
    }
    const device = entry.devicePixelContentBoxSize?.[0];
    if (device) {
      const mode = this.#api.getComputedStyle?.(this.#displayElement)?.writingMode ?? "";
      const vertical = mode.startsWith("vertical-") || mode.startsWith("sideways-");
      this.#contentBox = {
        width: vertical ? device.blockSize : device.inlineSize,
        height: vertical ? device.inlineSize : device.blockSize,
        device: true,
      };
    } else if (entry.contentRect) {
      this.#contentBox = {
        width: entry.contentRect.width,
        height: entry.contentRect.height,
        device: false,
      };
    }
    this.#updateDisplay();
  }

  #watchRatio(enabled) {
    if (this.#ratioQuery !== null && this.#ratioListener !== null) {
      this.#ratioQuery.removeEventListener("change", this.#ratioListener);
    }
    this.#ratioQuery = null;
    this.#ratioListener = null;
    if (!enabled || this.#closed || typeof this.#api.matchMedia !== "function") {
      return;
    }
    const ratio = this.#api.devicePixelRatio ?? 1;
    const query = this.#api.matchMedia(`(resolution: ${ratio}dppx)`);
    if (typeof query?.addEventListener !== "function") {
      return;
    }
    const listener = () => {
      if (this.#closed) {
        return;
      }
      this.#watchRatio(true);
      this.#updateDisplay();
    };
    query.addEventListener("change", listener);
    this.#ratioQuery = query;
    this.#ratioListener = listener;
  }

  #onPictureInPicture(event) {
    if (this.#closed) {
      return;
    }
    if (this.#pipWindow !== null) {
      this.#pipWindow.removeEventListener("resize", this.#onPipResize);
      this.#listeners = this.#listeners.filter(([target]) => target !== this.#pipWindow);
      this.#pipWindow = null;
    }
    const pipWindow = event?.pictureInPictureWindow;
    if (pipWindow && typeof pipWindow.addEventListener === "function") {
      this.#pipWindow = pipWindow;
      this.#listen(pipWindow, "resize", this.#onPipResize);
    }
    this.#updateDisplay();
  }

  #onPipResize = () => this.#updateDisplay();

  #computeDisplay() {
    const display = this.#rawDisplay();
    return display.width === 0 || display.height === 0 ? { width: 0, height: 0 } : display;
  }

  #rawDisplay() {
    if (this.#document()?.visibilityState === "hidden") {
      return { width: 0, height: 0 };
    }
    const ratio = this.#api.devicePixelRatio ?? 1;
    if (this.#pipWindow !== null) {
      return {
        width: deviceExtent(this.#pipWindow.width, ratio),
        height: deviceExtent(this.#pipWindow.height, ratio),
      };
    }
    if (this.#contentBox === null) {
      return { width: 0, height: 0 };
    }
    const scale = this.#contentBox.device ? 1 : ratio;
    return {
      width: deviceExtent(this.#contentBox.width, scale),
      height: deviceExtent(this.#contentBox.height, scale),
    };
  }

  #updateDisplay() {
    const display = this.#computeDisplay();
    if (display.width === this.#display.width && display.height === this.#display.height) {
      return;
    }
    this.#display = display;
    if (this.#tracks.size > 0) {
      this.#emitSnapshot();
    }
  }

  #attach(mediaSource) {
    const element = this.#element;
    this.#objectUrl = this.#api.URL.createObjectURL(mediaSource);
    if (this.#managed) {
      const alternate = this.#options.alternateSourceUrl;
      if (this.#options.airplayAlternateSource && alternate && element.ownerDocument) {
        const source = element.ownerDocument.createElement("source");
        source.type = "application/x-mpegURL";
        source.src = alternate;
        const primary = element.ownerDocument.createElement("source");
        primary.type = "video/mp4";
        primary.src = this.#objectUrl;
        element.append(primary, source);
        this.#alternateSources = [primary, source];
      } else {
        element.disableRemotePlayback = true;
        element.src = this.#objectUrl;
      }
    } else {
      element.src = this.#objectUrl;
    }
  }

  #onSourceOpen(buffers) {
    if (this.#closed) {
      return;
    }
    if (this.#buffersReady) {
      this.#settle();
      return;
    }
    try {
      for (const { trackId, mimeType } of buffers) {
        const buffer = this.#mediaSource.addSourceBuffer(this.#spelled(mimeType));
        buffer.mode = "segments";
        buffer.timestampOffset = this.#timestampOffset;
        const track = { queue: this.#createQueue(buffer), mimeType, trim: null };
        this.#tracks.set(trackId, track);
        if (this.#managed) {
          this.#listen(buffer, "bufferedchange", () => {
            if (this.#reset === null && track.trim === null) {
              if (track.mimeType.startsWith("video/")) this.#pruneRotation(buffer);
              this.#sink.buffered(trackId, rangesOf(buffer));
            }
          });
        }
      }
    } catch (error) {
      this.#fail(ElementErrorKind.notSupported, `addSourceBuffer failed: ${error?.message}`);
      return;
    }
    this.#buffersReady = true;
    this.#settleTimeline();
    if (this.#managed) {
      this.#sink.streaming(this.#mediaSource.streaming !== false);
    }
    if (this.#reset === null) {
      this.#runPending();
      this.#settle();
    } else {
      this.#finishReset(this.#reset);
    }
    this.#startTimer();
    this.#emitSnapshot();
  }

  #spelled(mimeType) {
    return acceptedSpelling(this.#mediaSource.constructor, mimeType) ?? mimeType;
  }

  #createQueue(buffer) {
    return new SourceBufferQueue(buffer, {
      currentTime: () => this.#element.currentTime,
      backBufferSeconds: 0,
      evictOnQuota: false,
    });
  }

  #run(trackId, operation, start, geometry) {
    this.#whenReady(trackId, (track) => {
      this.#execute(trackId, track, operation, start, geometry);
    });
  }

  #queueTypeChange(track, mimeType) {
    const epoch = this.#epoch;
    track.queue.changeType(this.#spelled(mimeType)).then(
      () => {
        track.mimeType = mimeType;
        this.#settle();
      },
      (error) => {
        if (this.#acceptsOperation(epoch)) {
          this.#fail(ElementErrorKind.notSupported, `changeType failed: ${error?.message}`);
        }
      },
    );
  }

  #whenReady(trackId, action) {
    if (this.#closed) return;
    if (!this.#buffersReady || this.#reset !== null) {
      this.#pending.push(() => this.#whenReady(trackId, action));
    } else {
      const track = this.#tracks.get(trackId);
      if (track) action(track);
    }
  }

  #runPending() {
    const pending = this.#pending;
    this.#pending = [];
    for (const run of pending) {
      run();
    }
  }

  #execute(trackId, track, operation, start, geometry) {
    const epoch = this.#epoch;
    const queue = track.queue;
    start(queue).then(
      () => {
        if (geometry && this.#acceptsOperation(epoch) && track.mimeType.startsWith("video/")) {
          if (geometry.rotation !== undefined) {
            this.#initialGeometry ??= geometry;
            this.#uniformGeometry &&= sameRotation(this.#initialGeometry, geometry);
          }
          this.#rotations = replaceRotationRange(this.#rotations, geometry);
          this.#pruneRotation(queue.sourceBuffer);
        }
        this.#complete(epoch, queue, trackId, operation, OperationOutcome.done);
      },
      (error) => {
        const outcome = error?.name === "QuotaExceededError"
          ? OperationOutcome.quotaExceeded
          : OperationOutcome.failed;
        this.#complete(epoch, queue, trackId, operation, outcome);
      },
    );
  }

  #complete(epoch, queue, trackId, operation, outcome) {
    if (!this.#acceptsOperation(epoch)) {
      return;
    }
    if (outcome === OperationOutcome.failed && this.#elementFailedToDecode()) {
      return;
    }
    this.#sink.operation(operation, trackId, outcome, rangesOf(queue.sourceBuffer));
    this.#settle();
  }

  #elementFailedToDecode() {
    return this.#element.error?.code === 3;
  }

  #acceptsOperation(epoch) {
    return !this.#closed && this.#reset === null && this.#epoch === epoch;
  }

  #isCurrentReset(reset) {
    return !this.#closed && this.#reset === reset;
  }

  async #drainTrack(track, reset) {
    const buffer = track.queue.sourceBuffer;
    const drained = track.queue.dispose({ drainUpdate: true });
    if (buffer.updating) {
      this.#abortBuffer(buffer);
    }
    await drained;
    if (!this.#isCurrentReset(reset)) return;
    track.queue = this.#createQueue(buffer);
  }

  async #emptyTrack(track) {
    if (!Number.isNaN(this.#mediaSource.duration)) {
      await track.queue.remove(0, infinitePosition);
    }
  }

  #seekableAt(position) {
    const ranges = this.#element.seekable;
    for (let index = 0; index < ranges?.length; index++) {
      if (ranges.start(index) <= position && position <= ranges.end(index)) {
        return true;
      }
    }
    return false;
  }

  #bufferedNear(position) {
    return [...this.#tracks.values()].some(({ queue }) =>
      rangesOf(queue.sourceBuffer).some(([start, end]) =>
        start - bufferedMarginSeconds <= position && position <= end + bufferedMarginSeconds));
  }

  async #seekAheadOfRemoval(position) {
    if (!this.#seekableAt(position) || this.#bufferedNear(position)) {
      return false;
    }
    this.#assignSeek(position);
    if (this.#element.seeking !== true) {
      return false;
    }
    return new Promise((resolve) => {
      this.#seekAnnounced = resolve;
    });
  }

  #settleSeekAhead(event = null) {
    const settle = this.#seekAnnounced;
    if (settle === null) return;
    const announced = event?.type === "seeking";
    if (!announced && this.#element.seeking === true) return;
    this.#seekAnnounced = null;
    settle(announced);
  }

  #abandonSeekAhead() {
    const settle = this.#seekAnnounced;
    this.#seekAnnounced = null;
    settle?.(false);
  }

  async #finishReset(reset) {
    const tracks = [...this.#tracks.values()];
    try {
      await Promise.all(tracks.map((track) => this.#drainTrack(track, reset)));
      if (!this.#isCurrentReset(reset)) return;
      const moved = reset.position != null && await this.#seekAheadOfRemoval(reset.position);
      if (!this.#isCurrentReset(reset)) return;
      await Promise.all(tracks.map((track) => this.#emptyTrack(track)));
      if (!this.#isCurrentReset(reset)) return;
      this.#settleTimeline();
      if (reset.position != null && !moved) {
        this.#assignSeek(reset.position);
      }
    } catch (error) {
      if (this.#isCurrentReset(reset)) {
        this.#fail(ElementErrorKind.decode, `Media Source reset failed: ${error?.message}`);
      }
      return;
    }
    this.#epoch = reset.epoch;
    this.#repaint = null;
    this.#reset = null;
    if (reset.position != null && this.#element.paused) this.#watchPicture(reset.position);
    for (const [trackId, track] of this.#tracks) {
      const mimeType = reset.types.get(trackId);
      if (mimeType !== undefined && mimeType !== track.mimeType) {
        this.#queueTypeChange(track, mimeType);
      }
      this.#sink.buffered(trackId, rangesOf(track.queue.sourceBuffer));
    }
    this.#emitSnapshot();
    this.#runPending();
    this.#settle();
  }

  #watchPicture(position) {
    this.#watchedPicture = { position, settledTime: null, mediaTime: null, ticksAhead: 0 };
    this.#requestPresentedFrame();
  }

  #requestPresentedFrame() {
    if (this.#frameRequest !== null ||
        typeof this.#element.requestVideoFrameCallback !== "function") {
      return;
    }
    const picture = this.#watchedPicture;
    this.#frameRequest = this.#element.requestVideoFrameCallback((_, { mediaTime }) => {
      if (this.#watchedPicture !== picture) return;
      this.#frameRequest = null;
      picture.mediaTime = mediaTime;
      this.#requestPresentedFrame();
    });
  }

  #stopWatchingPicture() {
    this.#watchedPicture = null;
    if (this.#frameRequest !== null) {
      this.#element.cancelVideoFrameCallback?.(this.#frameRequest);
      this.#frameRequest = null;
    }
  }

  #checkPicture() {
    const picture = this.#watchedPicture;
    if (picture === null) return;
    const element = this.#element;
    if (!element.paused) {
      this.#stopWatchingPicture();
      return;
    }
    if (picture.settledTime === null) return;
    if (element.currentTime !== picture.settledTime) {
      this.#stopWatchingPicture();
      return;
    }
    if (element.seeking) {
      picture.ticksAhead = 0;
      return;
    }
    const ahead = picture.mediaTime !== null &&
      picture.mediaTime - element.currentTime > presentedAheadSeconds;
    picture.ticksAhead = ahead ? picture.ticksAhead + 1 : 0;
    if (picture.ticksAhead === repaintConfirmationTicks) {
      this.#startRepaint(element.currentTime);
    }
  }

  #bufferedTogether(first, second) {
    return this.#tracks.size > 0 && [...this.#tracks.values()].every(({ queue }) =>
      rangesOf(queue.sourceBuffer).some(([start, end]) =>
        Math.min(first, second) >= start && Math.max(first, second) < end));
  }

  #startRepaint(position) {
    this.#stopWatchingPicture();
    const away = [position - repaintStepSeconds, position + repaintStepSeconds]
      .find((candidate) => this.#bufferedTogether(position, candidate));
    if (away === undefined) return;
    this.#element.currentTime = away;
    this.#repaint = {
      position,
      expectedTime: this.#element.currentTime,
      returning: false,
      ticks: 0,
    };
  }

  #advanceRepaint(tick = false) {
    const repaint = this.#repaint;
    if (repaint === null || this.#reset !== null) return;
    const element = this.#element;
    if (!element.paused) {
      this.#abandonRepaint();
      return;
    }
    if (element.currentTime !== repaint.expectedTime) {
      this.#repaint = null;
      return;
    }
    if (element.seeking && !(tick && ++repaint.ticks >= repaintPatienceTicks)) return;
    if (repaint.returning) {
      this.#repaint = null;
      return;
    }
    repaint.returning = true;
    repaint.ticks = 0;
    element.currentTime = repaint.position;
    repaint.expectedTime = element.currentTime;
  }

  #abandonRepaint() {
    const repaint = this.#repaint;
    this.#repaint = null;
    if (repaint !== null && !repaint.returning &&
        this.#element.currentTime === repaint.expectedTime) {
      this.#element.currentTime = repaint.position;
    }
  }

  #buffersIdle() {
    return [...this.#tracks.values()].every(({ queue }) => queue.idle);
  }

  #settle() {
    if (this.#closed || !this.#buffersReady || this.#reset !== null) return;
    this.#settleTimeline();
    this.#retrySeek();
    this.#settleThenEnd();
  }

  #assignSeek(position) {
    this.#element.currentTime = position;
    this.#assignedSeekTime = this.#element.currentTime;
    this.#pendingSeek = position;
    this.#seekRetries = 0;
  }

  #completeSeek() {
    const target = this.#pendingSeek;
    const element = this.#element;
    if (this.#reset !== null || target === null || element.readyState < 1 || element.seeking) return;
    const position = element.currentTime;
    const clampedToEnd = element.ended === true && position < target &&
      position >= element.duration - bufferedMarginSeconds;
    if (clampedToEnd || Math.abs(position - target) <= bufferedMarginSeconds) {
      this.#pendingSeek = null;
      const picture = this.#watchedPicture;
      if (picture === null) return;
      if (position === this.#assignedSeekTime &&
          Math.abs(position - picture.position) <= positionToleranceSeconds) {
        picture.settledTime = position;
      } else {
        this.#stopWatchingPicture();
      }
    }
  }

  #retrySeek() {
    const target = this.#pendingSeek;
    const element = this.#element;
    if (this.#closed || this.#reset !== null || target === null || element.seeking) return;
    if (Math.abs(element.currentTime - target) <= bufferedMarginSeconds || !this.#seekableAt(target)) return;
    if (this.#seekRetries > maximumSeekRetries) return;
    if (this.#seekRetries++ === maximumSeekRetries) {
      this.#fail(ElementErrorKind.sourceClosed, "the media element did not take the seek position");
      return;
    }
    element.currentTime = target;
    this.#assignedSeekTime = element.currentTime;
    this.#scheduleSnapshot();
  }

  #settleTimeline() {
    const timeline = this.#timeline;
    if (this.#closed || !timeline || timeline.applied || !this.#buffersReady ||
        this.#mediaSource.readyState !== "open" || !this.#buffersIdle()) {
      return;
    }
    const source = this.#mediaSource;
    const { duration, start, end } = timeline;
    const finite = Number.isFinite(duration);
    const exceeding = finite ? [...this.#tracks].filter(([, { queue }]) =>
      bufferedEnd(queue.sourceBuffer) > duration) : [];
    if (exceeding.length > 0 && !timeline.trimmed) {
      timeline.trimmed = true;
      const epoch = this.#epoch;
      Promise.all(exceeding.map(([trackId, track]) =>
        this.#trimTrack(trackId, track, epoch, duration))).then(
        () => this.#settle(),
        (error) => {
          if (this.#acceptsOperation(epoch) && this.#timeline === timeline) {
            timeline.applied = true;
            this.#fail(ElementErrorKind.decode, `Duration removal failed: ${error?.message}`);
          }
          this.#settle();
        },
      );
      return;
    }
    timeline.applied = true;
    try {
      const live = !finite && start !== null && end !== null;
      if (!live && this.#liveRangeSet) {
        source.clearLiveSeekableRange();
        this.#liveRangeSet = false;
      }
      if (finite) {
        const bound = Math.max(duration, ...exceeding.map(([, { queue }]) =>
          bufferedEnd(queue.sourceBuffer)));
        if (source.duration !== bound) {
          source.duration = bound;
          this.#followDurationChange();
        }
      } else if (live) {
        if (source.duration !== infinitePosition) source.duration = infinitePosition;
        if (typeof source.setLiveSeekableRange === "function") {
          source.setLiveSeekableRange(start, end);
          this.#liveRangeSet = true;
        }
      }
    } catch (error) {
      this.#fail(ElementErrorKind.decode, `Timeline update failed: ${error?.message}`);
    }
  }

  #followDurationChange() {
    const epoch = this.#reset?.epoch ?? this.#epoch;
    for (const { queue } of this.#tracks.values()) {
      queue.followUpdate()?.then(
        () => this.#settle(),
        (error) => {
          if (this.#acceptsOperation(epoch) && !this.#elementFailedToDecode()) {
            this.#fail(ElementErrorKind.decode, `Duration update failed: ${error?.message}`);
          }
        },
      );
    }
  }

  async #trimTrack(trackId, track, epoch, duration) {
    const queue = track.queue;
    track.trim = queue;
    try {
      await queue.remove(duration, infinitePosition);
      if (this.#acceptsOperation(epoch)) {
        this.#sink.buffered(trackId, rangesOf(queue.sourceBuffer), duration);
      }
    } finally {
      if (track.trim === queue) track.trim = null;
    }
  }

  #settleThenEnd() {
    if (!this.#endRequested || this.#closed || this.#mediaSource === null) {
      return;
    }
    if (!this.#buffersIdle()) {
      return;
    }
    if (this.#mediaSource.readyState === "ended") {
      this.#endRequested = false;
      return;
    }
    if (this.#mediaSource.readyState !== "open") {
      return;
    }
    this.#endRequested = false;
    try {
      this.#mediaSource.endOfStream();
      if (this.#timeline !== null) {
        this.#timeline.applied = false;
        this.#timeline.trimmed = false;
      }
    } catch (error) {
      this.#fail(ElementErrorKind.decode, `endOfStream failed: ${error?.message}`);
    }
  }

  #abortBuffer(buffer) {
    try {
      if (this.#mediaSource?.readyState === "open") {
        buffer.abort();
      }
    } catch {
      return;
    }
  }

  #onElementEvent(event) {
    if (this.#closed) {
      return;
    }
    if (event.type === "loadedmetadata") this.#hasMetadata = true;
    if (event.type === "error") {
      const code = this.#element.error?.code;
      const message = this.#element.error?.message || "Media element error";
      const kind = code === 3
        ? ElementErrorKind.decode
        : code === 4
          ? ElementErrorKind.notSupported
          : ElementErrorKind.sourceClosed;
      this.#fail(kind, message);
      return;
    }
    if (event.type === "play" || event.type === "playing") {
      this.#stopWatchingPicture();
      if (this.#reset === null) this.#abandonRepaint();
    }
    if (event.type === "seeking" && this.#element.seeking &&
        this.#watchedPicture?.settledTime != null) {
      this.#stopWatchingPicture();
    }
    this.#advanceRepaint();
    this.#emitSnapshot();
    this.#settleSeekAhead(event);
    this.#retrySeek();
  }

  #pruneRotation(buffer) {
    if (this.#rotations.length > 0) {
      const buffered = rangesOf(buffer);
      this.#rotations = this.#rotations.flatMap((geometry) => {
        const kept = [];
        for (const [from, to] of buffered) {
          const start = Math.max(from, geometry.start);
          const end = Math.min(to, geometry.end);
          if (end > start) kept.push({ ...geometry, start, end });
        }
        return kept;
      });
    }
    this.#updateRotation();
  }

  #publishRotation(rotation) {
    if (this.#rotation === rotation) return;
    this.#rotation = rotation;
    if (rotation) this.#element.setAttribute("data-lux-mse-rotation", String(rotation));
    else this.#element.removeAttribute("data-lux-mse-rotation");
    this.#element.dispatchEvent(new Event("lux-mse-rotation"));
  }

  #updateRotation() {
    const element = this.#element;
    const geometry = nearestRotationRange(this.#rotations, element.currentTime);
    if (!geometry) return;
    const { width, height, rotation } = geometry;
    if (!rotation) {
      this.#publishRotation(0);
      return;
    }
    const capability = this.#rotationCapability;
    if (capability.honoursMatrix === null && this.#uniformGeometry && this.#hasMetadata &&
        rotation !== 180 && width !== height) {
      if (element.videoWidth === width && element.videoHeight === height) capability.honoursMatrix = false;
      if (element.videoWidth === height && element.videoHeight === width) capability.honoursMatrix = true;
    }
    if (!this.#probingRotation && capability.honoursMatrix === null &&
        (!this.#uniformGeometry || rotation === 180 || width === height ||
          (this.#hasMetadata && element.videoWidth && element.videoHeight))) {
      this.#probingRotation = true;
      capability.probe ??= probeRotation(element.ownerDocument, this.#api, this.#mediaSource.constructor)
        .catch(() => null).then((honours) => {
          capability.honoursMatrix ??= honours;
          capability.probe = null;
        });
      capability.probe.then(() => {
        if (!this.#closed) this.#updateRotation();
      });
    }
    this.#publishRotation(capability.honoursMatrix === false ? rotation : 0);
  }

  #emitSnapshot() {
    if (this.#closed || this.#repaint !== null) {
      return;
    }
    const element = this.#element;
    this.#updateRotation();
    const quality = typeof element.getVideoPlaybackQuality === "function"
      ? element.getVideoPlaybackQuality()
      : null;
    const readyState = Math.min(4, Math.max(0, element.readyState | 0));
    const seeking = element.seeking === true;
    const ended = element.ended === true;
    this.#completeSeek();
    const advancing = !element.paused && !seeking && !ended
      && element.playbackRate > 0 && readyState >= 3;
    this.#sink.element({
      epoch: this.#epoch,
      observedAt: this.#now() / 1000,
      currentTime: element.currentTime,
      readyState,
      advancing,
      seeking,
      seekPending: this.#pendingSeek !== null,
      ended,
      totalVideoFrames: quality?.totalVideoFrames ?? 0,
      droppedVideoFrames: quality?.droppedVideoFrames ?? 0,
      corruptedVideoFrames: quality?.corruptedVideoFrames ?? 0,
      displayWidth: this.#display.width,
      displayHeight: this.#display.height,
      videoHeight: Math.max(0, (this.#rotation === 90 || this.#rotation === 270
        ? element.videoWidth
        : element.videoHeight) | 0),
    });
  }

  #startTimer() {
    if (this.#timer !== null || this.#options.snapshotIntervalMs <= 0) {
      return;
    }
    this.#timer = this.#api.setInterval(() => {
      this.#settleSeekAhead();
      this.#retrySeek();
      const repainting = this.#repaint !== null;
      this.#advanceRepaint(true);
      this.#checkPicture();
      if (repainting && this.#repaint === null) {
        this.#emitSnapshot();
      } else if (!this.#element.paused && !this.#element.seeking) {
        this.#emitSnapshot();
      }
    }, this.#options.snapshotIntervalMs);
  }

  #stopTimer() {
    if (this.#timer !== null) {
      this.#api.clearInterval(this.#timer);
      this.#timer = null;
    }
  }

  #listen(target, name, listener) {
    target.addEventListener(name, listener);
    this.#listeners.push([target, name, listener]);
  }

  #scheduleSnapshot() {
    queueMicrotask(() => this.#emitSnapshot());
  }

  #fail(kind, message) {
    queueMicrotask(() => {
      if (!this.#closed) {
        this.#sink.error(kind, message);
      }
    });
  }

  static readyStateName(value) {
    return readyStates[value];
  }
}
