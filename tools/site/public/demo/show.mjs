import { engineReady } from "./home.mjs";
import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "./home-source.mjs";
import { createMenu, createPlaces, guardFocus } from "./places.mjs";
import { takeTurns } from "./turns.mjs";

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
let opening = null;
let visible = false;
let stopped = calm.matches;
let current = 0;
let turn = 0;
let counting = 0;
let watching = 0;
let until = 0;
let reveal = false;
let giveBack;

function createUi(owner, options) {
  ui = places.dress(LuxUi.create(owner, options));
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

const chosen = name => show.querySelector(`input[name="show-${name}"]:checked`)?.value;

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
  place: value => places.show(value),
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
  look: {
    time: 7600,
    async play(wait) {
      reveal = true;
      for (const theme of ["dawn", "opal", "laser", "beam"]) {
        choose("theme", theme);
        await wait(1900);
      }
    },
  },
  subtitles: {
    time: 15400,
    async play(wait) {
      const theme = name => change.theme(name);
      choose("track", document.documentElement.lang.split("-")[0]);
      reveal = true;
      await wait(1600);
      reveal = false;
      await wait(3800);
      reveal = true;
      theme("opal");
      element.showControls();
      await wait(1900);
      openMenu();
      await wait(2300);
      closeMenu();
      await wait(1300);
      theme("beam");
      await wait(1300);
      openMenu();
      await wait(2200);
      closeMenu();
      theme("dawn");
      await wait(1000);
    },
    leave() {
      closeMenu();
      change.theme("dawn");
    },
  },
  screens: {
    time: 7800,
    async play(wait) {
      reveal = true;
      for (const place of ["medium", "phone", "tv"]) {
        choose("place", place);
        await wait(2600);
      }
    },
    place: "medium",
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
      ad.start(player, { muted: true, count: 1, skip: true, link: false });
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
  player.play().catch(() => {});
}

async function loadAd() {
  if (ad) return;
  const { createSampleAd } = await import("./sample-ad.mjs");
  ad ??= createSampleAd({ element, createPlayer: engine.createPlayer, openLink: () => {}, onEnd: () => {} });
}

function open(index) {
  const step = steps[items[index].dataset.step];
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
  if (step.place) mark("place", step.place);
  const place = step.place ?? "large";
  player.setSetting("ui.theme.options", items[index].dataset.step === "subtitles" ? [] : ["controls=always"]);
  if (stage.dataset.size !== place) places.show(place);
  if (items[index].dataset.step !== "look" && chosen("theme") !== "dawn") choose("theme", "dawn");
  window.dispatchEvent(new Event("luxchoices"));
}

function state(name) {
  show.dataset.state = name;
  label();
}

async function run(from) {
  const mine = ++turn;
  clearInterval(counting);
  const wait = ms => new Promise((resolve, reject) => setTimeout(() => mine === turn ? resolve() : reject(new Interrupted()), ms));
  let index = from;
  try {
    await ready();
    if (mine !== turn) return;
    take();
    film();
    for (;;) {
      open(index);
      state("idle");
      void show.offsetWidth;
      state("showing");
      await steps[items[index].dataset.step].play(wait);
      index = (index + 1) % items.length;
    }
  } catch (error) {
    if (!(error instanceof Interrupted)) throw error;
  }
}

function halt(name) {
  turn += 1;
  clearInterval(counting);
  if (name !== "yours" && ad?.active) ad.cancel();
  state(name);
}

function resume() {
  if (visible && !stopped) run(current).catch(() => {});
  else halt("idle");
}

function covered(on) {
  cover.classList.toggle("gone", !on);
  cover.inert = !on;
}

function film() {
  player.play().then(() => covered(false), error => {
    if (error?.name !== "NotAllowedError") return;
    halt("idle");
    covered(true);
  });
}

function held() {
  return ad?.active || menu.open && stage.matches(":hover") || document.fullscreenElement === element ||
    show.querySelector(".panel :focus-visible") !== null;
}

function yours() {
  if (!player || stopped) return;
  if (show.dataset.state !== "yours") halt("yours");
  clearInterval(counting);
  until = performance.now() + yoursMs;
  label();
  counting = setInterval(() => {
    if (held()) until = performance.now() + yoursMs;
    if (performance.now() >= until) resume();
    else label();
  }, 250);
}

function label() {
  const waiting = show.dataset.state === "yours";
  const left = Math.max(0, until - performance.now());
  show.classList.toggle("show-rest", stopped || waiting);
  const text = window.luxText(stopped ? "Play the tour" : waiting ? "Continue the tour" : "Pause the tour");
  if (words.textContent !== text) words.textContent = text;
  count.textContent = waiting ? Math.ceil(left / 1000) + " s" : "";
  pause.style.setProperty("--spent", waiting ? 100 - left / yoursMs * 100 : 100);
}

async function load() {
  [engine, { LuxUi }] = await Promise.all([engineReady(), import("lux/ui-binding")]);
  player = engine.createPlayer(element.videoElement);
  player.setSetting("ui.theme.id", "cat.lux.theme.dawn");
  player.setSetting("ui.theme.options", ["controls=always"]);
  player.setSetting("abr.cap_to_viewport", false);
  player.setSetting("abr.switch_buffer_ms", 1000);
  player.setSetting("abr.default_bandwidth_bps", 6000000);
  player.setSetting("abr.max_height", 1080);
  player.setSetting("buffer.forward_goal_ms", 5000);
  matchScreen(player, matchMedia("(dynamic-range: high)"));
  player.preload = 1;
  player.muted = true;
  player.loop = true;
  giveBack = guardFocus(element, () => places.onTv() || menu.open);
  element.uiFactory = createUi;
  element.attachPlayer(player);
  element.src = homeFilm;
  player.currentTime = startAt;
  for (const subtitle of homeSubtitles) {
    const url = new URL("../films/" + subtitle.file, import.meta.url).href;
    player.addTextTrackFromUrl(url, 0, subtitle.label, subtitle.language).dispose();
  }
  change.track(document.documentElement.lang.split("-")[0]);
  places.show("large");
  problem.hidden = true;
  covered(false);
}

function ready() {
  opening ??= load().catch(error => {
    opening = null;
    problem.textContent = window.luxText("The Lux engine could not load in this browser.");
    problem.hidden = false;
    throw error;
  });
  return opening;
}

items.forEach((item, index) => item.querySelector("button").addEventListener("click", () => {
  const begun = stopped ? ready().then(() => open(index)) : run(index);
  begun.catch(() => open(index));
}));

show.addEventListener("change", event => {
  const name = event.target.name?.replace("show-", "");
  if (!change[name]) return;
  ready().then(() => {
    change[name](event.target.value);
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

for (const panel of show.querySelectorAll(".panel")) {
  panel.addEventListener("focusin", event => {
    if (event.target.matches(":focus-visible")) yours();
  });
}

cover.querySelector("button").addEventListener("click", () => {
  const begun = stopped ? ready().then(film) : run(current);
  begun.catch(() => {});
});

pause.addEventListener("click", () => {
  if (show.dataset.state === "yours") {
    run(current).catch(() => {});
    return;
  }
  stopped = !stopped;
  if (stopped) {
    halt("idle");
    player?.pause();
  } else run(current).catch(() => {});
});
label();

function look() {
  if (show.dataset.state === "showing") {
    giveBack?.();
    if (reveal) element.showControls();
  }
  const { videoWidth, videoHeight } = element.videoElement ?? {};
  reading.textContent = videoWidth > 0 ? `${videoWidth} × ${videoHeight}` : "–";
}

function enter() {
  visible = true;
  watching = setInterval(look, 800);
}

function start() {
  if (navigator.connection?.saveData && !player || !problem.hidden) return;
  if (stopped) ready().catch(() => {});
  else run(current).catch(() => {});
}

function stop() {
  visible = false;
  clearInterval(watching);
  halt("idle");
  player?.pause();
}

const take = takeTurns({ target: stage, share: 0.45, element, enter, start, stop });

calm.addEventListener("change", () => {
  stopped = calm.matches;
  if (stopped) {
    halt("idle");
    player?.pause();
  } else if (visible && player) run(current).catch(() => {});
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
      if (tracks.some(track => track.language === language && track.mode === captionMode.showing)) mark("track", language);
    });
    places.show(stage.dataset.size);
  } else mark("track", language);
});
