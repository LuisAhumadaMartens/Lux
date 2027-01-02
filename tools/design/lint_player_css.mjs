import { readFileSync } from "node:fs";
import { resolve as resolvePath } from "node:path";
import { pathToFileURL } from "node:url";
import stylelint from "stylelint";

const root = new URL("../../", import.meta.url);
const path = process.argv[2] ?? new URL("web/lux_player_element.mjs", root).pathname;
const source = readFileSync(path, "utf8");
const match = source.match(/const STYLE = `([\s\S]*?)`;/);
if (match === null) {
  console.error(`${path} holds no STYLE template`);
  process.exit(1);
}

const config = JSON.parse(readFileSync(new URL("tools/design/stylelint.player.json", root), "utf8"));

async function expand(template) {
  const imported = new Map();
  for (const [, names, specifier] of source.matchAll(/^import \{([^}]*)\} from "(\.[^"]+)";/gm)) {
    for (const name of names.split(",")) imported.set(name.trim(), specifier);
  }
  let code = template;
  for (const [placeholder, name] of template.matchAll(/\$\{([^}]*)\}/g)) {
    const specifier = imported.get(name);
    const value = specifier && (await import(new URL(specifier, pathToFileURL(resolvePath(path)))))[name];
    if (typeof value !== "string") {
      console.error(`${path} STYLE interpolates ${placeholder}, which is not an imported style string`);
      process.exit(1);
    }
    code = code.replace(placeholder, () => value);
  }
  return code;
}

const code = await expand(match[1]);
const result = await stylelint.lint({ code, codeFilename: "lux_player_element.css", config });
const warnings = result.results.flatMap((entry) => entry.warnings);
for (const warning of warnings) {
  console.error(`${path} STYLE:${warning.line}:${warning.column} ${warning.text}`);
}
process.exit(warnings.length === 0 ? 0 : 1);
