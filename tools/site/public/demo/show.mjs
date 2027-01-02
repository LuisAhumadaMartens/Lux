import { engineReady } from "./home.mjs";
import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "./home-source.mjs";
import { createMenu, createPlaces, guardFocus } from "./places.mjs";
import { sceneLoader, takeTurns } from "./turns.mjs";

const show = document.getElementById("show");
const stage = show.querySelector(".stage");
const element = document.getElementById("show-player");
const cover = show.querySelector(".cover");
const problem = show.querySelector(".problem");
const pause = document.getElementById("show-pause");
const words = pause.querySelector("span");
const count = pause.querySelector("b");
const reading = document.getElementById("show-size");
const items = [...show.querySelectorAll("[data-step]")];
const calm = matchMedia("(prefers-reduced-motion: reduce)");
const yoursMs = 5000;
const startAt = 14;
const right = 3;
const down = 1;
const toSettings = 3;

let engine;
let LuxUi;
let player;
let ui;
let ad;
let manualStop;
let trackChoice;
let current = 0;
let turn = 0;
let counting = 0;
let cancelWait;
let until = 0;
let reveal = false;


function createUi(owner, options) {
  ui = places.dress(LuxUi.create(owner, options));
  ui.addEventListener("frame", () => {
    if (show.dataset.state === "showing" && reveal && !ui.section("modes").chrome_visible) element.showControls();
  });
  return ui;
}

const places = createPlaces({
  stage,
  element,
  player: () => player,
  ui: () => ui,
  steady: true,
  rebuild: () => element.uiFactory = createUi,
});

const menu = createMenu(() => ui);

class Interrupted extends Error {}

function mark(name, value) {
  const input = show.querySelector(`input[name="show-${name}"][value="${value}"]`);
  if (!input) return;
  input.checked = true;
  window.dispatchEvent(new Event("luxchoices"));
}

function withTracks(use) {
  const tracks = [...player.getTextTracks()];
  try {
    use(tracks);
  } finally {
    for (const track of tracks) track.dispose();
  }
}

const change = {
  theme: value => player.setSetting("ui.theme.id", "cat.lux.theme." + value),
  track: value => withTracks(tracks => {
    for (const track of tracks) track.mode = track.language === value ? captionMode.showing : captionMode.disabled;
  }),
  height(value) {
    if (value === "auto") return player.clearVideoTrackSelection();
    const tracks = player.getVideoTracks();
    const now = tracks.find(track => track.selected);
    const wanted = tracks.find(track => track.playable && track.height === Number(value) &&
      track.codecFamily === now?.codecFamily && track.dynamicRange === now?.dynamicRange);
    if (wanted) player.selectVideoTrack(wanted.id);
  },
};

function choose(name, value) {
  mark(name, value);
  change[name](value);
}

function press(name, act) {
  const key = stage.querySelector(`[data-remote="${name}"]`);
  key.classList.add("pressed");
  setTimeout(() => key.classList.remove("pressed"), 260);
  act();
}

function openMenu() {
  menu.set(true);
}

function closeMenu() {
  menu.set(false);
}

const steps = {
  subtitles: {
    time: 15400,
    async play(wait) {
      choose("track", trackChoice ?? document.documentElement.lang.split("-")[0]);
      reveal = true;
      await wait(1600);
      reveal = false;
      await wait(3800);
      reveal = true;
      change.theme("opal");
      element.showControls();
      await wait(1900);
      openMenu();
      await wait(2300);
      closeMenu();
      await wait(1300);
      change.theme("beam");
      await wait(1300);
      openMenu();
      await wait(2200);
      closeMenu();
      change.theme("dawn");
      await wait(1000);
    },
    leave() {
      closeMenu();
      change.theme("dawn");
    },
  },
  remote: {
    time: 8850,
    async play(wait) {
      reveal = true;
      await wait(700);
      const keys = [
        ...Array.from({ length: toSettings }, () => ["right", () => ui.dispatch("NAVIGATE", { argument: right })]),
        ["ok", openMenu],
        ["down", () => ui.dispatch("MENU_NAVIGATE", { argument: down })],
        ["down", () => ui.dispatch("MENU_NAVIGATE", { argument: down })],
        ["down", () => ui.dispatch("MENU_NAVIGATE", { argument: down })],
      ];
      for (const [name, act] of keys) {
        press(name, act);
        await wait(850);
      }
      await wait(1000);
      press("back", closeMenu);
      await wait(1200);
    },
    place: "tv",
  },
  quality: {
    time: 9400,
    async play(wait) {
      reveal = true;
      choose("height", "360");
      await wait(4400);
      choose("height", "1080");
      await wait(5000);
    },
    leave: () => choose("height", "auto"),
  },
  ads: {
    time: 8000,
    async play(wait) {
      await loadAd();
      await wait(0);
      turns.suspend(() => ad.start(player, { muted: true, count: 1, skip: true, link: false }));
      await wait(6600);
      endAd();
      await wait(1400);
    },
    leave: endAd,
  },
};

function endAd() {
  if (!ad?.active) return;
  ad.cancel();
  void turns.resume();
}

async function loadAd() {
  if (ad) return;
  const { createSampleAd } = await import("./sample-ad.mjs");
  ad ??= createSampleAd({ element, createPlayer: engine.createPlayer, openLink: () => {}, onEnd: () => {} });
}

function open(index) {
  const step = steps[items[index].dataset.step];
  if (index !== current && focused()) items[index].querySelector("button").focus({ preventScroll: true });
  if (player) {
    steps[items[current].dataset.step].leave?.();
    closeMenu();
  }
  current = index;
  items.forEach((item, i) => {
    item.classList.toggle("active", i === index);
    item.querySelector("button").setAttribute("aria-expanded", String(i === index));
  });
  show.style.setProperty("--time", step.time + "ms");
  if (!player) return;
  const place = step.place ?? "large";
  player.setSetting("ui.theme.options", items[index].dataset.step === "subtitles" ? [] : ["controls=always"]);
  if (stage.dataset.size !== place) places.show(place);
  change.theme("dawn");
  window.dispatchEvent(new Event("luxchoices"));
}

function state(name) {
  show.dataset.state = name;
  label();
}

const stopped = () => manualStop ?? calm.matches;

function focused() {
  const active = document.activeElement;
  return active === element || !!active?.closest("#show .panel, #show [data-remote]");
}

const canTour = () => turns.owns() && !stopped() && !focused() && element.presentation === "inline";

async function run() {
  if (!canTour()) return;
  halt("idle");
  const mine = turn;
  const wait = ms => new Promise((resolve, reject) => {
    if (mine !== turn) return reject(new Interrupted());
    const timer = setTimeout(() => {
      cancelWait = null;
      if (mine === turn && canTour()) resolve();
      else reject(new Interrupted());
    }, ms);
    cancelWait = () => {
      clearTimeout(timer);
      reject(new Interrupted());
    };
  });
  let index = current;
  try {
    while (mine === turn && canTour()) {
      reveal = false;
      open(index);
      state("idle");
      void show.offsetWidth;
      state("showing");
      await steps[items[index].dataset.step].play(wait);
      index = (index + 1) % items.length;
    }
  } catch (error) {
    if (!(error instanceof Interrupted)) halt("idle");
  }
}

function halt(name) {
  turn += 1;
  cancelWait?.();
  cancelWait = null;
  clearInterval(counting);
  counting = 0;
  if (name !== "yours" && ad?.active) ad.cancel();
  state(name);
}

function covered(on) {
  if (!on && cover.contains(document.activeElement)) items[current].querySelector("button").focus({ preventScroll: true });
  cover.classList.toggle("gone", !on);
  cover.inert = !on;
}

function yours() {
  if ((!turns.owns() && show.dataset.state !== "showing") || stopped()) return;
  if (show.dataset.state !== "yours") halt("yours");
  clearInterval(counting);
  until = performance.now() + yoursMs;
  label();
  if (focused()) return;
  counting = setInterval(() => {
    if (ad?.active || menu.open && stage.matches(":hover")) until = performance.now() + yoursMs;
    if (performance.now() >= until && canTour()) void run();
    else label();
  }, 250);
}

function label() {
  const waiting = show.dataset.state === "yours";
  const left = Math.max(0, until - performance.now());
  show.classList.toggle("show-rest", stopped() || waiting);
  const text = window.luxText(stopped() ? "Play the tour" : waiting ? "Continue the tour" : "Pause the tour");
  if (words.textContent !== text) words.textContent = text;
  count.textContent = waiting ? Math.ceil(left / 1000) + " s" : "";
  pause.style.setProperty("--spent", waiting ? 100 - left / yoursMs * 100 : 100);
}

const ready = sceneLoader(async retry => {
  [engine, { LuxUi }] = await Promise.all([engineReady(retry), import("lux/ui-binding")]);
  const made = engine.createPlayer(element.videoElement);
  try {
    made.setSetting("ui.theme.id", "cat.lux.theme.dawn");
    made.setSetting("ui.theme.options", ["controls=always"]);
    made.setSetting("abr.cap_to_viewport", false);
    made.setSetting("abr.switch_buffer_ms", 1000);
    made.setSetting("abr.default_bandwidth_bps", 6000000);
    made.setSetting("abr.max_height", 1080);
    made.setSetting("buffer.forward_goal_ms", 5000);
    matchScreen(made, matchMedia("(dynamic-range: high)"));
    made.preload = 1;
    made.muted = true;
    made.loop = true;
    player = made;
    element.poster = cover.querySelector("img").src;
    element.uiFactory = createUi;
    element.attachPlayer(made);
    element.src = homeFilm;
    made.currentTime = startAt;
    for (const subtitle of homeSubtitles) {
      const url = new URL("../films/" + subtitle.file, import.meta.url).href;
      made.addTextTrackFromUrl(url, 0, subtitle.label, subtitle.language).dispose();
    }
    choose("track", trackChoice ?? document.documentElement.lang.split("-")[0]);
    open(current);
  } catch (error) {
    player = ui = null;
    element.detachPlayer();
    made.dispose();
    throw error;
  }
}, problem);

items.forEach((item, index) => item.querySelector("button").addEventListener("click", () => {
  if (focused()) item.querySelector("button").focus({ preventScroll: true });
  halt("idle");
  open(index);
  if (turns.owns() && !stopped()) void run();
  else if (problem.hidden) ready().catch(() => {});
}));

show.addEventListener("change", event => {
  const { name: input, value } = event.target;
  const name = input?.replace("show-", "");
  if (!change[name]) return;
  if (name === "track") trackChoice = value;
  ready().then(() => {
    choose(name, value);
    element.showControls();
    yours();
  }, () => {});
});

stage.addEventListener("click", event => {
  const key = event.target.closest("[data-remote]");
  if (!key || !player) return;
  places.press(key.dataset.remote);
  if (event.detail === 0) key.focus();
});
for (const type of ["pointerdown", "keydown", "wheel"]) {
  stage.addEventListener(type, event => {
    if (event.isTrusted) yours();
  }, { capture: true, passive: true });
}
stage.addEventListener("pointermove", () => {
  if (show.dataset.state === "yours") yours();
});

show.addEventListener("focusin", () => {
  if (focused()) yours();
});
show.addEventListener("focusout", () => queueMicrotask(() => {
  if (show.dataset.state === "yours" && !focused()) yours();
}));

cover.querySelector("button").addEventListener("click", () => void turns.play());

pause.addEventListener("click", () => {
  if (show.dataset.state === "yours") {
    void run();
    return;
  }
  manualStop = !stopped();
  if (manualStop) {
    halt("idle");
    turns.pause();
  } else void turns.play();
  label();
});
label();

function readSize() {
  const { videoWidth, videoHeight } = element.videoElement ?? {};
  reading.textContent = videoWidth > 0 ? `${videoWidth} × ${videoHeight}` : "–";
}

for (const type of ["resize", "loadedmetadata"]) element.addEventListener(type, readSize);

guardFocus(element, () => menu.scripted || show.dataset.state === "showing");
const savesData = () => navigator.connection?.saveData && !player;
const turns = takeTurns({
  target: stage,
  share: 0.45,
  element,
  ready,
  auto: () => !stopped() && !savesData() && problem.hidden,
  warm() {
    if (!savesData() && problem.hidden) ready().catch(() => {});
  },
  started() {
    covered(false);
  },
  refuse() {
    halt("idle");
    covered(true);
  },
  start() {
    if (focused()) yours();
    else void run();
  },
  stop: () => halt("idle"),
});

element.addEventListener("presentationchange", () => {
  if (element.presentation !== "inline") {
    if (!ad?.active) halt("idle");
  } else if (turns.owns() && !stopped()) {
    if (focused()) yours();
    else void run();
  }
});
calm.addEventListener("change", () => {
  if (stopped()) halt("idle");
  turns.update();
  label();
});

places.watch();

window.addEventListener("luxlanguage", () => {
  const language = document.documentElement.lang.split("-")[0];
  label();
  if (player) {
    element.labels = {};
    withTracks(tracks => {
      followLanguage(tracks, document.documentElement.lang);
      if (tracks.some(track => track.language === language && track.mode === captionMode.showing)) {
        if (trackChoice) trackChoice = language;
        mark("track", language);
      }
    });
    places.show(stage.dataset.size);
  } else mark("track", language);
});
