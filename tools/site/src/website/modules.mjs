import { existsSync, readFileSync } from "node:fs";
import { join, posix } from "node:path";
import { repositoryRoot } from "../docs.mjs";
import { sitePath } from "../site.mjs";

const folders = [["demo/lux/", "web"], ["demo/", "tools/site/public/demo"], ["demo/", "tools/site/demo"]];
const statements = /(?:^|\n)\s*(?:import|export)\b[^"';]*?["']([^"']+)["']/g;

function sourceOf(path) {
  return folders.filter(([prefix]) => path.startsWith(prefix))
    .map(([prefix, folder]) => join(repositoryRoot, folder, path.slice(prefix.length)))
    .find(file => existsSync(file));
}

const preload = path => !path.startsWith("demo/inspector/") && path !== "demo/theme-option-labels.mjs";

export function moduleGraph(entries, imports) {
  const found = new Set();
  const visit = path => {
    const file = sourceOf(path);
    if (!file || found.has(path)) return;
    found.add(path);
    for (const [, name] of readFileSync(file, "utf8").matchAll(statements)) {
      if (imports[name]) visit(imports[name].slice(sitePath.length));
      else if (name.startsWith(".")) visit(posix.join(posix.dirname(path), name));
    }
  };
  for (const entry of entries) visit(imports[entry]?.slice(sitePath.length) ?? entry);
  return [...found].filter(preload).map(path => sitePath + path);
}
