import { cpSync, existsSync, mkdirSync, readdirSync } from "node:fs";
import { join, resolve } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { parseArgs } from "node:util";

const repositoryRoot = fileURLToPath(new URL("../../../", import.meta.url));

export function buildPlayground({ output }) {
  const destination = resolve(output);
  if (existsSync(destination) && readdirSync(destination).length > 0) {
    throw new Error(`${destination} must be empty or absent`);
  }
  mkdirSync(destination, { recursive: true });
  for (const name of ["index.html", "main.mjs", "playground.css", "theme.mjs", "export.mjs", "preview.vtt"]) {
    cpSync(join(repositoryRoot, "tools/site/playground", name), join(destination, name));
  }
  cpSync(join(repositoryRoot, "themes/classic/tokens"), join(destination, "tokens"), { recursive: true });
  cpSync(join(repositoryRoot, "design/contract/contract.json"), join(destination, "tokens/contract.json"));
  cpSync(join(repositoryRoot, "test/umbra/demux/fixtures/abr_baseline_160x90.mp4"), join(destination, "preview.mp4"));
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const { values } = parseArgs({ options: { output: { type: "string" } } });
  if (!values.output) {
    throw new Error("--output is required");
  }
  buildPlayground({ output: values.output });
}
