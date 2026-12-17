import { mkdir, writeFile } from "node:fs/promises";
import { resolve, sep } from "node:path";

const pngSignature = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const stemPattern = /^[A-Za-z0-9._-]{1,128}$/;
const extensions = new Set(["png", "json"]);
const versionPattern = /^[0-9A-Za-z .()_+-]{1,64}$/;

export const maxEvidenceBytes = 16 * 1024 * 1024;
export const maxEvidenceText = 1024 * 1024;
const maxString = 2000;
const maxItems = 500;
const maxDepth = 6;
const maxVersionParts = 8;
const hexDigits = Array.from("0123456789abcdef");
const trustedCharacters = Array.from({ length: 0x7f - 0x20 }, (_, index) => String.fromCharCode(0x20 + index)).concat(["\n", "\t"]);

export function pngFromBase64(text) {
  if (typeof text !== "string" || text.length > maxEvidenceBytes * 2 || !/^[A-Za-z0-9+/]+={0,2}$/.test(text)) {
    throw new Error("The screenshot is not base64 text");
  }
  const bytes = Buffer.from(text, "base64");
  if (bytes.length > maxEvidenceBytes || !bytes.subarray(0, pngSignature.length).equals(pngSignature)) {
    throw new Error("The screenshot is not a PNG image of a bounded size");
  }
  return bytes;
}

export function browserVersion(value) {
  return typeof value === "string" && versionPattern.test(value) ? value : null;
}

export function trustedText(text, limit = maxString) {
  let result = "";
  for (const character of text.slice(0, limit)) {
    const index = trustedCharacters.indexOf(character);
    result += index < 0 ? "?" : trustedCharacters[index];
  }
  return result;
}

function number(value) {
  return typeof value === "number" && Number.isFinite(value) ? Number(value) : null;
}

function boolean(value) {
  return value === true ? true : value === false ? false : null;
}

function digits(value) {
  if (typeof value !== "string" || !/^[0-9]{1,15}$/.test(value)) {
    return null;
  }
  return String(Number(value));
}

function hexadecimal(value) {
  if (typeof value !== "string" || !/^[0-9a-f]{1,64}$/.test(value)) {
    return null;
  }
  let result = "";
  for (let index = 0; index < value.length; index += 1) {
    result += hexDigits.find((digit) => digit === value.charAt(index)) ?? "0";
  }
  return result;
}

function version(value) {
  const text = browserVersion(value);
  if (text === null) {
    return null;
  }
  return (text.match(/[0-9]+/g) ?? []).slice(0, maxVersionParts).map((part) => String(Number(part))).join(".");
}

function member(value, allowed) {
  return allowed.find((candidate) => candidate === value) ?? null;
}

function build(value, rule, depth) {
  if (depth > maxDepth) {
    throw new Error("The evidence schema is nested too deeply");
  }
  switch (rule.kind) {
    case "number":
      return number(value);
    case "boolean":
      return boolean(value);
    case "digits":
      return digits(value);
    case "hexadecimal":
      return hexadecimal(value);
    case "version":
      return version(value);
    case "one-of":
      return member(value, rule.values);
    case "list": {
      const items = Array.isArray(value) ? value.slice(0, maxItems) : [];
      return items.map((item) => build(item, rule.item, depth + 1));
    }
    case "record": {
      const source = typeof value === "object" && value !== null ? value : {};
      const record = {};
      for (const key of Object.keys(rule.fields)) {
        record[key] = build(source[key], rule.fields[key], depth + 1);
      }
      return record;
    }
    case "constant":
      return rule.value;
    default:
      throw new Error("The evidence schema has an unknown rule");
  }
}

export const evidence = {
  number: { kind: "number" },
  boolean: { kind: "boolean" },
  digits: { kind: "digits" },
  hexadecimal: { kind: "hexadecimal" },
  version: { kind: "version" },
  oneOf: (values) => ({ kind: "one-of", values: Array.from(values) }),
  list: (item) => ({ kind: "list", item }),
  record: (fields) => ({ kind: "record", fields }),
  constant: (value) => ({ kind: "constant", value }),
};

async function evidencePath(directory, stem, extension) {
  if (typeof stem !== "string" || !stemPattern.test(stem) || !extensions.has(extension)) {
    throw new Error(`${stem}.${extension} is not an evidence file name`);
  }
  const root = resolve(directory);
  const target = resolve(root, `${stem}.${extension}`);
  if (!target.startsWith(`${root}${sep}`)) {
    throw new Error(`${stem}.${extension} is outside the evidence directory`);
  }
  await mkdir(root, { recursive: true });
  return target;
}

export async function writeJsonEvidence(directory, stem, value, schema) {
  const target = await evidencePath(directory, stem, "json");
  const text = `${JSON.stringify(build(value, schema, 0), null, 2)}\n`;
  if (text.length > maxEvidenceText) {
    throw new Error("The evidence record is larger than the size limit");
  }
  await writeFile(target, text, "utf8");
}

export async function writePngEvidence(directory, stem, base64) {
  const bytes = pngFromBase64(base64);
  const target = await evidencePath(directory, stem, "png");
  await writeFile(target, bytes);
}
