import assert from "node:assert/strict";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import { buildDemo, repositoryRoot } from "../demo/build.mjs";
import { buildPlayground } from "../playground/build.mjs";
import { assemble } from "./assemble.mjs";

test("publishes the playground and its assets beside the demo under a project base path", (t) => {
  const work = mkdtempSync(join(tmpdir(), "lux-playground-build-"));
  t.after(() => rmSync(work, { recursive: true, force: true }));
  const site = join(work, "site");
  mkdirSync(site);
  writeFileSync(join(site, "index.html"), "Docs");
  const demo = join(work, "demo");
  buildDemo({ output: demo });
  const playground = join(work, "playground");
  buildPlayground({ output: playground });

  const { artefact } = assemble({
    site,
    output: join(work, "out"),
    base: "/lux/",
    subtrees: [{ route: "demo", source: demo }, { route: "playground", source: playground }],
  });
  const page = join(artefact, "playground");
  assert.equal(artefact, join(work, "out", "lux"));
  const html = readFileSync(join(page, "index.html"), "utf8");
  assert.match(html, /href="\.\.\/demo\/design-tokens\.css"/);
  assert.match(html, /src="\.\/main\.mjs"/);
  assert.match(readFileSync(join(page, "preview.vtt"), "utf8"), /^WEBVTT/);
  assert.match(readFileSync(join(page, "export.mjs"), "utf8"), /export function exportOverrides/);
  assert.deepEqual(readFileSync(join(page, "preview.mp4")),
    readFileSync(join(repositoryRoot, "test/umbra/demux/fixtures/abr_baseline_160x90.mp4")));
  for (const path of ["resolver.json", "primitives.tokens.json", "semantic.tokens.json", "components.tokens.json", "contexts/scheme-light.tokens.json"]) {
    assert.equal(readFileSync(join(page, "tokens", path), "utf8"),
      readFileSync(join(repositoryRoot, "themes/classic/tokens", path), "utf8"));
  }
  assert.equal(readFileSync(join(page, "tokens/contract.json"), "utf8"),
    readFileSync(join(repositoryRoot, "design/contract/contract.json"), "utf8"));
  assert.match(readFileSync(join(page, "../demo/design-tokens.css"), "utf8"), /--lux-player-/);
});
