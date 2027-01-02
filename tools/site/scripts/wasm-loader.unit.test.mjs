import assert from "node:assert/strict";
import { test } from "node:test";
import { loadWasm, selectWasmVariant } from "../../../web/wasm-loader.mjs";

test("honours explicit single mode and worker preference", () => {
  assert.deepEqual(selectWasmVariant({
    threading: "single",
    useWorker: false,
    crossOriginIsolated: true,
    sharedArrayBuffer: true,
  }), {
    asset: "lux-single.js",
    threaded: false,
    useWorker: false,
  });
});

test("falls back when threaded mode lacks isolation support", () => {
  assert.deepEqual(selectWasmVariant({
    threading: "threaded",
    crossOriginIsolated: false,
    sharedArrayBuffer: true,
  }), {
    asset: "lux-single.js",
    threaded: false,
    useWorker: true,
  });
});

test("loads only the selected artifact", async () => {
  const seen = [];
  const result = await loadWasm({
    artifacts: {
      "lux-single.js": "single",
      "lux-threaded.js": "threaded",
    },
    settings: { threading: "auto", useWorker: false },
    environment: { crossOriginIsolated: false, sharedArrayBuffer: false },
    instantiate: async (artifact, variant) => {
      seen.push(artifact);
      return { artifact, variant };
    },
  });
  assert.deepEqual(seen, ["single"]);
  assert.equal(result.variant.useWorker, false);
});

test("does not resolve until the browser has answered for its codec claims", async (context) => {
  let answer;
  const answered = new Promise((resolve) => {
    answer = resolve;
  });
  context.after(() => {
    delete globalThis.MediaSource;
    delete globalThis.navigator.mediaCapabilities;
  });
  globalThis.MediaSource = class {
    static isTypeSupported() {
      return true;
    }
  };
  Object.defineProperty(globalThis.navigator, "mediaCapabilities", {
    configurable: true,
    value: { decodingInfo: () => answered },
  });
  let resolved = false;
  const loading = loadWasm({
    artifacts: { "lux-single.js": "single" },
    settings: { threading: "single" },
    instantiate: async (artifact) => ({ artifact }),
  }).then((loaded) => {
    resolved = true;
    return loaded;
  });
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(resolved, false);
  answer({ supported: false });
  assert.equal((await loading).artifact, "single");
});
