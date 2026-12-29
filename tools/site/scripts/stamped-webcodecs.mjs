export const stampedWebCodecsClips = [
  { format: "AV1 progressive MP4", source: "/stamped.mp4" },
  {
    format: "VP9 and Opus in WebM", source: "/progressive/stamped_vp9_opus.webm",
    video: "vp09.00.10.08", audio: "opus",
  },
  {
    format: "AV1 and Opus in WebM", source: "/progressive/stamped_av1_opus.webm",
    video: "av01.0.00M.08", audio: "opus",
  },
  {
    format: "VP9 and Opus in Matroska", source: "/progressive/stamped_vp9_opus.mkv",
    video: "vp09.00.10.08", audio: "opus",
  },
  {
    format: "H.264 and AAC in Matroska", source: "/progressive/stamped_h264_aac.mkv",
    video: "avc1.64000b", audio: "mp4a.40.2",
  },
];

export const webCodecsDecodes = (page, clip) => page.evaluate(async ({
  video, codedWidth, codedHeight, audio, sampleRate = 48000, numberOfChannels = 2, audioDescription,
}) => {
  if (typeof globalThis.VideoDecoder !== "function" || typeof globalThis.AudioDecoder !== "function") {
    return false;
  }
  const answers = await Promise.all([
    video === undefined ? { supported: true }
      : VideoDecoder.isConfigSupported({ codec: video, codedWidth, codedHeight }),
    audio === undefined ? { supported: true }
      : AudioDecoder.isConfigSupported({
        codec: audio, sampleRate, numberOfChannels,
        description: audioDescription === undefined ? undefined : Uint8Array.from(audioDescription),
      }),
  ]);
  return answers.every(({ supported }) => supported);
}, clip);
