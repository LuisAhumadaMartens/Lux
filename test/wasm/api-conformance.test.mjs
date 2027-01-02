import assert from "node:assert/strict";
import { resolve } from "node:path";
import { test } from "node:test";
import { pathToFileURL } from "node:url";

import { readApiConformanceCases } from "./api-conformance-cases.mjs";
import { replayApiConformance } from "./api-conformance.mjs";

const { default: createModule } = await import(pathToFileURL(resolve("lux_web_conformance_bindings.mjs")));
const module = await createModule();
const cases = await readApiConformanceCases();

for (const { name, source } of cases) {
  test(name, () => replayApiConformance(module, name, source));
}

test("reports the trace and step for an incorrect expectation", async () => {
  const [first] = cases;
  const wrong = first.source.replace(/^[ \t]*expect:.*$/m, "expect: wrong-event");
  assert.notEqual(wrong, first.source);
  await assert.rejects(replayApiConformance(module, first.name, wrong), (error) =>
    error.message.includes(first.name) && /\bstep 1\b/i.test(error.message));
});

test("the production module has no conformance driver exports", async () => {
  const { default: createProductionModule } = await import(pathToFileURL(resolve("../../web/lux_web_bindings.mjs")));
  const production = await createProductionModule();
  for (const operation of ["create", "attach", "step", "destroy"]) {
    assert.equal(production[`_lux_conformance_driver_${operation}`], undefined);
  }
});
