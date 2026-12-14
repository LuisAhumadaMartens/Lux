const fs = require("node:fs");
const path = require("node:path");
const imsc = path.resolve(process.argv[2]);
const { fromXML } = require(path.join(imsc, "src/main/js/doc.js"));
const { generateISD } = require(path.join(imsc, "src/main/js/isd.js"));
const { version } = require(path.join(imsc, "package.json"));

if (version !== "1.1.5") {
  throw new Error("Use imscJS 1.1.5 to regenerate the snapshots");
}

function style(element, property) {
  return element.styleAttrs[`http://www.w3.org/ns/ttml#styling ${property}`];
}

const monospaceSerif = ['"Courier New"', '"Liberation Mono"', '"Courier"', "monospace"];
const genericFamilies = {
  monospaceSerif,
  proportionalSansSerif: ['"Arial"', '"Helvetica"', '"Liberation Sans"', "sans-serif"],
  monospace: ["monospace"],
  sansSerif: ["sans-serif"],
  serif: ["serif"],
  proportionalSerif: ["serif"],
  monospaceSansSerif: ['"Consolas"', "monospace"],
};

function quoteFamily(name) {
  return `"${name.replaceAll("\\", "\\\\").replaceAll('"', '\\"')}"`;
}

function fontFamilies(element) {
  const families = [];
  for (const entry of style(element, "fontFamily") ?? ["monospaceSerif"]) {
    const name = entry.trim();
    const quoted = name.startsWith('"') || name.startsWith("'");
    const mapped = quoted
      ? [quoteFamily(name.slice(1, name.endsWith(name[0]) && name.length > 1 ? -1 : undefined))]
      : (genericFamilies[name] ?? [quoteFamily(name)]);
    for (const family of mapped) {
      if (!families.includes(family)) {
        families.push(family);
      }
    }
  }
  return families.join(", ");
}

function* paragraphs(element) {
  if (element.kind === "p") {
    yield element;
  } else {
    for (const child of element.contents ?? []) {
      yield* paragraphs(child);
    }
  }
}

function appendRuns(element, runs) {
  if (element.kind === "br") {
    runs.push({ key: "break", text: "" });
  } else if (element.text && style(element, "visibility") !== "hidden") {
    const flags = [
      style(element, "fontWeight") === "bold" ? "b" : "-",
      ["italic", "oblique"].includes(style(element, "fontStyle")) ? "i" : "-",
      style(element, "textDecoration")?.includes("underline") ? "u" : "-",
    ].join("");
    const [r, g, b, a] = style(element, "color") ?? [255, 255, 255, 255];
    const argb = [a, r, g, b].map((channel) => channel.toString(16).padStart(2, "0")).join("");
    const families = fontFamilies(element);
    const font = families === monospaceSerif.join(", ") ? "" : ` font ${quote(families)}`;
    const key = `text ${flags}${argb === "ffffffff" ? "" : ` ${argb}`}${font}`;
    if (runs.at(-1)?.key === key) {
      runs.at(-1).text += element.text;
    } else {
      runs.push({ key, text: element.text });
    }
  }
  for (const child of element.contents ?? []) {
    appendRuns(child, runs);
  }
}

function trimLineEnds(runs) {
  const result = [];
  for (const run of runs) {
    if (run.key === "break") {
      trimTrailingSpaces(result);
    }
    result.push(run);
  }
  trimTrailingSpaces(result);
  return result;
}

function trimTrailingSpaces(runs) {
  let index = runs.length - 1;
  while (index >= 0 && runs[index].key !== "break") {
    runs[index].text = runs[index].text.replace(/ +$/, "");
    if (runs[index].text !== "") {
      return;
    }
    runs.splice(index, 1);
    index -= 1;
  }
}

function quote(text) {
  return `"${text.replaceAll("\\", "\\\\").replaceAll('"', '\\"')}"`;
}

function snapshot(isd) {
  const regions = [...isd.contents].sort((a, b) =>
    Buffer.compare(Buffer.from(a.id ?? ""), Buffer.from(b.id ?? "")),
  );
  const lines = [];
  for (const region of regions) {
    const mode = style(region, "writingMode");
    const orientation = ["tb", "tblr", "tbrl"].includes(mode) ? "v" : "h";
    for (const paragraph of paragraphs(region)) {
      const runs = [];
      appendRuns(paragraph, runs);
      const content = trimLineEnds(runs);
      if (content.length === 0) {
        continue;
      }
      const direction = style(paragraph, "direction") === "rtl" ? "rtl" : "ltr";
      lines.push(`paragraph ${quote(region.id ?? "")} ${orientation} ${direction}\n`);
      lines.push(`align ${style(paragraph, "textAlign")}\n`);
      const origin = style(region, "origin");
      const x = (origin.w.rw + origin.w.rh) * 100;
      const y = (origin.h.rw + origin.h.rh) * 100;
      if (x !== 0 || y !== 0) {
        lines.push(`origin ${x.toFixed(6)} ${y.toFixed(6)}\n`);
      }
      const extent = style(region, "extent");
      const dimension = orientation === "v" ? extent.h : extent.w;
      const inlineSize = Math.min(100, (dimension.rw + dimension.rh) * 100);
      if (inlineSize !== 100) {
        lines.push(`inline-size ${inlineSize.toFixed(6)}\n`);
      }
      for (const { key, text } of content) {
        lines.push(key === "break" ? "break\n" : `${key} ${quote(text)}\n`);
      }
    }
  }
  return lines.join("");
}

for (const name of fs.readdirSync(__dirname).filter((name) => name.endsWith(".ttml"))) {
  const input = fs.readFileSync(path.join(__dirname, name), "utf8");
  const doc = fromXML(input);
  const events = new Set([0, ...doc.getMediaTimeEvents().filter(Number.isFinite)]);
  let previous;
  let result = "";
  for (const time of [...events].sort((a, b) => a - b)) {
    const active = snapshot(generateISD(doc, time));
    if (active !== previous) {
      result += `at ${time.toFixed(6)}\n${active}`;
      previous = active;
    }
  }
  fs.writeFileSync(path.join(__dirname, name.replace(/\.ttml$/, ".isd")), result);
}
