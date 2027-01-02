import { readFileSync } from "node:fs";
import { join } from "node:path";
import { pathToFileURL } from "node:url";
import { repositoryRoot } from "../docs.mjs";
import { localeRoot } from "./languages.mjs";
import { markdown } from "./markdown.mjs";

import { navigation } from "./content.mjs";

export const policyLinks = navigation.policies;
export const policyPath = slug => slug + "/";

export function policyFile(slug, lang) {
  return join(repositoryRoot, "tools/site/content/policies", lang, slug + ".md");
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
