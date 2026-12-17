import assert from "node:assert/strict";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";

import { playbackFile } from "./wasm-startup-report-playback.mjs";

function sourceRoot() {
  const root = mkdtempSync(join(tmpdir(), "lux-playback-"));
  mkdirSync(join(root, "web", "generated"), { recursive: true });
  writeFileSync(join(root, "web", "lux.mjs"), "export const lux = 1;\n");
  writeFileSync(join(root, "web", "generated", "icons.mjs"), "export const icons = 1;\n");
  return root;
}

test("serves the web modules and the HLS fixtures by their fixed routes", async () => {
  const root = sourceRoot();
  try {
    const module = await playbackFile("/web/lux.mjs", root);
    assert.equal(module.type, "text/javascript");
    assert.equal(module.body.toString(), "export const lux = 1;\n");
    assert.equal((await playbackFile("/web/generated/icons.mjs", root)).type, "text/javascript");
    const playlist = await playbackFile("/hls/master.m3u8", root);
    assert.equal(playlist.type, "application/vnd.apple.mpegurl");
    assert.match(playlist.body.toString(), /^#EXTM3U/);
    assert.equal((await playbackFile("/hls/video_low/init.mp4", root)).type, "video/mp4");
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});

test("refuses every path outside the fixed routes", async () => {
  const root = sourceRoot();
  try {
    for (const path of [
      "/web/../lux.mjs",
      "/web/%2e%2e/lux.mjs",
      "/web/lux.mjs?x=1",
      "/web/lux.js",
      "/hls/../master.m3u8",
      "/hls/master.m3u8/../../../../etc/passwd",
      "/hls/other/index.m3u8",
      "/etc/passwd",
      "web/lux.mjs",
    ]) {
      assert.equal(await playbackFile(path, root), null, path);
    }
  } finally {
    rmSync(root, { recursive: true, force: true });
  }
});
