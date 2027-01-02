import { stampedClips } from "./stamped-playback.mjs";

export const stampedWebCodecsClips = [
  { format: "AV1 progressive MP4", source: "/stamped.mp4", video: "av01.0.00M.08" },
  ...stampedClips,
];

export async function probeWebCodecs({
  video, trackVideo = video, codedWidth = 192, codedHeight = 128, videoDescription,
  audio, sampleRate = 48000, numberOfChannels = 2, audioDescription,
}) {
  const bytes = (description) => typeof description === "string"
    ? Uint8Array.from(description.match(/../g), (byte) => parseInt(byte, 16))
    : description && Uint8Array.from(description);
  const supports = async (decoder, config) => {
    if (typeof decoder?.isConfigSupported !== "function") return false;
    try {
      return (await decoder.isConfigSupported(config)).supported;
    } catch {
      return false;
    }
  };
  const answers = await Promise.all([
    supports(globalThis.VideoDecoder, {
      codec: trackVideo, codedWidth, codedHeight, description: bytes(videoDescription),
    }),
    audio === undefined ? true
      : supports(globalThis.AudioDecoder, {
        codec: audio, sampleRate, numberOfChannels, description: bytes(audioDescription),
      }),
  ]);
  return [video, audio].filter((_, index) => !answers[index]);
}

export const unsupportedWebCodecs = (page, clip) => page.evaluate(probeWebCodecs, clip);

export function observeWebCodecsStartup(hold) {
  const gate = Promise.withResolvers();
  const contexts = [];
  const history = [];
  const counts = { decoded: 0, presented: 0, demands: 0, animationFrames: 0 };
  let lastTimestamp = null;
  let held = false;
  let released = false;
  let hidden = false;
  let presentedAtHide = null;
  const record = (event, value) => {
    if (history.length < 40) {
      history.push({
        event, value, at: Math.round(performance.now()), audioTime: contexts.at(-1)?.currentTime,
      });
    }
  };
  const defer = (stage, run) => {
    if (stage !== hold || released) return run();
    held = true;
    return gate.promise.then(run);
  };
  const requestFrame = globalThis.requestAnimationFrame.bind(globalThis);
  const tick = () => {
    counts.animationFrames += 1;
    requestFrame(tick);
  };
  requestFrame(tick);
  if (hold === "animation frame") {
    Object.defineProperty(document, "visibilityState", {
      get: () => hidden ? "hidden" : "visible",
    });
    globalThis.requestAnimationFrame = (callback) => requestFrame((time) => {
      if (hidden) void defer("animation frame", () => callback(time));
      else callback(time);
    });
  }
  document.addEventListener("visibilitychange", () => record("visibility", document.visibilityState));
  document.addEventListener("click", (event) => {
    if (!event.isTrusted) return;
    const path = event.composedPath();
    const hitPlay = path.some((node) => node.dataset?.control === "play_pause");
    const hitSeek = path.some((node) => node.classList?.contains("seekbar"));
    record("click", hitPlay ? "play button" : hitSeek ? "seek bar" : "other");
    if (hitPlay && hold === "animation frame" && !released) {
      hidden = true;
      presentedAtHide = counts.presented;
      document.dispatchEvent(new Event("visibilitychange"));
    }
  }, { capture: true });

  const AudioContext = globalThis.AudioContext;
  globalThis.AudioContext = class extends AudioContext {
    constructor(options) {
      super(options);
      contexts.push(this);
      record("audio created", this.state);
      this.addEventListener("statechange", () => record("audio state", this.state));
      if (hold === "worklet module") {
        const addModule = this.audioWorklet.addModule.bind(this.audioWorklet);
        this.audioWorklet.addModule = (...args) => defer("worklet module", () => addModule(...args));
      }
    }

    resume() {
      record("audio resume", this.state);
      const resumed = super.resume();
      void resumed.then(() => record("audio resumed", this.state), () => record("audio rejected"));
      return hold === "audio resume" ? resumed.then(() => defer("audio resume", () => {})) : resumed;
    }

    get currentTime() {
      return hold === "audio clock" && !released ? 0 : super.currentTime;
    }
  };
  const AudioWorkletNode = globalThis.AudioWorkletNode;
  globalThis.AudioWorkletNode = class extends AudioWorkletNode {
    constructor(...args) {
      super(...args);
      this.port.addEventListener("message", ({ data }) => {
        if (data?.type === "demand" && counts.demands++ === 0) record("first demand");
      });
      if (hold === "worklet demand") {
        const onMessage = Object.getOwnPropertyDescriptor(MessagePort.prototype, "onmessage");
        Object.defineProperty(this.port, "onmessage", {
          set: (listener) => {
            const callback = typeof listener === "function" ? (event) => {
              void defer("worklet demand", () => listener.call(this.port, event));
            } : listener;
            onMessage.set.call(this.port, callback);
          },
        });
      }
    }
  };
  const VideoDecoder = globalThis.VideoDecoder;
  globalThis.VideoDecoder = class extends VideoDecoder {
    constructor(init) {
      super({
        ...init,
        output(frame) {
          if (counts.decoded++ === 0) record("first decoded");
          void defer("decoded frame", () => init.output(frame));
        },
      });
    }
  };

  globalThis.webCodecsStartup = {
    attach(element, player) {
      const canvas = element.canvasElement;
      canvas.setAttribute("data-lux-frames", "");
      canvas.addEventListener("luxframedrawn", ({ detail }) => {
        if (counts.presented++ === 0) record("first presented");
        lastTimestamp = detail.frame.timestamp;
      });
      for (const event of ["loadedmetadata", "play", "waiting", "playing", "pause", "ended", "error"]) {
        player.addEventListener(event, () => record(event));
      }
    },
    inspect() {
      return {
        ...counts, lastTimestamp, held, history, presentedAtHide, visibility: document.visibilityState,
        audio: contexts.map(({ state, currentTime }) => ({ state, currentTime })),
      };
    },
    release() {
      released = true;
      if (hidden) {
        hidden = false;
        document.dispatchEvent(new Event("visibilitychange"));
      }
      gate.resolve();
    },
  };
}
