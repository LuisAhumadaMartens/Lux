import { oklchValue } from "./theme.mjs";

export class ExportError extends Error {}

const tokenDirectory = "themes/classic/tokens";
const files = Object.freeze([
  { key: "primitives", name: "primitives.tokens.json" },
  { key: "semantic", name: "semantic.tokens.json" },
  { key: "components", name: "components.tokens.json" },
]);

function serialise(value, indent = "") {
  if (Array.isArray(value)) {
    if (value.every((item) => typeof item !== "object" || item === null)) {
      return `[${value.map((item) => JSON.stringify(item)).join(", ")}]`;
    }
    return `[\n${value.map((item) => `${indent}  ${serialise(item, `${indent}  `)}`).join(",\n")}\n${indent}]`;
  }
  if (value !== null && typeof value === "object") {
    const entries = Object.entries(value);
    if (entries.length === 0) {
      return "{}";
    }
    return `{\n${entries.map(([key, child]) =>
      `${indent}  ${JSON.stringify(key)}: ${serialise(child, `${indent}  `)}`).join(",\n")}\n${indent}}`;
  }
  return JSON.stringify(value);
}

export function serialiseTokens(document) {
  return `${serialise(document)}\n`;
}

function round(value) {
  return Number(value.toFixed(6));
}

function colourValue(red, green, blue, alpha) {
  const value = { colorSpace: "srgb", components: [red, green, blue].map(round) };
  if (alpha !== 1) {
    value.alpha = round(alpha);
  }
  return value;
}

function channel(text, scale) {
  return text.endsWith("%") ? Number(text.slice(0, -1)) / 100 : Number(text) / scale;
}

function toColour(text) {
  const hexMatch = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})?$/i.exec(text);
  if (hexMatch !== null) {
    const [red, green, blue, alpha] = hexMatch.slice(1).map((part) =>
      part === undefined ? 1 : Number.parseInt(part, 16) / 255);
    return { ...colourValue(red, green, blue, alpha), hex: text.slice(0, 7).toLowerCase() };
  }
  const oklch = oklchValue(text);
  if (oklch !== null) {
    return oklch;
  }
  const functional = /^rgb\(\s*(\S+)\s+(\S+)\s+(\S+?)(?:\s*\/\s*(\S+))?\s*\)$/i.exec(text);
  if (functional === null) {
    throw new ExportError(`Unsupported colour ${text}`);
  }
  const alpha = functional[4] === undefined ? 1 : channel(functional[4], 1);
  return colourValue(channel(functional[1], 255), channel(functional[2], 255), channel(functional[3], 255), alpha);
}

function toMeasurement(text, units) {
  const match = new RegExp(`^(.+?)(${units})$`, "i").exec(text);
  if (match === null) {
    throw new ExportError(`Unsupported measurement ${text}`);
  }
  return { value: Number(match[1]), unit: match[2].toLowerCase() };
}

function toShadow(text) {
  if (text.toLowerCase() === "none") {
    throw new ExportError("A shadow of none has no DTCG form; edit it to a visible shadow or reset it");
  }
  return text.split(/,\s+/).map((layer) => {
    const match = /^(inset\s+)?(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(.+)$/i.exec(layer.trim());
    if (match === null) {
      throw new ExportError(`Unsupported shadow ${text}`);
    }
    const shadow = {
      color: toColour(match[6]),
      offsetX: toMeasurement(match[2], "px|rem"),
      offsetY: toMeasurement(match[3], "px|rem"),
      blur: toMeasurement(match[4], "px|rem"),
      spread: toMeasurement(match[5], "px|rem"),
    };
    if (match[1] !== undefined) {
      shadow.inset = true;
    }
    return shadow;
  });
}

export function toDtcgValue(type, text) {
  switch (type) {
    case "color":
      return toColour(text);
    case "dimension":
      return toMeasurement(text, "px|rem");
    case "duration":
      return toMeasurement(text, "ms|s");
    case "cubicBezier":
      return text.replace(/^cubic-bezier\(/i, "").replace(/\)$/, "").split(",").map(Number);
    case "fontFamily":
      return text.split(",").map((family) => family.trim().replace(/^"(.*)"$/, "$1"));
    case "fontWeight":
    case "number":
      return Number(text);
    case "shadow":
      return toShadow(text);
    default:
      throw new ExportError(`Unsupported token type ${type}`);
  }
}

function locate(document, name) {
  let node = document;
  for (const segment of name.split(".")) {
    if (node === null || typeof node !== "object" || !Object.hasOwn(node, segment)) {
      return null;
    }
    node = node[segment];
  }
  if (Object.hasOwn(node, "$value")) {
    return node;
  }
  return Object.hasOwn(node, "$root") ? node.$root : null;
}

function insert(group, name, leaf, token) {
  let node = group;
  for (const segment of name.split(".")) {
    if (!Object.hasOwn(node, segment)) {
      node[segment] = {};
    }
    node = node[segment];
    if (Object.hasOwn(node, "$value")) {
      throw new ExportError(`Token ${name} collides with another override`);
    }
  }
  if (Object.hasOwn(node, leaf)) {
    throw new ExportError(`Token ${name} collides with another override`);
  }
  node[leaf] = token;
}

function wrapper(type, value, description, tier) {
  const token = { $type: type, $value: value, $description: description };
  if (tier !== null) {
    token.$extensions = { "com.lux": { tier } };
  }
  return token;
}

function appendGroup(primitives, group) {
  const ending = "\n  }\n}\n";
  if (!primitives.endsWith(ending)) {
    throw new ExportError("The primitive token file has an unexpected layout");
  }
  return `${primitives.slice(0, -"\n}\n".length)},\n  "playground": ${serialise(group, "  ")}\n}\n`;
}

function diffLines(before, after) {
  const rows = before.length;
  const columns = after.length;
  const lengths = Array.from({ length: rows + 1 }, () => new Int32Array(columns + 1));
  for (let row = rows - 1; row >= 0; row -= 1) {
    for (let column = columns - 1; column >= 0; column -= 1) {
      lengths[row][column] = before[row] === after[column]
        ? lengths[row + 1][column + 1] + 1
        : Math.max(lengths[row + 1][column], lengths[row][column + 1]);
    }
  }
  const operations = [];
  let row = 0;
  let column = 0;
  while (row < rows && column < columns) {
    if (before[row] === after[column]) {
      operations.push([" ", before[row]]);
      row += 1;
      column += 1;
    } else if (lengths[row + 1][column] >= lengths[row][column + 1]) {
      operations.push(["-", before[row]]);
      row += 1;
    } else {
      operations.push(["+", after[column]]);
      column += 1;
    }
  }
  for (; row < rows; row += 1) {
    operations.push(["-", before[row]]);
  }
  for (; column < columns; column += 1) {
    operations.push(["+", after[column]]);
  }
  return operations;
}

function splitLines(text) {
  return text.endsWith("\n") ? text.slice(0, -1).split("\n") : text.split("\n");
}

export function unifiedDiff(path, before, after) {
  if (before === after) {
    return "";
  }
  const first = splitLines(before);
  const second = splitLines(after);
  let prefix = 0;
  while (prefix < first.length && prefix < second.length && first[prefix] === second[prefix]) {
    prefix += 1;
  }
  let suffix = 0;
  while (suffix < first.length - prefix && suffix < second.length - prefix &&
         first[first.length - 1 - suffix] === second[second.length - 1 - suffix]) {
    suffix += 1;
  }
  const operations = [
    ...first.slice(0, prefix).map((line) => [" ", line]),
    ...diffLines(first.slice(prefix, first.length - suffix), second.slice(prefix, second.length - suffix)),
    ...first.slice(first.length - suffix).map((line) => [" ", line]),
  ];
  const context = 3;
  const changed = operations.flatMap(([kind], index) => kind === " " ? [] : [index]);
  const hunks = [];
  for (const index of changed) {
    const last = hunks.at(-1);
    if (last !== undefined && index - last.end <= 2 * context) {
      last.end = index;
    } else {
      hunks.push({ start: index, end: index });
    }
  }
  const lines = [
    `diff --git a/${path} b/${path}`,
    `--- a/${path}`,
    `+++ b/${path}`,
  ];
  for (const hunk of hunks) {
    const start = Math.max(0, hunk.start - context);
    const end = Math.min(operations.length, hunk.end + context + 1);
    const slice = operations.slice(start, end);
    const oldBefore = operations.slice(0, start).filter(([kind]) => kind !== "+").length;
    const newBefore = operations.slice(0, start).filter(([kind]) => kind !== "-").length;
    const oldCount = slice.filter(([kind]) => kind !== "+").length;
    const newCount = slice.filter(([kind]) => kind !== "-").length;
    lines.push(`@@ -${oldCount === 0 ? oldBefore : oldBefore + 1},${oldCount} ` +
      `+${newCount === 0 ? newBefore : newBefore + 1},${newCount} @@`);
    lines.push(...slice.map(([kind, line]) => `${kind}${line}`));
  }
  return `${lines.join("\n")}\n`;
}

export function exportOverrides(sources, catalog, edits) {
  const semantic = JSON.parse(sources.semantic);
  const components = JSON.parse(sources.components);
  for (const [name, document] of [["semantic", semantic], ["components", components]]) {
    if (serialiseTokens(document) !== sources[name]) {
      throw new ExportError(`The ${name} token file does not match the export layout`);
    }
  }
  const documents = { Semantic: semantic, Component: components };
  const primitiveGroup = {};
  const semanticGroup = {};
  const byName = new Map(catalog.map((token) => [token.name, token]));
  const changes = [];
  for (const name of [...edits.keys()].sort()) {
    const entry = byName.get(name);
    if (entry === undefined) {
      throw new ExportError(`Unknown token ${name}`);
    }
    const target = locate(documents[entry.group], name);
    if (target === null) {
      throw new ExportError(`Token ${name} is missing from the shipped sources`);
    }
    const css = edits.get(name);
    const before = target.$value;
    insert(primitiveGroup, name, "value",
      wrapper(entry.type, toDtcgValue(entry.type, css), `Playground override of ${name}.`, null));
    if (entry.group === "Semantic") {
      target.$value = `{playground.${name}.value}`;
    } else {
      insert(semanticGroup, name, "alias",
        wrapper(entry.type, `{playground.${name}.value}`, `Playground override of ${name}.`, "semantic"));
      target.$value = `{playground.${name}.alias}`;
    }
    changes.push({ name, tier: entry.group.toLowerCase(), before, after: css });
  }
  if (Object.keys(semanticGroup).length > 0) {
    semantic.playground = semanticGroup;
  }
  const updated = {
    primitives: Object.keys(primitiveGroup).length === 0 ? sources.primitives : appendGroup(sources.primitives, primitiveGroup),
    semantic: serialiseTokens(semantic),
    components: serialiseTokens(components),
  };
  const output = files.map(({ key, name }) => ({
    name,
    path: `${tokenDirectory}/${name}`,
    text: updated[key],
    changed: updated[key] !== sources[key],
  }));
  const patch = files.map(({ key, name }) =>
    unifiedDiff(`${tokenDirectory}/${name}`, sources[key], updated[key])).join("");
  return { files: output, patch, changes };
}

export function themeFolder(source, overrides, id) {
  const encoder = new TextEncoder();
  const manifest = JSON.parse(new TextDecoder().decode(source.get("theme.json")));
  manifest.id = id;
  manifest.name = "Playground theme";
  manifest.version = "0.1.0";
  manifest.description = "A theme created in the Lux token playground from Classic.";
  const folder = new Map(source);
  folder.set("theme.json", encoder.encode(JSON.stringify(manifest, null, 2) + "\n"));
  for (const { name, text } of overrides.files) {
    folder.set(`tokens/${name}`, encoder.encode(text));
  }
  return folder;
}
