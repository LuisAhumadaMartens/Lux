import { preRelease, sitePath, siteUrl } from "../site.mjs";
import { descriptionLimit, summarise } from "../summarise.mjs";
import { languages, translator } from "./languages.mjs";

export { descriptionLimit, summarise };
export const socialImageSize = { width: 1200, height: 630 };
export const socialCards = {
  home: { headline: "Open-source video player", line: "HLS and DASH, with themes, subtitles and ads." },
  demo: { headline: "Try the video player", line: "Play HLS and DASH in your browser." },
  themes: { headline: "Video player themes", line: "See each one on the real player." },
  docs: { headline: "Video player docs", line: "Guides for the web, Swift and C++." }
};
export const socialImageFile = (lang, kind = "home") => "social/" + kind + "-" + lang + ".jpg";

export function socialCard(path) {
  if (path === "demo/") return "demo";
  if (path === "inspect/" || path === "marketplace/") return "themes";
  return path.startsWith("guides/") ? "docs" : "home";
}

export function socialImageTags(lang, kind = "home") {
  const t = translator(lang);
  return [
    ["og:image", new URL(sitePath + socialImageFile(lang, kind), siteUrl).href],
    ["og:image:type", "image/jpeg"],
    ["og:image:width", String(socialImageSize.width)],
    ["og:image:height", String(socialImageSize.height)],
    ["og:image:alt", "Lux · " + t(socialCards[kind].headline)]
  ].map(([property, content]) => ({ property, content }));
}

export function homeTitle(lang) {
  const t = translator(lang);
  return ["Lux", t("Open-source video player"), ...(preRelease ? [t("Pre-release")] : [])].join(" · ");
}

export function alternates(path, untranslated = new Set()) {
  const offered = languages.filter(item => !untranslated.has(sitePath + item.dir + path));
  if (offered.length < 2) return [];
  const address = item => new URL(item.dir + path, siteUrl).href;
  return [...offered.map(item => ({ hreflang: item.id, href: address(item) })), { hreflang: "x-default", href: address(languages[0]) }];
}

export function pageMetadata({ lang, path, title, description, original = false }) {
  if (!description) throw new Error("Missing description for " + lang + "/" + path);
  const language = languages.find(item => item.id === lang);
  const canonical = new URL((original ? "" : language.dir) + path, siteUrl).href;
  const name = path === "" ? homeTitle(lang) : title + " · Lux";
  const summary = summarise(description);
  const image = socialImageTags(lang, socialCard(path));
  const properties = [
    ["og:type", path.startsWith("guides/") ? "article" : "website"],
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
      ...image,
      { name: "twitter:card", content: "summary_large_image" },
      { name: "twitter:title", content: name },
      { name: "twitter:description", content: summary },
      { name: "twitter:image", content: image[0].content },
      { name: "twitter:image:alt", content: image.at(-1).content }
    ]
  };
}
