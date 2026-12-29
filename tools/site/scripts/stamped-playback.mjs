import assert from "node:assert/strict";

const vp9 = "vp09.00.10.08";
const vp9TrackCodec = `${vp9}.01.02.02.02.00`;
const opusDescription = "4f707573486561640102380180bb0000000000";

export const stampedClips = [
  {
    format: "VP9 and Opus in WebM", source: "/progressive/stamped_vp9_opus.webm",
    video: vp9, trackVideo: vp9TrackCodec, videoBitrate: 222864, audio: "opus", audioDescription: opusDescription,
  },
  {
    format: "AV1 and Opus in WebM", source: "/progressive/stamped_av1_opus.webm",
    video: "av01.0.00M.08", videoBitrate: 296216, audio: "opus", audioDescription: opusDescription,
  },
  {
    format: "VP9 and Opus in Matroska", source: "/progressive/stamped_vp9_opus.mkv",
    video: vp9, trackVideo: vp9TrackCodec, videoBitrate: 222864, audio: "opus", audioDescription: opusDescription,
  },
  {
    format: "H.264 and AAC in Matroska", source: "/progressive/stamped_h264_aac.mkv",
    video: "avc1.64000b", videoBitrate: 181308, audio: "mp4a.40.2",
    videoDescription: "0164000bffe100186764000bacd943046c0440000003004000000c83c50a658001000668ebe08cb22cfdf8f800",
    audioDescription: "119056e500",
  },
];

export async function probeStampedPlayback({
  video, trackVideo = video, videoBitrate, audio, videoDescription, audioDescription,
}) {
  const { mediaSourceSupports } = await import("/web/media_source_driver.mjs");
  const toBytes = (hex) => hex === undefined ? undefined : Uint8Array.from(hex.match(/../g), (byte) => parseInt(byte, 16));
  const rejects = (supported) => [!supported[0] && video, !supported[1] && audio].filter(Boolean);
  const videoType = `video/mp4; codecs="${trackVideo}"`;
  const claimed = mediaSourceSupports(globalThis, "auto", videoType);
  const av1 = video.startsWith("av01.");
  let decodingSupported;
  if ((claimed || av1) && typeof navigator.mediaCapabilities?.decodingInfo === "function") {
    const result = await navigator.mediaCapabilities.decodingInfo({
      type: "media-source",
      video: { contentType: videoType, width: 192, height: 128, framerate: 25, bitrate: videoBitrate },
    }).catch(() => null);
    decodingSupported = result?.supported;
  }
  const mseVideo = claimed && (decodingSupported ?? true);
  const decodingDenied = av1 && decodingSupported === false;
  const paths = [["mse", rejects([
    mseVideo,
    mediaSourceSupports(globalThis, "auto", `audio/mp4; codecs="${audio}"`),
  ])]];
  const deviceRequiresMse = typeof globalThis.MediaSource !== "function" &&
    typeof globalThis.ManagedMediaSource === "function";
  if (!deviceRequiresMse) {
    const supports = async (decoder, config) => {
      if (typeof decoder?.isConfigSupported !== "function") return false;
      try {
        return (await decoder.isConfigSupported(config)).supported;
      } catch {
        return false;
      }
    };
    const supported = await Promise.all([
      supports(globalThis.VideoDecoder, {
        codec: trackVideo, codedWidth: 192, codedHeight: 128, description: toBytes(videoDescription),
      }),
      supports(globalThis.AudioDecoder, {
        codec: audio, sampleRate: 48000, numberOfChannels: 2, description: toBytes(audioDescription),
      }),
    ]);
    paths.push(["webcodecs", rejects(supported)]);
  }
  const supportedPaths = paths.filter(([, unsupported]) => unsupported.length === 0).map(([path]) => path);
  const unsupportedCodecs = supportedPaths.length === 0 ? [...new Set(paths.flatMap(([, codecs]) => codecs))] : [];
  return { supportedPaths, unsupportedCodecs, decodingDenied, deviceRequiresMse };
}

export function observeStampedPlayback() {
  const { element } = globalThis.fixture;
  globalThis.fixture.drawnFrames = 0;
  const gl = globalThis.WebGL2RenderingContext?.prototype;
  if (gl !== undefined && typeof globalThis.VideoFrame === "function") {
    const upload = gl.texImage2D;
    gl.texImage2D = function (...args) {
      const result = upload.apply(this, args);
      if (this.canvas === element.canvasElement && args.at(-1) instanceof globalThis.VideoFrame) {
        globalThis.fixture.drawnFrames += 1;
      }
      return result;
    };
  }
}

export function stampedPlaybackFinished() {
  const { element, player, errors } = globalThis.fixture;
  return player.ended || Boolean(player.error || element.videoElement.error || errors.length);
}

export function readStampedPlayback() {
  const { element, player, errors, playbackEvents, outputLogs, drawnFrames } = globalThis.fixture;
  const video = element.videoElement;
  return {
    outputPath: player.committedOutput,
    outputLogs,
    events: playbackEvents,
    errors,
    error: player.error?.message ?? video.error?.message ?? null,
    ended: player.ended,
    time: player.currentTime,
    duration: player.duration,
    onMediaSource: video.currentSrc.startsWith("blob:"),
    mediaFrames: video.getVideoPlaybackQuality().totalVideoFrames,
    canvasFrames: drawnFrames,
    canvasShown: !element.canvasElement.hidden,
  };
}

export function assertStampedPlayback(state, { supportedPaths }) {
  const detail = JSON.stringify(state);
  assert.deepEqual([state.error, state.errors], [null, []], detail);
  assert.ok(supportedPaths.includes(state.outputPath), detail);
  assert.ok(state.outputLogs.some((log) => log.startsWith(`web_output_selected path=${state.outputPath} reason=`)), detail);
  assert.deepEqual(state.events, ["playing", "ended"], detail);
  assert.equal(state.ended, true, detail);
  assert.ok(Math.abs(state.duration - 2) < 0.12 && Math.abs(state.time - state.duration) < 0.12, detail);
  if (state.outputPath === "mse") {
    assert.ok(state.onMediaSource && state.mediaFrames > 0, detail);
  } else {
    assert.ok(state.canvasShown && state.canvasFrames > 0, detail);
  }
}

export function assertStampedRefusal(state) {
  assert.deepEqual([state.error, state.errors, state.ended],
    ["LUX-4001: Codec is unsupported", [], false], JSON.stringify(state));
}
