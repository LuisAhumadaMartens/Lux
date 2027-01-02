import { AD_HOST, vast, vastPod, vastWrapper, vmap } from "./ad-matrix.mjs";

export const goldenEventTypes = Object.freeze([
  "adbreakstart", "adstart", "adquartile", "adskippablestatechange", "adskip", "adclick", "adcomplete", "adpause",
  "adresume", "adbreakend", "alladscompleted", "aderror",
]);

export const goldenTags = Object.freeze([
  Object.freeze({ id: "skippable", title: "a skipped pre-roll", ends: "alladscompleted", skips: true }),
  Object.freeze({ id: "linear", title: "a pre-roll that plays to its end", ends: "alladscompleted" }),
  Object.freeze({ id: "vmap", title: "a VMAP pre-roll, mid-roll and post-roll", ends: "alladscompleted" }),
  Object.freeze({ id: "wrapper", title: "a wrapper that redirects to an inline ad", ends: "alladscompleted" }),
  Object.freeze({ id: "pod", title: "a pod of three ads", ends: "alladscompleted" }),
  Object.freeze({ id: "empty", title: "a tag that returns no ad", ends: "aderror" }),
]);

const shortAdsOf = ({ shortAd, adType }) => (name) => ({ id: name, media: shortAd, type: adType, duration: 2 });

export function goldenRedirects(id, files) {
  return id === "wrapper" ? { "/inline": vast(shortAdsOf(files)("preroll")) } : {};
}

export function goldenResponse(id, { media, shortAd, adType }) {
  const short = shortAdsOf({ shortAd, adType });
  switch (id) {
    case "skippable":
      return vast({ id: "preroll", media, type: adType, duration: 8, skipAfter: 1 });
    case "linear":
      return vast(short("preroll"));
    case "vmap":
      return vmap([
        { offset: 0, ad: short("preroll") }, { offset: 3, ad: short("midroll") },
        { offset: "end", ad: short("postroll") },
      ]);
    case "wrapper":
      return vastWrapper({ id: "wrapper", adTagUrl: `${AD_HOST}/inline` });
    case "pod":
      return vastPod(["pod-first", "pod-middle", "pod-last"].map(short));
    case "empty":
      return "<?xml version=\"1.0\" encoding=\"UTF-8\"?><VAST version=\"3.0\"/>";
    default:
      throw new RangeError(`Unknown golden tag: ${id}`);
  }
}

export function describeEvent({ type, detail = {} }) {
  const parts = [type];
  if (detail.breakId) {
    parts.push(detail.breakId);
  }
  if (detail.adId) {
    parts.push(detail.adId, `${detail.podPosition}/${detail.podSize}`);
  }
  if (type === "adquartile") {
    parts.push(`quartile=${detail.quartile}`);
  }
  if (type === "adskippablestatechange") {
    parts.push(`skippable=${detail.skippable}`);
  }
  return parts.join(" ");
}

export function eventSequence({ cuePoints, events, skips = false }) {
  const lines = cuePoints.length > 0 ? [`adsloaded cues=${cuePoints.join(",")}`] : [];
  for (const line of events.filter(({ type }) => !skips || type !== "adquartile").map(describeEvent)) {
    if (line !== lines.at(-1)) {
      lines.push(line);
    }
  }
  return lines;
}

export function requestTally(paths) {
  const counts = new Map();
  for (const path of paths) {
    counts.set(path, (counts.get(path) ?? 0) + 1);
  }
  return Object.fromEntries([...counts].sort(([a], [b]) => a.localeCompare(b, "en")));
}
