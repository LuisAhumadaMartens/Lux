import { readFileSync } from "node:fs";
import { join } from "node:path";

const fills = { white: "#FFFFFF", ink: "#091935" };

export function markSvg(id, source = readFileSync(join(process.cwd(), "public/logo.svg"), "utf8")) {
  const fixed = source.replace(/  <style>.*?<\/style>\n/, "");
  const parts = fixed.split('class="play" fill="#091935"');
  if (parts.length !== 2) throw new Error("Expected a single adaptive play triangle");
  return parts.join('fill="' + fills[id] + '"');
}
