import assert from "node:assert/strict";
import { test } from "node:test";
import { AudioOutput, AudioOutputState } from "./audio_output.mjs";
import { createFrameOutputs, FrameOutputOperation } from "./webcodecs_decoder.mjs";

class Port {
  messages = [];

  postMessage(message, transfer = []) {
    this.messages.push(structuredClone(message, { transfer }));
  }

  receive(data) {
    this.onmessage?.({ data });
  }

  close() {
    this.closed = true;
  }
}

let Processor;
globalThis.AudioWorkletProcessor = class {
  port = new Port();
};
globalThis.registerProcessor = (name, processor) => {
  assert.equal(name, "lux-audio-output");
  Processor = processor;
};
globalThis.sampleRate = 1000;
globalThis.currentTime = 0;
await import("./audio_output.worklet.mjs");

function render(processor, frames) {
  const output = [new Float32Array(frames), new Float32Array(frames)];
  assert.equal(processor.process([], [output]), true);
  return output.map((channel) => [...channel]);
}

const settings = Object.freeze({ latencyHint: "playback", queueMs: 200 });

function worklet(epoch = 1, queueFrames = 200, deviceFrames = 0) {
  const processor = new Processor({ processorOptions: { channelCount: 2, epoch, queueFrames, deviceFrames } });
  processor.port.receive({ type: "resume" });
  return processor;
}

function supply(processor, samples, epoch = 1) {
  processor.port.receive({ type: "samples", epoch, samples: Float32Array.from(samples) });
}

const tick = () => new Promise(setImmediate);

test("the worklet sizes its queue and its refill mark from the queue length it is given", () => {
  const processor = worklet(1, 80);
  render(processor, 1);
  assert.equal(processor.port.messages.shift().framesWanted, 80);
  supply(processor, Array(160).fill(1));
  render(processor, 40);
  assert.deepEqual(processor.port.messages, []);
  render(processor, 1);
  assert.deepEqual(
    processor.port.messages.map(({ framesWanted, framesQueued }) => [framesWanted, framesQueued]),
    [[41, 39]],
  );
  supply(processor, Array(200).fill(1));
  assert.deepEqual(render(processor, 81), [[...Array(80).fill(1), 0], [...Array(80).fill(1), 0]]);
});

test("the worklet asks while half of its queue and one device buffer are still queued", () => {
  const processor = worklet(1, 200, 30);
  render(processor, 1);
  processor.port.messages.length = 0;
  supply(processor, Array(400).fill(1));
  render(processor, 70);
  assert.deepEqual(processor.port.messages, []);
  render(processor, 1);
  assert.deepEqual(
    processor.port.messages.map(({ framesWanted, framesQueued }) => [framesWanted, framesQueued]),
    [[71, 129]],
  );
});

test("a device buffer longer than half of the queue makes the worklet ask after every render", () => {
  const processor = worklet(1, 200, 150);
  render(processor, 1);
  processor.port.messages.length = 0;
  supply(processor, Array(400).fill(1));
  render(processor, 1);
  assert.deepEqual(
    processor.port.messages.map(({ framesWanted, framesQueued }) => [framesWanted, framesQueued]),
    [[1, 199]],
  );
});

test("the worklet refills below 100 ms and waits for a single outstanding demand", () => {
  const processor = worklet();
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  assert.equal(processor.port.messages[0].framesWanted, 200);
  assert.equal(processor.port.messages[0].framesQueued, 0);
  assert.equal(processor.port.messages[0].contextTime, 0.001);
  assert.equal(processor.port.messages[0].underrunFrames, 1);
  render(processor, 1);
  assert.equal(processor.port.messages.length, 1);
  supply(processor, Array.from({ length: 400 }, (_, index) => index + 1));
  render(processor, 100);
  assert.equal(processor.port.messages.length, 1);
  assert.deepEqual(render(processor, 1), [[201], [202]]);
  assert.equal(processor.port.messages[1].framesWanted, 101);
  assert.equal(processor.port.messages[1].framesQueued, 99);
  supply(processor, [401, 402, 403, 404]);
  const [left, right] = render(processor, 102);
  assert.deepEqual(left.slice(-5), [397, 399, 401, 403, 0]);
  assert.deepEqual(right.slice(-5), [398, 400, 402, 404, 0]);
  assert.equal(processor.port.messages[2].underrunFrames, 3);
});

test("discard clears queued audio and replaces an outstanding demand", () => {
  const processor = worklet();
  render(processor, 1);
  supply(processor, [1, 2, 3, 4]);
  assert.deepEqual(render(processor, 1), [[1], [2]]);
  processor.port.receive({ type: "discard", epoch: 2 });
  supply(processor, [9, 9], 1);
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  supply(processor, [9, 9], 1);
  supply(processor, [], 2);
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  assert.deepEqual(processor.port.messages.slice(-2).map(
    ({ epoch, framesQueued, underrunFrames }) => [epoch, framesQueued, underrunFrames],
  ), [[2, 0, 1], [2, 0, 2]]);
  supply(processor, [5, 6], 2);
  assert.deepEqual(render(processor, 1), [[5], [6]]);
});

function deferred() {
  let resolve;
  let reject;
  const promise = new Promise((allow, deny) => {
    resolve = allow;
    reject = deny;
  });
  return { promise, resolve, reject };
}

function fakeBrowser() {
  const contexts = [];
  const nodes = [];
  const userActivation = { hasBeenActive: false };
  const api = {
    navigator: { userActivation },
    VideoDecoder: class {},
    EncodedVideoChunk: class {},
    AudioContext: class {
      currentTime = 2;
      baseLatency = 0.012;
      destination = {};
      load = deferred();
      start = deferred();
      resumeCalls = 0;
      audioWorklet = {
        addModule: (url) => {
          this.worklet = url;
          return this.load.promise;
        },
      };

      constructor(options) {
        this.options = options;
        contexts.push(this);
      }

      resume() {
        this.resumeCalls += 1;
        return this.start.promise;
      }

      async close() {
        this.closed = true;
      }
    },
    AudioWorkletNode: class {
      port = new Port();

      constructor(context, name, options) {
        this.context = context;
        this.name = name;
        this.options = options;
        nodes.push(this);
      }

      connect(destination) {
        this.destination = destination;
      }

      disconnect() {
        this.destination = null;
      }
    },
  };
  return { api, contexts, nodes, userActivation };
}

const demand = (epoch) => ({
  type: "demand", epoch, framesWanted: 2, framesQueued: 1, contextTime: 1.5, underrunFrames: 0,
});

test("the audio context takes the latency hint and the worklet the queue length of each open", async () => {
  for (const [latencyHint, queueMs, sampleRate, queueFrames] of [
    ["playback", 200, 48_000, 9600],
    ["interactive", 80, 48_000, 3840],
    ["balanced", 50, 44_100, 2205],
    ["playback", 2000, 44_100, 88_200],
  ]) {
    const { api, contexts, nodes } = fakeBrowser();
    const audio = new AudioOutput({ api, onState() {} });
    assert.equal(audio.open(sampleRate, 2, 1, { latencyHint, queueMs }), true);
    assert.deepEqual(contexts[0].options, { sampleRate, latencyHint });
    contexts[0].load.resolve();
    await tick();
    assert.deepEqual(nodes[0].options.processorOptions, {
      channelCount: 2, epoch: 1, queueFrames, deviceFrames: Math.round(0.012 * sampleRate),
    });
    audio.close();
  }
});

test("the queue holds two device buffers when the queue length asks for less", async () => {
  for (const [baseLatency, queueFrames, deviceFrames] of [
    [0.1, 9600, 4800],
    [0.02, 3840, 960],
    [undefined, 3840, 0],
    [Number.NaN, 3840, 0],
    [-1, 3840, 0],
  ]) {
    const { api, contexts, nodes } = fakeBrowser();
    const audio = new AudioOutput({ api, onState() {} });
    const AudioContext = api.AudioContext;
    api.AudioContext = class extends AudioContext {
      baseLatency = baseLatency;
    };
    assert.equal(audio.open(48_000, 2, 1, { latencyHint: "playback", queueMs: 80 }), true);
    contexts[0].load.resolve();
    await tick();
    assert.deepEqual(nodes[0].options.processorOptions, { channelCount: 2, epoch: 1, queueFrames, deviceFrames });
    audio.close();
  }
});

test("an audio output that cannot allocate its shared ring closes the context it opened", () => {
  const { api, contexts } = fakeBrowser();
  api.crossOriginIsolated = true;
  api.SharedArrayBuffer = class {
    constructor() {
      throw new RangeError("out of memory");
    }
  };
  const audio = new AudioOutput({ api, sharedMemory: true, onState() {} });
  assert.equal(audio.open(48_000, 2, 1, settings), false);
  assert.equal(contexts.length, 1);
  assert.equal(contexts[0].closed, true);
  assert.equal(audio.open(48_000, 2, 1, settings), false);
  assert.equal(contexts.length, 2);
});

test("an audio output refuses a queue length that holds no whole frame", () => {
  for (const queueMs of [0, -200, Number.NaN, Number.POSITIVE_INFINITY, undefined]) {
    const { api, contexts } = fakeBrowser();
    const audio = new AudioOutput({ api, onState() {} });
    assert.equal(audio.open(48_000, 2, 1, { latencyHint: "playback", queueMs }), false);
    assert.deepEqual(contexts, []);
  }
});

test("frame output names the latency hint and passes the queue length to the audio output", async () => {
  for (const [index, latencyHint] of [[0, "interactive"], [1, "balanced"], [2, "playback"]]) {
    const { api, contexts, nodes } = fakeBrowser();
    const output = createFrameOutputs({
      HEAPU8: new Uint8Array(new ArrayBuffer(128)),
      _lux_web_audio_demand() {},
      _lux_web_audio_state() {},
    }, api);
    const id = output.invoke(FrameOutputOperation.claim);
    assert.equal(output.invoke(FrameOutputOperation.createAudio, id, 9), true);
    assert.equal(output.openAudio(9, 48_000, 2, 1, index, 500), true);
    assert.deepEqual(contexts[0].options, { sampleRate: 48_000, latencyHint });
    contexts[0].load.resolve();
    await tick();
    assert.equal(nodes[0].options.processorOptions.queueFrames, 24_000);
    output.invoke(FrameOutputOperation.destroyAudio, 9);
  }
});

test("activation denies synchronously and resume starts before the worklet loads", async () => {
  const { api, contexts, nodes, userActivation } = fakeBrowser();
  const events = [];
  const audio = new AudioOutput({ api, onState: (...args) => events.push(args) });
  assert.equal(audio.open(48_000, 2, 7, settings), true);
  assert.equal(audio.resume(), true);
  assert.equal(contexts[0].resumeCalls, 0);
  assert.deepEqual(events, []);
  userActivation.hasBeenActive = true;
  assert.equal(audio.resume(), false);
  assert.equal(contexts[0].resumeCalls, 1);
  assert.deepEqual(contexts[0].options, { sampleRate: 48_000, latencyHint: "playback" });
  assert.match(contexts[0].worklet.pathname, /\/audio_output\.worklet\.mjs$/);
  audio.discard(8);
  contexts[0].start.resolve();
  await tick();
  assert.deepEqual(events, []);
  contexts[0].load.resolve();
  await tick();
  assert.deepEqual(events, [[AudioOutputState.running, ""]]);
  assert.equal(nodes[0].name, "lux-audio-output");
  assert.deepEqual(nodes[0].options.processorOptions, {
    channelCount: 2, epoch: 8, queueFrames: 9600, deviceFrames: 576,
  });
  assert.equal(nodes[0].destination, contexts[0].destination);
  assert.equal(audio.contextTime, 2);
  audio.resume();
  assert.equal(contexts[0].resumeCalls, 1);
  audio.close();
  assert.equal(contexts[0].closed, true);
  assert.equal(nodes[0].port.closed, true);
  assert.equal(nodes[0].destination, null);
});

test("a refused resume can retry and stale setup or resume cannot notify after reopening", async () => {
  const { api, contexts, nodes } = fakeBrowser();
  delete api.navigator.userActivation;
  const events = [];
  const audio = new AudioOutput({ api, onState: (state) => events.push(state) });
  audio.open(48_000, 1, 1, settings);
  audio.resume();
  contexts[0].start.reject(new Error("denied"));
  await tick();
  assert.deepEqual(events, [AudioOutputState.notAllowed]);
  contexts[0].start = deferred();
  audio.resume();
  audio.close();
  audio.open(48_000, 1, 2, settings);
  audio.resume();
  contexts[0].load.resolve();
  contexts[0].start.resolve();
  contexts[1].load.resolve();
  contexts[1].start.resolve();
  await tick();
  assert.deepEqual(events, [AudioOutputState.notAllowed, AudioOutputState.running]);
  assert.equal(nodes.length, 1);
  assert.equal(nodes[0].context, contexts[1]);
  audio.close();
});

test("a pause during worklet startup holds the initial resume", async () => {
  const { api, contexts, nodes, userActivation } = fakeBrowser();
  userActivation.hasBeenActive = true;
  const audio = new AudioOutput({ api, onState() {} });
  audio.open(1000, 2, 1, settings);
  audio.resume();
  audio.pause();
  contexts[0].load.resolve();
  contexts[0].start.resolve();
  await tick();
  assert.deepEqual(nodes[0].port.messages, []);
  audio.resume();
  assert.deepEqual(nodes[0].port.messages, [{ type: "resume" }]);
  assert.equal(contexts[0].resumeCalls, 1);
  audio.close();
});

test("worklet installation failure is reported even with a pending resume", async () => {
  const { api, contexts, userActivation } = fakeBrowser();
  userActivation.hasBeenActive = true;
  const events = [];
  const audio = new AudioOutput({ api, onState: (...args) => events.push(args) });
  audio.open(48_000, 1, 1, settings);
  audio.resume();
  contexts[0].load.reject(new Error("module unavailable"));
  await tick();
  assert.equal(events[0][0], AudioOutputState.failed);
  assert.match(events[0][1], /module unavailable/);
  contexts[0].start.reject(new Error("late resume rejection"));
  audio.resume();
  await tick();
  assert.equal(events.length, 1);
  audio.close();
});

test("frame output copies PCM, forwards latency, and acknowledges empty demands", async () => {
  const { api, contexts, nodes, userActivation } = fakeBrowser();
  userActivation.hasBeenActive = true;
  const calls = [];
  const memory = new Uint8Array(new ArrayBuffer(128));
  const floats = new Float32Array(memory.buffer, 8, 4);
  floats.set([1, 2, 3, 4]);
  const module = {
    HEAPU8: memory,
    lengthBytesUTF8: (message) => message.length,
    _malloc: () => 64,
    stringToUTF8() {},
    _free() {},
    _lux_web_audio_state: (...args) => calls.push(args),
    _lux_web_audio_demand: (...args) => {
      calls.push(args);
      if (args[1] === 1) assert.equal(invoke("writeAudio", 9, 1, 8, 4), true);
    },
  };
  const output = createFrameOutputs(module, api);
  const invoke = (name, ...args) => output.invoke(FrameOutputOperation[name], ...args);
  const id = invoke("claim");
  assert.equal(invoke("createAudio", id, 9), true);
  assert.equal(output.openAudio(9, 48_000, 2, 1, 2, 200), true);
  assert.equal(invoke("resumeAudio", 9), false);
  contexts[0].load.resolve();
  contexts[0].start.resolve();
  await tick();
  assert.deepEqual(calls.shift(), [9, AudioOutputState.running, 64]);
  assert.deepEqual(nodes[0].port.messages.shift(), { type: "resume" });
  assert.equal(output.audioContextTime(9), 2);
  nodes[0].port.receive(demand(1));
  assert.deepEqual(calls.shift(), [9, 1, 2, 1, 1.5, 0.012 - 0.5]);
  assert.deepEqual(nodes[0].port.messages.shift().samples, floats);
  assert.equal(invoke("hasPendingAudioFrames", 9), true);
  assert.equal(memory.byteLength, 128);
  invoke("discardAudio", 9, 2);
  assert.deepEqual(nodes[0].port.messages.shift(), { type: "discard", epoch: 2 });
  assert.equal(invoke("hasPendingAudioFrames", 9), false);
  nodes[0].port.receive(demand(1));
  assert.deepEqual(calls, []);
  assert.equal(invoke("writeAudio", 9, 1, 8, 4), true);
  assert.deepEqual(nodes[0].port.messages, []);
  contexts[0].outputLatency = 0.02;
  nodes[0].port.receive(demand(2));
  assert.deepEqual(calls.shift(), [9, 2, 2, 1, 1.5, 0.012 + 0.02 - 0.5]);
  assert.deepEqual(nodes[0].port.messages.shift().samples, new Float32Array());
  invoke("destroyAudio", 9);
  assert.equal(contexts[0].closed, true);
  assert.equal(output.audioContextTime(9), 0);
});

test("audio demands use an output timestamp when it maps to the performance clock", async () => {
  const { api, contexts, nodes, userActivation } = fakeBrowser();
  api.performance = { now: () => 750 };
  userActivation.hasBeenActive = true;
  const calls = [];
  const audio = new AudioOutput({
    api,
    onState() {},
    onDemand: (message) => calls.push(message),
  });
  audio.open(48_000, 2, 1, settings);
  audio.resume();
  const [context] = contexts;
  context.outputLatency = 0.02;
  context.load.resolve();
  context.start.resolve();
  await tick();

  context.getOutputTimestamp = () => ({ contextTime: 1.25, performanceTime: 625 });
  nodes[0].port.receive(demand(1));
  assert.equal(calls.shift().outputDelay, 0.125);

  context.getOutputTimestamp = () => ({ contextTime: 0, performanceTime: 0 });
  nodes[0].port.receive(demand(1));
  assert.equal(calls.shift().outputDelay, 0.012 + 0.02 - 0.5);

  context.getOutputTimestamp = () => ({ contextTime: NaN, performanceTime: 625 });
  nodes[0].port.receive(demand(1));
  assert.equal(calls.shift().outputDelay, 0.012 + 0.02 - 0.5);
  audio.close();
});

for (const [browser, userAgent, queries] of [
  ["Firefox 161 on Linux", "Mozilla/5.0 (X11; Linux x86_64; rv:161.0) Gecko/20100101 Firefox/161.0", false],
  ["Firefox 163 on Ubuntu", "Mozilla/5.0 (X11; Ubuntu; Linux x86_64; rv:163.0) Gecko/20100101 Firefox/163.0", false],
  ["Firefox ESR 153 on FreeBSD", "Mozilla/5.0 (X11; FreeBSD amd64; rv:153.0) Gecko/20100101 Firefox/153.0", false],
  ["Firefox 164 on Linux", "Mozilla/5.0 (X11; Linux x86_64; rv:164.0) Gecko/20100101 Firefox/164.0", true],
  ["Firefox 161 on macOS",
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 10.15; rv:161.0) Gecko/20100101 Firefox/161.0", true],
  ["Firefox 161 on Windows",
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:161.0) Gecko/20100101 Firefox/161.0", true],
  ["Firefox 161 on Android", "Mozilla/5.0 (Android 16; Mobile; rv:161.0) Gecko/161.0 Firefox/161.0", true],
  ["Chrome on Linux",
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/146.0.0.0 Safari/537.36", true],
]) {
  test(`${browser} ${queries ? "is" : "is never"} asked for its output latency`, async () => {
    const { api, contexts, nodes, userActivation } = fakeBrowser();
    api.navigator.userAgent = userAgent;
    api.performance = { now: () => 750 };
    userActivation.hasBeenActive = true;
    const calls = [];
    const audio = new AudioOutput({
      api,
      onState() {},
      onDemand: (message) => calls.push(message),
    });
    audio.open(48_000, 2, 1, settings);
    audio.resume();
    const [context] = contexts;
    let latencyQueries = 0;
    Object.defineProperty(context, "outputLatency", {
      get() {
        latencyQueries += 1;
        return 0.2;
      },
    });
    context.getOutputTimestamp = () => {
      latencyQueries += 1;
      return { contextTime: 1.25, performanceTime: 625 };
    };
    context.load.resolve();
    context.start.resolve();
    await tick();

    nodes[0].port.receive(demand(1));
    assert.equal(latencyQueries, queries ? 1 : 0);
    assert.equal(calls.shift().outputDelay, queries ? 0.125 : 0.012 + 0.025 - 0.5);
    audio.close();
  });
}

test("pausing preserves queued PCM and resume renders the remaining tail once", async () => {
  const { api, contexts, nodes, userActivation } = fakeBrowser();
  userActivation.hasBeenActive = true;
  let demandCount = 0;
  const audio = new AudioOutput({
    api,
    onState() {},
    onDemand({ epoch }) {
      if (++demandCount === 1) {
        assert.equal(audio.write(epoch, Float32Array.of(1, 2, 3, 4, 5, 6)), true);
      }
    },
  });
  audio.open(1000, 2, 1, settings);
  audio.resume();
  contexts[0].load.resolve();
  contexts[0].start.resolve();
  await tick();
  const browserPort = nodes[0].port;
  const processor = new Processor(nodes[0].options);
  const deliverAudio = () => {
    for (const message of browserPort.messages.splice(0)) processor.port.receive(message);
  };
  const deliverDemands = () => {
    for (const message of processor.port.messages.splice(0)) browserPort.receive(message);
  };

  deliverAudio();
  render(processor, 1);
  deliverDemands();
  deliverAudio();
  assert.equal(audio.hasPendingFrames, true);
  assert.deepEqual(render(processor, 1), [[1], [2]]);
  audio.pause();
  deliverAudio();
  deliverDemands();
  deliverAudio();
  assert.deepEqual(render(processor, 200), [Array(200).fill(0), Array(200).fill(0)]);
  assert.deepEqual(processor.port.messages, []);
  assert.equal(demandCount, 1);
  assert.equal(audio.hasPendingFrames, true);

  audio.resume();
  deliverAudio();
  assert.deepEqual(render(processor, 3), [[3, 5, 0], [4, 6, 0]]);
  assert.equal(processor.port.messages[0].underrunFrames, 2);
  deliverDemands();
  deliverAudio();
  assert.equal(audio.hasPendingFrames, false);
  assert.equal(demandCount, 2);
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  audio.close();
});

async function connectSharedAudio(t, onDemand, queueMs = settings.queueMs) {
  const { api, contexts, nodes, userActivation } = fakeBrowser();
  api.SharedArrayBuffer = SharedArrayBuffer;
  api.crossOriginIsolated = true;
  userActivation.hasBeenActive = true;
  const audio = new AudioOutput({
    api,
    sharedMemory: true,
    onState() {},
    onDemand: (request) => onDemand(audio, request),
  });
  t.after(() => audio.close());
  assert.equal(audio.open(1000, 2, 1, { ...settings, queueMs }), true);
  assert.equal(audio.resume(), false);
  contexts[0].load.resolve();
  contexts[0].start.resolve();
  await tick();
  const node = nodes[0];
  assert.ok(node.options.processorOptions.sharedBuffer instanceof SharedArrayBuffer);
  const processor = new Processor(node.options);
  const deliverControls = () => {
    for (const message of node.port.messages.splice(0)) processor.port.receive(message);
  };
  const deliverDemands = () => {
    for (const message of processor.port.messages.splice(0)) node.port.receive(message);
  };
  deliverControls();
  return { audio, browserPort: node.port, processor, deliverControls, deliverDemands };
}

test("frame output selects shared audio only for an isolated page with a shared Wasm heap", async () => {
  for (const [isolated, Heap] of [
    [true, SharedArrayBuffer],
    [true, ArrayBuffer],
    [false, SharedArrayBuffer],
  ]) {
    const { api, contexts, nodes } = fakeBrowser();
    api.SharedArrayBuffer = SharedArrayBuffer;
    api.crossOriginIsolated = isolated;
    const output = createFrameOutputs({
      HEAPU8: new Uint8Array(new Heap(128)),
      _lux_web_audio_demand() {},
      _lux_web_audio_state() {},
    }, api);
    const invoke = (name, ...args) => output.invoke(FrameOutputOperation[name], ...args);
    const id = invoke("claim");
    assert.equal(invoke("createAudio", id, 9), true);
    assert.equal(output.openAudio(9, 1000, 2, 1, 2, 200), true);
    try {
      contexts[0].load.resolve();
      await tick();
      const { sharedBuffer } = nodes[0].options.processorOptions;
      assert.equal(sharedBuffer instanceof SharedArrayBuffer, isolated && Heap === SharedArrayBuffer);
    } finally {
      invoke("destroyAudio", 9);
    }
  }
});

test("the shared worklet renders interleaved samples through wraparound without replies", async (t) => {
  let next = 1;
  const { audio, browserPort, processor, deliverControls, deliverDemands } =
    await connectSharedAudio(t, (output, { epoch, framesWanted }) => {
      const samples = new Float32Array(2 * framesWanted);
      for (let frame = 0; frame < framesWanted; ++frame) {
        samples[2 * frame] = next;
        samples[2 * frame + 1] = -next;
        next += 1;
      }
      assert.equal(output.write(epoch, samples), true);
    });

  assert.deepEqual(render(processor, 1), [[0], [0]]);
  assert.equal(processor.port.messages.length, 1);
  assert.equal(processor.port.messages[0].framesWanted, 200);
  render(processor, 1);
  assert.equal(processor.port.messages.length, 1);
  deliverDemands();
  assert.deepEqual(browserPort.messages, []);
  assert.equal(audio.hasPendingFrames, true);

  audio.pause();
  deliverControls();
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  assert.deepEqual(processor.port.messages, []);
  audio.resume();
  deliverControls();

  for (let start = 1; start <= 1600; start += 160) {
    const frames = Array.from({ length: 160 }, (_, index) => start + index);
    assert.deepEqual(render(processor, frames.length), [frames, frames.map((value) => -value)]);
    const request = processor.port.messages[0];
    assert.equal(request.framesQueued, 40);
    assert.equal(request.underrunFrames, 2);
    deliverDemands();
    assert.deepEqual(browserPort.messages, []);
  }
});

test("the shared worklet plays on through a refill that arrives 90 ms late", async (t) => {
  const { processor, deliverDemands } =
    await connectSharedAudio(t, (output, { epoch, framesWanted }) => {
      assert.equal(output.write(epoch, new Float32Array(2 * framesWanted).fill(1)), true);
    });

  render(processor, 1);
  deliverDemands();
  render(processor, 101);
  assert.equal(processor.port.messages[0].framesQueued, 99);
  const [late] = render(processor, 90);
  assert.ok(late.every((value) => value === 1));
  deliverDemands();
  const [refilled] = render(processor, 100);
  assert.ok(refilled.every((value) => value === 1));
  assert.equal(processor.port.messages[0].underrunFrames, 1);
});

test("shared discard silences the old epoch and acknowledges empty demands without a reply", async (t) => {
  const demands = [];
  const { audio, browserPort, processor, deliverControls, deliverDemands } =
    await connectSharedAudio(t, (output, { epoch, underrunFrames }) => {
      demands.push([epoch, underrunFrames]);
      if (epoch === 1) assert.equal(output.write(epoch, Float32Array.of(1, 2, 3, 4)), true);
      if (epoch === 3 && underrunFrames === 2) {
        assert.equal(output.write(epoch, Float32Array.of(5, 6)), true);
      }
    });

  render(processor, 1);
  deliverDemands();
  assert.deepEqual(render(processor, 1), [[1], [2]]);
  assert.equal(processor.port.messages[0].epoch, 1);
  assert.equal(audio.hasPendingFrames, true);

  audio.discard(2);
  audio.discard(3);
  assert.equal(audio.hasPendingFrames, false);
  assert.equal(audio.write(1, Float32Array.of(9, 9)), true);
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  deliverDemands();
  assert.deepEqual(demands, [[1, 1]]);
  deliverControls();

  assert.deepEqual(render(processor, 1), [[0], [0]]);
  deliverDemands();
  assert.deepEqual(browserPort.messages, []);
  assert.deepEqual(render(processor, 1), [[0], [0]]);
  deliverDemands();
  assert.deepEqual(browserPort.messages, []);
  assert.deepEqual(demands, [[1, 1], [3, 1], [3, 2]]);
  assert.deepEqual(render(processor, 1), [[5], [6]]);
});

test("the shared ring holds the queue length and keeps its size across a discard", async (t) => {
  const { audio, processor, deliverControls, deliverDemands } =
    await connectSharedAudio(t, (output, { epoch, framesWanted }) => {
      assert.equal(output.write(epoch, new Float32Array(2 * framesWanted).fill(1)), true);
    }, 500);

  render(processor, 1);
  assert.equal(processor.port.messages[0].framesWanted, 500);
  deliverDemands();
  render(processor, 238);
  assert.deepEqual(processor.port.messages, []);
  render(processor, 1);
  assert.deepEqual(
    processor.port.messages.map(({ framesWanted, framesQueued }) => [framesWanted, framesQueued]),
    [[239, 261]],
  );

  audio.discard(2);
  deliverControls();
  processor.port.messages.length = 0;
  render(processor, 1);
  assert.deepEqual(
    processor.port.messages.map(({ epoch, framesWanted }) => [epoch, framesWanted]),
    [[2, 500]],
  );
});
