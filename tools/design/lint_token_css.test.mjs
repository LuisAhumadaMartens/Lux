import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import stylelint from "stylelint";

const configFile = new URL("./stylelint.config.json", import.meta.url).pathname;
const sheet = readFileSync(
  new URL("../../antumbra/generated/design-tokens.css", import.meta.url),
  "utf8",
);

async function lint(code) {
  const { results } = await stylelint.lint({
    code,
    codeFilename: "design-tokens.css",
    configFile,
  });
  return results[0].warnings.map((warning) => warning.rule);
}

function seeded(block) {
  return `${sheet}\n${block}\n`;
}

test("the generated token sheet passes", async () => {
  assert.deepEqual(await lint(sheet), []);
});

test("the config lists its rules without a shared preset", () => {
  const config = JSON.parse(readFileSync(configFile, "utf8"));
  assert.equal(config.extends, undefined);
});

const violations = {
  "alpha-value-notation": ":root {\n  --lux-a: rgb(0% 0% 0% / 0.5);\n}",
  "at-rule-no-unknown": "@lux-unknown {\n  :root {\n    --lux-a: 1;\n  }\n}",
  "block-no-empty": ":host {\n}",
  "color-function-notation": ":root {\n  --lux-a: rgb(0, 0, 0);\n}",
  "color-hex-length": ":root {\n  color: #ffffff;\n}",
  "color-no-invalid-hex": ":root {\n  color: #fffffg;\n}",
  "custom-property-no-missing-var-function":
    ":root {\n  color: --lux-color-neutral-0;\n}",
  "custom-property-pattern": ":root {\n  --colour-primary: 1;\n}",
  "declaration-block-no-duplicate-custom-properties":
    ":root {\n  --lux-a: 1;\n  --lux-a: 2;\n}",
  "declaration-block-no-duplicate-properties":
    ":root {\n  color: red;\n  color: blue;\n}",
  "declaration-property-value-no-unknown": ":root {\n  color: 12px;\n}",
  "function-name-case": ":root {\n  --lux-a: RGB(0% 0% 0%);\n}",
  "length-zero-no-unit": ":root {\n  margin: 0px;\n}",
  "lightness-notation": ":root {\n  color: oklch(0.5 0.1 120deg);\n}",
  "media-feature-name-no-unknown":
    "@media (lux-unknown: none) {\n  :root {\n    --lux-a: 1;\n  }\n}",
  "media-feature-name-value-no-unknown":
    "@media (prefers-reduced-motion: sometimes) {\n  :root {\n    --lux-a: 1;\n  }\n}",
  "media-feature-range-notation":
    "@media (min-width: 600px) {\n  :root {\n    --lux-a: 1;\n  }\n}",
  "media-query-no-invalid":
    "@media (width >= ) {\n  :root {\n    --lux-a: 1;\n  }\n}",
  "no-duplicate-selectors": ":root,\n:host {\n  --lux-a: 1;\n}",
  "no-irregular-whitespace": ":root {\n  --lux-a:\u00a01;\n}",
  "number-max-precision": ":root {\n  --lux-a: cubic-bezier(0.123456, 0, 0, 1);\n}",
  "property-no-unknown": ":root {\n  colour: red;\n}",
  "selector-no-invalid": ":root.:host {\n  --lux-a: 1;\n}",
  "selector-not-notation": ":host(:not(.a):not(.b)) {\n  --lux-a: 1;\n}",
  "selector-pseudo-class-no-unknown": ":lux-unknown {\n  --lux-a: 1;\n}",
  "value-keyword-case": ":root {\n  display: BLOCK;\n}",
  "value-no-invalid": ":root {\n  color: red !imprtant;\n}",
};

for (const [rule, block] of Object.entries(violations)) {
  test(`a seeded ${rule} violation fails`, async () => {
    const rules = await lint(seeded(block));
    assert.ok(rules.includes(rule), `${rule} not reported: ${rules.join(", ")}`);
  });
}

test("an empty sheet fails", async () => {
  assert.ok((await lint("")).includes("no-empty-source"));
});

test("every rule in the config has a seeded violation", () => {
  const config = JSON.parse(readFileSync(configFile, "utf8"));
  const covered = new Set([...Object.keys(violations), "no-empty-source"]);
  assert.deepEqual(
    Object.keys(config.rules).filter((rule) => !covered.has(rule)),
    [],
  );
});
