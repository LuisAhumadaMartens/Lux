import { engineReady } from "./home.mjs";
import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "./home-source.mjs";
import { guardFocus, televisionUi } from "./places.mjs";

const journey = document.getElementById("themes");
const pin = journey.querySelector(".pin");
const space = journey.querySelector(".space");
const device = journey.querySelector(".device");
const body = journey.querySelector(".body");
const film = journey.querySelector(".film");
const page = journey.querySelector(".page");
const deck = journey.querySelector(".deck");
const stand = journey.querySelector(".stand");
const island = journey.querySelector(".island");
const element = document.getElementById("journey-player");
const cover = journey.querySelector(".cover");
const problem = journey.querySelector(".problem");
const titles = [...journey.querySelectorAll(".titles p")];
const rail = journey.querySelector(".rail>div");
const names = [...rail.children];
const stops = [...journey.querySelectorAll(".road i")];
const calm = matchMedia("(prefers-reduced-motion: reduce)");

const startAt = 14;
const scrubFrom = 30;
const scrubSeconds = 9;
const themeEveryMs = 110;
const up = 0;
const down = 1;
const densities = { laptop: "desktop", tv: "tv", tablet: "tablet", phone: "phone", wide: "desktop" };

let engine;
let LuxUi;
let player;
let ui;
let opening = null;
let visible = false;
let frame = 0;
let seen = null;
let road = [];
let room = { width: 0, height: 0 };
let centres = [];
let index = 0;
let shownDevice = "laptop";
let shownTheme = stops[0].dataset.theme;
let changedAt = 0;
let row = 0;
let scrubbing = false;
let taken = false;
let giveBack;

const mix = (from, to, part) => from + (to - from) * part;
const within = (value, low, high) => Math.min(Math.max(value, low), high);
const ease = part => part * part * (3 - 2 * part);

function shape(name, grown) {
  const { width, height } = room;
  const narrow = width < 620;
  const fit = (ratio, wide, tall) => {
    const w = Math.min(width * wide, height * tall * ratio) * mix(0.86, 1, grown);
    return { width: w, height: w / ratio };
  };
  const whole = (box, real, rest) => ({ ...box, film: [0, 0, box.width, box.height], real, deck: 0, stand: 0, page: 0, ...rest });
  switch (name) {
    case "laptop": return whole(fit(1.6, 0.8, 0.94), narrow ? 560 : 1024, { bezel: 9, round: 7, deck: 1 });
    case "tv": return whole(fit(16 / 9, 0.94, 0.95), narrow ? 960 : 1280, { bezel: 5, round: 3, stand: 1 });
    case "tablet": return whole(fit(1.43, 0.84, 0.97), narrow ? 620 : 1024, { bezel: 13, round: 14 });
    case "phone": {
      const box = fit(390 / 800, 0.8, 0.99);
      const scale = box.width / 390;
      return { ...box, film: [0, 54 * scale, box.width, 219.375 * scale], real: 390, bezel: 7, round: 44 * scale, deck: 0, stand: 0, page: 1 };
    }
    default: {
      const small = Math.min(width * 0.8, height * 0.8 * 16 / 9);
      const w = mix(small, Math.min(width, height * 1.04 * 16 / 9), grown);
      return whole({ width: w, height: w * 9 / 16 }, Math.max(narrow ? 560 : 854, w), { bezel: 0, round: narrow ? 4 : 12 });
    }
  }
}

function blend(a, b, part) {
  const made = { real: part < 0.5 ? a.real : b.real, film: a.film.map((value, i) => mix(value, b.film[i], part)) };
  for (const key of ["width", "height", "bezel", "round", "deck", "stand", "page"]) made[key] = mix(a[key], b[key], part);
  return made;
}

function draw(now, turn) {
  device.style.width = now.width + now.bezel * 2 + "px";
  device.style.height = now.height + now.bezel * 2 + "px";
  body.style.setProperty("--bezel", now.bezel + "px");
  body.style.setProperty("--round", now.round + "px");
  body.style.setProperty("--turn", turn * 16 + "deg");
  body.style.setProperty("--lean", Math.abs(turn) * 5 + "deg");
  pin.style.setProperty("--rise", -Math.max(0, (room.height - now.height) / 2 - 34) * 0.8 + "px");
  const [x, y, width, height] = now.film;
  const scale = width / now.real;
  film.style.width = now.real + "px";
  film.style.height = height / scale + "px";
  film.style.transform = `translate(${x}px,${y}px) scale(${scale})`;
  page.style.opacity = within(now.page * 2 - 1, 0, 1);
  page.style.transform = `scale(${now.width / 390},${now.height / 800})`;
  island.style.opacity = page.style.opacity;
  deck.style.opacity = within(now.deck * 2 - 1, 0, 1);
  stand.style.opacity = within(now.stand * 2 - 1, 0, 1);
}

function measure() {
  room = { width: space.clientWidth, height: space.clientHeight };
  const first = stops[0].offsetTop;
  road = stops.map(stop => ({ top: stop.offsetTop - first, height: stop.offsetHeight }));
  centres = names.map(name => name.offsetLeft + name.offsetWidth / 2);
}

function spans() {
  const found = [];
  stops.forEach((stop, i) => {
    const last = found.at(-1);
    const end = road[i].top + road[i].height;
    if (last?.name === stop.dataset.device) last.end = end;
    else found.push({ name: stop.dataset.device, start: road[i].top, end });
  });
  return found;
}

function createUi(owner, options) {
  ui = LuxUi.create(owner, options);
  return shownDevice === "tv" ? televisionUi(ui) : ui;
}

function setDevice(name) {
  if (name === shownDevice) return;
  shownDevice = name;
  row = 0;
  element.setAttribute("data-lux-density", densities[name]);
  if (!player) return;
  const navigation = name === "tv" ? "on" : "auto";
  if (player.getSetting("ui.spatial_navigation") === navigation) return;
  player.setSetting("ui.spatial_navigation", navigation);
  element.uiFactory = createUi;
}

function setTheme(now) {
  const wanted = stops[index].dataset.theme;
  if (!player || wanted === shownTheme || now - changedAt < themeEveryMs) return;
  changedAt = now;
  shownTheme = wanted;
  player.setSetting("ui.theme.id", wanted);
}

function act(part) {
  if (!player || taken || shownTheme !== stops[index].dataset.theme) return;
  const name = stops[index].dataset.act;
  const inside = part > 0.24 && part < 0.84;
  const menu = name === "settings" && inside;
  if (ui.section("menu").open !== menu) {
    ui.dispatch("OPEN_MENU");
    row = 0;
  } else if (menu) {
    const wanted = Math.round(within((part - 0.38) / 0.1, 0, 4));
    if (row !== wanted) {
      ui.dispatch("MENU_NAVIGATE", { argument: wanted > row ? down : up });
      row += Math.sign(wanted - row);
    }
  }
  if (!menu) giveBack();
  const statistics = name === "statistics" && inside;
  if (element.statsVisible !== statistics) element.statsVisible = statistics;
  const scrub = name === "scrub" && part > 0.16 && part < 0.9;
  if (scrub) {
    if (!scrubbing) player.pause();
    const time = scrubFrom + (part - 0.16) / 0.74 * scrubSeconds;
    if (!player.seeking && Math.abs(player.currentTime - time) > 1 / 60) player.currentTime = time;
  } else if (scrubbing) player.play().catch(() => {});
  scrubbing = scrub;
}

function arrive(next) {
  if (next === index) return;
  index = next;
  taken = false;
  titles.forEach((title, i) => {
    title.classList.toggle("now", i === index);
    title.classList.toggle("gone", i < index);
  });
  names.forEach((name, i) => name.setAttribute("aria-pressed", String(i === index)));
}

function place(at, now) {
  if (calm.matches) {
    draw(shape("laptop", 1), 0);
    return;
  }
  const end = road.at(-1).top + road.at(-1).height;
  const y = within(at, 0, end - 1);
  const next = road.findLastIndex(({ top }) => top <= y);
  const part = (y - road[next].top) / road[next].height;
  arrive(next);
  const all = spans();
  const here = all.findIndex(span => y < span.end);
  const reach = innerHeight * 0.2;
  const grown = (span, where) => ease(within((where - span.start) / (span.end - span.start), 0, 1));
  const span = all[here];
  let other = null;
  let blended = 0;
  if (span.end - y < reach && all[here + 1]) {
    other = all[here + 1];
    blended = ease((reach - (span.end - y)) / (2 * reach));
  } else if (y - span.start < reach && all[here - 1]) {
    other = all[here - 1];
    blended = ease((reach - (y - span.start)) / (2 * reach));
  }
  const mine = shape(span.name, grown(span, y));
  const forward = other && all.indexOf(other) > here;
  draw(other ? blend(mine, shape(other.name, forward ? 0 : 1), blended) : mine, other ? (forward ? -1 : 1) * Math.sin(blended * Math.PI) : 0);
  setDevice(span.name);
  setTheme(now);
  act(part);
  const last = Math.min(next + 1, centres.length - 1);
  rail.style.transform = `translateX(${pin.clientWidth / 2 - mix(centres[next], centres[last], ease(within((part - 0.6) / 0.8, 0, 0.5)))}px)`;
  pin.style.setProperty("--drift", -y / end * 90 + "px");
}

function target() {
  return -journey.querySelector(".track").getBoundingClientRect().top;
}

function step(now) {
  frame = 0;
  if (!visible || calm.matches) return;
  const at = target();
  seen = seen === null ? at : mix(seen, at, 0.16);
  if (Math.abs(at - seen) < 0.4) seen = at;
  place(seen, now);
  if (seen !== at || player && shownTheme !== stops[index].dataset.theme || pending()) follow();
}

function pending() {
  const part = (seen - road[index].top) / road[index].height;
  return !taken && player && stops[index].dataset.act && part > 0 && part < 1;
}

function follow() {
  if (!frame) frame = requestAnimationFrame(step);
}

async function load() {
  [engine, { LuxUi }] = await Promise.all([engineReady(), import("lux/ui-binding")]);
  const made = engine.createPlayer(element.videoElement);
  made.setSetting("ui.theme.id", stops[index].dataset.theme);
  made.setSetting("ui.spatial_navigation", shownDevice === "tv" ? "on" : "auto");
  made.setSetting("abr.max_height", 1080);
  made.setSetting("buffer.forward_goal_ms", 12000);
  matchScreen(made, matchMedia("(dynamic-range: high)"));
  made.preload = 1;
  made.muted = true;
  made.loop = true;
  shownTheme = stops[index].dataset.theme;
  player = made;
  giveBack = guardFocus(element, () => ui?.section("menu").open);
  element.uiFactory = createUi;
  element.attachPlayer(made);
  element.src = homeFilm;
  made.currentTime = startAt;
  const language = document.documentElement.lang.split("-")[0];
  for (const subtitle of homeSubtitles) {
    const url = new URL("../films/" + subtitle.file, import.meta.url).href;
    const track = made.addTextTrackFromUrl(url, 0, subtitle.label, subtitle.language);
    track.mode = subtitle.language === language ? captionMode.showing : captionMode.disabled;
    track.dispose();
  }
  cover.classList.add("gone");
  cover.inert = true;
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

function play() {
  return ready().then(() => {
    if (visible && !calm.matches && !scrubbing && !taken) player.play().catch(() => {});
    follow();
  }, () => {});
}

names.forEach((name, i) => name.addEventListener("click", () => {
  if (calm.matches) {
    arrive(i);
    ready().then(() => setTheme(Infinity), () => {});
    return;
  }
  const { top, height } = road[i];
  scrollTo({ top: scrollY - target() + top + Math.min(height * 0.5, innerHeight * 0.16), behavior: "smooth" });
}));
cover.querySelector("button").addEventListener("click", () => ready().then(() => player.play().catch(() => {}), () => {}));
for (const type of ["pointerdown", "keydown"]) {
  element.addEventListener(type, event => {
    if (event.isTrusted) taken = true;
  }, { capture: true, passive: true });
}


new ResizeObserver(() => {
  measure();
  seen = null;
  place(calm.matches ? 0 : target(), performance.now());
}).observe(space);
window.addEventListener("scroll", () => {
  if (visible && !calm.matches) follow();
}, { passive: true });
new IntersectionObserver(([entry]) => {
  visible = entry.isIntersecting;
  if (!visible) {
    player?.pause();
    return;
  }
  seen = null;
  if (!calm.matches) follow();
  if (navigator.connection?.saveData && !player) return;
  play();
}, { threshold: 0.35 }).observe(pin);
setInterval(() => {
  if (visible && player && !player.paused && !taken) element.showControls();
}, 800);
window.addEventListener("luxlanguage", () => {
  measure();
  if (!player) return;
  element.labels = {};
  const tracks = [...player.getTextTracks()];
  followLanguage(tracks, document.documentElement.lang);
  for (const track of tracks) track.dispose();
});
