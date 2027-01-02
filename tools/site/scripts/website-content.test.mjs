import assert from "node:assert/strict";
import { test } from "node:test";
import { checkLocale, languages, localeContent } from "../src/website/languages.mjs";

for (const { id } of languages) {
  test(id + " reports a missing interface key", () => {
    const content = structuredClone(localeContent(id));
    delete content.text.openLuxDemo;
    assert.throws(() => checkLocale(id, content), new RegExp("i18n/" + id + "\\.json[^]*text\\.openLuxDemo"));
  });

  test(id + " reports an unknown interface key", () => {
    const content = structuredClone(localeContent(id));
    content.text.openLuxDmeo = content.text.openLuxDemo;
    assert.throws(() => checkLocale(id, content), new RegExp("i18n/" + id + "\\.json[^]*openLuxDmeo"));
  });

  test(id + " reports interface text with the wrong type", () => {
    const content = structuredClone(localeContent(id));
    content.text.openLuxDemo = 1;
    assert.throws(() => checkLocale(id, content), new RegExp("i18n/" + id + "\\.json[^]*expected string[^]*text\\.openLuxDemo"));
  });
}
