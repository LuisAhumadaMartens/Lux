import { readFile, writeFile } from "node:fs/promises";

export async function assembleStyles(directory) {
  for (const name of ["site.css", "workspace.css"]) {
    const entry = new URL(name, directory);
    let source = await readFile(entry, "utf8");
    for (const [statement, file] of source.matchAll(/^@import "(\.\/[^"]+)";$/gm)) {
      source = source.replace(statement, (await readFile(new URL(file, entry), "utf8")).trimEnd());
    }
    await writeFile(entry, source);
  }
}
