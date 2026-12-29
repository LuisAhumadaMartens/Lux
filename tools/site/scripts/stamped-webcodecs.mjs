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
