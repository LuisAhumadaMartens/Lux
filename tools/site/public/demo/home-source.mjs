export function requiresManagedMediaSource(api = globalThis) {
  return typeof api.MediaSource !== "function" && typeof api.ManagedMediaSource === "function";
}

export function homeSource(base, api = globalThis) {
  if (requiresManagedMediaSource(api)) {
    return { url: new URL("./media/av-markers/index.m3u8", base).href, outputPath: null };
  }
  return { url: new URL("./media/vp8-vorbis.webm", base).href, outputPath: "webcodecs" };
}
