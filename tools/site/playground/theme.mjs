export const editHints = Object.freeze({
  color: "oklch(70% 0.15 250), #rrggbb or #rrggbbaa",
  dimension: "12px or 1rem",
  fontFamily: "Avenir Next, sans-serif",
  fontWeight: "1 to 1000",
  number: "1.5",
  duration: "120ms or 0.12s",
  cubicBezier: "cubic-bezier(0.2, 0, 0.4, 1)",
  shadow: "0px 2px 6px 0px oklch(0% 0 0 / 0.5)",
});

const genericFamilies = new Set([
  "serif", "sans-serif", "monospace", "cursive", "fantasy", "system-ui", "ui-serif",
  "ui-sans-serif", "ui-monospace", "ui-rounded", "math", "emoji", "fangsong",
]);
const decimal = /^[+-]?(?:\d+(?:\.\d+)?|\.\d+)(?:e[+-]?\d+)?$/i;
const dimension = /^(.+?)(px|rem)$/i;
const duration = /^(.+?)(ms|s)$/i;
const hexColour = /^#(?:[0-9a-f]{6}|[0-9a-f]{8})$/i;

function collectTokens(node, path, inheritedType, group, tokens) {
  const type = node.$type ?? inheritedType;
  if (Object.hasOwn(node, "$value")) {
    if (Object.hasOwn(editHints, type)) {
      tokens.push({
        name: path.join("."),
        group,
        type,
        description: node.$description ?? "",
      });
    }
    return;
  }

  for (const [name, child] of Object.entries(node)) {
    if (name === "$root") {
      collectTokens(child, path, type, group, tokens);
    } else if (!name.startsWith("$")) {
      collectTokens(child, [...path, name], type, group, tokens);
    }
  }
}

export function editableTokens(semanticDocument, componentDocument) {
  const tokens = [];
  collectTokens(semanticDocument, [], null, "Semantic", tokens);
  collectTokens(componentDocument, [], null, "Component", tokens);
  return tokens;
}

export function propertyName(name) {
  return `--lux-${name.replaceAll(".", "-")}`;
}

function parseNumber(input) {
  if (!decimal.test(input)) {
    return null;
  }
  const value = Number(input);
  return Number.isFinite(value) ? value : null;
}

function parseMeasurement(value, pattern, minimum) {
  const match = pattern.exec(value);
  if (match === null) {
    return null;
  }
  const magnitude = parseNumber(match[1]);
  return magnitude !== null && magnitude >= minimum ? `${magnitude}${match[2].toLowerCase()}` : null;
}

function parseCubicBezier(value) {
  const match = /^cubic-bezier\(([^()]*)\)$/i.exec(value);
  if (match === null) {
    return null;
  }
  const points = match[1].split(",").map((point) => parseNumber(point.trim()));
  if (points.length !== 4 || points.includes(null) || points[0] < 0 || points[0] > 1 ||
      points[2] < 0 || points[2] > 1) {
    return null;
  }
  return `cubic-bezier(${points.join(", ")})`;
}

function parseRgbChannel(input, maximum) {
  const percentage = input.endsWith("%");
  const value = parseNumber(percentage ? input.slice(0, -1) : input);
  return value !== null && value >= 0 && value <= (percentage ? 100 : maximum)
    ? `${value}${percentage ? "%" : ""}`
    : null;
}

export function oklchValue(input) {
  const match = /^oklch\(\s*([^\s/]+)\s+([^\s/]+)\s+([^\s/]+?)(?:\s*\/\s*([^\s/]+))?\s*\)$/i.exec(input);
  if (match === null) {
    return null;
  }
  const percentage = match[1].endsWith("%");
  const lightness = parseNumber(percentage ? match[1].slice(0, -1) : match[1]);
  const chroma = parseNumber(match[2]);
  const hue = parseNumber(match[3].replace(/deg$/i, ""));
  const opacity = match[4] === undefined ? 1 : parseNumber(match[4].replace(/%$/, ""));
  if (lightness === null || chroma === null || hue === null || opacity === null) {
    return null;
  }
  const alpha = match[4]?.endsWith("%") ? opacity / 100 : opacity;
  if (lightness < 0 || lightness > (percentage ? 100 : 1) ||
      chroma < 0 || chroma > 1 || alpha < 0 || alpha > 1) {
    return null;
  }
  const percent = percentage ? lightness : lightness * 100;
  const degrees = Number(((hue % 360 + 360) % 360).toFixed(6)) % 360;
  const fraction = Number((percent / 100).toFixed(8));
  const endpoint = fraction === 0 || fraction === 1;
  const value = {
    colorSpace: "oklch",
    components: [fraction, endpoint ? 0 : chroma, endpoint ? 0 : degrees],
  };
  if (alpha !== 1) {
    value.alpha = alpha;
  }
  return value;
}

function parseColour(input) {
  if (hexColour.test(input)) {
    return input.toLowerCase();
  }
  const value = oklchValue(input);
  if (value === null) {
    return null;
  }
  const [lightness, chroma, hue] = value.components;
  const percent = Number((lightness * 100).toFixed(6));
  return `oklch(${percent}% ${chroma} ${hue}${value.alpha === undefined ? "" : ` / ${value.alpha}`})`;
}

function parseShadowColour(input) {
  const colour = parseColour(input);
  if (colour !== null) {
    return colour;
  }
  const match = /^rgb\(\s*([^\s/]+)\s+([^\s/]+)\s+([^\s/]+?)(?:\s*\/\s*([^\s/]+))?\s*\)$/i.exec(input);
  if (match === null) {
    return null;
  }
  const channels = match.slice(1, 4).map((channel) => parseRgbChannel(channel, 255));
  const alpha = match[4] === undefined ? "" : parseRgbChannel(match[4], 1);
  if (channels.includes(null) || alpha === null) {
    return null;
  }
  return `rgb(${channels.join(" ")}${alpha === "" ? "" : ` / ${alpha}`})`;
}

function parseShadowLayer(input) {
  const parts = input.trim().split(/\s+/);
  const inset = parts[0].toLowerCase() === "inset";
  const start = inset ? 1 : 0;
  const lengths = parts.slice(start, start + 4).map(
    (length, index) => parseMeasurement(length, dimension, index === 2 ? 0 : -Infinity),
  );
  const colour = parseShadowColour(parts.slice(start + 4).join(" "));
  if (lengths.length !== 4 || lengths.includes(null) || colour === null) {
    return null;
  }
  return `${inset ? "inset " : ""}${lengths.join(" ")} ${colour}`;
}

function parseShadow(value) {
  if (value.toLowerCase() === "none") {
    return "none";
  }
  const layers = value.split(",").map(parseShadowLayer);
  return layers.includes(null) ? null : layers.join(", ");
}

function parseFontFamily(input) {
  const families = input.split(",").map((family) => family.trim());
  if (!families.every((family) => /^(?:"[\p{L}\p{N}][\p{L}\p{N} -]*"|[\p{L}\p{N}][\p{L}\p{N} -]*)$/u.test(family))) {
    return null;
  }
  return families.map((family) => genericFamilies.has(family.toLowerCase())
    ? family.toLowerCase()
    : `"${family.replaceAll('"', "")}"`).join(", ");
}

function canonicalEdit(token, value) {
  switch (token.type) {
    case "color":
      return parseColour(value);
    case "dimension":
      return parseMeasurement(value, dimension, -Infinity);
    case "duration":
      return parseMeasurement(value, duration, 0);
    case "cubicBezier":
      return parseCubicBezier(value);
    case "shadow":
      return parseShadow(value);
    case "fontFamily":
      return parseFontFamily(value);
    case "fontWeight": {
      const weight = parseNumber(value);
      return weight !== null && weight >= 1 && weight <= 1000 ? String(weight) : null;
    }
    case "number": {
      const number = parseNumber(value);
      return number === null ? null : String(number);
    }
    default:
      return null;
  }
}

export function parseEdit(token, input) {
  const maximumLength = 512;
  if (typeof input !== "string" || input.length > maximumLength) {
    return null;
  }
  const value = canonicalEdit(token, input.trim());
  return value !== null && value.length <= maximumLength ? value : null;
}

export function readEdits(hash, catalog) {
  const params = new URLSearchParams(hash.replace(/^#/, ""));
  const edits = new Map();
  for (const token of catalog) {
    const value = parseEdit(token, params.get(token.name));
    if (value !== null) {
      edits.set(token.name, value);
    }
  }
  return edits;
}

export function writeEdits(edits) {
  const params = new URLSearchParams();
  for (const name of [...edits.keys()].sort()) {
    params.set(name, edits.get(name));
  }
  return params.size === 0 ? "" : `#${params}`;
}

export function compositeOver([r, g, b, alpha], background) {
  return [r, g, b].map((channel, index) => alpha * channel + (1 - alpha) * background[index]);
}

export function relativeLuminance(rgb) {
  const linear = rgb.map((value) => value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4);
  return linear[0] * 0.2126 + linear[1] * 0.7152 + linear[2] * 0.0722;
}

export function contrastRatio(foreground, background) {
  const first = relativeLuminance(compositeOver(foreground, background));
  const second = relativeLuminance(background);
  return (Math.max(first, second) + 0.05) / (Math.min(first, second) + 0.05);
}
