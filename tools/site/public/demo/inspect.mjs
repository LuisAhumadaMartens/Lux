import { inspectorMoments, startAt } from "./inspector/moments.mjs";
import { defineLuxPlayer } from "lux/player-element";
import { loadEngine } from "./engine.mjs";
import { matchScreen } from "./home-source.mjs";
import { bringIntoList, fadeEdges } from "./list.mjs";
import { createPlaces } from "./places.mjs";
import { addFilmSubtitles, speak } from "./subtitles.mjs";
import { drawThemes } from "./theme-drawings.mjs";
import { readAddress, writeAddress } from "./inspector/address.mjs";
import { showOptions } from "./inspector/options.mjs";

const element = document.getElementById("player");
const stage = document.querySelector(".stage");
const message = document.getElementById("message");
const optionRoot = document.getElementById("theme-options");
const list = document.getElementById("theme-list");
const hosts = list.querySelectorAll(".preview");
const names = new Map([...list.querySelectorAll("button")].map(button => [button.dataset.theme, button.textContent]));
const firstTheme = document.getElementById("main").dataset.firstTheme;
let theme = firstTheme;
const text = window.luxText;
const themeSetting = "ui.theme.id";
const firstSize = stage.clientWidth < 620 ? "mini" : "large";
const usual = input => input.name === "size" ? input.value === firstSize : input.defaultChecked;
const chosen = name => document.querySelector(`input[name="${name}"]:checked`)?.value;
const switched = name => document.getElementById(name).checked;
const inputs = () => [...document.querySelectorAll(".lab input[name]:not([name^=option-])")];
const arrange = () => window.dispatchEvent(new Event("luxchoices"));

let engine;
let player;
let films;
let themes;

const places = createPlaces({
  stage,
  element,
  player: () => player,
  ui: () => moments.ui,
  rebuild() {
    element.uiFactory = moments.createUi;
    if (chosen("moment") !== "ad") moments.enter(chosen("moment"));
  },
});

const moments = inspectorMoments({
  element,
  dress: ui => places.dress(ui),
  getPlayer: () => player,
  getEngine: () => engine,
  chosen,
  choose,
});

const address = { names, firstTheme, inputs, usual };

function restoreAddress() {
  theme = readAddress(address);
  arrange();
}

function rememberAddress() {
  writeAddress({ theme, ...address });
}

function choose(name, value) {
  document.querySelector(`input[name="${name}"][value="${value}"]`).checked = true;
  arrange();
  apply[name]();
  rememberAddress();
}

function setOrFollowTheme(key, value) {
  if (value === undefined) player.resetUserSetting(key);
  else player.setSetting(key, value);
}

function currentTheme() {
  return themes.find(({ id }) => id.endsWith("." + theme));
}

function updateOptions() {
  showOptions({ root: optionRoot, theme: currentTheme(), player, text, chosen });
  arrange();
}

function resize() {
  places.show(chosen("size"));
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
    updateOptions();
    if (chosen("moment") !== "ad") moments.enter(chosen("moment"));
  },
  moment() {
    drawWall();
    moments.enter(chosen("moment"));
  },
  film() {
    loadFilm();
    moments.enter(chosen("moment"));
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
  restoreAddress();
  markTheme();
  resize();
  places.watch();
  drawWall();
  fadeEdges(list);
  const tile = list.querySelector("[aria-pressed=true]").closest(".look");
  if (theme !== firstTheme) bringIntoList(list, tile);
  defineLuxPlayer();
  [engine, films, themes] = await Promise.all([loadEngine({ video: element.videoElement }), json("./films.json"), json("./themes.json")]);
  ({ player } = engine);
  element.uiFactory = moments.createUi;
  player.setSetting(themeSetting, currentTheme().id);
  matchScreen(player, matchMedia("(dynamic-range: high)"));
  player.preload = 2;
  player.muted = true;
  for (const name of ["step", "skip", "swipe", "statistics"]) apply[name]();
  places.prepare();
  element.attachPlayer(player);
  loadFilm();
  updateOptions();
  await moments.enter(chosen("moment"));
  document.documentElement.dataset.inspect = "ready";
}

document.querySelector(".lab").addEventListener("click", event => {
  if (event.target.name === "size") {
    resize();
    rememberAddress();
  }
  if (!player) return;
  const picture = event.target.closest("#theme-list button");
  if (picture) {
    bringIntoList(list, picture.closest(".look"));
    if (picture.dataset.theme === theme) return;
    theme = picture.dataset.theme;
    apply.theme();
    rememberAddress();
    return;
  }
  if (event.target.closest("#lab-reset")) {
    history.replaceState(null, "", location.pathname + location.search);
    restoreAddress();
    applyAll();
    return;
  }
  const key = event.target.closest("[data-remote]");
  if (key) {
    places.press(key.dataset.remote);
    if (event.detail === 0) key.focus();
    return;
  }
  const skip = event.target.closest("[data-skip]");
  if (skip) {
    if (chosen("moment") !== "controls") choose("moment", "controls");
    moments.ui.dispatch("SEEK_STEPS", { argument: Number(skip.dataset.skip) });
    return;
  }
  if (event.target.matches("input") && event.target.name !== "size" && apply[event.target.name]) {
    apply[event.target.name]();
    rememberAddress();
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
  updateOptions();
});
window.addEventListener("hashchange", () => {
  restoreAddress();
  if (player) applyAll();
});

start().catch(() => {
  message.textContent = text("The Lux engine could not load in this browser.");
  message.hidden = false;
});
