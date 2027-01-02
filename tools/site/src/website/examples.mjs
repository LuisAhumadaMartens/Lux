import { readFileSync } from "node:fs";
import { join } from "node:path";
import { repositoryRoot } from "../docs.mjs";
import { platformExamples } from "./content.mjs";
import { repository, repositoryBranch } from "../site.mjs";

function dedent(lines) {
  const margins = lines.filter((line) => line.trim() !== "").map((line) => /^ */.exec(line)[0].length);
  const margin = Math.min(...margins);
  return lines.map((line) => line.slice(margin));
}

export function excerpt(file, ranges, root = repositoryRoot) {
  const lines = readFileSync(join(root, file), "utf8").split("\n");
  return ranges.map(([first, count = 1]) => {
    const at = lines.findIndex((line) => line.trim() === first);
    if (at === -1) {
      throw new Error(`${file} no longer contains the line "${first}" that the homepage shows`);
    }
    return dedent(lines.slice(at, at + count)).join("\n");
  }).join("\n\n");
}

export function examples(root = repositoryRoot) {
  return platformExamples.map(({ href, excerpts, ...example }) => ({
    ...example,
    href: `${repository}/${href.type}/${repositoryBranch}/${href.path}`,
    code: excerpts.map(({ file, lines }) => excerpt(file, lines, root)).join("\n\n"),
  }));
}
