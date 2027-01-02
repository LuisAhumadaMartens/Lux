import { followLanguage, homeFilm, matchScreen } from "./home-source.mjs";
import { addSubtitles, withTracks } from "./subtitles.mjs";
import { sceneLoader, takeTurns } from "./turns.mjs";

const get = id => document.getElementById(id);
const player = get("player");
const screen = get("screen");
const centre = get("centre");
const message = get("message");
const poster = get("poster");
const metadata = 1;
const bufferGoal = "buffer.forward_goal_ms";
const idleBufferMs = 5000;
let attaching;
let failed = false;

async function loadPlayer() {
  const [{ defineLuxPlayer }, { loadEngine }] = await Promise.all([import("lux/player-element"), import("./engine.mjs")]);
  defineLuxPlayer();
  const engine = await loadEngine({ video: player.videoElement });
  try {
    engine.player.setSetting("ui.theme.id", screen.dataset.theme);
    matchScreen(engine.player, matchMedia("(dynamic-range: high)"));
    engine.player.preload = metadata;
    const fullBufferMs = engine.player.getSetting(bufferGoal);
    engine.player.setSetting(bufferGoal, idleBufferMs);
    player.attachPlayer(engine.player);
    player.src = homeFilm;
    addSubtitles(engine.player, document.documentElement.lang);
    player.addEventListener("play", () => engine.player.setSetting(bufferGoal, fullBufferMs), { once: true });
    return engine;
  } catch (error) {
    player.detachPlayer();
    engine.player.dispose();
    throw error;
  }
}

export function engineReady(retry = false) {
  if (retry && failed) {
    attaching = null;
    failed = false;
  }
  attaching ??= loadPlayer().then(engine => {
    failed = false;
    return engine;
  }, error => {
    failed = true;
    throw error;
  });
  return attaching;
}

const ready = sceneLoader(engineReady, message);

function reveal() {
  const focusWasOnPlay = document.activeElement === centre;
  screen.classList.add("started");
  poster.inert = true;
  if (focusWasOnPlay) player.focus();
}

const turns = takeTurns({
  target: screen,
  share: 0.25,
  element: player,
  ready,
  started: reveal,
  background: () => document.hidden && player.player?.paused === false && !player.player.muted,
  refuse(error) {
    if (failed) return;
    message.textContent = error.name === "NotAllowedError"
      ? window.luxText("Press play again to start the preview.")
      : error.message;
    message.hidden = false;
  },
});

centre.addEventListener("click", async () => {
  if (centre.hasAttribute("aria-disabled")) return;
  centre.setAttribute("aria-disabled", "true");
  try {
    await turns.play();
  } finally {
    centre.removeAttribute("aria-disabled");
  }
});
player.addEventListener("playing", () => message.hidden = true);
centre.disabled = false;
window.addEventListener("luxlanguage", () => {
  if (player.player) {
    player.labels = {};
    withTracks(player.player, tracks => followLanguage(tracks, document.documentElement.lang));
  }
});

function prepare() {
  if (navigator.connection?.saveData) return;
  engineReady().then(reveal, () => {});
}

if (document.readyState === "complete") prepare();
else window.addEventListener("load", prepare, { once: true });
