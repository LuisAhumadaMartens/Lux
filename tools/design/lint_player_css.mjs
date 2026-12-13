import { readFileSync } from "node:fs";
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

const result = await stylelint.lint({ code: match[1], codeFilename: "lux_player_element.css", config });
const warnings = result.results.flatMap((entry) => entry.warnings);
for (const warning of warnings) {
  console.error(`${path} STYLE:${warning.line}:${warning.column} ${warning.text}`);
}
process.exit(warnings.length === 0 ? 0 : 1);
