const get = id => document.getElementById(id);
const player = get("player");
const screen = get("screen");
const centre = get("centre");
const message = get("message");
const source = new URL("./media/vp8-vorbis.webm", import.meta.url).href;

function report(text) {
  message.textContent = text;
  message.hidden = false;
}

async function start() {
  const [{ defineLuxPlayer }, { loadEngine }] = await Promise.all([import("lux/player-element"), import("./engine.mjs")]);
  defineLuxPlayer();
  const engine = await loadEngine({ video: player.videoElement });
  engine.player.setSetting("engine.output_path", "webcodecs");
  try {
    engine.player.loop = true;
  } catch {
    player.addEventListener("ended", () => {
      player.currentTime = 0;
      player.play().catch(() => {});
    });
  }
  player.attachPlayer(engine.player);
  centre.disabled = false;
  centre.onclick = () => {
    screen.classList.add("started");
    get("poster").inert = true;
    if (!player.hasAttribute("src")) player.setAttribute("src", source);
    player.play().catch(error => report(error.message));
    player.focus();
  };
}

start().catch(() => report(window.luxText("The Lux engine could not load in this browser.")));
