import { readFileSync } from "node:fs";
import { join } from "node:path";
import { pathToFileURL } from "node:url";
import { docsRoot, repositoryRoot } from "../docs.mjs";
import { sitePath } from "../site.mjs";
import { languages, localeRoot, translator } from "./languages.mjs";
import { markdown } from "./markdown.mjs";
import { summaries } from "./summaries.mjs";

export const groups = [
  ["Get started", [
    ["start", "Start here"], ["web", "Web"], ["frameworks", "React, Vue and Angular"], ["apple", "Swift"], ["cpp-cmake", "C++"], ["lux-cli", "Command line"]
  ]],
  ["How to", [
    ["control-the-player-from-code", "Control it from code"], ["change-the-theme", "Change the theme"],
    ["add-subtitles", "Add subtitles"], ["player-behaviour", "How the player behaves"]
  ]],
  ["Playback", [
    ["live-streaming", "HLS, DASH and live"], ["quality-tracks-and-buffering", "Quality and buffering"],
    ["text-and-captions", "Text and captions"], ["accessibility", "Accessibility"],
    ["hdr", "HDR and colour"], ["network-protocols", "Network protocols"],
    ["sample-films", "Sample films"]
  ]],
  ["Ads and protection", [
    ["ads", "Ads"], ["ima-ads-android", "IMA ads on Android"], ["ima-ads-web", "IMA ads on the web"], ["ima-dai-web", "IMA DAI on the web"], ["drm", "DRM"]
  ]],
  ["Player themes", [
    ["designing-a-theme", "Design your own theme"], ["theme-icons", "Theme icons"], ["theme-fonts", "Theme fonts"], ["animating-a-theme", "Animating a theme"],
    ["signing-a-theme", "Signing a theme"]
  ]],
  ["Maintenance", [
    ["performance", "Performance"], ["av-sync-capture", "A/V sync capture"], ["troubleshooting", "Troubleshooting"], ["versioning-and-migration", "Migration"]
  ]]
];

export const guidePath = slug => "guides/" + slug + "/";
export const guideFile = slug => join(docsRoot, "guides", slug + ".md");

const isFallback = (lang, slug) => lang !== "en" && slug !== "web";

export const guideFallbacks = new Set(languages.flatMap(({ id }) => groups.flatMap(([, pages]) => pages)
  .filter(([slug]) => isFallback(id, slug)).map(([slug]) => localeRoot(id) + guidePath(slug))));

function translateWeb(source, lang) {
  const blocks = new Map([...source.matchAll(/^```(\w+)[^]*?^```/gm)].map(match => [match[1], match[0]]));
  const template = readFileSync(join(repositoryRoot, "tools/site/src/website/i18n/web." + lang + ".md"), "utf8");
  return template.replace(/{{(\w+)}}/g, (_, key) => {
    if (!blocks.has(key)) throw new Error("Missing web guide sample " + key);
    return blocks.get(key);
  });
}

export async function guides(lang) {
  const t = translator(lang);
  const root = localeRoot(lang);
  const render = await markdown();
  const list = groups.flatMap(([group, pages]) => pages.map(([slug, label]) => ({ group, slug, label })));
  return Promise.all(list.map(async page => {
    const file = guideFile(page.slug);
    const source = readFileSync(file, "utf8");
    const title = source.split("\n")[0].replace(/^#\s+/, "");
    const fallback = isFallback(lang, page.slug);
    const intro = fallback ? summaries[page.slug]?.[lang === "es" ? 0 : 1] ?? "" : "";
    const body = lang !== "en" && !fallback ? "# " + title + "\n\n" + translateWeb(source, lang) : source;
    const { code, metadata } = await render.render(body, { fileURL: pathToFileURL(file) });
    const article = root === sitePath ? code : code.replaceAll('href="' + sitePath + "guides/", 'href="' + root + "guides/");
    return {
      ...page,
      root,
      fallback,
      intro,
      label: t(page.label),
      title: fallback ? t(page.label) : title,
      article,
      headings: metadata.headings.filter(h => h.depth === 2),
      description: fallback ? intro : metadata.frontmatter.description
    };
  }));
}
