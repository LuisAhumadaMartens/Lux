import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "./home-source.mjs";
import { takeTurns } from "./turns.mjs";

const get = id => document.getElementById(id);
const player = get("player");
const screen = get("screen");
const centre = get("centre");
const message = get("message");
const poster = get("poster");
let starting = false;

function report(text) {
  message.textContent = text;
  message.hidden = false;
}

const metadata = 1;
const bufferGoal = "buffer.forward_goal_ms";
const idleBufferMs = 5000;
let attaching = null;

function tracks() {
  return player.player ? [...player.player.getTextTracks()] : [];
}

function release(list) {
  for (const track of list) track.dispose();
}

function addSubtitles(engine) {
  const language = document.documentElement.lang.split("-")[0];
  for (const subtitle of homeSubtitles) {
    const url = new URL("../films/" + subtitle.file, import.meta.url).href;
    const track = engine.player.addTextTrackFromUrl(url, 0, subtitle.label, subtitle.language);
    track.mode = subtitle.language === language ? captionMode.showing : captionMode.disabled;
    track.dispose();
  }
}

async function loadPlayer() {
  const [{ defineLuxPlayer }, { loadEngine }] = await Promise.all([import("lux/player-element"), import("./engine.mjs")]);
  defineLuxPlayer();
  const engine = await loadEngine({ video: player.videoElement });
  engine.player.setSetting("ui.theme.id", screen.dataset.theme);
  matchScreen(engine.player, matchMedia("(dynamic-range: high)"));
  engine.player.preload = metadata;
  const fullBufferMs = engine.player.getSetting(bufferGoal);
  engine.player.setSetting(bufferGoal, idleBufferMs);
  player.addEventListener("play", () => engine.player.setSetting(bufferGoal, fullBufferMs), { once: true });
  player.attachPlayer(engine.player);
  player.src = homeFilm;
  addSubtitles(engine);
  return engine;
}

function attachEngine() {
  attaching ??= loadPlayer().catch((error) => {
    attaching = null;
    throw error;
  });
  return attaching;
}

export function engineReady() {
  return attachEngine();
}

function reveal() {
  const focusWasOnPlay = document.activeElement === centre;
  screen.classList.add("started");
  poster.inert = true;
  if (focusWasOnPlay) player.focus();
}

async function start() {
  if (starting) return;
  starting = true;
  centre.setAttribute("aria-disabled", "true");
  message.hidden = true;
  try {
    try {
      await attachEngine();
      reveal();
    } catch {
      report(window.luxText("The Lux engine could not load in this browser."));
      return;
    }
    try {
      await player.play();
    } catch (error) {
      report(error.name === "NotAllowedError"
        ? window.luxText("Press play again to start the preview.")
        : error.message);
    }
  } finally {
    starting = false;
    centre.removeAttribute("aria-disabled");
  }
}

let held = false;

function outside() {
  return document.pictureInPictureElement === player || document.fullscreenElement === player ||
    player.videoElement?.webkitPresentationMode === "picture-in-picture";
}

takeTurns({
  target: screen,
  share: 0.25,
  element: player,
  wants: () => held || player.player?.paused === false,
  start() {
    if (!held) return;
    held = false;
    player.play().catch(() => {});
  },
  stop() {
    if (player.player?.paused !== false || outside() || document.hidden && !player.player.muted) return;
    held = true;
    player.player.pause();
  },
});

player.addEventListener("play", () => held = false);
centre.addEventListener("click", start);
player.addEventListener("playing", () => message.hidden = true);
centre.disabled = false;
window.addEventListener("luxlanguage", () => {
  if (player.player) player.labels = {};
  const list = tracks();
  followLanguage(list, document.documentElement.lang);
  release(list);
});

function prepare() {
  if (navigator.connection?.saveData) return;
  attachEngine().then(reveal, () => {});
}

if (document.readyState === "complete") prepare();
else window.addEventListener("load", prepare, { once: true });
