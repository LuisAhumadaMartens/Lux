import { mkdir, writeFile } from "node:fs/promises";
import { resolve } from "node:path";

const pngSignature = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const stemPattern = /^[A-Za-z0-9._-]{1,128}$/;
const extensions = new Set(["png", "html", "json"]);
const versionPattern = /^[0-9A-Za-z .()_+-]{1,64}$/;

export const maxEvidenceBytes = 16 * 1024 * 1024;
export const maxEvidenceText = 1024 * 1024;
const maxString = 2000;
const maxItems = 500;
const maxDepth = 6;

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

export function boundedText(value, limit = maxEvidenceText) {
  if (typeof value !== "string") {
    throw new TypeError("The page source is not text");
  }
  return value.length > limit ? value.slice(0, limit) : value;
}

export function browserVersion(value) {
  return typeof value === "string" && versionPattern.test(value) ? value : null;
}

export function plainValue(value, depth = 0) {
  if (value === null || typeof value === "boolean") {
    return value;
  }
  if (typeof value === "number") {
    return Number.isFinite(value) ? value : null;
  }
  if (typeof value === "string") {
    return value.length > maxString ? value.slice(0, maxString) : value;
  }
  if (depth >= maxDepth) {
    return null;
  }
  if (Array.isArray(value)) {
    return value.slice(0, maxItems).map((item) => plainValue(item, depth + 1));
  }
  if (typeof value === "object") {
    const plain = {};
    for (const key of Object.keys(value).slice(0, maxItems)) {
      plain[key.slice(0, maxString)] = plainValue(value[key], depth + 1);
    }
    return plain;
  }
  return null;
}

export async function writeEvidence(directory, stem, extension, content) {
  if (!stemPattern.test(stem) || !extensions.has(extension)) {
    throw new Error(`${stem}.${extension} is not an evidence file name`);
  }
  await mkdir(directory, { recursive: true });
  await writeFile(resolve(directory, `${stem}.${extension}`), content);
}
