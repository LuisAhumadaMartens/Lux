import { z } from "astro/zod";
import themeIndex from "../../../../themes/index.json" with { type: "json" };
import examples from "../../content/examples.json" with { type: "json" };
import guides from "../../content/guides.json" with { type: "json" };
import inspection from "../../content/inspector.json" with { type: "json" };
import localeList from "../../content/locales.json" with { type: "json" };
import links from "../../content/navigation.json" with { type: "json" };
import scenes from "../../content/show.json" with { type: "json" };
import themes from "../../content/showcase.json" with { type: "json" };
import cards from "../../content/social-cards.json" with { type: "json" };
import { controlsKeys, textKeys } from "./translation-keys.mjs";

export const text = z.string().refine(value => value.trim().length > 0, "Expected non-empty text");

export function checkContent(file, schema, data) {
  const result = schema.safeParse(data);
  if (!result.success) throw new Error(file + "\n" + z.prettifyError(result.error));
  return result.data;
}

const translationKeys = new Set([...textKeys, ...controlsKeys]);
const unknownTranslation = key => "Unknown translation key " + JSON.stringify(key);
const translationKey = text.pipe(z.string().refine(key => translationKeys.has(key), {
  error: issue => unknownTranslation(issue.input)
}));
const name = z.string().regex(/^[a-z0-9-]+$/);
const positive = z.number().positive();
const sitePath = z.string().regex(/^(?:[^/\s]+\/)*$/);
const labelled = z.tuple([name, translationKey]);
const presetLink = z.tuple([translationKey, name]);
const nonEmpty = schema => z.array(schema).min(1, "Expected at least one entry");

function inspectorLabels(keys) {
  return z.partialRecord(z.enum(keys), translationKey).superRefine((labels, context) => {
    for (const key of keys) {
      if (!Object.hasOwn(labels, key)) {
        context.addIssue({ code: "custom", path: [key], message: "Missing inspector choice" });
      }
    }
  });
}

const localesSchema = nonEmpty(z.strictObject({
  id: name,
  tag: text,
  territory: text,
  label: text,
  dir: sitePath
})).refine(items => items[0]?.dir === "" &&
  items.slice(1).every(({ id, dir }) => dir === id + "/") &&
  new Set(items.map(({ id }) => id)).size === items.length, "Expected the default language first and a unique directory for every other language");

const navigationSchema = z.strictObject({
  header: nonEmpty(z.strictObject({ text: translationKey, path: sitePath, page: name })),
  policies: nonEmpty(labelled)
});

const guidesSchema = z.strictObject({
  groups: nonEmpty(z.tuple([translationKey, nonEmpty(labelled)])),
  actions: z.record(name, presetLink)
});

const inspectorSchema = z.strictObject({
  moments: inspectorLabels(["controls", "settings", "statistics", "ended", "ad", "loading", "error"]),
  sizes: inspectorLabels(["large", "medium", "small", "mini", "tiny"]),
  devices: inspectorLabels(["phone", "sideways", "tablet", "tv"]),
  skipSteps: nonEmpty(positive),
  skipFeedback: inspectorLabels(["theme", "arrow", "number", "icon"])
});

const showOption = z.tuple([name, text]).superRefine(([value, label], context) => {
  if (value === "auto" && !translationKeys.has(label)) {
    context.addIssue({ code: "custom", path: [1], message: unknownTranslation(label) });
  }
});

const showSchema = nonEmpty(z.strictObject({
  id: name,
  title: translationKey,
  description: translationKey,
  field: z.enum(["track", "height"]).optional(),
  options: nonEmpty(showOption).optional()
}).refine(step => step.field !== "height" || step.options !== undefined, {
  path: ["options"], message: "Height requires at least one option"
}));

const themeIds = new Set(themeIndex.themes.map(({ id }) => id));
const screen = z.strictObject({ width: positive, height: positive, density: name, touch: z.boolean().optional() });
const picture = z.strictObject({ screen: name, film: name, time: z.number().nonnegative(), settings: z.boolean().optional() });

const showcaseSchema = z.strictObject({
  defaultTheme: text,
  retired: z.array(text),
  screens: z.record(name, screen).refine(screens => Object.keys(screens).length > 0, "Expected at least one screen"),
  chosen: z.array(picture.extend({ theme: name })),
  spare: nonEmpty(picture),
  journeyDevices: nonEmpty(z.tuple([name, name]))
}).superRefine(({ defaultTheme, retired, screens, chosen, spare }, context) => {
  if (retired.includes(defaultTheme)) {
    context.addIssue({ code: "custom", path: ["defaultTheme"], message: "Default theme is retired: " + defaultTheme });
  } else if (!themeIds.has(defaultTheme)) {
    context.addIssue({ code: "custom", path: ["defaultTheme"], message: "Unknown theme in themes/index.json: " + defaultTheme });
  }
  for (const [list, pictures] of [["chosen", chosen], ["spare", spare]]) {
    for (const [index, { screen }] of pictures.entries()) {
      if (!Object.hasOwn(screens, screen)) {
        context.addIssue({ code: "custom", path: [list, index, "screen"], message: "Unknown screen: " + screen });
      }
    }
  }
});

const examplesSchema = nonEmpty(z.strictObject({
  id: name,
  label: translationKey,
  status: translationKey,
  guide: name.nullable(),
  href: z.strictObject({ type: z.enum(["tree", "blob"]), path: text }),
  description: translationKey,
  excerpts: nonEmpty(z.strictObject({
    file: text,
    lines: nonEmpty(z.union([z.tuple([text]), z.tuple([text, z.number().int().positive()])]))
  }))
}));

const card = z.strictObject({ headline: translationKey, line: translationKey });
const socialCardsSchema = z.strictObject({ home: card, demo: card, themes: card, docs: card });

const schemas = {
  "locales.json": localesSchema,
  "navigation.json": navigationSchema,
  "guides.json": guidesSchema,
  "inspector.json": inspectorSchema,
  "show.json": showSchema,
  "showcase.json": showcaseSchema,
  "examples.json": examplesSchema,
  "social-cards.json": socialCardsSchema
};

export const checkSiteContent = (file, data) => checkContent("content/" + file, schemas[file], data);

export const languages = checkSiteContent("locales.json", localeList);
export const navigation = checkSiteContent("navigation.json", links);
export const guideCatalogue = checkSiteContent("guides.json", guides);
export const inspector = checkSiteContent("inspector.json", inspection);
export const showSteps = checkSiteContent("show.json", scenes);
export const showcase = checkSiteContent("showcase.json", themes);
export const platformExamples = checkSiteContent("examples.json", examples);
export const socialCards = checkSiteContent("social-cards.json", cards);
