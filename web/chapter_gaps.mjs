const THIN_GAP_PX = 3;
const GAP_PX = 4;
const THIN_LINE_PX = 5;
const AD_CLEARANCE_PX = 16;
const TITLE_WIDTH_PX = 148;
const MINIMAL_WIDTH_PX = 240;
const AD_DOT_AWAKE_PX = 9;
const AD_DOT_GROWTH_PX = 1;
const AD_DOT_GAP_PX = 2.5;
const TV_SCALE = 1.5;

export const CHAPTER_GAPS_STYLE = `.seekbar[data-chapter-gaps] .track {
  mask-image: var(--chapter-gaps);
}
.root[data-progress-states] .seekbar[data-ad-dots][data-chapter-gaps] .track {
  mask-image: var(--ad-gaps, linear-gradient(currentcolor, currentcolor)), var(--chapter-gaps);
  mask-composite: intersect;
}
.root[data-width-minimal] .seekbar[data-chapter-gaps] .track {
  mask-image: none;
}
.scrub-chapter {
  display: block;
  max-width: var(--chapter-title-width);
  overflow: hidden;
  font-weight: 700;
  text-overflow: ellipsis;
  white-space: nowrap;
  unicode-bidi: plaintext;
}`;

export function chapterGapWidth(restHeight, { tv = false } = {}) {
  return (restHeight <= THIN_LINE_PX ? THIN_GAP_PX : GAP_PX) * (tv ? TV_SCALE : 1);
}

export function chaptersDrawn({ segments, live, ad, width }) {
  return segments === "chapters" && !live && !ad && width >= MINIMAL_WIDTH_PX;
}

export function adClearSpaces(markers, { start, end, width, position, dots, edge, awakeHeight, tv = false }) {
  const length = end - start;
  if (length <= 0) return [];
  const scale = tv ? TV_SCALE : 1;
  const dot = Math.max(AD_DOT_AWAKE_PX, awakeHeight + AD_DOT_GROWTH_PX) * scale;
  const reach = dot * (edge ? 0.75 : 0.5) + AD_DOT_GAP_PX;
  return markers
    .filter((marker) => marker.style === "highlight" && !marker.played && (!dots || marker.start_us > position)
      && marker.start_us <= end && marker.start_us + marker.duration_us >= start)
    .map((marker) => {
      const from = Math.max(marker.start_us - start, 0) / length * width;
      if (dots) return { start: from - reach, end: from + reach };
      const to = Math.min(marker.start_us + marker.duration_us - start, length) / length * width;
      return { start: from, end: Math.max(to, from) };
    });
}

export function chapterGaps(chapters, { start, end, width, gap, clear = [] }) {
  const length = end - start;
  if (length <= 0 || width <= 0) return [];
  const edges = [...new Set(chapters.flatMap((chapter) => [chapter.start_us, chapter.end_us]))]
    .filter((time) => time > start && time < end)
    .sort((a, b) => a - b);
  return edges
    .map((time) => {
      const centre = (time - start) / length * width;
      return { time, start: centre - gap / 2, end: centre + gap / 2 };
    })
    .filter((cut) => !clear.some((space) => cut.start < space.end + AD_CLEARANCE_PX
      && cut.end > space.start - AD_CLEARANCE_PX));
}

export function chapterMask(gaps, { width, gap, rtl = false }) {
  if (gaps.length === 0 || width <= 0) return null;
  const half = gap / 2;
  const stops = ["#000 0"];
  const places = gaps
    .map(({ start, end }) => (rtl ? width - (start + end) / 2 : (start + end) / 2) / width * 100)
    .sort((a, b) => a - b);
  for (const place of places) {
    const at = Math.round(place * 1e4) / 1e4;
    stops.push(`#000 calc(${at}% - ${half}px)`, `transparent calc(${at}% - ${half}px)`,
      `transparent calc(${at}% + ${half}px)`, `#000 calc(${at}% + ${half}px)`);
  }
  stops.push("#000 100%");
  return `linear-gradient(to right, ${stops.join(", ")})`;
}

export function chapterTitleAt(chapters, position) {
  const chapter = chapters.find(({ start_us: start, end_us: end }) => position >= start && position < end);
  return chapter?.title ?? "";
}

export function labelChapter(node, title, document) {
  node.querySelector(":scope > .scrub-chapter")?.remove();
  if (title === "") return;
  const label = document.createElement("b");
  label.setAttribute("class", "scrub-chapter");
  label.setAttribute("dir", "auto");
  label.style.setProperty("--chapter-title-width", `${TITLE_WIDTH_PX}px`);
  label.textContent = title;
  node.prepend(label);
}
