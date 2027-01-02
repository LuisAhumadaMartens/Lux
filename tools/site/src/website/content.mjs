import { z } from "astro/zod";
import examples from "../../content/examples.json" with { type: "json" };
import guides from "../../content/guides.json" with { type: "json" };
import inspection from "../../content/inspector.json" with { type: "json" };
import localeList from "../../content/locales.json" with { type: "json" };
import links from "../../content/navigation.json" with { type: "json" };
import scenes from "../../content/show.json" with { type: "json" };
import themes from "../../content/showcase.json" with { type: "json" };
import cards from "../../content/social-cards.json" with { type: "json" };

export const text = z.string().refine(value => value.trim().length > 0, "Expected non-empty text");

export function checkContent(file, schema, data) {
  const result = schema.safeParse(data);
  if (!result.success) throw new Error(file + "\n" + z.prettifyError(result.error));
  return result.data;
}

const name = z.string().min(1).regex(/^[a-z0-9-]+$/);
const label = z.string().min(1);
const labels = z.record(label, label);
const labelled = z.tuple([name, label]);
const positive = z.number().positive();
const sitePath = z.string().regex(/^(?:[^/]+\/)*$/);
const guidePage = z.tuple([name, label]);
const presetLink = z.tuple([label, name]);

export const languages = checkContent("content/locales.json", z.array(z.strictObject({
  id: name,
  tag: label,
  territory: label,
  label,
  dir: sitePath
})).min(1).refine(items => items[0].dir === "" &&
  items.slice(1).every(({ id, dir }) => dir === id + "/") &&
  new Set(items.map(({ id }) => id)).size === items.length, "Expected the default language first and a unique directory for every other language"), localeList);

export const navigation = checkContent("content/navigation.json", z.strictObject({
  header: z.array(z.strictObject({ text: label, path: sitePath, page: name })),
  policies: z.array(labelled)
}), links);

export const guideCatalogue = checkContent("content/guides.json", z.strictObject({
  groups: z.array(z.tuple([label, z.array(guidePage)])),
  actions: z.record(name, presetLink)
}), guides);

export const inspector = checkContent("content/inspector.json", z.strictObject({
  moments: labels,
  sizes: labels,
  devices: labels,
  skipSteps: z.array(positive),
  skipFeedback: labels
}), inspection);

export const showSteps = checkContent("content/show.json", z.array(z.strictObject({
  id: name,
  title: label,
  description: label,
  field: z.enum(["track", "height"]).optional(),
  options: z.array(z.tuple([label, label])).optional()
})), scenes);

const screen = z.strictObject({ width: positive, height: positive, density: name, touch: z.boolean().optional() });
const picture = z.strictObject({ screen: name, film: name, time: z.number().nonnegative(), settings: z.boolean().optional() });

export const showcase = checkContent("content/showcase.json", z.strictObject({
  defaultTheme: label,
  retired: z.array(label),
  screens: z.record(name, screen),
  chosen: z.array(picture.extend({ theme: name })),
  spare: z.array(picture).min(1),
  journeyDevices: z.array(z.tuple([name, name])).min(1)
}), themes);

export const platformExamples = checkContent("content/examples.json", z.array(z.strictObject({
  id: name,
  label,
  status: label,
  guide: name.nullable(),
  href: z.strictObject({ type: z.enum(["tree", "blob"]), path: label }),
  description: label,
  excerpts: z.array(z.strictObject({
    file: label,
    lines: z.array(z.union([z.tuple([label]), z.tuple([label, z.number().int().positive()])]))
  }))
})), examples);

const card = z.strictObject({ headline: label, line: label });
export const socialCards = checkContent("content/social-cards.json", z.strictObject({
  home: card, demo: card, themes: card, docs: card
}), cards);
