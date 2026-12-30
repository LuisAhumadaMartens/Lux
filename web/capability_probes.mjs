const stableValue = (value) => Array.isArray(value)
  ? value.map(stableValue)
  : value !== null && typeof value === "object"
    ? Object.fromEntries(Object.entries(value)
      .sort(([left], [right]) => left < right ? -1 : left > right ? 1 : 0)
      .map(([key, item]) => [key, stableValue(item)]))
    : value;

const stableKey = (value) => JSON.stringify(stableValue(value));

const answerOf = (info) => Object.freeze({
  supported: info.supported === true,
  smooth: info.smooth === true,
  powerEfficient: info.powerEfficient === true,
});

const safeCall = async (callback, fallback) => {
  if (typeof callback !== "function") {
    return fallback;
  }
  try {
    return await callback();
  } catch {
    return fallback;
  }
};

const descriptionKey = (description) => {
  if (!(description?.byteLength > 0)) {
    return "";
  }
  const bytes = ArrayBuffer.isView(description)
    ? new Uint8Array(description.buffer, description.byteOffset, description.byteLength)
    : new Uint8Array(description);
  return bytes.join(",");
};

const configurationKey = (type, config) => stableKey([
  type, config.codec, config.codedWidth ?? 0, config.codedHeight ?? 0,
  config.sampleRate ?? 0, config.numberOfChannels ?? 0, descriptionKey(config.description),
  config.displayAspectWidth ?? 0, config.displayAspectHeight ?? 0,
  config.hardwareAcceleration ?? "no-preference",
]);

export class CodecAnswers {
  #configurations = new Map();
  #codecs = new Set();

  record(type, config, supported) {
    const key = configurationKey(type, config);
    this.#configurations.set(key, this.#configurations.get(key) === true || supported === true);
    if (supported === true) {
      this.#codecs.add(`${type}:${config.codec}`);
    }
  }

  of(type, config) {
    return config.description === null
      ? undefined
      : this.#configurations.get(configurationKey(type, config));
  }

  supportsSome(type, codec) {
    return this.#codecs.has(`${type}:${codec}`);
  }
}

export class CapabilitySession {
  #api;
  #cache = new Map();
  #webcodecs = new CodecAnswers();

  constructor(api = globalThis) {
    this.#api = api;
  }

  get webcodecs() {
    return this.#webcodecs;
  }

  async Probe(stream, options = {}) {
    const key = stableKey({ stream, options });
    if (!this.#cache.has(key)) {
      this.#cache.set(key, this.#Probe(stream, options));
    }
    return this.#cache.get(key);
  }

  get cacheSize() {
    return this.#cache.size;
  }

  async #Probe(stream, options) {
    const mediaSource = options.isIphone
      ? this.#api.ManagedMediaSource
      : this.#api.MediaSource ?? this.#api.ManagedMediaSource;
    const mediaSourceName = options.isIphone
      ? "managed_media_source"
      : this.#api.MediaSource
        ? "media_source"
        : "managed_media_source";
    const mimeType = stream.mseMimeType ?? stream.mimeType;
    const mseTypeSupported = typeof mediaSource?.isTypeSupported === "function"
      ? await safeCall(() => mediaSource.isTypeSupported(mimeType), false)
      : false;
    const mediaCapabilities = this.#api.navigator?.mediaCapabilities;
    const decodingConfig = {
      video: stream.type === "video" ? {
        contentType: mimeType,
        width: stream.width,
        height: stream.height,
        bitrate: stream.bitrate,
        framerate: stream.frameRate,
      } : undefined,
      audio: stream.type === "audio" ? {
        contentType: mimeType,
        channels: stream.channels ?? "2",
        bitrate: stream.bitrate,
        samplerate: stream.sampleRate ?? 48000,
      } : undefined,
    };
    const unanswered = Symbol("unanswered");
    const ask = (type) => typeof mediaCapabilities?.decodingInfo === "function"
      ? safeCall(() => mediaCapabilities.decodingInfo({ type, ...decodingConfig }), unanswered)
      : unanswered;
    const mseAnswer = await ask("media-source");
    const fileAnswer = await ask("file");
    const answered = (answer) => answer !== unanswered && answer !== null && typeof answer === "object";
    const decodingInfo = answered(mseAnswer)
      ? mseAnswer
      : { supported: mseTypeSupported, smooth: false, powerEfficient: false };
    const fileDecodingInfo = answered(fileAnswer)
      ? fileAnswer
      : { supported: false, smooth: false, powerEfficient: false };
    const decoder = stream.type === "audio" ? this.#api.AudioDecoder : this.#api.VideoDecoder;
    const config = stream.type === "audio"
      ? { codec: stream.codec, sampleRate: stream.sampleRate ?? 48000, numberOfChannels: stream.channels ?? 2 }
      : {
        codec: stream.codec,
        ...(stream.width > 0 && stream.height > 0 && {
          codedWidth: stream.width, codedHeight: stream.height,
        }),
      };
    const decoderResult = typeof decoder?.isConfigSupported === "function"
      ? await safeCall(() => decoder.isConfigSupported(config), undefined)
      : undefined;
    if (typeof stream.codec === "string" && typeof decoderResult?.supported === "boolean") {
      this.#webcodecs.record(stream.type, config, decoderResult.supported);
    }
    return Object.freeze({
      mediaSource: mediaSourceName,
      mse: Object.freeze({
        supported: mseTypeSupported && decodingInfo.supported === true,
        smooth: decodingInfo.smooth === true,
        powerEfficient: decodingInfo.powerEfficient === true,
      }),
      webcodecs: Object.freeze({
        supported: decoderResult?.supported === true,
        smooth: fileDecodingInfo.smooth === true,
        powerEfficient: fileDecodingInfo.powerEfficient === true,
      }),
      decodingInfo: Object.freeze({
        mse: answered(mseAnswer) ? answerOf(mseAnswer) : null,
        file: answered(fileAnswer) ? answerOf(fileAnswer) : null,
      }),
    });
  }
}

const records = new WeakMap();
const observers = new WeakMap();

const isElement = (element) => element !== null && typeof element === "object";

export function reportCapabilityProbe(element, session, trackId, stream) {
  if (!isElement(element) || typeof trackId !== "string" || trackId === "") {
    return;
  }
  let tracks = records.get(element);
  if (tracks === undefined) {
    tracks = new Map();
    records.set(element, tracks);
  }
  const track = `${stream.type}:${trackId}`;
  const key = stableKey(stream);
  if (tracks.get(track)?.key === key) {
    return;
  }
  const entry = { key, stream, result: null };
  tracks.set(track, entry);
  Promise.resolve()
    .then(() => session.Probe(stream))
    .then((result) => {
      entry.result = result;
      const answers = result?.decodingInfo;
      if (records.get(element)?.get(track) !== entry || (!answers?.mse && !answers?.file)) {
        return;
      }
      for (const listener of [...(observers.get(element) ?? [])]) {
        listener();
      }
    }, () => {});
}

export function observeCapabilityProbes(element, listener) {
  if (!isElement(element)) {
    return () => {};
  }
  let listeners = observers.get(element);
  if (listeners === undefined) {
    listeners = new Set();
    observers.set(element, listeners);
  }
  listeners.add(listener);
  return () => {
    listeners.delete(listener);
  };
}

export function clearCapabilityProbes(element) {
  if (isElement(element)) {
    records.delete(element);
  }
}

export function capabilityProbesFor(element, path, selected = {}) {
  const tracks = isElement(element) ? records.get(element) : undefined;
  if (tracks === undefined || (path !== "mse" && path !== "webcodecs")) {
    return [];
  }
  const answerFor = (result) => {
    const answers = result?.decodingInfo;
    if (path === "mse") {
      return answers?.mse ?? null;
    }
    return answers?.file?.supported === true ? answers.file : null;
  };
  const probeOf = (type, track) => typeof track?.id === "string" && track.id !== ""
    ? tracks.get(`${type}:${track.id}`)
    : undefined;
  const answers = [];
  for (const [type, probe] of [
    ["video", probeOf("video", selected.video)],
    ["audio", probeOf("audio", selected.audio) ?? probeOf("audio", selected.video)],
  ]) {
    const answer = answerFor(probe?.result);
    if (answer !== null) {
      answers.push(Object.freeze({
        type,
        contentType: probe.stream.mimeType,
        supported: answer.supported,
        smooth: answer.smooth,
        powerEfficient: answer.powerEfficient,
      }));
    }
  }
  return answers;
}
