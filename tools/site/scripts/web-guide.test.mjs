import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { registerHooks } from "node:module";
import { join } from "node:path";
import { pathToFileURL } from "node:url";
import { test } from "node:test";

import { repositoryRoot } from "../demo/build.mjs";

const examples = join(repositoryRoot, "test/consumer/examples/web");
const html = readFileSync(join(examples, "embed.html"), "utf8");
const importMap = JSON.parse(/<script type="importmap">([\s\S]*?)<\/script>/.exec(html)[1]).imports;
const source = readFileSync(join(examples, "embed.mjs"), "utf8");

function stub(code) {
  return `data:text/javascript,${encodeURIComponent(code)}`;
}

test("every import map target of the web guide page is an SDK file", () => {
  for (const [specifier, target] of Object.entries(importMap)) {
    const file = target.replace(/^\.\/lux\//, "");
    assert.ok(existsSync(join(repositoryRoot, "web", file)), `${specifier} points at missing web/${file}`);
  }
});

test("the web guide sample imports only specifiers its page maps", () => {
  const specifiers = [...source.matchAll(/^import .*?from "([^"]+)";$|^import "([^"]+)";$/gm)]
    .map((match) => match[1] ?? match[2]);
  assert.ok(specifiers.length > 0);
  for (const specifier of specifiers) {
    assert.ok(specifier in importMap, `${specifier} is not in the import map of embed.html`);
  }
});

test("the web guide sample loads the engine and attaches a player to the element", async () => {
  const calls = { defined: 0, created: [], attached: [] };
  globalThis.luxGuideCalls = calls;
  globalThis.document = { querySelector: () => null };
  globalThis.location = { href: "https://example.test/embed.html" };
  const engine = stub("export default async function create() { return { engine: true }; }");
  const table = {
    lux: stub(`export class LuxPlayer {
      static create(module, options) {
        globalThis.luxGuideCalls.created.push({ module, options });
        return { handle: "player" };
      }
    }`),
    "lux/fetch-transport": stub("export {};"),
    "lux/player-element": stub("export function defineLuxPlayer() { globalThis.luxGuideCalls.defined += 1; }"),
    "lux/wasm-loader": pathToFileURL(join(repositoryRoot, "web/wasm-loader.mjs")).href,
  };
  registerHooks({
    resolve(specifier, context, nextResolve) {
      return specifier in table ? { url: table[specifier], shortCircuit: true } : nextResolve(specifier, context);
    },
  });
  const { embed } = await import(pathToFileURL(join(examples, "embed.mjs")).href);
  const video = { tag: "video" };
  const element = {
    videoElement: video,
    attachPlayer(player) {
      calls.attached.push(player);
    },
    src: "",
  };
  const player = await embed({ element, source: "https://media.test/a.m3u8", engineUrl: engine });
  assert.equal(calls.defined, 1);
  assert.deepEqual(calls.created, [{ module: { engine: true }, options: { video } }]);
  assert.deepEqual(calls.attached, [player]);
  assert.equal(element.src, "https://media.test/a.m3u8");
});

test("the web guide sample plays only https addresses and http addresses on localhost", async () => {
  const { embed, playableAddress } = await import(pathToFileURL(join(examples, "embed.mjs")).href);
  const base = "https://example.test/embed.html";
  assert.equal(playableAddress("https://media.test/a.m3u8", base), "https://media.test/a.m3u8");
  assert.equal(playableAddress("http://localhost:8080/a.m3u8", base), "http://localhost:8080/a.m3u8");
  assert.equal(playableAddress("http://127.0.0.1/a.mpd", base), "http://127.0.0.1/a.mpd");
  assert.equal(playableAddress("http://[::1]/a.mpd", base), "http://[::1]/a.mpd");
  assert.equal(playableAddress("/media/a.m3u8", base), "https://example.test/media/a.m3u8");
  for (const refused of [
    "javascript:alert(1)",
    "data:text/html,<script>alert(1)</script>",
    "http://media.test/a.m3u8",
    "http://localhost.evil.test/a.m3u8",
    "file:///etc/passwd",
    "https://",
  ]) {
    assert.equal(playableAddress(refused, base), null, refused);
  }
  assert.equal(playableAddress("http://[::", undefined), null);
  const element = { src: "", videoElement: {}, attachPlayer() {} };
  await assert.rejects(embed({ element, source: "javascript:alert(1)", engineUrl: "unused" }), /https addresses/);
  assert.equal(element.src, "");
});
