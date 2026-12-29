import assert from "node:assert/strict";
import { readdir, readFile } from "node:fs/promises";

export async function readApiConformanceCases() {
  const directory = new URL("../api_conformance/traces/", import.meta.url);
  const files = await readdir(directory, { withFileTypes: true });
  const names = files.filter((file) => file.isFile() && file.name.endsWith(".trace"))
    .map((file) => file.name).sort();
  assert.ok(names.length > 0, "No shared API conformance traces found");
  return Promise.all(names.map(async (name) => ({
    name,
    source: await readFile(new URL(encodeURIComponent(name), directory), "utf8"),
  })));
}
