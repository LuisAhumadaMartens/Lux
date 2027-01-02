import { readFileSync } from "node:fs";
import { join } from "node:path";
import { repositoryRoot } from "../docs.mjs";

const retired = new Set(["cat.lux.theme.classic", "cat.lux.theme.inline", "cat.lux.theme.edge"]);

export const defaultTheme = "cat.lux.theme.dawn";

export function websiteThemes(root = repositoryRoot) {
  const read = (...parts) => JSON.parse(readFileSync(join(root, "themes", ...parts), "utf8"));
  return read("index.json").themes.filter(({ id }) => !retired.has(id)).map(({ id, path }) => {
    const { name, description, options = {}, settings, settingsMenu, statistics, layoutDefaults, clock } = read(path, "theme.json");
    return { id, path, name, description, options, settings, settingsMenu, statistics, layout: layoutDefaults.desktop, clock };
  });
}
