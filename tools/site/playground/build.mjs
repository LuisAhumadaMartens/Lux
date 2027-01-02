import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { join, relative, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { parseArgs } from "node:util";
import { playgroundPolicy, withPolicy } from "../scripts/content-security-policy.mjs";

const repositoryRoot = fileURLToPath(new URL("../../../", import.meta.url));

function folderFiles(root) {
  return readdirSync(root, { recursive: true, withFileTypes: true })
    .filter((entry) => entry.isFile())
    .map((entry) => relative(root, join(entry.parentPath, entry.name)).replaceAll("\\", "/"))
    .filter((path) => path.split("/").every((segment) => !segment.startsWith(".")))
    .sort();
}

export function starterTheme() {
  const theme = join(repositoryRoot, "themes/daylight");
  const tokens = join(repositoryRoot, "tools/design/tokens");
  const manifest = JSON.parse(readFileSync(join(theme, "theme.json"), "utf8"));
  const declared = [...manifest.tokens.base, ...Object.values(manifest.tokens.contexts)
    .flatMap((contexts) => Object.values(contexts).flat())];
  const shared = new Set(folderFiles(tokens).map((name) => `tokens/${name}`));
  manifest.tokens.base = manifest.tokens.base.filter((path) => shared.has(path));
  const files = new Map(folderFiles(theme)
    .filter((path) => !path.startsWith("tokens/"))
    .map((path) => [path, readFileSync(join(theme, path))]));
  for (const path of declared.filter((path) => shared.has(path))) {
    files.set(path, readFileSync(join(tokens, path.slice("tokens/".length))));
  }
  files.set("theme.json", Buffer.from(`${JSON.stringify(manifest, null, 2)}\n`));
  return files;
}

function writeThemeSource(destination) {
  const source = Object.fromEntries([...starterTheme()]
    .sort(([left], [right]) => left < right ? -1 : 1)
    .map(([path, content]) => [path, content.toString("base64")]));
  writeFileSync(destination, JSON.stringify(source));
}

export function buildPlayground({ output, checker = null }) {
  const destination = resolve(output);
  if (existsSync(destination) && readdirSync(destination).length > 0) {
    throw new Error(`${destination} must be empty or absent`);
  }
  mkdirSync(destination, { recursive: true });
  for (const name of [
    "index.html", "main.mjs", "playground.css", "theme.mjs", "export.mjs", "zip.mjs", "theme-check-panel.mjs", "preview.vtt",
  ]) {
    cpSync(join(repositoryRoot, "tools/site/playground", name), join(destination, name));
  }
  const page = join(destination, "index.html");
  writeFileSync(page, withPolicy(readFileSync(page, "utf8"), playgroundPolicy));
  writeThemeSource(join(destination, "theme-source.json"));
  mkdirSync(join(destination, "tokens"));
  cpSync(join(repositoryRoot, "design/contract/contract.json"), join(destination, "tokens/contract.json"));
  cpSync(join(repositoryRoot, "test/umbra/demux/fixtures/abr_baseline_160x90.mp4"), join(destination, "preview.mp4"));
  mkdirSync(join(destination, "checker"));
  cpSync(join(repositoryRoot, "web/theme_check.mjs"), join(destination, "checker/theme_check.mjs"));
  if (checker !== null) {
    for (const name of ["lux_theme_check.mjs", "lux_theme_check.wasm"]) {
      cpSync(join(resolve(checker), name), join(destination, "checker", name));
    }
  }
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const { values } = parseArgs({ options: { output: { type: "string" }, checker: { type: "string" } } });
  if (!values.output) {
    throw new Error("--output is required");
  }
  buildPlayground({ output: values.output, checker: values.checker ?? null });
}
