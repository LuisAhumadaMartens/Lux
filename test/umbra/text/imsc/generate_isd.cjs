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

function argbOf(colour) {
  const [r, g, b, a] = colour ?? [0, 0, 0, 0];
  return ((a << 24) | (r << 16) | (g << 8) | b) >>> 0;
}

function compositeOver(top, bottom) {
  const topAlpha = top >>> 24;
  const bottomWeight = Math.floor(((bottom >>> 24) * (255 - topAlpha)) / 255);
  const alpha = topAlpha + bottomWeight;
  if (alpha === 0) {
    return 0;
  }
  let result = alpha << 24;
  for (const shift of [0, 8, 16]) {
    const channel = Math.floor(
      (((top >>> shift) & 255) * topAlpha + ((bottom >>> shift) & 255) * bottomWeight + Math.floor(alpha / 2)) / alpha,
    );
    result |= Math.min(channel, 255) << shift;
  }
  return result >>> 0;
}

function scaleAlpha(argb, opacity) {
  return (((Math.round((argb >>> 24) * opacity) << 24) | (argb & 0xffffff)) >>> 0);
}

function emphasisOf(element, opacity) {
  const emphasis = style(element, "textEmphasis");
  if (typeof emphasis !== "object" || emphasis === null || emphasis.style === "none") {
    return "";
  }
  const colour = Array.isArray(emphasis.color)
    ? ` ${scaleAlpha(argbOf(emphasis.color), opacity).toString(16).padStart(8, "0")}`
    : "";
  return ` emphasis ${emphasis.style} ${emphasis.symbol} ${emphasis.position}${colour}`;
}

function regionOpacity(region, animated) {
  if (animated) {
    return 1;
  }
  const value = style(region, "opacity");
  return Number.isFinite(value) ? Math.min(1, Math.max(0, value)) : 1;
}

function* paragraphs(element, backdrop = 0) {
  if (element.kind === "p") {
    yield { paragraph: element, backdrop: compositeOver(argbOf(style(element, "backgroundColor")), backdrop) };
  } else {
    const inner = element.kind === "region" ? 0 : compositeOver(argbOf(style(element, "backgroundColor")), backdrop);
    for (const child of element.contents ?? []) {
      yield* paragraphs(child, inner);
    }
  }
}

function appendRuns(element, runs, backdrop, defaultFontSize, opacity) {
  if (element.kind === "br") {
    runs.push({ key: "break", text: "" });
  } else if (element.text && style(element, "visibility") !== "hidden") {
    const flags = [
      style(element, "fontWeight") === "bold" ? "b" : "-",
      ["italic", "oblique"].includes(style(element, "fontStyle")) ? "i" : "-",
      style(element, "textDecoration")?.includes("underline") ? "u" : "-",
    ].join("");
    const [r, g, b, a] = style(element, "color") ?? [255, 255, 255, 255];
    const argb = scaleAlpha(argbOf([r, g, b, a]), opacity).toString(16).padStart(8, "0");
    const families = fontFamilies(element);
    const font = families === monospaceSerif.join(", ") ? "" : ` font ${quote(families)}`;
    const fill = scaleAlpha(compositeOver(argbOf(style(element, "backgroundColor")), backdrop) >>> 0, opacity);
    const background = fill >>> 24 === 0 ? "" : ` bg ${fill.toString(16).padStart(8, "0")}`;
    const fontSize = style(element, "fontSize");
    const sizeText = (fontSize.rh * 100).toFixed(6);
    const size = sizeText === defaultFontSize ? "" : ` size ${sizeText}`;
    const emphasis = emphasisOf(element, opacity);
    const key = `text ${flags}${argb === "ffffffff" ? "" : ` ${argb}`}${background}${size}${font}${emphasis}`;
    if (runs.at(-1)?.key === key) {
      runs.at(-1).text += element.text;
    } else {
      runs.push({ key, text: element.text });
    }
  }
  const inner = element.kind === "span" ? compositeOver(argbOf(style(element, "backgroundColor")), backdrop) : backdrop;
  for (const child of element.contents ?? []) {
    appendRuns(child, runs, inner, defaultFontSize, opacity);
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

function appendImages(element, rectangle, images) {
  if (element.kind === "image") {
    images.push(`image ${quote(element.src)} ${rectangle}\n`);
  }
  for (const child of element.contents ?? []) {
    appendImages(child, rectangle, images);
  }
}

function snapshot(isd, defaultFontSize, animated) {
  const regions = [...isd.contents].sort((a, b) =>
    Buffer.compare(Buffer.from(a.id ?? ""), Buffer.from(b.id ?? "")),
  );
  const lines = [];
  const images = [];
  for (const region of regions) {
    const origin = style(region, "position") ?? style(region, "origin");
    const extent = style(region, "extent");
    const rectangle = [origin.w, origin.h, extent.w, extent.h]
      .map((length) => ((length.rw + length.rh) * 100).toFixed(6))
      .join(" ");
    appendImages(region, rectangle, images);
    const mode = style(region, "writingMode");
    const orientation = ["tb", "tblr", "tbrl"].includes(mode) ? "v" : "h";
    for (const { paragraph, backdrop } of paragraphs(region)) {
      const runs = [];
      appendRuns(paragraph, runs, backdrop, defaultFontSize, regionOpacity(region, animated));
      const content = trimLineEnds(runs);
      if (content.length === 0) {
        continue;
      }
      const direction = style(paragraph, "direction") === "rtl" ? "rtl" : "ltr";
      lines.push(`paragraph ${quote(region.id ?? "")} ${orientation} ${direction}\n`);
      lines.push(`align ${style(paragraph, "textAlign")}\n`);
      const lineHeight = style(paragraph, "lineHeight");
      if (lineHeight !== "normal") {
        lines.push(`line-height ${(lineHeight.rh * 100).toFixed(6)}\n`);
      }
      const shear = style(paragraph, "shear");
      if (Number.isFinite(shear) && shear !== 0) {
        lines.push(`shear ${shear.toFixed(6)}\n`);
      }
      const fill = scaleAlpha(argbOf(style(region, "backgroundColor")), regionOpacity(region, animated));
      if (fill >>> 24 !== 0 && style(region, "visibility") !== "hidden") {
        const left = Math.min(100, Math.max(0, (origin.w.rw + origin.w.rh) * 100));
        const top = Math.min(100, Math.max(0, (origin.h.rw + origin.h.rh) * 100));
        const width = Math.min(100 - left, Math.max(0, (extent.w.rw + extent.w.rh) * 100));
        const height = Math.min(100 - top, Math.max(0, (extent.h.rw + extent.h.rh) * 100));
        lines.push(
          `region-background ${fill.toString(16).padStart(8, "0")} ` +
            `${left.toFixed(6)} ${top.toFixed(6)} ${width.toFixed(6)} ${height.toFixed(6)}\n`,
        );
      }
      const displayAlign = orientation === "h" ? style(region, "displayAlign") : "before";
      const share = { before: 0, center: 0.5, after: 1 }[displayAlign];
      const [top, left, bottom, right] =
        orientation === "h"
          ? style(region, "padding").map((side) => side.rw + side.rh)
          : [0, 0, 0, 0];
      const contentHeight = Math.max(0, extent.h.rw + extent.h.rh - top - bottom);
      const x = Math.min(100, (origin.w.rw + origin.w.rh + left) * 100);
      const y = Math.min(100, (origin.h.rw + origin.h.rh + top + contentHeight * share) * 100);
      if (x !== 0 || y !== 0) {
        lines.push(`origin ${x.toFixed(6)} ${y.toFixed(6)}\n`);
      }
      if (share !== 0) {
        lines.push(`block ${displayAlign === "after" ? "end" : "center"}\n`);
      }
      const dimension = orientation === "v" ? extent.h : extent.w;
      const padded = orientation === "h" ? left + right : 0;
      const inlineSize = Math.min(100, Math.max(0, dimension.rw + dimension.rh - padded) * 100);
      if (inlineSize !== 100) {
        lines.push(`inline-size ${inlineSize.toFixed(6)}\n`);
      }
      for (const { key, text } of content) {
        lines.push(key === "break" ? "break\n" : `${key} ${quote(text)}\n`);
      }
    }
  }
  return lines.join("") + images.sort().join("");
}

for (const name of fs.readdirSync(__dirname).filter((name) => name.endsWith(".ttml"))) {
  const input = fs.readFileSync(path.join(__dirname, name), "utf8");
  const doc = fromXML(input);
  const animated = /<(?:\w+:)?set\b[^>]*opacity/.test(input);
  const events = new Set([0, ...doc.getMediaTimeEvents().filter(Number.isFinite)]);
  let previous;
  let result = "";
  for (const time of [...events].sort((a, b) => a - b)) {
    const active = snapshot(generateISD(doc, time), (doc.cellLength.h.rh * 100).toFixed(6), animated);
    if (active !== previous) {
      result += `at ${time.toFixed(6)}\n${active}`;
      previous = active;
    }
  }
  fs.writeFileSync(path.join(__dirname, name.replace(/\.ttml$/, ".isd")), result);
}
