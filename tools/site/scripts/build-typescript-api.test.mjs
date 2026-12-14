import assert from "node:assert/strict";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import { buildReference, documentDeclarations, readSidecar } from "./build-typescript-api.mjs";

test("reads one description per heading", () => {
  const entries = readSidecar("# Title\n\nIntro.\n\n## `First`\n\nOne.\n\n## `First.member`\n\nTwo\nlines.\n");
  assert.deepEqual([...entries], [["First", "One."], ["First.member", "Two\nlines."]]);
});

test("rejects duplicate, empty and comment-closing entries", () => {
  assert.throws(() => readSidecar("## A\n\nOne.\n\n## A\n\nTwo.\n"), /Duplicate/);
  assert.throws(() => readSidecar("## A\n\n"), /Invalid/);
  assert.throws(() => readSidecar("## A\n\nEnds */ here.\n"), /Invalid/);
});

test("adds descriptions to exports, members and nested literal members", () => {
  const source = [
    "export interface Box {",
    "  readonly size: number;",
    "  readonly cause: Box | { readonly truncated: true } | null;",
    "}",
    "export declare function open(box: Box): void;",
    "",
  ].join("\n");
  const entries = new Map([
    ["Box", "A box."],
    ["Box.size", "Width."],
    ["Box.cause", "Cause."],
    ["Box.cause.truncated", "Cut short."],
    ["open", "Opens it."],
  ]);
  const used = new Set();
  const output = documentDeclarations("box.d.ts", source, entries, new Map(), used);
  for (const text of ["A box.", "Width.", "Cause.", "Cut short.", "Opens it."]) {
    assert.ok(output.includes(text), text);
  }
  assert.deepEqual([...used].sort(), [...entries.keys()].sort());
});

test("reports exported declarations without a description", () => {
  const source = "export interface Box {\n  readonly size: number;\n}\n";
  assert.throws(
    () => documentDeclarations("box.d.ts", source, new Map([["Box", "A box."]]), new Map(), new Set()),
    /Missing TypeScript API documentation[\s\S]*Box\.size/,
  );
});

test("does not require descriptions for private members", () => {
  const source = "export class Box {\n  private secret: number;\n  readonly size: number;\n}\n";
  const output = documentDeclarations(
    "box.d.ts", source, new Map([["Box", "A box."], ["Box.size", "Width."]]), new Map(), new Set());
  assert.ok(output.includes("Width."));
});

test("builds the reference for the public declarations", async () => {
  const output = mkdtempSync(join(tmpdir(), "lux-typescript-api-test-"));
  try {
    await buildReference(output);
    assert.ok(existsSync(join(output, "index.html")));
    const page = readFileSync(join(output, "classes", "LuxPlayer.html"), "utf8");
    assert.match(page, /Playback controller shaped like an HTML media element/);
  } finally {
    rmSync(output, { recursive: true, force: true });
  }
});
