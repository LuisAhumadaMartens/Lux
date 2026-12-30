import { defineLuxPlayer } from "lux/player-element";
import { loadEngine } from "../demo/engine.mjs";
import { ExportError, exportOverrides, themeFolder } from "./export.mjs";
import { zipFolder } from "./zip.mjs";
import {
  compositeOver,
  contrastRatio,
  editHints,
  editableTokens,
  parseEdit,
  propertyName,
  readEdits,
  writeEdits,
} from "./theme.mjs";

const part = (id) => document.getElementById(id);
const root = document.documentElement;
const videoUrl = new URL("./preview.mp4", import.meta.url).href;

async function readJson(path) {
  const response = await fetch(new URL(path, import.meta.url));
  if (!response.ok) {
    throw new Error(`Could not load ${path}`);
  }
  return response.json();
}

function readColour(context, css) {
  if (css.startsWith("#")) {
    const channels = css.slice(1).match(/../g).map((channel) => Number.parseInt(channel, 16) / 255);
    return channels.length === 3 ? [...channels, 1] : channels;
  }
  const channels = /^rgb\(([\d.]+)% ([\d.]+)% ([\d.]+)%(?: \/ ([\d.]+)%)?\)$/.exec(css);
  if (channels !== null) {
    return [...channels.slice(1, 4).map((channel) => Number(channel) / 100), Number(channels[4] ?? 100) / 100];
  }
  context.clearRect(0, 0, 1, 1);
  context.fillStyle = "#000000";
  context.fillStyle = css;
  context.fillRect(0, 0, 1, 1);
  return Array.from(context.getImageData(0, 0, 1, 1).data, (channel) => channel / 255);
}

function contrastThreshold(pair, value) {
  if (pair.role === "graphic") return 3;
  if (pair.role === "large_text") {
    const dimension = value(pair.fontSize);
    const size = Number.parseFloat(dimension) * (dimension.endsWith("rem") ? 16 : 1);
    if (size >= 24 || (size >= 18.66 && Number(value(pair.fontWeight)) >= 700)) return 3;
  }
  return 4.5;
}

function showContrast(context, computed, rows) {
  const value = (name) => computed.getPropertyValue(propertyName(name)).trim();
  const colour = (name) => readColour(context, value(name));
  for (const { pair, ratioCell, resultCell } of rows) {
    const minimum = contrastThreshold(pair, value);
    const foreground = colour(pair.foreground);
    const background = colour(pair.background);
    if (background[3] < 1 && pair.backdrop === undefined) {
      ratioCell.textContent = "—";
      resultCell.textContent = "Needs a backdrop";
      continue;
    }
    const ratio = Math.min(...[[0, 0, 0], [1, 1, 1]].map((frame) => {
      const behind = pair.backdrop === undefined ? frame : compositeOver(colour(pair.backdrop), frame);
      return contrastRatio(foreground, compositeOver(background, behind));
    }));
    ratioCell.textContent = `${ratio.toFixed(2)}:1`;
    resultCell.textContent = `${ratio < minimum ? "Below" : "Meets"} ${minimum}:1 in preview`;
  }
}

async function startEditor() {
  const [source, contract] = await Promise.all([
    readJson("./theme-source.json"),
    readJson("./tokens/contract.json"),
  ]);
  const themeFiles = new Map(Object.entries(source).map(([path, base64]) =>
    [path, Uint8Array.from(atob(base64), (byte) => byte.charCodeAt(0))]));
  const decoder = new TextDecoder();
  const sources = Object.fromEntries(["primitives", "semantic", "components"].map((tier) =>
    [tier, decoder.decode(themeFiles.get(`tokens/${tier}.tokens.json`))]));
  const catalog = editableTokens(JSON.parse(sources.semantic), JSON.parse(sources.components));
  let edits = new Map();
  const editors = [];
  const groups = new Map();
  const canvas = document.createElement("canvas");
  canvas.width = canvas.height = 1;
  const context = canvas.getContext("2d", { willReadFrequently: true });
  const pairs = contract.contrastPairs.filter((pair) => pair.role !== "exempt");
  const rows = pairs.map((pair) => {
    const row = part("contrast-pairs").insertRow();
    row.insertCell().textContent = `${pair.foreground} / ${pair.background}`;
    return { pair, ratioCell: row.insertCell(), resultCell: row.insertCell() };
  });

  const patchLink = part("download-patch");
  let exportResult = null;
  let archiveUrl = null;

  part("download-theme").addEventListener("click", () => {
    if (exportResult === null) return;
    const suffix = Array.from(crypto.getRandomValues(new Uint8Array(16)), (byte) =>
      byte.toString(16).padStart(2, "0")).join("");
    const id = `cat.lux.playground.theme_${suffix}`;
    const folder = themeFolder(themeFiles, exportResult, id);
    if (archiveUrl !== null) URL.revokeObjectURL(archiveUrl);
    archiveUrl = URL.createObjectURL(zipFolder("playground-theme", folder));
    const link = document.createElement("a");
    link.href = archiveUrl;
    link.download = "playground-theme.zip";
    link.click();
  });

  function refreshExport() {
    const patch = part("export-patch");
    const status = part("export-status");
    const failing = rows.filter(({ resultCell }) => resultCell.textContent.startsWith("Below")).length;
    let result = null;
    try {
      result = edits.size === 0 ? null : exportOverrides(sources, catalog, edits);
      status.textContent = result === null
        ? "Edit a token to export it."
        : `${result.changes.length} ${result.changes.length === 1 ? "override" : "overrides"} ready.` +
          (failing === 0 ? "" : ` ${failing} contrast ${failing === 1 ? "pair is" : "pairs are"} below the preview minimum.`);
    } catch (error) {
      if (!(error instanceof ExportError)) {
        throw error;
      }
      status.textContent = error.message;
    }
    exportResult = result;
    patch.value = result?.patch ?? "";
    part("copy-patch").disabled = result === null;
    if (patchLink.hasAttribute("href")) URL.revokeObjectURL(patchLink.href);
    if (result === null) {
      patchLink.removeAttribute("href");
    } else {
      patchLink.href = URL.createObjectURL(new Blob([result.patch], { type: "text/x-diff" }));
    }
    part("export-downloads").hidden = result === null;
  }

  function refresh() {
    const computed = getComputedStyle(root);
    for (const { token, textInput, picker, reset } of editors) {
      const css = computed.getPropertyValue(propertyName(token.name)).trim();
      textInput.placeholder = css;
      if (picker !== null) {
        const rgb = readColour(context, css).slice(0, 3);
        picker.value = `#${rgb.map((channel) => Math.round(channel * 255).toString(16).padStart(2, "0")).join("")}`;
      }
      reset.disabled = !edits.has(token.name) && textInput.value === "";
    }
    showContrast(context, computed, rows);
    refreshExport();
    const link = new URL(location.href);
    link.hash = writeEdits(edits);
    part("permalink").value = link.href;
    part("reset-tokens").disabled = edits.size === 0 && editors.every(({ textInput }) => textInput.value === "");
  }

  function update(token, textInput) {
    const value = parseEdit(token, textInput.value);
    const invalid = value === null && textInput.value.trim() !== "";
    textInput.setAttribute("aria-invalid", String(invalid));
    if (!invalid) {
      const property = propertyName(token.name);
      if (value === null) {
        edits.delete(token.name);
        root.style.removeProperty(property);
      } else {
        edits.set(token.name, value);
        root.style.setProperty(property, value);
      }
    }
    refresh();
  }

  function replaceEdits(nextEdits) {
    for (const { token, textInput } of editors) {
      const value = nextEdits.get(token.name);
      const property = propertyName(token.name);
      if (value === undefined) {
        root.style.removeProperty(property);
      } else {
        root.style.setProperty(property, value);
      }
      textInput.value = value ?? "";
      textInput.removeAttribute("aria-invalid");
    }
    edits = nextEdits;
    refresh();
  }

  for (const token of catalog) {
    const group = `${token.group} · ${token.name.split(".")[0]}`;
    if (!groups.has(group)) {
      const details = document.createElement("details");
      const summary = document.createElement("summary");
      summary.textContent = group;
      details.append(summary);
      part("editors").append(details);
      groups.set(group, details);
    }
    const field = document.createElement("fieldset");
    field.className = "token-field";
    const label = document.createElement("label");
    const textInput = document.createElement("input");
    const description = document.createElement("small");
    const reset = document.createElement("button");
    textInput.id = `edit-${token.name}`;
    textInput.spellcheck = false;
    label.htmlFor = textInput.id;
    label.textContent = token.name;
    description.id = `help-${token.name}`;
    description.textContent = `${token.description} Use ${editHints[token.type]}.`;
    textInput.setAttribute("aria-describedby", description.id);
    reset.type = "button";
    reset.textContent = "Reset";
    reset.setAttribute("aria-label", `Reset ${token.name}`);
    textInput.addEventListener("input", () => update(token, textInput));
    reset.addEventListener("click", () => {
      textInput.value = "";
      update(token, textInput);
    });
    field.append(label, textInput);
    let picker = null;
    if (token.type === "color") {
      picker = document.createElement("input");
      picker.type = "color";
      picker.setAttribute("aria-label", `Pick ${token.name}`);
      picker.addEventListener("input", () => {
        textInput.value = picker.value;
        update(token, textInput);
      });
      field.append(picker);
    }
    field.append(reset, description);
    groups.get(group).append(field);
    editors.push({ token, textInput, picker, reset });
  }

  part("reset-tokens").addEventListener("click", () => replaceEdits(new Map()));
  part("copy-link").addEventListener("click", async () => {
    const link = part("permalink");
    try {
      await navigator.clipboard.writeText(link.value);
      part("share-status").textContent = "Link copied.";
    } catch {
      link.select();
      part("share-status").textContent = "Copy the selected link.";
    }
  });
  part("copy-patch").addEventListener("click", async () => {
    const patch = part("export-patch");
    try {
      await navigator.clipboard.writeText(patch.value);
      part("export-status").textContent = "Patch copied.";
    } catch {
      patch.select();
      part("export-status").textContent = "Copy the selected patch.";
    }
  });
  addEventListener("hashchange", () => replaceEdits(readEdits(location.hash, catalog)));
  for (const query of ["(prefers-color-scheme: light)", "(prefers-contrast: more)", "(color-gamut: p3)", "(color-gamut: rec2020)"]) {
    matchMedia(query).addEventListener("change", refresh);
  }
  replaceEdits(readEdits(location.hash, catalog));
  part("editor-status").textContent = "";
}

async function startPreview() {
  defineLuxPlayer();
  const preview = part("preview");
  const status = part("preview-status");
  const { player } = await loadEngine({ video: preview.videoElement });
  preview.attachPlayer(player);
  preview.src = videoUrl;
  preview.addEventListener("error", () => {
    status.textContent = "The preview source could not play.";
  });
  const play = part("play-preview");
  let captionsAdded = false;
  play.disabled = false;
  play.addEventListener("click", () => {
    if (preview.src !== videoUrl) {
      preview.src = videoUrl;
    }
    status.textContent = "";
    if (!captionsAdded) {
      let track;
      try {
        track = player.addTextTrackFromUrl(new URL("./preview.vtt", import.meta.url).href, 0, "English", "en");
        track.mode = 2;
        captionsAdded = true;
      } catch {
        status.textContent = "The sample captions could not be loaded.";
      } finally {
        track?.dispose();
      }
    }
    preview.play().catch(() => { status.textContent = "The preview source could not play."; });
    preview.showControls();
  });
  const error = part("show-error");
  error.disabled = false;
  error.addEventListener("click", () => {
    preview.src = new URL("./missing-preview.mp4", import.meta.url).href;
    status.textContent = "Loading the error sample…";
  });
  status.textContent = "";
}

startEditor().catch(() => { part("editor-status").textContent = "The token catalogue could not be loaded."; });
startPreview().catch(() => { part("preview-status").textContent = "The playback engine is unavailable in this build."; });
