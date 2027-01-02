import { readFileSync } from "node:fs";
import { join } from "node:path";
import { pathToFileURL } from "node:url";
import { docsRoot, repositoryRoot } from "../docs.mjs";
import { sitePath } from "../site.mjs";
import { languages, localeContent, localeRoot, translator } from "./languages.mjs";
import { markdown } from "./markdown.mjs";
import { guideCatalogue } from "./content.mjs";

export const { groups, actions: guideActions } = guideCatalogue;

export const guidePath = slug => "guides/" + slug + "/";
export const guideFile = slug => join(docsRoot, "guides", slug + ".md");

const isFallback = (lang, slug) => lang !== "en" && slug !== "web";

export const guideFallbacks = new Set(languages.flatMap(({ id }) => groups.flatMap(([, pages]) => pages)
  .filter(([slug]) => isFallback(id, slug)).map(([slug]) => localeRoot(id) + guidePath(slug))));

function translateWeb(source, lang) {
  const blocks = new Map([...source.matchAll(/^```(\w+)[^]*?^```/gm)].map(match => [match[1], match[0]]));
  const template = readFileSync(join(repositoryRoot, "tools/site/content/guides", lang, "web.md"), "utf8");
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
    const intro = fallback ? localeContent(lang).guideSummaries[page.slug] : "";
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
