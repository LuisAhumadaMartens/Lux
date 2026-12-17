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

export function plainValue(value, depth = 0, textLimit = maxString) {
  if (value === null) {
    return null;
  }
  if (typeof value === "boolean") {
    return value ? true : false;
  }
  if (typeof value === "number") {
    return Number.isFinite(value) ? Number(value) : null;
  }
  if (typeof value === "string") {
    return trustedText(value, textLimit);
  }
  if (depth >= maxDepth) {
    return null;
  }
  if (Array.isArray(value)) {
    return value.slice(0, maxItems).map((item) => plainValue(item, depth + 1, textLimit));
  }
  if (typeof value === "object") {
    const plain = {};
    for (const key of Object.keys(value).slice(0, maxItems)) {
      plain[trustedText(key)] = plainValue(value[key], depth + 1, textLimit);
    }
    return plain;
  }
  return null;
}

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

export async function writeJsonEvidence(directory, stem, value, textLimit = maxString) {
  const target = await evidencePath(directory, stem, "json");
  const text = `${JSON.stringify(plainValue(value, 0, textLimit), null, 2)}\n`;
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
