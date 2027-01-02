import assert from "node:assert/strict";
import { readdirSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";

import { docsRoot } from "../src/docs.mjs";
import { groups } from "../src/website/guides.mjs";
import { languages, localeContent } from "../src/website/languages.mjs";

const listed = groups.flatMap(([, pages]) => pages);
const written = readdirSync(join(docsRoot, "guides"))
  .filter(name => name.endsWith(".md") && name !== "README.md")
  .map(name => name.slice(0, -".md".length));

test("the website publishes every guide once", () => {
  assert.deepEqual(listed.map(([slug]) => slug).sort(), written.sort());
});

test("every guide but the translated web guide has a summary in both languages", () => {
  for (const [slug] of listed) {
    if (slug === "web") continue;
    for (const { id } of languages.slice(1)) assert.ok(localeContent(id).guideSummaries[slug], id + "/" + slug);
  }
});
