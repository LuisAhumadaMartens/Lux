import { readFile, writeFile } from "node:fs/promises";
import { basename, dirname, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../..", import.meta.url));
const filename = process.argv[2];
const map = JSON.parse(await readFile(filename, "utf8"));
map.sources = map.sources.map((source, index) => {
  const repoPath = relative(root, resolve(dirname(filename), source));
  if (/^(antumbra|penumbra|umbra|web)\//.test(repoPath)) {
    return `lux://source/${repoPath.split("/").map(encodeURIComponent).join("/")}`;
  }
  return `lux://external/${index}/${encodeURIComponent(basename(source))}`;
});
delete map.sourcesContent;
await writeFile(filename, JSON.stringify(map));
