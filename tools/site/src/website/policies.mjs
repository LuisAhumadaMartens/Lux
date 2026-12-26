import { readFileSync } from "node:fs";
import { join } from "node:path";
import { pathToFileURL } from "node:url";
import { repositoryRoot } from "../docs.mjs";
import { localeRoot } from "./languages.mjs";
import { markdown } from "./markdown.mjs";

export const policyLinks = [["licence", "Licence"], ["privacy", "Privacy"], ["trademarks", "Name and mark"]];
export const policyPath = slug => slug + "/";

export function policyFile(slug, lang) {
  const file = lang === "en" ? join("policies", slug + ".md") : join("i18n", slug + "." + lang + ".md");
  return join(repositoryRoot, "tools/site/src/website", file);
}

export async function policies(lang) {
  const render = await markdown();
  return Promise.all(policyLinks.map(async ([slug]) => {
    const file = policyFile(slug, lang);
    const source = readFileSync(file, "utf8").replaceAll("](/", "](" + localeRoot("en"));
    const { code, metadata } = await render.render(source, { fileURL: pathToFileURL(file) });
    const title = metadata.headings.find(heading => heading.depth === 1).text;
    return { slug, title, description: metadata.frontmatter.description, article: code };
  }));
}
