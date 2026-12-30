export const AudioOutputState = Object.freeze({
  closed: 0,
  suspended: 1,
  running: 2,
  notAllowed: 3,
  failed: 4,
});

export const audioLatencyHints = Object.freeze(["interactive", "balanced", "playback"]);

const readIndex = 0;
const writeIndex = 1;
const suppliedIndex = 2;
const discardedIndex = 3;
const headerSize = 4;
const x11Gecko = /\(X11;[^)]*\brv:(\d+)\.\d+\) Gecko\//;
const firstGeckoWithSafeLatencyQuery = 164;
const assumedOutputLatency = 0.025;

export class SharedAudioRing {
  static allocate(Buffer, targetFrames, channels) {
    return new Buffer((headerSize + (targetFrames + 1) * channels) * Float32Array.BYTES_PER_ELEMENT);
  }

  constructor(buffer, channels) {
    this.positions = new Int32Array(buffer, 0, headerSize);
    this.samples = new Float32Array(buffer, headerSize * Int32Array.BYTES_PER_ELEMENT);
    this.channels = channels;
  }

  get discarded() {
    return Atomics.load(this.positions, discardedIndex) !== 0;
  }

  get framesQueued() {
    const read = Atomics.load(this.positions, readIndex);
    const write = Atomics.load(this.positions, writeIndex);
    return (write - read + this.samples.length) % this.samples.length / this.channels;
  }

  write(samples) {
    const write = Atomics.load(this.positions, writeIndex);
    const first = Math.min(samples.length, this.samples.length - write);
    this.samples.set(samples.subarray(0, first), write);
    this.samples.set(samples.subarray(first));
    Atomics.store(this.positions, writeIndex, (write + samples.length) % this.samples.length);
    Atomics.store(this.positions, suppliedIndex, 1);
  }

  takeAcknowledgement() {
    return Atomics.exchange(this.positions, suppliedIndex, 0) !== 0;
  }

  get readOffset() {
    return Atomics.load(this.positions, readIndex);
  }

  set readOffset(offset) {
    Atomics.store(this.positions, readIndex, offset);
  }

  discard() {
    Atomics.store(this.positions, discardedIndex, 1);
  }
}

function latency(value) {
  return Number.isFinite(value) && value >= 0 ? value : 0;
}

function latencyQueryCanDeadlock(userAgent) {
  const version = x11Gecko.exec(userAgent ?? "")?.[1];
  return version !== undefined && Number(version) < firstGeckoWithSafeLatencyQuery;
}

function elapsedSince(context, demandTime) {
  return Math.max(context.currentTime - demandTime, 0);
}

function outputDelay(context, demandTime, performance, userAgent) {
  if (latencyQueryCanDeadlock(userAgent)) {
    return latency(context.baseLatency) + assumedOutputLatency - elapsedSince(context, demandTime);
  }
  const timestamp = context.getOutputTimestamp?.();
  if (Number.isFinite(timestamp?.performanceTime) && timestamp.performanceTime > 0
      && Number.isFinite(timestamp.contextTime)) {
    const delay = demandTime - timestamp.contextTime
      + (timestamp.performanceTime - performance?.now?.()) / 1000;
    if (Number.isFinite(delay)) return delay;
  }
  return latency(context.baseLatency) + latency(context.outputLatency) - elapsedSince(context, demandTime);
}

export class AudioOutput {
  #api;
  #onDemand;
  #onState;
  #sharedMemory;
  #session = null;

  constructor({ api, onDemand, onState, sharedMemory = false }) {
    this.#api = api;
    this.#onDemand = onDemand;
    this.#onState = onState;
    this.#sharedMemory = sharedMemory && api.crossOriginIsolated === true
      && typeof api.SharedArrayBuffer === "function";
  }

  get contextTime() {
    return this.#session?.context.currentTime ?? 0;
  }

  get hasPendingFrames() {
    const session = this.#session;
    return session?.ring ? session.ring.framesQueued > 0 : session?.hasPendingFrames ?? false;
  }

  open(sampleRate, channelCount, epoch, { latencyHint, queueMs }) {
    if (this.#session) return false;
    const requestedFrames = Math.ceil(sampleRate * queueMs / 1000);
    if (!Number.isSafeInteger(requestedFrames) || requestedFrames <= 0) return false;
    let context;
    try {
      context = new this.#api.AudioContext({ sampleRate, latencyHint });
    } catch {
      return false;
    }
    const deviceFrames = Math.round(latency(context.baseLatency) * sampleRate);
    const queueFrames = Math.max(requestedFrames, 2 * deviceFrames);
    let sharedBuffer;
    try {
      if (this.#sharedMemory) {
        sharedBuffer = SharedAudioRing.allocate(this.#api.SharedArrayBuffer, queueFrames, channelCount);
      }
    } catch {
      void context.close().catch(() => {});
      return false;
    }
    const session = {
      context,
      channelCount,
      queueFrames,
      deviceFrames,
      epoch,
      sharedBuffer,
      ring: sharedBuffer ? new SharedAudioRing(sharedBuffer, channelCount) : null,
      node: null,
      demand: null,
      hasPendingFrames: false,
      paused: true,
      resuming: false,
      state: AudioOutputState.suspended,
      ready: null,
    };
    this.#session = session;
    session.ready = this.#prepare(session);
    return true;
  }

  async #prepare(session) {
    try {
      const workletUrl = new URL("./audio_output.worklet.mjs", import.meta.url);
      await session.context.audioWorklet.addModule(workletUrl);
      if (this.#session !== session) return false;
      const processorOptions = {
        channelCount: session.channelCount,
        epoch: session.epoch,
        queueFrames: session.queueFrames,
        deviceFrames: session.deviceFrames,
      };
      if (session.ring) processorOptions.sharedBuffer = session.sharedBuffer;
      const node = new this.#api.AudioWorkletNode(session.context, "lux-audio-output", {
        numberOfInputs: 0,
        numberOfOutputs: 1,
        outputChannelCount: [session.channelCount],
        processorOptions,
      });
      session.node = node;
      node.port.onmessage = ({ data }) => this.#receiveDemand(session, data);
      node.connect(session.context.destination);
      return true;
    } catch (error) {
      await Promise.resolve();
      this.#setState(session, AudioOutputState.failed, String(error));
      return false;
    }
  }

  #setState(session, state, message = "") {
    if (this.#session !== session || session.state === state) return;
    session.state = state;
    this.#onState(state, message);
  }

  resume() {
    const session = this.#session;
    if (!session || session.state === AudioOutputState.failed) return false;
    if (session.state === AudioOutputState.running) {
      if (session.paused) session.node.port.postMessage({ type: "resume" });
      session.paused = false;
      return false;
    }
    session.paused = false;
    if (session.resuming) return false;
    if (this.#api.navigator?.userActivation?.hasBeenActive === false) {
      session.state = AudioOutputState.notAllowed;
      return true;
    }
    session.state = AudioOutputState.suspended;
    session.resuming = true;
    void this.#resume(session);
    return false;
  }

  pause() {
    const session = this.#session;
    if (!session || session.paused) return;
    session.paused = true;
    session.node?.port.postMessage({ type: "pause" });
  }

  async #resume(session) {
    try {
      const resumed = session.context.resume();
      const ready = session.ready.then((prepared) => {
        if (!prepared) throw new Error("Audio worklet setup did not complete");
      });
      await Promise.all([ready, resumed]);
    } catch (error) {
      await Promise.resolve();
      session.resuming = false;
      if (!session.paused && session.state !== AudioOutputState.failed) {
        this.#setState(session, AudioOutputState.notAllowed, String(error));
      }
      return;
    }
    session.resuming = false;
    if (this.#session !== session) return;
    if (!session.paused) session.node.port.postMessage({ type: "resume" });
    this.#setState(session, AudioOutputState.running);
  }

  #receiveDemand(session, demand) {
    if (this.#session !== session || demand?.type !== "demand" || demand.epoch !== session.epoch) return;
    session.hasPendingFrames = demand.framesQueued > 0;
    session.demand = demand;
    try {
      if (!session.paused && session.state === AudioOutputState.running) {
        this.#onDemand({
          ...demand,
          outputDelay: outputDelay(session.context, demand.contextTime, this.#api.performance,
            this.#api.navigator?.userAgent),
        });
      }
    } finally {
      if (this.#session === session && session.demand === demand) {
        this.write(demand.epoch, new Float32Array());
      }
    }
  }

  write(epoch, samples) {
    const session = this.#session;
    if (!session) return false;
    if (epoch !== session.epoch) return true;
    const demand = session.demand;
    if (!demand || samples.length % session.channelCount !== 0
        || samples.length / session.channelCount > demand.framesWanted) return false;
    if (session.ring) {
      session.ring.write(samples);
    } else {
      const owned = samples.slice();
      session.node.port.postMessage({ type: "samples", epoch, samples: owned }, [owned.buffer]);
      session.hasPendingFrames ||= samples.length > 0;
    }
    session.demand = null;
    return true;
  }

  discard(epoch) {
    const session = this.#session;
    if (!session) return;
    if (session.ring) {
      const sharedBuffer = SharedAudioRing.allocate(this.#api.SharedArrayBuffer,
        session.queueFrames, session.channelCount);
      session.ring.discard();
      session.sharedBuffer = sharedBuffer;
      session.ring = new SharedAudioRing(sharedBuffer, session.channelCount);
    }
    session.epoch = epoch;
    session.demand = null;
    session.hasPendingFrames = false;
    const message = { type: "discard", epoch };
    if (session.ring) message.sharedBuffer = session.sharedBuffer;
    session.node?.port.postMessage(message);
  }

  close() {
    const session = this.#session;
    if (!session) return;
    this.#session = null;
    if (session.node) {
      session.node.port.onmessage = null;
      session.node.port.close();
      session.node.disconnect();
    }
    void session.context.close().catch(() => {});
  }
}
