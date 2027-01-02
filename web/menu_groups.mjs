const BARS = "menu.quality";
const PANEL_MENU = '.menu[data-menu-style="panel"]';
const CHOICE = '[role="menuitemradio"]';

export const GROUP_SIZES = Object.freeze({
  "bars-height": 62, "bars-gap": 4, "bar-text": 11, "bar-step": 7, "bar-base": 6, "bar-corner": 6, "bar-focus-corner": 9,
  "now-top": 6, "now-end": 2, "now-gap": 8, "now-text": 11.5, "pill-y": 5, "pill-x": 11, "pill-text": 12.5, "pill-row": 0,
  "segment-picture": 6, "segment-top": 2, "segment-end": 8, "segment-label": 11.5, "segment-label-gap": 5,
  "segment-corner": 10, "segment-inset": 2, "segment-text": 12.5, "choice-y": 4, "choice-x": 8, "choice-corner": 8,
});

export const GROUP_TOUCH_SIZES = Object.freeze({
  "bars-height": 78, "pill-y": 11, "pill-x": 14, "pill-row": 44, "choice-y": 13,
});

export const GROUP_COLOURS = Object.freeze({
  "--menu-bar-fill": "rgb(255 255 255 / 20%)",
  "--menu-bar-playing": "rgb(255 255 255 / 55%)",
  "--menu-bar-remote": "rgb(255 255 255 / 60%)",
  "--menu-segment-fill": "rgb(255 255 255 / 10%)",
  "--menu-segment-remote": "rgb(255 255 255 / 30%)",
  "--menu-pill-fill": "rgb(255 255 255 / 14%)",
  "--menu-pill-remote": "rgb(255 255 255 / 26%)",
});

export const MENU_GROUPS_STYLE = `${PANEL_MENU} :is(.menu-segment, .menu-bars, .menu-now) {
  list-style: none;
  padding-inline: var(--menu-row-x);
}
${PANEL_MENU} :is(.menu-segment, .menu-bars, .menu-now) ${CHOICE} {
  justify-content: center;
  gap: 0;
  min-height: 0;
  text-align: center;
  white-space: nowrap;
}
${PANEL_MENU} .menu-segment {
  padding-block: var(--menu-segment-top) var(--menu-segment-end);
}
${PANEL_MENU} .menu-segment[data-group="menu.picture"] {
  padding-block: var(--menu-segment-picture);
}
.menu-segment-label {
  display: block;
  margin-bottom: var(--menu-segment-label-gap);
  font-size: var(--menu-segment-label);
  opacity: .68;
}
.menu-segment-choices {
  display: flex;
  gap: var(--menu-segment-inset);
  padding: var(--menu-segment-inset);
  border-radius: var(--menu-segment-corner);
  background: var(--menu-segment-fill);
}
.root ${PANEL_MENU} .menu-segment ${CHOICE} {
  flex: 1 1 0;
  padding: var(--menu-choice-y) var(--menu-choice-x);
  border-radius: var(--menu-choice-corner);
  font-size: var(--menu-segment-text);
  font-weight: inherit;
}
.root ${PANEL_MENU} :is(.menu-segment ${CHOICE}, .menu-pill)[aria-checked="true"] {
  background: var(--menu-focus-fill);
  color: var(--menu-focus-ink);
}
${PANEL_MENU} .menu-bars > [role="group"] {
  display: flex;
  align-items: flex-end;
  gap: var(--menu-bars-gap);
  height: var(--menu-bars-height);
}
.root ${PANEL_MENU} .menu-bars ${CHOICE} {
  flex: 1 1 0;
  flex-direction: column;
  align-items: stretch;
  justify-content: flex-end;
  gap: var(--menu-bars-gap);
  height: 100%;
  padding: 0;
  border-radius: var(--menu-bar-corner);
  background: transparent;
  font-size: var(--menu-bar-text);
  font-weight: inherit;
}
${PANEL_MENU} .menu-bars ${CHOICE}::before {
  content: "";
  display: block;
  height: calc(var(--menu-bar-rank) * var(--menu-bar-step) + var(--menu-bar-base));
  border-radius: var(--menu-bar-corner);
  background: var(--menu-bar-fill);
}
${PANEL_MENU} .menu-bars ${CHOICE}[aria-checked="true"]::before {
  background: var(--lux-player-seekbar-played);
}
${PANEL_MENU} .menu-bars ${CHOICE}[data-playing]::before {
  background: var(--menu-bar-playing);
}
${PANEL_MENU} .menu-now {
  display: flex;
  align-items: center;
  gap: var(--menu-now-gap);
  padding-block: var(--menu-now-top) var(--menu-now-end);
}
.root ${PANEL_MENU} .menu-pill {
  flex: none;
  min-height: var(--menu-pill-row);
  padding: var(--menu-pill-y) var(--menu-pill-x);
  border-radius: var(--lux-radius-pill);
  background: var(--menu-pill-fill);
  font-size: var(--menu-pill-text);
  font-weight: inherit;
}
.menu-now-line {
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
  font-size: var(--menu-now-text);
  opacity: .7;
}
.root[data-layout="tv"] ${PANEL_MENU} :is(.menu-segment ${CHOICE}, .menu-pill)[aria-checked="true"]:not([data-highlighted]) {
  color: inherit;
}
.root[data-layout="tv"] ${PANEL_MENU} .menu-segment ${CHOICE}[aria-checked="true"]:not([data-highlighted]) {
  background: var(--menu-segment-remote);
}
.root[data-layout="tv"] ${PANEL_MENU} .menu-pill[aria-checked="true"]:not([data-highlighted]) {
  background: var(--menu-pill-remote);
}
.root[data-layout="tv"] ${PANEL_MENU} :is(.menu-segment ${CHOICE}, .menu-pill)[data-highlighted] {
  background: var(--menu-focus-fill);
  color: var(--menu-focus-ink);
}
.root[data-layout="tv"] ${PANEL_MENU} .menu-bars ${CHOICE}[aria-checked="true"]:not([data-highlighted])::before {
  background: var(--menu-bar-remote);
}
.root[data-layout="tv"] ${PANEL_MENU} .menu-bars ${CHOICE}[data-highlighted] {
  border-radius: var(--menu-bar-focus-corner);
  background: var(--menu-focus-fill);
  color: var(--menu-focus-ink);
}
.root[data-layout="tv"] ${PANEL_MENU} .menu-bars ${CHOICE}[data-highlighted]::before {
  background: var(--menu-focus-ink);
}`;

const HEIGHT_4K = 2160;
const BITS_PER_MEGABIT = 1_000_000;
const CODECS = Object.freeze({ h264: "H.264", hevc: "HEVC", av1: "AV1", vp9: "VP9" });

export const megabitsText = (bitsPerSecond) => bitsPerSecond > 0
  ? `${(bitsPerSecond / BITS_PER_MEGABIT).toFixed(1)} Mbit/s` : undefined;

export function playingText(video) {
  if (video === undefined) return "";
  const picture = [video.height > 0 ? `${video.height}p` : "", video.range === "sdr" ? "SDR" : "HDR"]
    .filter((part) => part !== "").join(" ");
  return [picture, CODECS[video.codec], megabitsText(video.bitrate_bps)].filter(Boolean).join(", ");
}

export const barText = (video, label) => video?.height === HEIGHT_4K ? "4K" : video?.height > 0 ? String(video.height) : label;

const make = (name, properties) => {
  const node = document.createElement(name);
  for (const [key, value] of Object.entries(properties)) node.setAttribute(key, value);
  return node;
};

const asChoice = (item) => {
  const choice = make("div", {});
  for (const { name, value } of item.attributes) choice.setAttribute(name, value);
  choice.append(...[...item.childNodes].filter((child) => !child.matches?.(".icon")));
  return choice;
};

function barsRows(items, nodes, title, automatic, nowLine) {
  const playing = automatic?.node.selected ? automatic.node.video?.height : undefined;
  const bars = items.map((item, index) => {
    const bar = asChoice(item);
    const { video } = nodes[index];
    bar.textContent = barText(video, item.textContent);
    bar.setAttribute("aria-label", nodes[index].label);
    bar.style.setProperty("--menu-bar-rank", String(index + 1));
    bar.toggleAttribute("data-playing", playing !== undefined && video?.height === playing);
    return bar;
  });
  const group = make("div", { role: "group", "aria-label": title });
  group.append(...bars);
  const chart = make("li", { role: "none", class: "menu-bars" });
  chart.append(group);
  if (automatic === undefined) return [chart];
  const pill = asChoice(automatic.item);
  pill.className = "menu-pill";
  pill.textContent = automatic.node.label;
  const line = make("span", { class: "menu-now-line" });
  line.textContent = nowLine;
  const now = make("li", { role: "none", class: "menu-now" });
  now.append(pill, line);
  return [chart, now];
}

function segmentRow(items, group, title, divided) {
  const label = make("span", { class: "menu-segment-label", "aria-hidden": "true" });
  label.textContent = title;
  const choices = make("div", { role: "group", "aria-label": title, class: "menu-segment-choices" });
  choices.append(...items.map(asChoice));
  const row = make("li", { role: "none", class: "menu-segment", "data-group": group });
  if (divided) row.setAttribute("data-break", "");
  row.append(label, choices);
  return row;
}

export function groupedRows(items, nodes, { title, nowLine }) {
  const barred = nodes.some((node) => node?.group === BARS);
  const rows = [];
  let automatic;
  for (let start = 0; start < items.length;) {
    const group = nodes[start]?.group;
    let end = start + 1;
    while (group !== undefined && end < items.length && nodes[end]?.group === group) end += 1;
    if (group === BARS) {
      const next = barred && nodes[end] !== undefined && nodes[end].group === undefined;
      automatic = next ? { item: items[end], node: nodes[end] } : undefined;
      rows.push(...barsRows(items.slice(start, end), nodes.slice(start, end), title(BARS), automatic,
        nowLine(automatic?.node)));
      if (next) end += 1;
    } else if (group !== undefined) {
      rows.push(segmentRow(items.slice(start, end), group, title(group), !barred && start > 0));
    } else {
      rows.push(...items.slice(start, end));
    }
    start = end;
  }
  return rows;
}
