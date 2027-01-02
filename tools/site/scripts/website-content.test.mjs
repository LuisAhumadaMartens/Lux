import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";
import { checkSiteContent } from "../src/website/content.mjs";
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

const read = file => JSON.parse(readFileSync(new URL("../content/" + file, import.meta.url), "utf8"));

function rejects(file, path, detail, edit) {
  test(file + " rejects " + detail + " at " + (path || "the root"), () => {
    const data = read(file);
    edit(data);
    assert.throws(() => checkSiteContent(file, data), error => {
      assert.ok(error.message.startsWith("content/" + file + "\n"), error.message);
      assert.ok(error.message.includes(detail), error.message);
      if (path) assert.ok(error.message.includes("at " + path), error.message);
      return true;
    });
  });
}

rejects("showcase.json", "defaultTheme", "Unknown theme in themes/index.json", data => {
  data.defaultTheme = "cat.lux.theme.unknown";
});
rejects("showcase.json", "defaultTheme", "Default theme is retired", data => {
  data.retired.push(data.defaultTheme);
});
for (const list of ["chosen", "spare"]) {
  rejects("showcase.json", list + "[0].screen", "Unknown screen: unknown", data => {
    data[list][0].screen = "unknown";
  });
}
rejects("showcase.json", "screens", "Expected at least one screen", data => {
  data.screens = {};
});

for (const [group, first] of [
  ["moments", "controls"], ["sizes", "large"], ["devices", "phone"], ["skipFeedback", "theme"]
]) {
  rejects("inspector.json", group + "." + first, "Missing inspector choice", data => {
    data[group] = {};
  });
}
rejects("inspector.json", "moments.ended", "Missing inspector choice", data => {
  delete data.moments.ended;
});
rejects("inspector.json", "moments", 'Unrecognized key: "unknown"', data => {
  data.moments.unknown = "settings";
});
rejects("inspector.json", "skipSteps", "Expected at least one entry", data => {
  data.skipSteps = [];
});
rejects("navigation.json", "header", "Expected at least one entry", data => {
  data.header = [];
});
rejects("guides.json", "groups[0][1]", "Expected at least one entry", data => {
  data.groups[0][1] = [];
});
rejects("show.json", "[2].options", "Height requires at least one option", data => {
  delete data[2].options;
});
rejects("examples.json", "[0].excerpts[0].lines", "Expected at least one entry", data => {
  data[0].excerpts[0].lines = [];
});
rejects("show.json", "", "Expected at least one entry", data => {
  data.length = 0;
});

rejects("locales.json", "[0].label", "Expected non-empty text", data => {
  data[0].label = " \t";
});
rejects("examples.json", "[0].href.path", "Expected non-empty text", data => {
  data[0].href.path = "   ";
});
rejects("social-cards.json", "home.headline", "Expected non-empty text", data => {
  data.home.headline = " \n";
});
rejects("navigation.json", "header[0].text", 'Unknown translation key "unknown"', data => {
  data.header[0].text = "unknown";
});
rejects("guides.json", "actions.web[0]", 'Unknown translation key "unknown"', data => {
  data.actions.web[0] = "unknown";
});
rejects("inspector.json", "moments.controls", 'Unknown translation key "unknown"', data => {
  data.moments.controls = "unknown";
});
rejects("show.json", "[2].options[0][1]", 'Unknown translation key "unknown"', data => {
  data[2].options[0][1] = "unknown";
});
rejects("examples.json", "[0].status", 'Unknown translation key "unknown"', data => {
  data[0].status = "unknown";
});
rejects("social-cards.json", "home.line", 'Unknown translation key "unknown"', data => {
  data.home.line = "unknown";
});

test("inspector choices retain the order in the catalogue", () => {
  const data = read("inspector.json");
  data.moments = Object.fromEntries(Object.entries(data.moments).reverse());
  assert.deepEqual(Object.keys(checkSiteContent("inspector.json", data).moments), Object.keys(data.moments));
});
