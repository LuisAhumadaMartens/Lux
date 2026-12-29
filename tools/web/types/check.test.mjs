import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";

const here = dirname(fileURLToPath(import.meta.url));
const tsc = join(here, "node_modules", "typescript", "bin", "tsc");
const available = existsSync(tsc);
const requiresCompiler = { skip: !available && "run npm ci in tools/web/types" };
const ts = available ? (await import("@typescript/typescript6")).default : undefined;

const flags = [
  "--ignoreConfig", "--noEmit", "--strict", "--exactOptionalPropertyTypes",
  "--target", "es2023", "--lib", "es2023,dom", "--module", "esnext",
  "--moduleResolution", "bundler", "--allowImportingTsExtensions",
  "--verbatimModuleSyntax", "--types", "", "--pretty", "false"
];

const rejected = [
  ["misspelt-event-name.ts", "TS2345"],
  ["misspelt-removed-event-name.ts", "TS2345"],
  ["listener-for-another-event.ts", "TS2345"],
  ["misspelt-setting-key.ts", "TS2345"],
  ["string-for-integer-setting.ts", "TS2345"],
  ["number-for-boolean-setting.ts", "TS2345"],
  ["string-for-list-setting.ts", "TS2345"],
  ["string-for-app-setting.ts", "TS2345"],
  ["misspelt-reset-user-setting-key.ts", "TS2345"],
  ["unknown-enum-value.ts", "TS2345"],
  ["boolean-setting-read-as-string.ts", "TS2322"],
  ["can-play-type-compared-with-a-number.ts", "TS2367"],
  ["number-for-cue-id.ts", "TS2322"],
  ["track-id-read-as-number.ts", "TS2322"],
  ["misspelt-ui-intent.ts", "TS2345"],
  ["misspelt-ui-section.ts", "TS2769"],
  ["misspelt-ad-restriction-kind.ts", "TS2367"],
  ["ad-time-mapping-without-previous-break.ts", "TS2741"]
];

function compile(arguments_) {
  const result = spawnSync(process.execPath, [tsc, ...arguments_], { cwd: here, encoding: "utf8" });
  assert.equal(result.error, undefined);
  return result;
}

function diagnostics(output) {
  return output.split("\n").filter((line) => /: error TS\d+:/.test(line));
}

function explicitAnyDiagnostics(filename, source) {
  const declaration = ts.createSourceFile(filename, source, ts.ScriptTarget.Latest);
  const found = [];
  function visit(node) {
    if (node.kind === ts.SyntaxKind.AnyKeyword) {
      const { line, character } = declaration.getLineAndCharacterOfPosition(node.getStart(declaration));
      found.push(`${filename}:${line + 1}:${character + 1}: explicit 'any' type`);
    }
    ts.forEachChild(node, visit);
  }
  visit(declaration);
  return found;
}

test("the public SDK declaration contains no explicit any types", requiresCompiler, () => {
  const filename = "web/lux.d.ts";
  const source = readFileSync(join(here, "../../..", filename), "utf8");
  const found = explicitAnyDiagnostics(filename, source);
  assert.equal(found.length, 0, found.join("\n"));
});

test("the declaration check reports explicit any types at their locations", requiresCompiler, () => {
  const filename = "fixtures/explicit-any.d.ts";
  const source = readFileSync(join(here, filename), "utf8");
  assert.deepEqual(explicitAnyDiagnostics(filename, source), [
    "fixtures/explicit-any.d.ts:2:10: explicit 'any' type",
    "fixtures/explicit-any.d.ts:3:27: explicit 'any' type",
  ]);
});

test("the declaration check allows any in prose, property names and string types", requiresCompiler, () => {
  const source = [
    "/* Accepts any supported format. */",
    'export type Format = { any: "any" };',
  ].join("\n");
  assert.deepEqual(explicitAnyDiagnostics("format.d.ts", source), []);
});

test("the declaration file and a typed consumer compile cleanly", requiresCompiler, () => {
  const result = compile(["--project", "tsconfig.json", "--pretty", "false"]);
  assert.equal(result.status, 0, result.stdout + result.stderr);
});

for (const [name, code] of rejected) {
  test(`${name} fails to compile with ${code}`, requiresCompiler, () => {
    const file = join("negative", name);
    const result = compile([...flags, file]);
    assert.notEqual(result.status, 0);
    const found = diagnostics(result.stdout);
    assert.equal(found.length, 1, result.stdout);
    assert.ok(found[0].startsWith(`${file.split("\\").join("/")}(`), found[0]);
    assert.ok(found[0].includes(`error ${code}:`), found[0]);
  });
}

test("every negative fixture is listed", () => {
  const listed = new Set(rejected.map(([name]) => name));
  const files = readdirSync(join(here, "negative"));
  assert.deepEqual(new Set(files), listed);
});
