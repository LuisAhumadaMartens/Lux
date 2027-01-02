import { defineLuxPlayer } from "lux/player-element";
import { SettingsModel, renderSettingsPanel } from "lux/settings-panel";
import { findPreset } from "./presets.mjs";
import { createSampleAd } from "./sample-ad.mjs";
import {
  networkFailureMessage,
  parseSourceUrl,
  permalinkFor,
  readAdChoices,
  readSelection,
  sampleAdDefaults,
  parseSubtitleUrl,
  sourceKind,
  sourceProblemMessages,
  subtitleLabel,
  subtitleProblemMessages,
} from "./state.mjs";

const showingMode = 2;
const invalidArgument = 1;
const subtitlesKind = 0;

const networkErrorCode = 2;

function make(document, tag, attributes = {}, children = []) {
  const node = document.createElement(tag);
  for (const [name, value] of Object.entries(attributes)) {
    if (name === "text") {
      node.textContent = value;
    } else if (value !== false && value !== null && value !== undefined) {
      node.setAttribute(name, value === true ? "" : String(value));
    }
  }
  node.append(...children);
  return node;
}

function setMessage(node, text, tone) {
  node.textContent = text;
  node.setAttribute("data-tone", tone);
  node.hidden = text === "";
}

const themeIdKey = "ui.theme.id";
const themeOptionsKey = "ui.theme.options";
const seekStepKey = "ui.controls.seek_step_ms";
const swipeKey = "ui.fullscreen.swipe_gesture";
const orientationKey = "ui.fullscreen.lock_orientation";
const statisticsKey = "ui.statistics.enabled";
const errorDetailsKey = "ui.error.details";

function themeOptionsFor(theme, entries) {
  const allowed = new Map((theme?.options ?? []).map(({ key, values }) => [key, values]));
  const selected = new Set();
  return entries.filter((entry) => {
    const separator = entry.indexOf("=");
    const key = entry.slice(0, separator);
    const value = entry.slice(separator + 1);
    if (separator <= 0 || !value || value.includes("=")) {
      return false;
    }
    if (!allowed.has(key)) {
      return true;
    }
    if (selected.has(key) || !allowed.get(key).includes(value)) {
      return false;
    }
    selected.add(key);
    return true;
  });
}

function mountThemePicker(root, model, themes, translate, { defaultTheme, optionText, choices }) {
  const document = root.ownerDocument;
  const part = (id) => document.getElementById(id);
  const select = part("theme-select");
  const optionsRoot = part("theme-options");
  const settingsRoot = part("theme-settings");
  const list = part("theme-list");
  const defaultId = defaultTheme ?? themes[0]?.id;
  const currentId = () => model.get(themeIdKey) || defaultId;
  const currentTheme = () => themes.find(({ id }) => id === currentId());
  const previous = part("theme-previous");
  const next = part("theme-next");
  const settings = new Map();
  let renderedTheme;
  let optionInputs = [];
  const worded = [];

  function say(node, text) {
    worded.push([node, text]);
    node.textContent = translate(text);
    return node;
  }

  function tidyOptions(theme) {
    const entries = model.get(themeOptionsKey);
    const kept = themeOptionsFor(theme, entries);
    if (kept.length !== entries.length) {
      return model.set(themeOptionsKey, kept);
    }
  }

  async function chooseTheme(id) {
    if (id === currentId()) {
      return;
    }
    await tidyOptions(themes.find((theme) => theme.id === id));
    await model.set(themeIdKey, id === defaultId ? "" : id);
  }

  async function cycle(step) {
    const index = themes.findIndex(({ id }) => id === currentId());
    const start = index < 0 ? (step > 0 ? -1 : 0) : index;
    const theme = themes[(start + step + themes.length) % themes.length];
    await chooseTheme(theme.id);
    part("theme-announcement").textContent = theme.name;
  }

  function addSetting(key, text, input, read, write) {
    input.id = key;
    input.addEventListener("change", () => model.set(key, read(input)));
    settings.set(key, () => write(input, model.get(key)));
    settingsRoot.append(make(document, "div", { class: "theme-field" }, [
      say(make(document, "label", { for: input.id }), text), input,
    ]));
  }

  const seekStep = model.descriptor(seekStepKey);
  if (seekStep) {
    const input = make(document, "input", {
      type: "number", required: true, min: seekStep.minimum / 1000, max: seekStep.maximum / 1000, step: "0.001",
    });
    addSetting(seekStepKey, "Skip seconds", input,
      (field) => field.validity.valid ? Math.round(field.valueAsNumber * 1000) : model.get(seekStepKey),
      (field, value) => { field.value = String(value / 1000); });
  }
  function addToggle(key, text) {
    if (model.descriptor(key)) {
      addSetting(key, text, make(document, "input", { type: "checkbox" }),
        (input) => input.checked, (input, value) => { input.checked = value; });
    }
  }
  addToggle(statisticsKey, "Allow statistics");
  addToggle(errorDetailsKey, "Allow error details");
  addToggle(swipeKey, "Slide to fullscreen");
  const orientation = model.descriptor(orientationKey);
  if (orientation) {
    const labels = { content: "Follow video", landscape: "Always sideways", none: "Follow device" };
    const input = make(document, "select", {}, orientation.values.map(({ value }) =>
      say(make(document, "option", { value }), labels[value] ?? value)));
    addSetting(orientationKey, "Phone fullscreen orientation", input,
      (field) => field.value, (field, value) => { field.value = value; });
  }
  for (const { key, text, labels } of choices) {
    const descriptor = model.descriptor(key);
    if (descriptor?.kind === "enum") {
      addSetting(key, text, make(document, "select", {}, descriptor.values.map(({ value }) =>
        say(make(document, "option", { value }), labels?.[value] ?? value))),
      (field) => field.value, (field, value) => { field.value = value; });
    } else {
      addToggle(key, text);
    }
  }

  function show() {
    if (select) {
      select.value = currentId() ?? "";
    }
    for (const button of list?.querySelectorAll("button[data-theme]") ?? []) {
      button.setAttribute("aria-pressed", String(button.getAttribute("data-theme") === currentId()));
    }
    const theme = currentTheme();
    if (renderedTheme !== theme) {
      renderedTheme = theme;
      optionInputs = (theme?.options ?? []).map((option) => {
        const input = make(document, "select", { id: "theme-option-" + option.key }, option.values.map((value) =>
          make(document, "option", { value, text: optionText(value) })));
        const name = option.key.replaceAll("_", " ");
        const label = make(document, "label", {
          for: input.id, text: optionText(name[0].toUpperCase() + name.slice(1)), title: option.description,
        });
        input.addEventListener("change", () => {
          const kept = model.get(themeOptionsKey).filter((entry) => !entry.startsWith(option.key + "="));
          if (input.value !== option.default) {
            kept.push(option.key + "=" + input.value);
          }
          model.set(themeOptionsKey, kept);
        });
        const field = make(document, "div", { class: "theme-field" }, [label, input]);
        return { input, field, option };
      });
      optionsRoot.replaceChildren(...optionInputs.map(({ field }) => field));
      optionsRoot.hidden = optionInputs.length === 0;
    }
    const entries = new Map(themeOptionsFor(theme, model.get(themeOptionsKey)).map((entry) => entry.split("=")));
    for (const { input, option } of optionInputs) {
      input.value = entries.get(option.key) ?? option.default;
    }
    for (const sync of settings.values()) {
      sync();
    }
  }

  if (select) {
    select.append(...themes.map(({ id, name }) => make(document, "option", { value: id, text: name })));
    select.disabled = themes.length === 0;
    previous.disabled = next.disabled = themes.length < 2;
    select.addEventListener("change", () => chooseTheme(select.value));
    previous.addEventListener("click", () => cycle(-1));
    next.addEventListener("click", () => cycle(1));
  }
  list?.addEventListener("click", (event) => {
    const button = event.target.closest("button[data-theme]");
    if (button) {
      chooseTheme(button.getAttribute("data-theme"));
    }
  });
  part("theme-reset").addEventListener("click", async () => {
    for (const key of [themeOptionsKey, themeIdKey, ...settings.keys()]) {
      if (!model.isDefault(key) || model.error(key)) {
        await model.reset(key);
      }
    }
  });
  root.addEventListener("keydown", (event) => {
    if ((event.key !== "ArrowLeft" && event.key !== "ArrowRight") ||
        event.altKey || event.ctrlKey || event.metaKey || event.shiftKey ||
        event.defaultPrevented || event.isComposing) {
      return;
    }
    if (event.target.matches('input[type="number"]') &&
        !document.defaultView.matchMedia("(pointer: none)").matches) {
      return;
    }
    const controls = [...root.querySelectorAll("button, select, input")]
      .filter((control) => !control.disabled && !control.closest("[hidden]"));
    const index = controls.indexOf(event.target);
    const adjacent = controls[index + (event.key === "ArrowRight" ? 1 : -1)];
    if (index >= 0 && adjacent) {
      adjacent.focus();
      event.preventDefault();
    }
  });
  tidyOptions(currentTheme());
  model.subscribe(show);
  show();
  function relabel() {
    for (const [node, text] of worded) {
      node.textContent = translate(text);
    }
    renderedTheme = undefined;
    show();
  }
  return { chooseTheme, relabel };
}

export async function startDemo({
  document,
  location,
  history,
  storage = null,
  presets,
  showPresetCredits = true,
  themes,
  loadEngine,
  translate = (text) => text,
  defaultTheme = null,
  defaultPreset = null,
  optionText = (text) => text,
  choices = [],
  onSource = () => {},
  adClips,
  openLink = (href) => globalThis.open(href, "_blank", "noopener"),
}) {
  defineLuxPlayer();
  const part = (id) => document.getElementById(id);
  const form = part("source-form");
  const input = part("source-input");
  const subtitleInput = part("subtitle-input");
  const presetList = part("preset-list");
  const message = part("message");
  const engineStatus = part("engine-status");
  const permalink = part("permalink");
  const copyButton = part("copy-link");
  const settingsRoot = part("settings");
  const player = part("player");

  const requested = readSelection(location.search);
  const model = new SettingsModel({ storage, hash: location.hash });
  const { chooseTheme, relabel } = mountThemePicker(part("theme-picker"), model, themes, translate, { defaultTheme, optionText, choices });
  renderSettingsPanel(model, settingsRoot);

  const selection = { preset: null, src: null, sub: null };
  const extras = {
    "document.fullscreenEnabled": String(document.fullscreenEnabled),
    "document.webkitFullscreenEnabled": String(document.webkitFullscreenEnabled),
    "Element.requestFullscreen": typeof Element.prototype.requestFullscreen,
    "Element.webkitRequestFullscreen": typeof Element.prototype.webkitRequestFullscreen,
    "video.webkitEnterFullscreen": typeof player.videoElement.webkitEnterFullscreen,
  };
  let engine = null;
  let forcedOutputPath = null;
  let sampleAd = null;

  const adPlay = part("ad-play");
  const adInputs = { muted: part("ad-muted"), count: part("ad-count"), skip: part("ad-skip"), link: part("ad-link") };
  const adChoices = () => ({
    muted: adInputs.muted.checked,
    count: Number(adInputs.count.value),
    skip: adInputs.skip.checked,
    link: adInputs.link.checked,
  });

  function showAdChoices(choices) {
    adInputs.muted.checked = choices.muted;
    adInputs.count.value = String(choices.count);
    adInputs.skip.checked = choices.skip;
    adInputs.link.checked = choices.link;
  }

  function updateStats() {
    player.statsExtras = { ...extras };
  }

  function updatePermalink() {
    const base = permalinkFor(location.href, selection, adChoices());
    const href = model.permalink(base);
    if (permalink) {
      permalink.value = href;
    }
    try {
      history.replaceState(null, "", href);
    } catch {
      permalink?.setAttribute("data-history", "unavailable");
    }
    return href;
  }

  function showPresetState() {
    for (const button of presetList.querySelectorAll("button[data-preset]")) {
      button.setAttribute("aria-pressed", String(button.getAttribute("data-preset") === selection.preset));
    }
  }

  let addedSubtitle = null;

  function detachSubtitle() {
    const track = addedSubtitle;
    addedSubtitle = null;
    if (track === null) return;
    try {
      engine.player.removeTextTrack(track);
    } catch (error) {
      if (error?.status !== invalidArgument) throw error;
    } finally {
      track.dispose();
    }
  }

  function attachSubtitle(href) {
    try {
      addedSubtitle = engine.player.addTextTrackFromUrl(href, subtitlesKind, subtitleLabel(href), "");
      addedSubtitle.mode = showingMode;
    } catch (error) {
      setMessage(message, `${translate("The subtitles could not be added:")} ${error?.message ?? error}`, "warning");
    }
  }

  function chooseSource(href, presetId, announce, subtitle = null) {
    sampleAd?.cancel();
    selection.preset = presetId;
    selection.src = presetId === null ? href : null;
    selection.sub = subtitle;
    input.value = href;
    subtitleInput.value = subtitle ?? "";
    showPresetState();
    updatePermalink();
    setMessage(message, "", "info");
    if (engine === null) {
      if (announce) {
        setMessage(message, engineStatus.textContent, "warning");
      }
      return false;
    }
    const forcedPath = (presetId === null ? null : findPreset(presets, presetId)?.outputPath) ?? null;
    if (forcedPath !== forcedOutputPath) {
      forcedOutputPath = forcedPath;
      engine.player.setSetting("engine.output_path", forcedPath ?? model.get("engine.output_path"));
    }
    detachSubtitle();
    player.setAttribute("src", href);
    part("source-kind").textContent = sourceKind(href);
    if (subtitle !== null) {
      attachSubtitle(subtitle);
    }
    onSource(engine.player, presetId);
    return true;
  }

  function play() {
    if (engine !== null) {
      player.play().catch((error) => {
        if (error?.name !== "AbortError") {
          setMessage(message, `${translate("Playback did not start:")} ${error?.message ?? error}`, "warning");
        }
      });
    }
  }

  for (const preset of presets) {
    const button = make(document, "button", {
      type: "button",
      "data-preset": preset.id,
      "data-kind": preset.kind,
      "aria-pressed": "false",
      text: preset.title,
    });
    button.addEventListener("click", () => {
      if (chooseSource(new URL(preset.url, location.href).href, preset.id, true)) {
        play();
      }
    });
    const item = make(document, "li", { "data-kind": preset.kind }, [button]);
    if (showPresetCredits) {
      item.append(make(document, "details", { class: "preset-source" }, [
        make(document, "summary", { text: "Source and terms" }),
        make(document, "p", { text: preset.terms }),
        make(document, "a", { href: preset.source, rel: "noreferrer", text: "Where this stream comes from" }),
      ]));
    }
    presetList.append(item);
  }

  presetList.addEventListener("keydown", (event) => {
    if (event.key !== "ArrowDown" && event.key !== "ArrowUp") {
      return;
    }
    const buttons = [...presetList.querySelectorAll("button[data-preset]")];
    const index = buttons.indexOf(document.activeElement);
    if (index < 0) {
      return;
    }
    const next = buttons[(index + (event.key === "ArrowDown" ? 1 : buttons.length - 1)) % buttons.length];
    next.focus();
    event.preventDefault();
  });

  const problems = new Map();

  function noteFor(field) {
    return part(`${field.id}-note`) ?? message;
  }

  function showProblem(field, text) {
    problems.set(field, text);
    field.setAttribute("aria-invalid", "true");
    setMessage(noteFor(field), translate(text), "error");
  }

  function clearProblem(field) {
    field.removeAttribute("aria-invalid");
    if (problems.delete(field)) {
      setMessage(noteFor(field), "", "info");
    }
  }

  for (const field of [input, subtitleInput]) {
    field.addEventListener("input", () => clearProblem(field));
  }

  function relabelAll() {
    relabel();
    for (const [field, text] of problems) {
      setMessage(noteFor(field), translate(text), "error");
    }
  }

  form.addEventListener("submit", (event) => {
    event.preventDefault();
    const parsed = parseSourceUrl(input.value);
    if (!parsed.ok) {
      showProblem(input, sourceProblemMessages[parsed.reason]);
      return;
    }
    const subtitle = parseSubtitleUrl(subtitleInput.value);
    if (!subtitle.ok) {
      showProblem(subtitleInput, subtitleProblemMessages[subtitle.reason]);
      return;
    }
    clearProblem(input);
    clearProblem(subtitleInput);
    if (chooseSource(parsed.url, null, true, subtitle.url)) {
      play();
    }
  });

  copyButton?.addEventListener("click", async () => {
    const href = updatePermalink();
    try {
      await globalThis.navigator.clipboard.writeText(href);
      copyButton.setAttribute("data-copied", "true");
    } catch {
      permalink.select();
    }
  });

  model.subscribe(updatePermalink);

  showAdChoices(readAdChoices(location.search));
  for (const control of Object.values(adInputs)) {
    control.addEventListener("change", updatePermalink);
  }
  part("theme-reset").addEventListener("click", () => {
    showAdChoices(sampleAdDefaults);
    updatePermalink();
  });
  adPlay.addEventListener("click", () => {
    setMessage(message, "", "info");
    if (selection.preset === null && selection.src === null && presets.length > 0) {
      chooseSource(new URL(presets[0].url, location.href).href, presets[0].id, true);
    }
    try {
      if (sampleAd.start(engine.player, adChoices())) {
        adPlay.disabled = true;
        player.scrollIntoView({ block: "nearest" });
      }
    } catch (error) {
      setMessage(message, `${translate("The sample ad could not be played.")} ${error?.message ?? error}`, "warning");
    }
  });

  player.addEventListener("error", (event) => {
    const code = event.detail?.error?.code ?? player.player?.error?.code;
    if (code === networkErrorCode) {
      setMessage(message, translate(networkFailureMessage), "error");
    }
  });

  updateStats();
  let engineFailure = "";
  engineStatus.textContent = "Loading the playback engine…";
  engineStatus.setAttribute("data-state", "loading");
  try {
    engine = await loadEngine({
      video: player.videoElement,
      settings: {
        threading: model.get("engine.threading"),
        useWorker: model.get("engine.use_worker"),
      },
    });
  } catch (error) {
    engine = null;
    engineFailure = error?.message ?? String(error);
  }

  if (engine === null) {
    engineStatus.textContent = "The playback engine is not part of this build yet, so streams cannot play. "
      + "Presets, permalinks and settings still work.";
    engineStatus.setAttribute("data-state", "unavailable");
    engineStatus.setAttribute("title", engineFailure);
    document.documentElement.setAttribute("data-engine", "unavailable");
  } else {
    await model.applyTo(engine.player);
    player.attachPlayer(engine.player);
    if (engine.createPlayer !== undefined) {
      sampleAd = createSampleAd({
        element: player,
        createPlayer: engine.createPlayer,
        clips: adClips,
        openLink,
        onEnd: (reason) => {
          adPlay.disabled = false;
          if (reason === "failed") {
            setMessage(message, translate("The sample ad could not be played."), "warning");
          }
        },
      });
      adPlay.disabled = false;
    }
    engineStatus.textContent = `Playback engine ready (${engine.label}).`;
    engineStatus.setAttribute("data-state", "ready");
    document.documentElement.setAttribute("data-engine", "ready");
    extras["WASM variant"] = engine.label;
    extras.Isolation = globalThis.crossOriginIsolated === true ? "cross-origin isolated" : "not isolated";
    updateStats();
  }

  if (requested.preset !== null) {
    const preset = findPreset(presets, requested.preset);
    if (preset === null) {
      setMessage(message, `${translate("There is no preset called")} ${requested.preset}.`, "error");
    } else {
      chooseSource(new URL(preset.url, location.href).href, preset.id, false);
    }
  } else if (requested.src !== null) {
    const parsed = parseSourceUrl(requested.src);
    const subtitle = parseSubtitleUrl(requested.sub);
    if (parsed.ok) {
      chooseSource(parsed.url, null, false, subtitle.ok ? subtitle.url : null);
      if (!subtitle.ok) {
        subtitleInput.value = requested.sub;
        showProblem(subtitleInput, subtitleProblemMessages[subtitle.reason]);
      }
    } else {
      input.value = requested.src;
      showProblem(input, sourceProblemMessages[parsed.reason]);
    }
  } else if (defaultPreset !== null) {
    const preset = findPreset(presets, defaultPreset);
    chooseSource(new URL(preset.url, location.href).href, preset.id, false);
  } else {
    updatePermalink();
  }
  document.documentElement.setAttribute("data-demo", "ready");
  return { model, selection, engine, chooseTheme, relabel: relabelAll, updatePermalink };
}
