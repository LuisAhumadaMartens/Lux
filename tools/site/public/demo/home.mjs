import { homeSource } from "./home-source.mjs";

const get = id => document.getElementById(id);
const player = get("player");
const screen = get("screen");
const centre = get("centre");
const message = get("message");
const poster = get("poster");
const theme = get("preview-theme");
let starting = false;

function report(text) {
  message.textContent = text;
  message.hidden = false;
}

async function attachEngine() {
  const source = homeSource(import.meta.url);
  const [{ defineLuxPlayer }, { loadEngine }] = await Promise.all([import("lux/player-element"), import("./engine.mjs")]);
  defineLuxPlayer();
  const engine = await loadEngine({ video: player.videoElement });
  engine.player.setSetting("ui.theme.id", theme.value);
  if (source.outputPath !== null) engine.player.setSetting("engine.output_path", source.outputPath);
  try {
    engine.player.loop = true;
  } catch {
    player.addEventListener("ended", () => {
      player.currentTime = 0;
      player.play().catch(() => {});
    });
  }
  player.attachPlayer(engine.player);
  player.src = source.url;
}

async function start() {
  if (starting) return;
  starting = true;
  centre.setAttribute("aria-disabled", "true");
  message.hidden = true;
  try {
    if (!player.player) {
      try {
        await attachEngine();
      } catch {
        report(window.luxText("The Lux engine could not load in this browser."));
        return;
      }
    }
    try {
      await player.play();
    } catch (error) {
      report(error.name === "NotAllowedError"
        ? window.luxText("Press play again to start the preview.")
        : error.message);
      return;
    }
    const focusWasOnPlay = document.activeElement === centre;
    screen.classList.add("started");
    poster.inert = true;
    if (focusWasOnPlay) player.focus();
  } finally {
    starting = false;
    centre.removeAttribute("aria-disabled");
  }
}

centre.addEventListener("click", start);
theme.addEventListener("change", () => player.player?.setSetting("ui.theme.id", theme.value));
centre.disabled = false;
theme.disabled = false;
