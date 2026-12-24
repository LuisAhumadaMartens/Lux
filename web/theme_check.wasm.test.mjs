import assert from "node:assert/strict";
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { join, relative, sep } from "node:path";
import { pathToFileURL } from "node:url";

import { checkTheme } from "./theme_check.mjs";

const [modulePath, corpus, bundles] = process.argv.slice(2);
const { default: createModule } = await import(pathToFileURL(modulePath));

function folderFiles(root) {
  return new Map(readdirSync(root, { recursive: true, withFileTypes: true })
    .filter((entry) => entry.isFile())
    .map((entry) => {
      const file = join(entry.parentPath, entry.name);
      return [relative(root, file).split(sep).join("/"), readFileSync(file)];
    }));
}

function caseTheme(directory, expectation) {
  const files = folderFiles(join(corpus, "base"));
  const overlay = join(directory, "files");
  if (existsSync(overlay)) {
    for (const [path, bytes] of folderFiles(overlay)) {
      files.set(path, bytes);
    }
  }
  for (const path of expectation.delete ?? []) {
    files.delete(path);
  }
  return { files: [...files].map(([path, bytes]) => ({ path, bytes })) };
}

const line = ({ severity, rule, file, member }) => `${severity} ${rule} ${file} ${member}`;

const cases = readdirSync(join(corpus, "cases"), { withFileTypes: true }).filter((entry) => entry.isDirectory());
assert.ok(cases.length > 0, "the corpus has no case");

for (const { name } of cases) {
  const directory = join(corpus, "cases", name);
  const expectation = JSON.parse(readFileSync(join(directory, "expected.json"), "utf8"));
  const official = expectation.official === true;
  const result = await checkTheme(createModule, caseTheme(directory, expectation), { strict: official });
  const actual = result.diagnostics
    .filter(({ rule }) => official || rule !== "theme.icon.omitted")
    .map((diagnostic) => (diagnostic.rule === "theme.icon.omitted"
      ? { ...diagnostic, rule: "theme.icon.required" }
      : diagnostic))
    .map(line)
    .sort();
  assert.deepEqual(actual, expectation.diagnostics.map(line).sort(), name);
  assert.equal(result.ok, expectation.diagnostics.length === 0, name);
}

const rules = (result) => result.diagnostics.map(({ rule }) => rule);

const members = [...folderFiles(join(corpus, "base"))].map(([path, bytes]) => (
  [path, path.endsWith(".json") ? JSON.parse(bytes.toString("utf8")) : bytes.toString("utf8")]
));
const bundle = new TextEncoder().encode(JSON.stringify({ bundle: 1, files: Object.fromEntries(members) }));
const packed = await checkTheme(createModule, { bundle });
assert.equal(packed.ok, true, JSON.stringify(packed.diagnostics));
assert.ok(rules(packed).includes("theme.bundle.canonical"), JSON.stringify(packed.diagnostics));

const incomplete = await checkTheme(createModule, { bundle: readFileSync(join(bundles, "minimal.lux")) });
assert.equal(incomplete.ok, false);
assert.ok(rules(incomplete).includes("theme.manifest.required"), JSON.stringify(incomplete.diagnostics));

const empty = await checkTheme(createModule, { files: [] });
assert.equal(empty.ok, false);
assert.ok(rules(empty).includes("theme.manifest.missing"), JSON.stringify(empty.diagnostics));
