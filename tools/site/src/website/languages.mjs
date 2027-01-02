import { readFileSync } from "node:fs";
import { join } from "node:path";
import { z } from "astro/zod";
import { repositoryRoot } from "../docs.mjs";
import { sitePath } from "../site.mjs";
import { checkContent, guideCatalogue, languages, showcase, text } from "./content.mjs";
import { controlsKeys, settingGroupsKeys, textKeys } from "./translation-keys.mjs";

export { languages };

const mainLanguage = languages[0].id;
const themeIndex = JSON.parse(readFileSync(join(repositoryRoot, "themes/index.json"), "utf8"));
const themeKeys = themeIndex.themes.map(({ id }) => id).filter(id => !showcase.retired.includes(id));
const summaryKeys = guideCatalogue.groups.flatMap(([, pages]) => pages.map(([slug]) => slug)).filter(slug => slug !== "web");
const browserFallbacks = ["Terminal", "Serve this folder over HTTP to load Lux."];
const exact = (keys, schema = text) => z.strictObject(Object.fromEntries(keys.map(key => [key, schema])));

export function checkLocale(lang, data) {
  return checkContent(localeFile(lang), z.strictObject({
    headlineEmphasisFirst: z.boolean(),
    text: exact(textKeys),
    controls: exact(controlsKeys),
    browserFallbacks: exact(browserFallbacks),
    settingGroups: exact(settingGroupsKeys),
    guideSummaries: exact(summaryKeys, lang === mainLanguage ? z.null() : text),
    themeDescriptions: exact(themeKeys),
  }), data);
}

function localeFile(lang) {
  return "content/i18n/" + lang + ".json";
}

function readLocale(lang) {
  const file = localeFile(lang);
  try {
    return JSON.parse(readFileSync(join(repositoryRoot, "tools/site", file), "utf8"));
  } catch (error) {
    throw new Error("Cannot read " + file + "\n" + error.message, { cause: error });
  }
}

const translations = new Map(languages.map(({ id }) => [id, checkLocale(id, readLocale(id))]));

export function localeContent(lang) {
  const content = translations.get(lang);
  if (!content) throw new Error("Unknown website language " + lang);
  return content;
}

export const localeRoot = lang => sitePath + languages.find(item => item.id === lang).dir;

export function translator(lang) {
  const { text, controls } = localeContent(lang);
  return key => {
    if (Object.hasOwn(text, key)) return text[key];
    if (Object.hasOwn(controls, key)) return controls[key];
    throw new Error(localeFile(lang) + ": unknown text key " + JSON.stringify(key));
  };
}

export function runtime(lang) {
  const content = localeContent(lang);
  const controls = lang === mainLanguage ? Object.entries(content.controls).filter(([key, value]) => key !== value) : Object.entries(content.controls);
  const overrides = Object.entries(content.browserFallbacks).filter(([key, value]) => key !== value);
  return Object.fromEntries([...controls, ...overrides]);
}
