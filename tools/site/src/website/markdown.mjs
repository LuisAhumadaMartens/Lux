import { createMarkdownProcessor } from "@astrojs/markdown-remark";
import { remarkRepositoryLinks } from "../remark-repository-links.mjs";
import { repository, repositoryBranch, sitePath } from "../site.mjs";

const text = node => node.value ?? (node.children ?? []).map(text).join("");

function remarkDescription() {
  return (tree, file) => {
    const paragraph = tree.children.find(node => node.type === "paragraph" && node.children[0]?.type !== "strong");
    file.data.astro.frontmatter.description = paragraph ? text(paragraph) : "";
  };
}

let processor;
export function markdown() {
  processor ??= createMarkdownProcessor({
    syntaxHighlight: "prism",
    remarkPlugins: [[remarkRepositoryLinks, { base: sitePath, repository, branch: repositoryBranch }], remarkDescription]
  });
  return processor;
}
