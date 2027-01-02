import { elementRect } from "./fullscreen_geometry.mjs";
const fontFamilies = Object.freeze({
  monospace_serif: "\"Courier New\", Courier, monospace",
  proportional_serif: "Georgia, \"Times New Roman\", serif",
  monospace_sans: "\"Lucida Console\", Monaco, monospace",
  proportional_sans: "\"Helvetica Neue\", Arial, sans-serif",
  casual: "\"Comic Sans MS\", \"Chalkboard SE\", cursive",
  cursive: "\"Apple Chancery\", \"Snell Roundhand\", cursive",
});

function edgeShadows(edge, dark, light) {
  switch (edge) {
    case "none": return "none";
    case "raised": return `1px 1px 0 ${dark}, -1px -1px 0 ${light}`;
    case "depressed": return `-1px -1px 0 ${dark}, 1px 1px 0 ${light}`;
    case "uniform": return Array(3).fill(`0 0 3px ${dark}`).join(", ");
    case "drop_shadow": return `2px 2px 3px ${dark}`;
    default: return "";
  }
}

const maxAvoidanceSteps = 64;
const regionScrollSeconds = 0.433;
const anchorShift = Object.freeze({ start: 0, centre: 0.5, end: 1 });
const emptyPreferences = Object.freeze({});
const cssWritingModes = new Map([["vertical_rl", "vertical-rl"], ["vertical_lr", "vertical-lr"]]);

function isVertical(cue) {
  return cssWritingModes.has(cue.writing_mode);
}

const emphasisSides = Object.freeze({
  horizontal: { before: "over left", after: "under left" },
  vertical_rl: { before: "over right", after: "under left" },
  vertical_lr: { before: "under left", after: "over right" },
});

function emphasisPosition(position, writingMode, lineIndex) {
  const sides = emphasisSides[writingMode] ?? emphasisSides.horizontal;
  if (position === "outside") {
    return lineIndex === 0 ? sides.before : sides.after;
  }
  return sides[position] ?? sides.before;
}

function emphasisStyle(emphasis) {
  return emphasis.style === "auto" ? "filled" : `${emphasis.style} ${emphasis.symbol}`;
}

function shearTransform(shear, writingMode) {
  const angle = shear * -0.9;
  return cssWritingModes.has(writingMode) ? `skewY(${angle}deg)` : `skewX(${angle}deg)`;
}

function hasOutsideEmphasis(parts) {
  return parts.some((run) => run.emphasis?.position === "outside");
}

function colourText(hex, opacity) {
  const red = Number.parseInt(hex.slice(1, 3), 16);
  const green = Number.parseInt(hex.slice(3, 5), 16);
  const blue = Number.parseInt(hex.slice(5, 7), 16);
  const alpha = opacity ?? 1;
  return `rgb(${red} ${green} ${blue} / ${alpha})`;
}

function runColour(hex, opacity = 1) {
  const alpha = Number.parseInt(hex.slice(7, 9), 16) / 255 * opacity;
  return colourText(hex.slice(0, 7), alpha);
}

function resolveFrameColour(preferenceColour, preferenceOpacity, base) {
  const rgb = preferenceColour ?? base.slice(0, 7);
  const alpha = preferenceOpacity ?? Number.parseInt(base.slice(7, 9), 16) / 255;
  return colourText(rgb, alpha);
}

function resolveColour(preferenceColour, preferenceOpacity, authorColour, token) {
  if (preferenceColour !== null && preferenceColour !== undefined) {
    return colourText(preferenceColour, preferenceOpacity ?? 1);
  }
  const base = authorColour ?? `var(${token})`;
  if (preferenceOpacity === null || preferenceOpacity === undefined) {
    return base;
  }
  return `color-mix(in srgb, ${base} ${preferenceOpacity * 100}%, transparent)`;
}

export function frameShadows(appearance) {
  if (Array.isArray(appearance?.shadows) && appearance.shadows.length > 0) return appearance.shadows;
  const shadow = appearance?.shadow;
  return shadow == null ? [] : [{ ...shadow, blur: 0 }];
}

function paintEdge(css, preferences, appearance) {
  const edge = preferences.edge_style ?? appearance?.edge_style;
  const outline = edge == null ? appearance?.outline : null;
  const shadowList = edge == null ? frameShadows(appearance) : [];
  if (outline != null) {
    css.setProperty("-webkit-text-stroke", `${2 * outline.width}em ${runColour(outline.colour)}`);
    css.setProperty("paint-order", "stroke fill");
  } else {
    css.removeProperty("-webkit-text-stroke");
    css.removeProperty("paint-order");
  }
  let shadows = "";
  if (edge != null) {
    const dark = appearance != null
      ? colourText(appearance.background.colour, 1) : "var(--lux-player-captions-window)";
    const light = appearance != null
      ? colourText(appearance.text, 1) : "var(--lux-player-captions-text)";
    shadows = edgeShadows(edge, dark, light);
  } else if (shadowList.length > 0) {
    shadows = shadowList.map(({ colour, x, y, blur, unit = "em", opacity }) =>
      `${x}${unit} ${y}${unit} ${blur > 0 ? `${blur}${unit}` : 0} ${runColour(colour, opacity)}`).join(", ");
  }
  if (shadows === "") css.removeProperty("text-shadow");
  else css.setProperty("text-shadow", shadows);
}

function paintCueBackground(css, preferences, appearance, flow, boxColour) {
  if (appearance == null) {
    css.removeProperty("background-image");
    css.removeProperty("border-radius");
    if (preferences.window_color != null || preferences.window_opacity != null) {
      css.setProperty("background-color", resolveColour(
        preferences.window_color, preferences.window_opacity, "transparent", "--lux-player-captions-window"));
    } else {
      css.removeProperty("background-color");
    }
    return;
  }
  if (flow === null) {
    css.setProperty("padding", `${appearance.background.padding}em`);
  }
  css.setProperty("border-radius", `${appearance.background.radius}em`);
  css.setProperty("background-color", resolveFrameColour(
    preferences.window_color, preferences.window_opacity, appearance.window));
  if (boxColour !== null) {
    css.setProperty("background-image", `linear-gradient(${boxColour}, ${boxColour})`);
  } else {
    css.removeProperty("background-image");
  }
}

function splitLines(runs) {
  const lines = [[]];
  for (const run of runs) {
    const parts = run.text.split("\n");
    parts.forEach((part, index) => {
      if (index > 0) {
        lines.push([]);
      }
      if (part !== "") {
        lines[lines.length - 1].push({ ...run, text: part });
      }
    });
  }
  return lines;
}

function lineSignature(line) {
  return JSON.stringify(line);
}

function cueKey(cue) {
  return `${cue.track}:${cue.id}`;
}

function intersects(a, b) {
  return a.x < b.x + b.width && b.x < a.x + a.width &&
    a.y < b.y + b.height && b.y < a.y + a.height;
}

const origin = Object.freeze({ x: 0, y: 0 });
const avoidanceDuration = 135;
const asideMotion = Object.freeze({ duration: 200, easing: "cubic-bezier(.2,.9,.25,1)", composite: "add" });
const relaxDelay = 100;

function clipped(rect, bounds) {
  const x = Math.max(rect.x, bounds.x);
  const y = Math.max(rect.y, bounds.y);
  const width = Math.min(rect.x + rect.width, bounds.x + bounds.width) - x;
  const height = Math.min(rect.y + rect.height, bounds.y + bounds.height) - y;
  return width > 0 && height > 0 ? { x, y, width, height } : null;
}

function addBounds(group, rect) {
  if (rect === null) return;
  const home = group.home;
  if (home === null) {
    group.home = rect;
    return;
  }
  const x = Math.min(home.x, rect.x);
  const y = Math.min(home.y, rect.y);
  group.home = { x, y, width: Math.max(home.x + home.width, rect.x + rect.width) - x,
    height: Math.max(home.y + home.height, rect.y + rect.height) - y };
}

function translated(home, offset) {
  return { ...home, x: home.x + offset.x, y: home.y + offset.y };
}

function clearOffset(home, area, obstacles, offset) {
  const rect = translated(home, offset);
  return rect.x >= 0 && rect.y >= 0 && rect.x + rect.width <= area.width &&
    rect.y + rect.height <= area.height && !obstacles.some((other) => intersects(rect, other));
}

function coveredArea(rect, obstacles) {
  return obstacles.reduce((sum, other) => {
    const width = Math.min(rect.x + rect.width, other.x + other.width) - Math.max(rect.x, other.x);
    const height = Math.min(rect.y + rect.height, other.y + other.height) - Math.max(rect.y, other.y);
    return sum + Math.max(0, width) * Math.max(0, height);
  }, 0);
}

function leastCoveringOffset(home, bottom, obstacles) {
  const rows = [0, bottom];
  for (const rect of obstacles) rows.push(rect.y - home.height, rect.y + rect.height);
  let best = origin;
  let covered = coveredArea(home, obstacles);
  for (const row of rows) {
    const y = Math.max(0, Math.min(bottom, row)) - home.y;
    const area = coveredArea(translated(home, { x: 0, y }), obstacles);
    const closer = Math.abs(y) - Math.abs(best.y);
    if (area < covered || (area === covered && (closer < 0 || (closer === 0 && y < best.y)))) {
      best = { x: 0, y };
      covered = area;
    }
  }
  return best;
}

function nearestOffset(home, area, obstacles, lane = { x: 0, width: area.width }) {
  if (!obstacles.some((other) => intersects(home, other))) return origin;
  const left = lane.x;
  const right = lane.x + lane.width - home.width;
  const bottom = area.height - home.height;
  if (right < left || bottom < 0) return origin;
  const columns = new Set([home.x, left, right]);
  for (const rect of obstacles) {
    columns.add(rect.x - home.width).add(rect.x + rect.width);
  }
  const byTop = [...obstacles].sort((a, b) => a.y - b.y);
  let best = origin;
  let distance = Infinity;
  const consider = (x, y) => {
    const dx = x - home.x;
    const dy = y - home.y;
    const squared = dx * dx + dy * dy;
    if (squared < distance || (squared === distance && (dy < best.y || (dy === best.y && dx < best.x)))) {
      best = { x: dx, y: dy };
      distance = squared;
    }
  };
  for (const x of columns) {
    if (x < left || x > right) continue;
    let low = 0;
    for (const rect of byTop) {
      if (x <= rect.x - home.width || x >= rect.x + rect.width) continue;
      const high = Math.min(bottom, rect.y - home.height);
      if (low <= high) consider(x, Math.max(low, Math.min(home.y, high)));
      low = Math.max(low, rect.y + rect.height);
      if (low > bottom) break;
    }
    if (low <= bottom) consider(x, Math.max(low, Math.min(home.y, bottom)));
  }
  return distance === Infinity ? leastCoveringOffset(home, bottom, obstacles) : best;
}

function middleOf(box) {
  const { left, top, width, height } = box;
  return { x: left + width / 2, y: top + height / 2 };
}

function displayedOffset(motion, now) {
  const remaining = Math.max(0, 1 - (now - motion.start) / avoidanceDuration) ** 3;
  return { x: motion.target.x + (motion.from.x - motion.target.x) * remaining,
    y: motion.target.y + (motion.from.y - motion.target.y) * remaining };
}

function updateMotion(group, target, area, obstacles, now, instant) {
  let motion = group.motion;
  if (motion === null) {
    motion = { from: target, target, start: now, relaxingSince: null };
    group.motion = motion;
  }
  const old = motion.target;
  let relaxing = false;
  if ((target.x !== old.x || target.y !== old.y) && clearOffset(group.home, area, obstacles, old)) {
    const home = target.x === 0 && target.y === 0;
    if (!home && Math.hypot(target.x - old.x, target.y - old.y) <= 1) target = old;
    else relaxing = true;
  }
  if (relaxing) {
    motion.relaxingSince ??= now;
    if (now - motion.relaxingSince < relaxDelay) target = old;
  } else {
    motion.relaxingSince = null;
  }
  if (target.x !== old.x || target.y !== old.y) {
    motion.from = displayedOffset(motion, now);
    motion.start = now;
    motion.target = target;
  }
  if (instant) motion.from = motion.target;
  return displayedOffset(motion, now);
}

const frameHeightVariable = "--lux-caption-frame-height";
const fullPercent = 100;

function bitmapKey(bitmap) {
  return `${bitmap.track}:${bitmap.id}:${bitmap.start_us}:${bitmap.width}x${bitmap.height}`;
}

function defaultPaintPixels(canvas, pixels, width, height) {
  const context = canvas.getContext("2d");
  const Image = canvas.ownerDocument.defaultView?.ImageData ?? globalThis.ImageData;
  if (context === null || Image === undefined) return false;
  context.putImageData(new Image(pixels, width, height), 0, 0);
  return true;
}

function bitmapRoot(picture, aspect) {
  if (!Number.isFinite(aspect) || aspect <= 0) return picture;
  const width = Math.min(picture.width, picture.height * aspect);
  const height = Math.min(picture.height, picture.width / aspect);
  return {
    x: picture.x + (picture.width - width) / 2,
    y: picture.y + (picture.height - height) / 2,
    width,
    height,
  };
}

export function placeBitmap(bitmap, picture, safe, density) {
  let rect;
  if (bitmap.region !== null && bitmap.region !== undefined) {
    const root = bitmapRoot(picture, bitmap.root_aspect_ratio);
    rect = {
      x: root.x + root.width * bitmap.region.x / fullPercent,
      y: root.y + root.height * bitmap.region.y / fullPercent,
      width: root.width * bitmap.region.width / fullPercent,
      height: root.height * bitmap.region.height / fullPercent,
    };
    if (!(rect.width > 0 && rect.height > 0)) return null;
  } else {
    const naturalWidth = bitmap.width / density;
    const naturalHeight = bitmap.height / density;
    const scale = Math.min(1, safe.width / naturalWidth, safe.height / naturalHeight);
    const width = naturalWidth * scale;
    const height = naturalHeight * scale;
    rect = { x: safe.x + (safe.width - width) / 2, y: safe.y + safe.height - height, width, height };
  }
  rect.x = Math.min(Math.max(rect.x, safe.x), Math.max(safe.x, safe.x + safe.width - rect.width));
  rect.y = Math.min(Math.max(rect.y, safe.y), Math.max(safe.y, safe.y + safe.height - rect.height));
  return rect;
}

function defaultMeasure(node) {
  const style = node.ownerDocument.defaultView.getComputedStyle(node);
  const width = Number.parseFloat(style.width);
  const height = Number.parseFloat(style.height);
  return { width: Number.isFinite(width) ? width : node.offsetWidth,
    height: Number.isFinite(height) ? height : node.offsetHeight };
}

export class CaptionLayer {
  constructor(container, options = {}) {
    this.container = container;
    this.document = options.document ?? container.ownerDocument;
    this.measure = options.measure ?? defaultMeasure;
    this.rect = options.rect ?? elementRect;
    this.size = options.size ?? (() => ({
      width: container.clientWidth,
      height: container.clientHeight,
    }));
    this.lineHeightOverride = options.lineHeight ?? null;
    this.pictureRect = options.pictureRect ?? null;
    this.pixelDensity = options.pixelDensity ??
      (() => this.document.defaultView?.devicePixelRatio ?? 1);
    this.paintPixels = options.paintPixels ?? defaultPaintPixels;
    this.requestFrame = options.requestFrame ??
      (typeof globalThis.requestAnimationFrame === "function"
        ? (callback) => globalThis.requestAnimationFrame(callback)
        : null);
    this.cancelFrame = options.cancelFrame ??
      (typeof globalThis.cancelAnimationFrame === "function"
        ? (token) => globalThis.cancelAnimationFrame(token)
        : null);
    this.source = options.source ?? null;
    this.safe = this.document.createElement("div");
    this.safe.setAttribute("data-caption-safe-area", "");
    this.safe.style.setProperty("position", "absolute");
    this.safe.style.setProperty("pointer-events", "none");
    this.safe.style.setProperty("box-sizing", "border-box");
    this.regionLayer = this.document.createElement("div");
    this.regionLayer.setAttribute("data-caption-regions", "");
    this.regionLayer.style.setProperty("position", "absolute");
    this.regionLayer.style.setProperty("pointer-events", "none");
    this.regionLayer.style.setProperty("box-sizing", "border-box");
    this.bitmapLayer = this.document.createElement("div");
    this.bitmapLayer.setAttribute("data-caption-bitmaps", "");
    this.bitmapLayer.style.setProperty("position", "absolute");
    this.bitmapLayer.style.setProperty("inset", "0");
    this.bitmapLayer.style.setProperty("overflow", "hidden");
    this.bitmapLayer.style.setProperty("pointer-events", "none");
    container.appendChild(this.regionLayer);
    container.appendChild(this.bitmapLayer);
    container.appendChild(this.safe);
    this.bitmaps = new Map();
    this.paintedPicture = null;
    this.cues = new Map();
    this.regions = new Map();
    this.painted = null;
    this.paintedVersion = null;
    this.controlsTop = null;
    this.aside = null;
    this.occupiedRects = options.occupiedRects ?? (() => []);
    this.reduceMotion = options.reduceMotion ??
      (() => this.document.defaultView?.matchMedia?.("(prefers-reduced-motion: reduce)").matches === true);
    this.now = options.now ?? (() => performance.now());
    this.groups = new Map();
    this.avoidanceArea = null;
    this.obstacles = null;
    this.moving = false;
    this.showing = false;
    this.frameToken = null;
    this.framePending = false;
    this.disposed = false;
    this.runFrame = () => {
      this.framePending = false;
      this.frameToken = null;
      if (this.disposed || (!this.showing && !this.moving)) {
        return;
      }
      try {
        if (this.showing) this.refresh();
        else this.updateAvoidance();
      } finally {
        if (this.showing || this.moving) this.scheduleFrame();
      }
    };
    this.resizeObserver = null;
    if (options.observeResize !== false && typeof globalThis.ResizeObserver === "function") {
      this.resizeObserver = new globalThis.ResizeObserver(() => this.relayout());
      this.resizeObserver.observe(container);
    }
  }

  setSource(source) {
    this.source = source;
    this.paintedVersion = null;
  }

  setShowing(showing) {
    if (this.disposed || this.showing === showing) {
      return;
    }
    this.showing = showing;
    if (showing) {
      this.paintedVersion = null;
      this.scheduleFrame();
      return;
    }
    if (this.framePending && this.cancelFrame !== null) {
      this.cancelFrame(this.frameToken);
    }
    this.framePending = false;
    this.frameToken = null;
    this.paintedVersion = null;
    this.clear();
  }

  scheduleFrame() {
    if (this.framePending || this.requestFrame === null) {
      return;
    }
    this.framePending = true;
    this.frameToken = this.requestFrame(this.runFrame);
  }

  refresh() {
    if (this.source !== null) {
      const frame = this.source.take();
      if (frame.version !== this.paintedVersion) {
        this.paint(this.source.read());
        this.paintedVersion = frame.version;
        return;
      }
    }
    if (this.bitmaps.size > 0 && this.paintedPicture !== JSON.stringify(this.picture())) {
      this.relayout();
      return;
    }
    this.updateAvoidance();
  }

  setOccupiedRects(rectangles) {
    const snapshot = rectangles.map(({ x, y, width, height }) => ({ x, y, width, height }));
    this.occupiedRects = () => snapshot;
    this.updateAvoidance();
  }

  setAside(aside) {
    if (this.disposed || (this.aside?.left === aside?.left && this.aside?.right === aside?.right)) return;
    this.aside = aside;
    const moves = !this.reduceMotion() && this.painted?.avoid_controls === true;
    const before = new Map();
    for (const { node } of moves ? this.cues.values() : []) before.set(node, middleOf(this.rect(node)));
    this.relayout();
    for (const [node, from] of before) {
      const to = middleOf(this.rect(node));
      const x = from.x - to.x;
      const y = from.y - to.y;
      if (Math.abs(x) + Math.abs(y) > 1) node.animate?.([{ translate: `${x}px ${y}px` }, { translate: "0px 0px" }], asideMotion);
    }
  }

  laneBeside(cue, start, fullWidth) {
    if (this.aside === null || !this.painted.avoid_controls || cue.placement !== "flow" ||
        cue.region !== null || isVertical(cue)) return null;
    const { left, right } = this.aside;
    return { x: left - start, width: Math.max(0, fullWidth - left - right) };
  }

  setControlsTop(top) {
    const resolved = typeof top === "number" && Number.isFinite(top) ? top : null;
    if (resolved === this.controlsTop) {
      return;
    }
    this.controlsTop = resolved;
    this.relayout();
  }

  clear() {
    for (const entry of this.cues.values()) {
      entry.node.remove();
    }
    this.cues.clear();
    for (const node of this.regions.values()) {
      node.remove();
    }
    this.regions.clear();
    for (const entry of this.bitmaps.values()) {
      entry.node.remove();
    }
    this.bitmaps.clear();
    this.paintedPicture = null;
    this.groups.clear();
    this.moving = false;
    this.obstacles = null;
    this.painted = null;
  }

  paint(document) {
    if (this.disposed) {
      return;
    }
    this.painted = document;
    const preferences = document.preferences ?? emptyPreferences;
    const appearance = document.style;
    const cues = preferences.enabled === false ? [] : document.cues;
    const inset = document.safe_area.inset_percent;
    for (const edge of ["top", "right", "bottom", "left"]) {
      this.safe.style.setProperty(edge, `${inset}%`);
      this.regionLayer.style.setProperty(edge, `${inset}%`);
    }
    const lineNodes = new Map();
    const keep = new Set(cues.map(cueKey));
    for (const [id, entry] of this.cues) {
      if (keep.has(id)) {
        continue;
      }
      for (const line of entry.lines) {
        const pool = lineNodes.get(line.signature) ?? [];
        pool.push(line.node);
        lineNodes.set(line.signature, pool);
      }
    }
    const flows = new Map();
    for (const flow of document.region_flows ?? []) {
      flows.set(`${flow.track}:${flow.region}`, flow);
    }
    const next = new Map();
    for (const cue of cues) {
      const flow = cue.region === null ? null : flows.get(`${cue.track}:${cue.region}`) ?? null;
      const signature = JSON.stringify([cue, preferences, appearance, flow]);
      const key = cueKey(cue);
      const existing = this.cues.get(key);
      if (existing !== undefined && existing.signature === signature) {
        next.set(key, existing);
        continue;
      }
      next.set(key, this.buildCue(cue, preferences, appearance, signature, existing, lineNodes, flow));
    }
    for (const [id, entry] of this.cues) {
      if (!next.has(id)) {
        entry.node.remove();
      }
    }
    this.cues = next;
    this.paintRegions(preferences.enabled === false ? [] : document.region_backgrounds ?? [], preferences);
    this.paintBitmaps(preferences.enabled === false ? [] : document.bitmap_cues ?? []);
    let previous = null;
    for (const entry of next.values()) {
      if (previous === null) {
        if (this.safe.firstChild !== entry.node) {
          this.safe.insertBefore(entry.node, this.safe.firstChild);
        }
      } else if (previous.nextSibling !== entry.node) {
        this.safe.insertBefore(entry.node, previous.nextSibling);
      }
      previous = entry.node;
    }
    this.relayout();
  }

  paintRegions(backgrounds, preferences) {
    const next = new Map();
    for (const background of backgrounds) {
      const key = `${background.track}:${background.region}`;
      const node = this.regions.get(key) ?? this.document.createElement("div");
      node.setAttribute("data-caption-region-background", background.region);
      const style = node.style;
      style.setProperty("position", "absolute");
      style.setProperty("box-sizing", "border-box");
      style.setProperty("left", `${background.x}%`);
      style.setProperty("top", `${background.y}%`);
      style.setProperty("width", `${background.width}%`);
      style.setProperty("height", `${background.height}%`);
      style.setProperty("background-color", resolveFrameColour(
        preferences.window_color, preferences.window_opacity, background.colour));
      next.set(key, node);
    }
    for (const [key, node] of this.regions) {
      if (!next.has(key)) {
        node.remove();
      }
    }
    let previousNode = null;
    for (const node of next.values()) {
      const expected = previousNode === null ? this.regionLayer.firstChild : previousNode.nextSibling;
      if (node.parentNode !== this.regionLayer || expected !== node) {
        this.regionLayer.insertBefore(node, expected);
      }
      previousNode = node;
    }
    this.regions = next;
  }

  paintBitmaps(bitmaps) {
    const next = new Map();
    for (const bitmap of bitmaps) {
      const key = bitmapKey(bitmap);
      const node = this.bitmaps.get(key)?.node ?? this.buildBitmap(bitmap);
      if (node === null) continue;
      next.set(key, { bitmap, node });
    }
    for (const [key, entry] of this.bitmaps) {
      if (!next.has(key)) entry.node.remove();
    }
    this.bitmaps = next;
  }

  buildBitmap(bitmap) {
    const pixels = this.source?.readBitmap?.(bitmap) ?? null;
    if (pixels === null) return null;
    const node = this.document.createElement("canvas");
    node.width = bitmap.width;
    node.height = bitmap.height;
    node.setAttribute("data-caption-bitmap", bitmap.id);
    node.style.setProperty("position", "absolute");
    if (!this.paintPixels(node, pixels, bitmap.width, bitmap.height)) return null;
    this.bitmapLayer.appendChild(node);
    return node;
  }

  picture() {
    const { width, height } = this.size();
    return this.pictureRect?.() ?? { x: 0, y: 0, width, height };
  }

  layoutBitmaps(groupFor, base, inset) {
    const picture = this.picture();
    this.paintedPicture = JSON.stringify(picture);
    if (this.bitmaps.size === 0) return;
    const { width, height } = this.size();
    const left = Math.max(picture.x, 0);
    const top = Math.max(picture.y, 0);
    const visible = {
      width: Math.max(0, Math.min(picture.x + picture.width, width) - left),
      height: Math.max(0, Math.min(picture.y + picture.height, height) - top),
    };
    const safe = {
      x: left + visible.width * inset,
      y: top + visible.height * inset,
      width: visible.width * (1 - 2 * inset),
      height: visible.height * (1 - 2 * inset),
    };
    for (const [key, { bitmap, node }] of this.bitmaps) {
      const rect = safe.width > 0 && safe.height > 0
        ? placeBitmap(bitmap, picture, safe, this.pixelDensity())
        : null;
      node.style.setProperty("visibility", rect === null ? "hidden" : "inherit");
      if (rect === null) continue;
      node.style.setProperty("left", `${rect.x}px`);
      node.style.setProperty("top", `${rect.y}px`);
      node.style.setProperty("width", `${rect.width}px`);
      node.style.setProperty("height", `${rect.height}px`);
      const group = groupFor(`bitmap:${key}`);
      addBounds(group, { x: rect.x - base.x, y: rect.y - base.y, width: rect.width, height: rect.height });
      group.nodes.push(node);
    }
  }

  buildCue(cue, preferences, appearance, signature, existing, lineNodes, flow) {
    const node = existing?.node ?? this.document.createElement("div");
    const style = node.style;
    node.setAttribute("data-caption-cue", cue.id);
    if (cue.region !== null) {
      node.setAttribute("data-caption-region", cue.region);
    }
    style.setProperty("position", "absolute");
    style.setProperty("box-sizing", "border-box");
    style.setProperty("margin", "0");
    style.setProperty("padding", "0");
    style.setProperty("left", "0");
    style.setProperty("top", "0");
    style.setProperty("text-align", cue.text_align === "centre" ? "center" : cue.text_align);
    style.setProperty("direction", cue.direction);
    style.setProperty("writing-mode", cssWritingModes.get(cue.writing_mode) ?? "horizontal-tb");
    style.setProperty("white-space", "pre-wrap");
    style.setProperty("overflow-wrap", "anywhere");
    style.setProperty("visibility", "hidden");
    if (cue.shear !== undefined && cue.shear !== 0) {
      style.setProperty("transform", shearTransform(cue.shear, cue.writing_mode));
    } else {
      style.removeProperty("transform");
    }
    if (flow === null) {
      style.setProperty("width", "max-content");
      style.removeProperty("transition");
      style.removeProperty("clip-path");
      const horizontalWriting = !isVertical(cue);
      const extent = horizontalWriting ? cue.box.horizontal.extent : cue.box.vertical.extent;
      style.removeProperty(horizontalWriting ? "max-height" : "max-width");
      style.setProperty(horizontalWriting ? "max-width" : "max-height", `${extent ?? 100}%`);
    } else {
      style.setProperty("width", `${flow.width}%`);
      style.removeProperty("max-width");
      style.removeProperty("max-height");
      if (flow.scroll) {
        style.setProperty(
          "transition",
          `top ${regionScrollSeconds}s linear, clip-path ${regionScrollSeconds}s linear`,
        );
      } else {
        style.removeProperty("transition");
      }
    }
    const scale = preferences.font_size_scale ?? appearance?.font_size_scale ?? 1;
    style.setProperty(
      "font-size",
      scale === 1
        ? "var(--lux-player-captions-font_size)"
        : `calc(var(--lux-player-captions-font_size) * ${scale})`,
    );
    style.setProperty("line-height", "1.3");
    const family = preferences.font_family ?? appearance?.font_family;
    if (family === "small_caps") {
      style.setProperty("font-variant", "small-caps");
      style.removeProperty("font-family");
    } else if (Object.hasOwn(fontFamilies, family)) {
      style.setProperty("font-family", fontFamilies[family]);
      style.removeProperty("font-variant");
    } else {
      style.removeProperty("font-family");
      style.removeProperty("font-variant");
    }
    if (appearance != null) {
      style.setProperty("color", resolveFrameColour(
        preferences.text_color, preferences.text_opacity, appearance.text));
    } else {
      style.removeProperty("color");
    }
    const runBackgrounds = appearance != null &&
      (preferences.background_color == null || preferences.background_opacity == null) &&
      cue.runs.some((run) => run.background != null && run.text !== "");
    const background = appearance == null ? null : resolveFrameColour(
      preferences.background_color, preferences.background_opacity, appearance.background.colour);
    paintCueBackground(style, preferences, appearance, flow, runBackgrounds ? null : background);
    paintEdge(style, preferences, appearance);
    const lines = [];
    const oldLines = existing?.lines ?? [];
    for (const old of oldLines) {
      old.node.remove();
    }
    const reusable = new Map();
    for (const old of oldLines) {
      const pool = reusable.get(old.signature) ?? [];
      pool.push(old.node);
      reusable.set(old.signature, pool);
    }
    for (const [index, parts] of splitLines(cue.runs).entries()) {
      const basis = cue.font_size_basis_height > 0 ? cue.font_size_basis_height : 0;
      const pitch = basis > 0 && cue.line_height > 0 ? cue.line_height : 0;
      const mode = cue.writing_mode;
      const place = hasOutsideEmphasis(parts) ? Math.min(index, 1) : 0;
      const signature = lineSignature([parts, preferences, appearance, runBackgrounds, cue.ruby, basis, pitch, mode, place]);
      let lineNode = reusable.get(signature)?.shift() ?? lineNodes.get(signature)?.shift();
      if (lineNode === undefined) {
        lineNode = this.buildLine(parts, preferences, appearance, runBackgrounds ? background : null,
          cue.ruby, basis, pitch, mode, place);
      }
      node.appendChild(lineNode);
      lines.push({ signature, node: lineNode });
    }
    if (existing === undefined && cue.fade_in_us > 0 && typeof node.animate === "function") {
      node.animate([{ opacity: 0 }, { opacity: 1 }], { duration: cue.fade_in_us / 1000 });
    }
    return { node, signature, lines, cue, flow, beside: false };
  }

  buildLine(parts, preferences, appearance, runBackground, ruby, basis, pitch, writingMode, lineIndex) {
    const line = this.document.createElement("div");
    line.style.setProperty("display", "block");
    const scale = preferences.font_size_scale ?? appearance?.font_size_scale ?? 1;
    if (pitch > 0) {
      line.style.setProperty(
        "line-height",
        `calc(var(${frameHeightVariable}, 0px) * ${(pitch * scale) / basis})`,
      );
    }
    if (parts.length === 0) {
      line.style.setProperty("min-height", pitch > 0 ? line.style.getPropertyValue("line-height") : "1.3em");
    }
    for (const run of parts) {
      const span = this.document.createElement("span");
      span.textContent = run.text;
      const style = span.style;
      if (run.bold) {
        style.setProperty("font-weight", "bold");
      }
      if (run.italic) {
        style.setProperty("font-style", "italic");
      }
      if (run.underline) {
        style.setProperty("text-decoration", "underline");
      }
      if (run.emphasis !== undefined && run.emphasis !== null) {
        const mark = emphasisStyle(run.emphasis);
        const side = emphasisPosition(run.emphasis.position, writingMode, lineIndex);
        const colour = run.emphasis.colour === null ? "currentcolor" : runColour(run.emphasis.colour);
        for (const prefix of ["", "-webkit-"]) {
          style.setProperty(`${prefix}text-emphasis-style`, mark);
          style.setProperty(`${prefix}text-emphasis-position`, side);
          style.setProperty(`${prefix}text-emphasis-color`, colour);
        }
      }
      if (run.voice !== "") {
        span.setAttribute("data-voice", run.voice);
      }
      if (run.language !== "") {
        span.setAttribute("lang", run.language);
      }
      if (run.classes.length > 0) {
        span.setAttribute("data-class", run.classes.join(" "));
      }
      if (run.font_size > 0) {
        style.setProperty(
          "font-size",
          basis > 0
            ? `calc(var(${frameHeightVariable}, 0px) * ${(run.font_size * scale) / basis})`
            : `${run.font_size * scale}px`,
        );
      }
      if (preferences.font_family == null && run.font_family != null) {
        style.setProperty("font-family", run.font_family);
        style.setProperty("font-variant", "normal");
      }
      if (appearance == null) {
        style.setProperty("color", resolveColour(
          preferences.text_color, preferences.text_opacity,
          run.colour == null ? null : runColour(run.colour), "--lux-player-captions-text"));
        style.setProperty("background-color", resolveColour(
          preferences.background_color, preferences.background_opacity,
          run.background == null ? null : runColour(run.background), "--lux-player-captions-window"));
      } else {
        if (run.colour != null) {
          style.setProperty("color", resolveFrameColour(
            preferences.text_color, preferences.text_opacity, run.colour));
        }
        if (runBackground !== null) {
          style.setProperty("background-color", run.background == null ? runBackground : resolveFrameColour(
            preferences.background_color, preferences.background_opacity, run.background));
        }
      }
      line.appendChild(span);
    }
    if (ruby !== null && ruby !== undefined) {
      const wrapper = this.document.createElement("ruby");
      while (line.firstChild !== null && line.firstChild !== undefined) {
        wrapper.appendChild(line.firstChild);
      }
      const annotation = this.document.createElement("rt");
      annotation.textContent = ruby;
      wrapper.appendChild(annotation);
      line.appendChild(wrapper);
    }
    return line;
  }

  relayout() {
    if (this.disposed || this.painted === null) {
      return;
    }
    const document = this.painted;
    const { width: fullWidth, height: fullHeight } = this.size();
    this.safe.style.setProperty(frameHeightVariable, `${fullHeight}px`);
    const inset = document.safe_area.inset_percent / 100;
    const area = {
      width: fullWidth * (1 - 2 * inset),
      height: fullHeight * (1 - 2 * inset),
    };
    const limit = document.avoid_controls && this.controlsTop !== null
      ? this.controlsTop - fullHeight * inset
      : null;
    const lineHeight = this.lineHeight();
    const placed = [];
    const items = [];
    const stacks = new Map();
    for (const entry of this.cues.values()) {
      const cue = entry.cue;
      const beside = this.laneBeside(cue, fullWidth * inset, fullWidth);
      const lane = beside ?? { x: 0, width: area.width };
      if (beside !== null || entry.beside) {
        const extent = cue.box.horizontal.extent ?? 100;
        entry.node.style.setProperty("max-width", beside === null ? `${extent}%` : `${beside.width * extent / 100}px`);
        entry.beside = beside !== null;
      }
      const size = this.measure(entry.node);
      if (entry.flow !== null) {
        const item = {
          entry,
          cue,
          rect: { x: 0, y: 0, width: size.width, height: size.height },
          home: { x: 0, y: 0 },
          clip: null,
        };
        const key = `${cue.track}:${cue.region}`;
        const stack = stacks.get(key) ?? { flow: entry.flow, members: [] };
        stack.members.push(item);
        stacks.set(key, stack);
        items.push(item);
        continue;
      }
      const rect = {
        x: lane.x + this.axisStart(cue.box.horizontal, lane.width, size.width, lineHeight),
        y: this.axisStart(cue.box.vertical, area.height, size.height, lineHeight),
        width: size.width,
        height: size.height,
      };
      rect.x = Math.min(Math.max(rect.x, lane.x), lane.x + Math.max(0, lane.width - rect.width));
      rect.y = Math.min(Math.max(rect.y, 0), Math.max(0, area.height - rect.height));
      const item = { entry, cue, rect, home: { x: rect.x, y: rect.y }, clip: null, lane };
      if (cue.placement === "flow") {
        if (limit !== null && rect.y + rect.height > limit) {
          rect.y = Math.max(0, limit - rect.height);
        }
        this.avoidOverlaps(item, placed, area, limit, lineHeight);
        placed.push(item);
      }
      items.push(item);
    }
    for (const stack of stacks.values()) {
      this.stackRegion(stack, area);
    }
    const offset = document.preferences?.position_offset_percent ?? 0;
    const delta = this.offsetDelta(items, offset, area, limit);
    this.avoidanceArea = { x: fullWidth * inset, y: fullHeight * inset, ...area };
    this.obstacles = null;
    const groups = new Map();
    const groupFor = (key) => {
      if (!groups.has(key)) {
        groups.set(key, { home: null, nodes: [], motion: this.groups.get(key)?.motion ?? null });
      }
      return groups.get(key);
    };
    const shifted = new Map();
    for (const item of items) {
      const { entry, rect, cue, home } = item;
      const y = cue.placement === "flow" ? rect.y + delta : rect.y;
      entry.node.style.setProperty("left", `${rect.x}px`);
      entry.node.style.setProperty("top", `${y}px`);
      entry.node.style.setProperty("visibility", "inherit");
      if (item.clip === null) {
        entry.node.style.removeProperty("clip-path");
      } else {
        const clip = item.clip;
        const top = Math.max(0, clip.y + delta - y);
        const bottom = Math.max(0, y + rect.height - (clip.y + delta + clip.height));
        const left = Math.max(0, clip.x - rect.x);
        const right = Math.max(0, rect.x + rect.width - (clip.x + clip.width));
        entry.node.style.setProperty("clip-path", `inset(${top}px ${right}px ${bottom}px ${left}px)`);
      }
      const key = `${cue.track}:${cue.region}`;
      const background = cue.region === null ? undefined : this.regions.get(key);
      const axis = cue.box.vertical;
      const stackAtEnd = cue.placement === "flow" && axis.from === "end" &&
        axis.unit === "lines" && axis.offset === 0;
      const identity = stackAtEnd
        ? `flow:${cue.track}:${cue.writing_mode}:${JSON.stringify(cue.box.horizontal)}`
        : `cue:${cueKey(cue)}`;
      const group = groupFor(cue.region === null ? identity : `region:${key}`);
      group.lane = item.lane;
      const painted = { ...rect, y };
      addBounds(group, item.clip === null ? painted : clipped(painted, { ...item.clip, y: item.clip.y + delta }));
      group.nodes.push(entry.node);
      if (background !== undefined && !shifted.has(key)) {
        shifted.set(key, { x: rect.x - home.x, y: y - home.y });
        background.style.setProperty("transform", `translate(${rect.x - home.x}px, ${y - home.y}px)`);
      }
    }
    for (const bg of document.region_backgrounds ?? []) {
      const key = `${bg.track}:${bg.region}`;
      const node = this.regions.get(key);
      if (!node) continue;
      const group = groupFor(`region:${key}`);
      const shift = shifted.get(key) ?? origin;
      addBounds(group, { x: area.width * bg.x / 100 + shift.x, y: area.height * bg.y / 100 + shift.y,
        width: area.width * bg.width / 100, height: area.height * bg.height / 100 });
      group.nodes.push(node);
    }
    this.layoutBitmaps(groupFor, this.avoidanceArea, inset);
    for (const [key, group] of groups) {
      const previous = this.groups.get(key);
      if (key.startsWith("flow:") && previous && !group.nodes.some((node) => previous.nodes.includes(node))) {
        group.motion = null;
      }
    }
    this.groups = groups;
    this.updateAvoidance();
  }

  updateAvoidance() {
    const area = this.avoidanceArea;
    if (this.disposed || this.painted === null || this.groups.size === 0 || area === null) {
      this.moving = false;
      return;
    }
    const obstacles = [];
    if (this.painted.avoid_controls) {
      for (const rect of this.occupiedRects()) {
        const hit = clipped(rect, area);
        if (hit !== null) obstacles.push({ ...hit, x: hit.x - area.x, y: hit.y - area.y });
      }
    }
    const changed = this.obstacles === null || this.obstacles.length !== obstacles.length ||
      obstacles.some((r, i) => {
        const prev = this.obstacles[i];
        return prev.x !== r.x || prev.y !== r.y || prev.width !== r.width || prev.height !== r.height;
      });
    this.obstacles = obstacles;
    if (!changed && !this.moving) return;
    const now = this.now();
    const instant = this.reduceMotion() || this.requestFrame === null;
    this.moving = false;
    const placed = [];
    const groups = [...this.groups.values()].filter((group) => group.home !== null);
    const clearHomes = groups.filter((group) => !obstacles.some((r) => intersects(group.home, r)));
    for (const group of groups) {
      const blockers = [...obstacles];
      for (const clear of clearHomes) {
        if (!intersects(group.home, clear.home)) blockers.push(clear.home);
      }
      for (const earlier of placed) {
        if (!intersects(earlier.home, group.home)) blockers.push(translated(earlier.home, earlier.motion.target));
      }
      if (!this.painted.avoid_controls) group.motion = null;
      const target = this.painted.avoid_controls ? nearestOffset(group.home, area, blockers, group.lane) : origin;
      const offset = updateMotion(group, target, area, blockers, now, instant);
      placed.push(group);
      const motion = group.motion;
      this.moving ||= offset.x !== motion.target.x || offset.y !== motion.target.y ||
        (motion.relaxingSince !== null && now - motion.relaxingSince < relaxDelay);
      const { home, lane = { x: 0, width: area.width } } = group;
      const x = offset.x === 0 ? 0 :
        Math.max(lane.x - home.x, Math.min(offset.x, lane.x + Math.max(0, lane.width - home.width) - home.x));
      const y = offset.y === 0 ? 0 :
        Math.max(-home.y, Math.min(offset.y, Math.max(0, area.height - home.height) - home.y));
      const value = x === 0 && y === 0 ? "" : `${x}px ${y}px`;
      for (const node of group.nodes) {
        if (node.style.getPropertyValue("translate") !== value) {
          if (value) {
            node.style.setProperty("translate", value);
          } else {
            node.style.removeProperty("translate");
          }
        }
      }
    }
    if (this.moving && !this.showing) this.scheduleFrame();
  }

  stackRegion(stack, area) {
    const { flow, members } = stack;
    const region = {
      x: area.width * flow.x / 100,
      y: area.height * flow.y / 100,
      width: area.width * flow.width / 100,
      height: area.height * flow.height / 100,
    };
    let bottom = region.y + region.height;
    for (let index = members.length - 1; index >= 0; index -= 1) {
      const item = members[index];
      item.rect.x = region.x;
      item.rect.y = bottom - item.rect.height;
      item.clip = region;
      bottom -= item.rect.height;
    }
  }

  lineHeight() {
    if (this.lineHeightOverride !== null) {
      return this.lineHeightOverride();
    }
    const view = this.document.defaultView;
    if (view === null || view === undefined || typeof view.getComputedStyle !== "function") {
      return 0;
    }
    const first = this.cues.values().next().value;
    if (first === undefined) {
      return 0;
    }
    const style = view.getComputedStyle(first.node);
    const size = Number.parseFloat(style.fontSize);
    return Number.isFinite(size) ? size * 1.3 : 0;
  }

  axisStart(axis, extent, size, lineHeight) {
    const position = axis.unit === "lines"
      ? axis.offset * lineHeight
      : extent * axis.offset / 100;
    const shift = size * anchorShift[axis.anchor];
    return axis.from === "end" ? extent - position - size : position - shift;
  }

  avoidOverlaps(item, placed, area, limit, lineHeight) {
    const { cue, rect } = item;
    const vertical = isVertical(cue);
    const towardStart = vertical
      ? cue.writing_mode === "vertical_rl"
      : cue.box.vertical.from === "end" || cue.box.vertical.anchor === "end";
    const collides = (candidate) => placed.some((other) =>
      (cue.region === null || other.cue.region === null || cue.region === other.cue.region) &&
      intersects(candidate, other.rect));
    const low = 0;
    const high = vertical
      ? Math.max(0, area.width - rect.width)
      : Math.max(low, Math.min(area.height - rect.height, limit === null ? Infinity : limit - rect.height));
    const axis = vertical ? "x" : "y";
    const extent = vertical ? "width" : "height";
    const search = (towardLow) => {
      const candidate = { ...rect };
      for (let step = 0; step < maxAvoidanceSteps; step += 1) {
        const blocker = placed.find((other) =>
          (cue.region === null || other.cue.region === null || cue.region === other.cue.region) &&
          intersects(candidate, other.rect));
        if (blocker === undefined) {
          return candidate;
        }
        const target = towardLow
          ? blocker.rect[axis] - candidate[extent]
          : blocker.rect[axis] + blocker.rect[extent];
        const clamped = Math.min(Math.max(target, low), high);
        if (clamped === candidate[axis]) {
          return null;
        }
        candidate[axis] = clamped;
      }
      return null;
    };
    if (!collides(rect)) {
      return;
    }
    const found = search(towardStart) ?? search(!towardStart);
    if (found !== null) {
      rect.x = found.x;
      rect.y = found.y;
    }
  }

  offsetDelta(items, offset, area, limit) {
    if (offset === 0 || !Number.isFinite(offset) || items.length === 0 ||
        offset < -50 || offset > 50) {
      return 0;
    }
    const flow = items.filter((item) => item.cue.placement === "flow");
    if (flow.length === 0) {
      return 0;
    }
    const requested = area.height * offset / 100;
    const top = Math.min(...flow.map((item) => item.rect.y));
    const bottom = Math.max(...flow.map((item) => item.rect.y + item.rect.height));
    const topDelta = -top;
    const bottomDelta = Math.min(area.height, limit ?? area.height) - bottom;
    if (topDelta <= bottomDelta) {
      return Math.min(Math.max(requested, topDelta), bottomDelta);
    }
    return Math.min(Math.max(requested, Math.min(0, bottomDelta)), Math.max(0, topDelta));
  }

  dispose() {
    if (this.disposed) {
      return;
    }
    this.showing = false;
    if (this.framePending) this.cancelFrame?.(this.frameToken);
    this.framePending = false;
    this.frameToken = null;
    this.clear();
    this.disposed = true;
    this.resizeObserver?.disconnect();
    this.regionLayer.remove();
    this.bitmapLayer.remove();
    this.safe.remove();
    this.source = null;
  }
}
