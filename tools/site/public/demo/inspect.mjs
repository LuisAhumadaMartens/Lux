import { LuxUi, LuxUiSection, LuxUiViewSection } from "lux/ui-binding";
import { defineLuxPlayer } from "lux/player-element";
import { loadEngine } from "./engine.mjs";
import { matchScreen } from "./home-source.mjs";
import { bringIntoList, fadeEdges } from "./list.mjs";
import { addFilmSubtitles, speak } from "./subtitles.mjs";
import { drawThemes } from "./theme-drawings.mjs";

const element = document.getElementById("player");
const stage = document.querySelector(".stage");
const screen = stage.querySelector(".screen");
const message = document.getElementById("message");
const optionRoot = document.getElementById("theme-options");
const list = document.getElementById("theme-list");
const hosts = list.querySelectorAll(".preview");
const names = new Map([...list.querySelectorAll("button")].map(button => [button.dataset.theme, button.textContent]));
const firstTheme = document.getElementById("main").dataset.firstTheme;
let theme = firstTheme;
const text = window.luxText;
const startAt = 13;
const optionLabels = { theme: "Theme’s own", always: "Always visible", ambient: "Light from the film", Fill: "Around the film" };
const themeSetting = "ui.theme.id";
const realSizes = {
  medium: [640, 360],
  small: [426, 240],
  mini: [320, 180],
  tiny: [240, 135],
  phone: [390, 844, "phone"],
  sideways: [844, 390, "phone"],
  tablet: [1024, 640, "tablet"],
  tv: [1280, 720, "tv"],
};
const chosen = name => document.querySelector(`input[name="${name}"]:checked`)?.value;
const switched = name => document.getElementById(name).checked;
const inputs = () => [...document.querySelectorAll(".lab input[name]:not([name^=option-])")];
const arrange = () => window.dispatchEvent(new Event("luxchoices"));

let engine;
let player;
let ui;
let held = null;
let films;
let themes;
let ad;
let turn = 0;

function readAddress() {
  const wanted = new URLSearchParams(location.hash.slice(1));
  theme = names.has(wanted.get("theme")) ? wanted.get("theme") : firstTheme;
  for (const input of inputs()) {
    if (input.type === "checkbox") input.checked = wanted.has(input.name) ? wanted.get(input.name) === "on" : input.defaultChecked;
    else if (wanted.has(input.name) ? wanted.get(input.name) === input.value : input.name !== "text" && input.defaultChecked) input.checked = true;
  }
  arrange();
}

function writeAddress() {
  const values = inputs().filter(input => input.checked !== input.defaultChecked && (input.type === "checkbox" || input.checked) && input.name !== "text")
    .map(input => [input.name, input.type === "checkbox" ? input.checked ? "on" : "off" : input.value]);
  if (theme !== firstTheme) values.unshift(["theme", theme]);
  history.replaceState(null, "", location.pathname + location.search + (values.length > 0 ? "#" + new URLSearchParams(values) : ""));
}

function createUi(owner, options) {
  ui = LuxUi.create(owner, options);
  const read = ui.section.bind(ui);
  ui.section = name => {
    const own = read(name);
    if (name === "modes" && held) return { ...own, ...held };
    if (name === "animation" && held?.spinner) return { ...own, loops: [{ slot: "loading" }] };
    return own;
  };
  return ui;
}

function hold(state) {
  held = state;
  if (!ui) return;
  ui.section("controls");
  const changed = 1 << LuxUiSection.MODES | 1 << LuxUiSection.CONTROLS | 1 << LuxUiViewSection.ANIMATION;
  ui.dispatchEvent(new CustomEvent("frame", { detail: { changed } }));
}

function known() {
  if (player.duration > 0) return Promise.resolve();
  return new Promise(resolve => player.addEventListener("loadedmetadata", resolve, { once: true }));
}

const heldStates = {
  loading: { phase: "playing", spinner: true },
  error: { phase: "error", spinner: false, chrome_visible: false, error: { code: 1003, retryable: true } },
};

async function enter(moment) {
  const mine = ++turn;
  ad?.cancel();
  hold(heldStates[moment] ?? null);
  element.statsVisible = moment === "statistics";
  await known();
  if (mine !== turn) return;
  if (moment === "ended") {
    player.currentTime = player.duration - 0.2;
    player.play().catch(() => {});
  } else if (player.ended || player.currentTime < 1) {
    player.currentTime = startAt;
    await player.play().catch(() => {});
    player.pause();
  }
  if (moment === "ad") {
    await startAd(mine);
  }
  if (mine !== turn) return;
  if (ui.section("menu").open !== (moment === "settings")) ui.dispatch("OPEN_MENU");
  element.showControls();
}

async function startAd(mine) {
  const { createSampleAd } = await import("./sample-ad.mjs");
  if (mine !== turn) return;
  ad ??= createSampleAd({
    element,
    createPlayer: engine.createPlayer,
    openLink: href => window.open(href, "_blank", "noopener"),
    onEnd: reason => {
      if (reason === "cancelled" || chosen("moment") !== "ad") return;
      choose("moment", "controls");
    }
  });
  ad.start(player, { muted: true, count: 2, skip: true, link: true });
}

function choose(name, value) {
  document.querySelector(`input[name="${name}"][value="${value}"]`).checked = true;
  arrange();
  apply[name]();
  writeAddress();
}

function setOrFollowTheme(key, value) {
  if (value === undefined) player.resetUserSetting(key);
  else player.setSetting(key, value);
}

function currentTheme() {
  return themes.find(({ id }) => id.endsWith("." + theme));
}

function showOptions() {
  const theme = currentTheme();
  const values = new Map(player.getSetting("ui.theme.options").map(entry => entry.split("=")));
  optionRoot.replaceChildren(...theme.options.map(option => {
    const choice = document.createElement("div");
    const label = document.createElement("span");
    const words = document.createElement("div");
    const name = option.key[0].toUpperCase() + option.key.slice(1).replaceAll("_", " ");
    label.textContent = text(optionLabels[name] ?? name);
    choice.className = "choice";
    choice.setAttribute("role", "group");
    choice.setAttribute("aria-label", label.textContent);
    words.className = "words";
    for (const value of option.values) {
      const word = document.createElement("label");
      const input = document.createElement("input");
      Object.assign(input, { type: "radio", name: "option-" + option.key, value, checked: (values.get(option.key) ?? option.default) === value });
      input.addEventListener("change", () => {
        const entries = theme.options.map(({ key }) => [key, chosen("option-" + key)]);
        player.setSetting("ui.theme.options", entries.filter(([key, picked]) => picked !== theme.options.find(item => item.key === key).default).map(entry => entry.join("=")));
      });
      word.append(input, text(optionLabels[value] ?? value));
      words.append(word);
    }
    choice.append(label, words);
    return choice;
  }));
  arrange();
}

function settle() {
  const size = stage.dataset.size;
  const narrow = stage.clientWidth < 620;
  const wide = narrow ? 800 : 1100;
  stage.style.setProperty("--tall", narrow && size === "phone" ? 1.25 : 0.5625);
  stage.style.setProperty("--wide", wide);
  stage.style.setProperty("--unit", stage.clientWidth / wide);
  const real = realSizes[size];
  if (!real) {
    for (const name of ["width", "height", "transform"]) screen.style.removeProperty(name);
    return;
  }
  const outer = stage.getBoundingClientRect();
  const slot = stage.querySelector(`[data-place="${size}"] .slot`).getBoundingClientRect();
  screen.style.width = real[0] + "px";
  screen.style.height = real[1] + "px";
  screen.style.transform = `translate(${slot.x - outer.x}px,${slot.y - outer.y}px) scale(${slot.width / real[0]})`;
}

function resize() {
  const size = chosen("size");
  stage.dataset.size = size;
  element.setAttribute("data-lux-density", realSizes[size]?.[2] ?? "desktop");
  settle();
  arrange();
}

function loadFilm() {
  const film = films.find(({ id }) => id === chosen("film"));
  element.src = film.hls;
  player.currentTime = startAt;
  addFilmSubtitles(player, film.id, chosen("text"));
}

function drawWall() {
  return drawThemes(hosts, chosen("moment")).catch(() => {});
}

function markTheme() {
  for (const button of list.querySelectorAll("button")) button.setAttribute("aria-pressed", String(button.dataset.theme === theme));
  for (const facts of document.querySelectorAll("[data-facts]")) facts.hidden = facts.dataset.facts !== theme;
  document.getElementById("theme-name").textContent = names.get(theme);
}

const apply = {
  theme() {
    player.setSetting("ui.theme.options", []);
    player.setSetting(themeSetting, currentTheme().id);
    markTheme();
    showOptions();
    if (chosen("moment") !== "ad") enter(chosen("moment"));
  },
  moment() {
    drawWall();
    enter(chosen("moment"));
  },
  film() {
    loadFilm();
    enter(chosen("moment"));
  },
  text: () => speak(element, chosen("text")),
  size: resize,
  step: () => player.setSetting("ui.controls.seek_step_ms", Number(chosen("step")) * 1000),
  skip: () => setOrFollowTheme("ui.controls.skip_feedback", chosen("skip") === "theme" ? undefined : chosen("skip")),
  swipe: () => player.setSetting("ui.fullscreen.swipe_gesture", switched("swipe")),
  statistics: () => player.setSetting("ui.statistics.enabled", switched("statistics")),
};

function applyAll() {
  for (const name of ["size", "step", "skip", "swipe", "statistics", "film", "theme", "moment"]) apply[name]();
}

async function start() {
  const json = name => fetch(new URL(name, import.meta.url)).then(response => response.json());
  readAddress();
  markTheme();
  resize();
  new ResizeObserver(settle).observe(stage);
  drawWall();
  fadeEdges(list);
  const tile = list.querySelector("[aria-pressed=true]").closest(".look");
  if (theme !== firstTheme) bringIntoList(list, tile);
  defineLuxPlayer();
  [engine, films, themes] = await Promise.all([loadEngine({ video: element.videoElement }), json("./films.json"), json("./themes.json")]);
  ({ player } = engine);
  element.uiFactory = createUi;
  player.setSetting(themeSetting, currentTheme().id);
  matchScreen(player, matchMedia("(dynamic-range: high)"));
  player.preload = 2;
  player.muted = true;
  for (const name of ["step", "skip", "swipe", "statistics"]) apply[name]();
  element.attachPlayer(player);
  loadFilm();
  showOptions();
  await enter(chosen("moment"));
  document.documentElement.dataset.inspect = "ready";
}

document.querySelector(".lab").addEventListener("click", event => {
  if (event.target.name === "size") {
    resize();
    writeAddress();
  }
  if (!player) return;
  const picture = event.target.closest("#theme-list button");
  if (picture) {
    bringIntoList(list, picture.closest(".look"));
    if (picture.dataset.theme === theme) return;
    theme = picture.dataset.theme;
    apply.theme();
    writeAddress();
    return;
  }
  if (event.target.closest("#lab-reset")) {
    history.replaceState(null, "", location.pathname + location.search);
    readAddress();
    applyAll();
    return;
  }
  const skip = event.target.closest("[data-skip]");
  if (skip) {
    if (chosen("moment") !== "controls") choose("moment", "controls");
    ui.dispatch("SEEK_STEPS", { argument: Number(skip.dataset.skip) });
    return;
  }
  if (event.target.matches("input") && event.target.name !== "size" && apply[event.target.name]) {
    apply[event.target.name]();
    writeAddress();
  }
});
element.addEventListener("click", event => {
  if (chosen("moment") === "error" && event.composedPath().some(node => node.classList?.contains("error-retry"))) choose("moment", "controls");
}, true);
let choice = null;
document.addEventListener("change", event => choice = event.target.closest(".lab .words") ? event.target : null);
window.addEventListener("pointerdown", () => choice = null, true);
window.addEventListener("keydown", event => {
  if (event.key === "Tab") choice = null;
}, true);
element.addEventListener("focusin", () => {
  if (choice) setTimeout(() => choice?.focus({ preventScroll: true }));
});
window.addEventListener("luxlanguage", () => {
  document.querySelector(`input[name="text"][value="${document.documentElement.lang}"]`).checked = true;
  drawWall();
  resize();
  markTheme();
  if (!player) return;
  speak(element, document.documentElement.lang);
  showOptions();
});
window.addEventListener("hashchange", () => {
  readAddress();
  if (player) applyAll();
});

start().catch(() => {
  message.textContent = text("The Lux engine could not load in this browser.");
  message.hidden = false;
});
