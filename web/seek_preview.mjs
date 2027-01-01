const TV_SCALE = 1.5;

export const SEEK_PREVIEW = Object.freeze({
  textPx: 12,
  nameWeight: 650,
  nameWidthPx: 148,
  nameGapPx: 1,
  abovePx: 14,
  aboveFingerPx: 34,
  aboveEdgePx: 50,
  aboveEdgeFingerPx: 57,
  endClearancePx: 60,
  fingerEndClearancePx: 80,
  fadeMs: 120,
  captionGapPx: 6,
  fingerCaptionWidthPx: 480,
  markReachPx: 4.5,
  ink: "#fff",
  shadow: "0 1px 3px #000",
  adInk: "#ffc83d",
  image: Object.freeze({ widthPx: 120, aspect: 16 / 9, radiusPx: 10, borderPx: 1.5, gapPx: 5 }),
});

export const SEEK_PREVIEW_STYLE = `.scrub-time {
  position: absolute;
  left: var(--seek-preview-left);
  bottom: var(--seek-preview-bottom);
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: var(--seek-preview-name-gap);
  transform: translateX(-50%);
  color: var(--seek-preview-ink);
  font-size: var(--seek-preview-text);
  line-height: normal;
  font-variant-numeric: tabular-nums;
  text-shadow: var(--seek-preview-shadow);
  white-space: nowrap;
  pointer-events: none;
  opacity: 1;
  transition: opacity var(--seek-preview-fade) linear, display var(--seek-preview-fade) allow-discrete;
}
.scrub-time[hidden] {
  display: none;
  opacity: 0;
}
@starting-style {
  .scrub-time:not([hidden]) {
    opacity: 0;
  }
}
.scrub-time .scrub-chapter {
  font-weight: var(--seek-preview-name-weight);
}
.scrub-ad {
  color: var(--seek-preview-ad-ink);
  font-weight: 700;
}
.root[data-preview-hides-captions] .captions {
  visibility: hidden;
}`;

export function seekPreviewScale({ tv = false } = {}) {
  return tv ? TV_SCALE : 1;
}

export function seekPreviewLeft(fraction, { width, rtl = false, tv = false, finger = false }) {
  if (!(width > 0)) return 0;
  const reach = (finger ? SEEK_PREVIEW.fingerEndClearancePx : SEEK_PREVIEW.endClearancePx) * seekPreviewScale({ tv });
  const visual = (rtl ? 1 - fraction : fraction) * width;
  if (width <= reach * 2) return width / 2;
  return Math.min(Math.max(visual, reach), width - reach);
}

function seekPreviewAbove({ finger, edge }) {
  if (edge) return finger ? SEEK_PREVIEW.aboveEdgeFingerPx : SEEK_PREVIEW.aboveEdgePx;
  return finger ? SEEK_PREVIEW.aboveFingerPx : SEEK_PREVIEW.abovePx;
}

export function seekPreviewBottom({ seekbarBottom, lineTop, tv = false, finger = false, edge = false }) {
  return seekbarBottom - lineTop + seekPreviewAbove({ finger, edge }) * seekPreviewScale({ tv });
}

export function adMarkAt(markers, { position, playhead, start, end, width }) {
  const length = end - start;
  if (!(length > 0) || !(width > 0)) return false;
  const reach = SEEK_PREVIEW.markReachPx / width * length;
  return markers.some((marker) => !marker.played
    && playhead < marker.start_us + Math.max(marker.duration_us ?? 0, 0)
    && position >= marker.start_us - reach
    && position <= marker.start_us + Math.max(marker.duration_us ?? 0, 0) + reach);
}

export function hidesCaptionsWhileDragging({ finger, width }) {
  return finger && width < SEEK_PREVIEW.fingerCaptionWidthPx;
}

export function captionClearance(box) {
  if (box === null || !(box.width > 0) || !(box.height > 0)) return null;
  const gap = SEEK_PREVIEW.captionGapPx;
  return { left: box.left - gap, top: box.top - gap, width: box.width + 2 * gap, height: box.height + 2 * gap };
}

export function placeSeekPreview(node, { left, bottom, tv = false, reducedMotion = false }) {
  const scale = seekPreviewScale({ tv });
  node.style.setProperty("--seek-preview-left", `${left}px`);
  node.style.setProperty("--seek-preview-bottom", `${bottom}px`);
  node.style.setProperty("--seek-preview-text", `${SEEK_PREVIEW.textPx * scale}px`);
  node.style.setProperty("--seek-preview-name-gap", `${SEEK_PREVIEW.nameGapPx * scale}px`);
  node.style.setProperty("--seek-preview-name-weight", String(SEEK_PREVIEW.nameWeight));
  node.style.setProperty("--seek-preview-ink", SEEK_PREVIEW.ink);
  node.style.setProperty("--seek-preview-shadow", SEEK_PREVIEW.shadow);
  node.style.setProperty("--seek-preview-ad-ink", SEEK_PREVIEW.adInk);
  node.style.setProperty("--seek-preview-fade", reducedMotion ? "0s" : `${SEEK_PREVIEW.fadeMs}ms`);
}

export function writeSeekPreview(node, { time, ad = "" }, document) {
  let clock = node.querySelector(":scope > .scrub-clock");
  if (clock === null) {
    clock = document.createElement("span");
    clock.setAttribute("class", "scrub-clock");
    node.replaceChildren(clock);
  }
  const mark = ad === "" ? [] : [Object.assign(document.createElement("b"), { className: "scrub-ad", textContent: ad })];
  clock.replaceChildren(document.createTextNode(ad === "" ? time : `${time} `), ...mark);
}
