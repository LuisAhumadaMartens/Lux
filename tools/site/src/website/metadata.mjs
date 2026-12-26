import { sitePath, siteUrl } from "../site.mjs";
import { languages, translator } from "./languages.mjs";

export const descriptionLimit = 200;
export const socialImageSize = { width: 1200, height: 630 };
export const socialImageFile = lang => "social/" + lang + ".png";
export const socialImageAlt = "Lux, an open-source video player";

export function summarise(text) {
  const plain = text.replace(/\s+/g, " ").trim();
  if (plain.length <= descriptionLimit) return plain;
  const head = plain.slice(0, descriptionLimit);
  const sentence = head.lastIndexOf(". ");
  if (sentence >= descriptionLimit / 2) return head.slice(0, sentence + 1);
  return head.slice(0, head.lastIndexOf(" ")).replace(/[.,;:]$/, "") + "…";
}

export function socialImageTags(lang) {
  const t = translator(lang);
  return [
    ["og:image", new URL(sitePath + socialImageFile(lang), siteUrl).href],
    ["og:image:type", "image/png"],
    ["og:image:width", String(socialImageSize.width)],
    ["og:image:height", String(socialImageSize.height)],
    ["og:image:alt", t(socialImageAlt)]
  ].map(([property, content]) => ({ property, content }));
}

export function pageMetadata({ lang, path, title, description }) {
  if (!description) throw new Error("Missing description for " + lang + "/" + path);
  const language = languages.find(item => item.id === lang);
  const canonical = new URL(language.dir + path, siteUrl).href;
  const name = title + " · Lux";
  const summary = summarise(description);
  const properties = [
    ["og:type", "website"],
    ["og:site_name", "Lux"],
    ["og:title", name],
    ["og:description", summary],
    ["og:url", canonical],
    ["og:locale", language.territory],
    ...languages.filter(item => item !== language).map(item => ["og:locale:alternate", item.territory])
  ].map(([property, content]) => ({ property, content }));
  return {
    title: name,
    canonical,
    meta: [
      { name: "description", content: summary },
      ...properties,
      ...socialImageTags(lang),
      { name: "twitter:card", content: "summary_large_image" }
    ]
  };
}
