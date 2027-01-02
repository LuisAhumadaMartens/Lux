import { engineReady } from "./home.mjs";
import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "./home-source.mjs";
import { createMenu, guardFocus, televisionUi, unitOf } from "./places.mjs";
import { takeTurns } from "./turns.mjs";

const journey = document.getElementById("themes");
const pin = journey.querySelector(".pin");
const space = journey.querySelector(".space");
const device = journey.querySelector(".device");
const body = journey.querySelector(".body");
const film = journey.querySelector(".film");
const page = journey.querySelector(".page");
const neck = journey.querySelector(".neck");
const foot = journey.querySelector(".foot");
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
const settleMs = 600;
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
let room = { width: 0, height: 0, pin: 0 };
let parts = [];
let centres = [];
let index = 0;
let shownDevice = "laptop";
let shownTheme = stops[0].dataset.theme;
let changedAt = 0;
let row = 0;
let scrubbing = false;
let taken = false;
let asked = -1;
let settled = 0;
let looked = -1;
let giveBack;

const menu = createMenu(() => ui);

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
  const whole = (box, real, rest) => ({ ...box, film: [0, 0, box.width, box.height], real, neck: 0, foot: [20, 0], page: 0, ...rest });
  switch (name) {
    case "laptop": return whole(fit(1.6, 0.8, 0.94), narrow ? 560 : 1024, { bezel: 9, round: 7, foot: [114, 13] });
    case "tv": return whole(fit(16 / 9, 0.94, 0.95), (narrow ? 960 : 1280) / unitOf("tv"), { bezel: 5, round: 3, neck: 15, foot: [34, 5] });
    case "tablet": return whole(fit(1.43, 0.84, 0.97), narrow ? 620 : 1024, { bezel: 13, round: 14 });
    case "phone": {
      const box = fit(390 / 800, 0.8, 0.99);
      const scale = box.width / 390;
      return { ...box, film: [0, 54 * scale, box.width, 219.375 * scale], real: 390, bezel: 7, round: 44 * scale, neck: 0, foot: [20, 0], page: 1 };
    }
    default: {
      const small = Math.min(width * 0.8, height * 0.8 * 16 / 9);
      const w = mix(small, Math.min(width, height * 1.04 * 16 / 9), grown);
      return whole({ width: w, height: w * 9 / 16 }, Math.max(narrow ? 560 : 854, w), { bezel: 0, round: narrow ? 4 : 12 });
    }
  }
}

function blend(a, b, part) {
  const each = key => a[key].map((value, i) => mix(value, b[key][i], part));
  const made = { film: each("film"), foot: each("foot") };
  for (const key of ["width", "height", "real", "bezel", "round", "neck", "page"]) made[key] = mix(a[key], b[key], part);
  return made;
}

const pixel = value => Math.round(value * devicePixelRatio) / devicePixelRatio;

function draw(now, unit) {
  const bezel = pixel(now.bezel);
  const width = pixel(now.width);
  const height = pixel(now.height);
  const corner = space.getBoundingClientRect();
  const left = pixel(corner.left + (room.width - width) / 2 - bezel) - corner.left;
  const top = pixel(corner.top + (room.height - height) / 2 - bezel) - corner.top;
  device.style.width = width + bezel * 2 + "px";
  device.style.height = height + bezel * 2 + "px";
  device.style.transform = `translate(${left}px,${top}px)`;
  body.style.setProperty("--bezel", bezel + "px");
  body.style.setProperty("--round", now.round + "px");
  pin.style.setProperty("--rise", -Math.max(0, (room.height - height) / 2 - 34) * 0.8 + "px");
  const real = now.real * unit;
  const scale = width / real;
  const tall = pixel(now.film[3]);
  film.style.width = real + "px";
  film.style.height = tall / scale + "px";
  film.style.transform = `translate(0,${pixel(now.film[1])}px) scale(${scale})`;
  page.style.opacity = now.page;
  page.style.transform = `scale(${width / 390},${height / 800})`;
  island.style.opacity = now.page;
  neck.style.height = now.neck + "px";
  foot.style.width = now.foot[0] + "%";
  foot.style.height = now.foot[1] + "px";
  foot.style.transform = `translateY(${now.neck}px)`;
}

function measure() {
  room = { width: space.clientWidth, height: space.clientHeight, pin: pin.clientWidth };
  const first = stops[0].offsetTop;
  road = stops.map(stop => ({ top: stop.offsetTop - first, height: stop.offsetHeight }));
  centres = names.map(name => name.offsetLeft + name.offsetWidth / 2);
  parts = spans();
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
  settled = performance.now() + settleMs;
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
  settled = now + settleMs;
  shownTheme = wanted;
  player.setSetting("ui.theme.id", wanted);
}

function act(part) {
  if (!player || taken || shownTheme !== stops[index].dataset.theme) return false;
  const name = stops[index].dataset.act;
  const inside = part > 0.24 && part < 0.84;
  const settings = name === "settings" && inside;
  let more = false;
  if (menu.set(settings)) {
    row = 0;
    more = true;
  } else if (settings) {
    const wanted = Math.round(within((part - 0.38) / 0.1, 0, 4));
    if (row !== wanted) {
      ui.dispatch("MENU_NAVIGATE", { argument: wanted > row ? down : up });
      row += Math.sign(wanted - row);
      more = true;
    }
  }
  if (!settings) giveBack();
  const statistics = name === "statistics" && inside;
  if (element.statsVisible !== statistics) element.statsVisible = statistics;
  const scrub = name === "scrub" && part > 0.16 && part < 0.9;
  if (scrub) {
    if (!scrubbing) {
      player.pause();
      asked = -1;
    }
    const time = scrubFrom + (part - 0.16) / 0.74 * scrubSeconds;
    if (!player.seeking && Math.abs(asked - time) > 1 / 60) {
      asked = time;
      player.currentTime = time;
    }
  } else if (scrubbing) play();
  scrubbing = scrub;
  return more;
}

function tidy() {
  if (!player) return;
  menu.set(false);
  element.statsVisible = false;
  scrubbing = false;
  row = 0;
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
  if (!(room.width > 0 && room.height > 0)) return false;
  if (calm.matches) {
    draw(shape("laptop", 1), unitOf("laptop"));
    return false;
  }
  const end = road.at(-1).top + road.at(-1).height;
  const y = within(at, 0, end - 1);
  const next = road.findLastIndex(({ top }) => top <= y);
  const part = (y - road[next].top) / road[next].height;
  arrive(next);
  const all = parts;
  const here = all.findIndex(span => y < span.end);
  const reach = innerHeight * 0.28;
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
  draw(other ? blend(mine, shape(other.name, forward ? 0 : 1), blended) : mine, unitOf(span.name));
  setDevice(span.name);
  setTheme(now);
  const more = act(part);
  const last = Math.min(next + 1, centres.length - 1);
  const centre = centres[looked] ?? mix(centres[next], centres[last], ease(within((part - 0.6) / 0.8, 0, 0.5)));
  rail.style.transform = `translateX(${room.pin / 2 - centre}px)`;
  pin.style.setProperty("--drift", -y / end * 90 + "px");
  return more;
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
  const more = place(seen, now);
  if (more || seen !== at || player && (shownTheme !== stops[index].dataset.theme || now < settled)) follow();
}

function follow() {
  if (!frame) frame = requestAnimationFrame(step);
}

async function load() {
  [engine, { LuxUi }] = await Promise.all([engineReady(), import("lux/ui-binding")]);
  const made = engine.createPlayer(element.videoElement);
  made.setSetting("ui.theme.id", stops[index].dataset.theme);
  made.setSetting("ui.theme.options", ["controls=always"]);
  made.setSetting("ui.spatial_navigation", shownDevice === "tv" ? "on" : "auto");
  made.setSetting("abr.max_height", 1080);
  made.setSetting("buffer.forward_goal_ms", 12000);
  matchScreen(made, matchMedia("(dynamic-range: high)"));
  made.preload = 1;
  made.muted = true;
  made.loop = true;
  shownTheme = stops[index].dataset.theme;
  player = made;
  giveBack = guardFocus(element, () => menu.open);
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
  settled = performance.now() + settleMs;
  problem.hidden = true;
  covered(false);
}

function covered(on) {
  cover.classList.toggle("gone", !on);
  cover.inert = !on;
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
  player.play().then(() => covered(false), error => {
    if (error?.name === "NotAllowedError") covered(true);
  });
}

function begin() {
  ready().then(() => {
    if (visible && !calm.matches && !scrubbing && !taken) play();
    follow();
  }, () => {});
}

names.forEach((name, i) => name.addEventListener("click", () => {
  if (calm.matches) {
    arrive(i);
    ready().then(() => {
      changedAt = -Infinity;
      setTheme(performance.now());
    }, () => {});
    return;
  }
  if (!road[i]) return;
  const { top, height } = road[i];
  scrollTo({ top: scrollY - target() + top + Math.min(height * 0.5, innerHeight * 0.16), behavior: "smooth" });
}));
cover.querySelector("button").addEventListener("click", () => ready().then(play, () => {}));
for (const type of ["pointerdown", "keydown"]) {
  element.addEventListener(type, event => {
    if (event.isTrusted) taken = true;
  }, { capture: true, passive: true });
}

element.addEventListener("seeked", () => {
  if (scrubbing) follow();
});

rail.addEventListener("focusin", event => {
  if (calm.matches || !event.target.matches(":focus-visible")) return;
  looked = names.indexOf(event.target);
  rail.parentElement.scrollLeft = 0;
  rail.style.transform = `translateX(${room.pin / 2 - centres[looked]}px)`;
});
rail.addEventListener("focusout", () => {
  looked = -1;
  follow();
});
rail.parentElement.addEventListener("scroll", () => rail.parentElement.scrollLeft = 0);

function renew(now) {
  measure();
  seen = null;
  place(calm.matches ? 0 : target(), now);
  follow();
}

new ResizeObserver(() => requestAnimationFrame(renew)).observe(space);
window.addEventListener("scroll", () => {
  if (visible && !calm.matches) follow();
}, { passive: true });
takeTurns({
  target: pin,
  share: 0.35,
  element,
  enter() {
    visible = true;
    seen = null;
    follow();
  },
  start() {
    if (navigator.connection?.saveData && !player || !problem.hidden) return;
    begin();
  },
  stop() {
    visible = false;
    tidy();
    player?.pause();
  },
});
calm.addEventListener("change", () => requestAnimationFrame(now => {
  if (calm.matches) {
    tidy();
    player?.pause();
  } else rail.style.transform = "";
  renew(now);
  if (visible && player) begin();
}));
window.addEventListener("luxlanguage", () => {
  renew(performance.now());
  if (!player) return;
  element.labels = {};
  const tracks = [...player.getTextTracks()];
  followLanguage(tracks, document.documentElement.lang);
  for (const track of tracks) track.dispose();
});
