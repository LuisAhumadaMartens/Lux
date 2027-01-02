import { readFile, readdir, stat } from "node:fs/promises";
import { isAbsolute, relative, resolve, sep } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { importSpecifiers } from "./module-imports.mjs";

export async function checkSdkImports(packageDirectory) {
  const root = resolve(packageDirectory);
  const files = await readdir(root, { recursive: true, withFileTypes: true });
  const missing = [];
  for (const file of files) {
    if (!file.isFile() || !/\.(?:[cm]?js|d\.[cm]?ts)$/.test(file.name)) continue;
    const importer = resolve(file.parentPath, file.name);
    for (const specifier of importSpecifiers(await readFile(importer, "utf8"), { includeAssets: true })) {
      if (!/^\.\.?\//.test(specifier)) continue;
      const target = fileURLToPath(new URL(specifier, pathToFileURL(importer)));
      const name = relative(root, target);
      if (isAbsolute(name) || name === ".." || name.startsWith(`..${sep}`) ||
          !(await stat(target, { throwIfNoEntry: false }))?.isFile()) {
        const source = relative(root, importer).split(sep).join("/");
        missing.push(`${source} imports ${specifier}`);
      }
    }
  }
  if (missing.length) {
    throw new Error(`Missing SDK package imports:\n${[...new Set(missing)].sort().join("\n")}`);
  }
}
