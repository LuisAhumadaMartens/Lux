import { dressFields } from "./fields.mjs";
import { bringIntoList, fadeEdges } from "./list.mjs";
import { ownVideos } from "./own-videos.mjs";
import { groupSettings } from "./setting-groups.mjs";
import { addFilmSubtitles, speak } from "./subtitles.mjs";
import { addMenus, drawThemes } from "./theme-drawings.mjs";

const get = id => document.getElementById(id);
const main = get("main");
const defaultTheme = main.dataset.defaultTheme;
const text = window.luxText;
const optionLabels = { theme: "Theme’s own", always: "Always visible", ambient: "Light from the film", Fill: "Around the film" };
const choices = [
  { key: "video.preferred_range", text: "Picture", labels: { auto: "Automatic", hdr: "HDR", sdr: "SDR" } },
  { key: "ui.video.fit", text: "Film size", labels: { contain: "Whole film", cover: "Fill the player", stretch: "Stretch" } },
  { key: "ui.keyboard_shortcuts.enabled", text: "Keyboard shortcuts" },
  { key: "ui.pip.enabled", text: "Picture in picture" }
];

function storage() {
  try { return localStorage; } catch { return null; }
}

function filmPresets(films) {
  return films.flatMap(film => ["hls", "dash"].map(kind => ({
    id: film.id+"-"+kind, title: film.title+", "+kind.toUpperCase(), kind, url: film[kind], source: film.source, terms: film.credit
  })));
}

function arrangeFilms(films) {
  const list = get("preset-list");
  for (const film of films) {
    let format = "hls";
    const card = list.querySelector(`[data-film="${film.id}"]`);
    const buttons = ["hls", "dash"].map(kind => list.querySelector(`button[data-preset="${film.id}-${kind}"]`));
    for (const button of buttons) {
      button.title = film.title+", "+button.dataset.kind.toUpperCase();
      button.textContent = button.dataset.kind.toUpperCase();
      button.addEventListener("click", () => format = button.dataset.kind);
    }
    card.querySelector(".formats").append(...buttons);
    card.querySelector(".film-play").addEventListener("click", () => buttons.find(button => button.dataset.kind === format).click());
  }
  for (const item of list.querySelectorAll("li[data-kind]")) item.remove();
}

function softenChanges(player) {
  const poster = get("poster");
  const [picture, frame] = poster.children;
  let limit;
  const uncover = () => {
    clearTimeout(limit);
    poster.classList.add("gone");
  };
  const cover = () => {
    const video = player.videoElement;
    if (!(video.readyState >= 2 && video.videoWidth > 0)) return;
    frame.width = Math.min(1280, video.videoWidth);
    frame.height = frame.width*video.videoHeight/video.videoWidth;
    frame.getContext("2d").drawImage(video, 0, 0, frame.width, frame.height);
    picture.hidden = true;
    frame.hidden = false;
    poster.hidden = false;
    poster.classList.remove("gone");
    clearTimeout(limit);
    limit = setTimeout(uncover, 3000);
  };
  poster.addEventListener("transitionend", () => poster.hidden = poster.classList.contains("gone"));
  player.videoElement.addEventListener("loadeddata", uncover);
  player.addEventListener("error", uncover);
  get("preset-list").addEventListener("click", event => {
    const button = event.target.closest("button[data-preset]");
    if (button && button.getAttribute("aria-pressed") !== "true") cover();
  }, true);
  get("source-form").addEventListener("submit", cover, true);
  return uncover;
}

function openOwn(open) {
  get("source-form").hidden = !open;
  get("own-open").setAttribute("aria-expanded", String(open));
}

function closeOwn() {
  openOwn(false);
  get("own-open").focus({ preventScroll: true });
}

function markOwn(player, own) {
  const films = get("preset-list");
  const mark = () => {
    const src = player.getAttribute("src");
    get("own-open").toggleAttribute("data-chosen", src !== null && !films.querySelector("[data-preset][aria-pressed=true]") && !own.has(src));
  };
  new MutationObserver(mark).observe(films, { subtree: true, attributeFilter: ["aria-pressed"] });
  new MutationObserver(mark).observe(player, { attributeFilter: ["src"] });
  mark();
  return mark;
}

function showThemes() {
  const shelf = document.querySelectorAll("#theme-list .preview");
  return Promise.all([drawThemes(shelf, "controls"), addMenus(shelf)]).catch(() => {});
}

function describeTheme(model, themes) {
  const id = model.get("ui.theme.id") || defaultTheme;
  get("theme-name").textContent = themes.find(theme => theme.id === id)?.name ?? "";
  for (const facts of document.querySelectorAll(".facts")) facts.hidden = facts.dataset.theme !== id;
}

async function boot() {
  const json = name => fetch(new URL(name, import.meta.url)).then(response => response.json());
  const [{ loadEngine }, { startDemo }, films, samples, catalogue] = await Promise.all([
    import("./engine.mjs"),
    import("./demo.mjs"),
    json("./films.json"),
    json("./presets.json"),
    json("./themes.json"),
  ]);
  const offered = new Set([...document.querySelectorAll("#theme-list button")].map(button => button.dataset.theme));
  const themes = catalogue.filter(({ id }) => offered.has(id));
  const ownTests = "https://lux.cat/demo/";
  const tests = samples.filter(({ url }) => url.startsWith("./") || url.startsWith(ownTests))
    .map(sample => ({ ...sample, url: new URL(sample.url.replace(ownTests, "./"), import.meta.url).href }));
  const presets = [...filmPresets(films), ...tests];
  const player = get("player");
  const poster = get("poster");
  const asked = new URLSearchParams(location.search);
  if (asked.has("preset") || asked.has("src")) poster.hidden = true;
  const { engine, model, relabel, updatePermalink } = await startDemo({
    document, location, history, storage: storage(), presets, themes, translate: text,
    onSource: (player, preset) => addFilmSubtitles(player, preset?.replace(/-(?:hls|dash)$/, ""), document.documentElement.lang),
    defaultTheme, defaultPreset: films[0].id+"-hls", choices,
    optionText: value => text(optionLabels[value] ?? value),
    loadEngine: async options => {
      const loaded = await loadEngine(options);
      loaded.player.setAppSetting("ui.theme.id", defaultTheme);
      if (!matchMedia("(dynamic-range: high)").matches) loaded.player.setAppSetting("video.preferred_range", "sdr");
      loaded.player.preload = 1;
      return loaded;
    }
  });
  arrangeFilms(films);
  const nameFields = dressFields({ root: get("settings"), model, text });
  const nameGroups = groupSettings({ root: get("settings"), filter: get("filter"), model, text });
  const own = ownVideos({
    list: get("own-list"), section: get("own-videos"), player, storage: storage(), text,
    open({ url, sub }) {
      get("source-input").value = url;
      get("subtitle-input").value = sub ?? "";
      get("source-form").requestSubmit();
    }
  });
  const mark = markOwn(player, own);
  openOwn(asked.has("src") && !own.has(asked.get("src")));
  get("own-close").addEventListener("click", closeOwn);
  get("source-form").addEventListener("keydown", event => {
    if (event.key === "Escape") closeOwn();
  });
  get("own-open").addEventListener("click", () => {
    openOwn(get("source-form").hidden);
    if (!get("source-form").hidden) get("source-input").select();
  });
  describeTheme(model, themes);
  model.subscribe(() => {
    describeTheme(model, themes);
    if (engine && model.get("ui.theme.id") === "") engine.player.resetUserSetting("ui.theme.id");
  });
  const uncover = softenChanges(player);
  if (player.videoElement.readyState >= 2 || !engine) uncover();
  setTimeout(uncover, 3000);
  const ready = get("engine-status").textContent;
  const describeEngine = () => {
    const translated = document.documentElement.lang !== "en-GB";
    get("engine-status").textContent = !engine ? text("The Lux engine could not load in this browser.")
      : translated ? text("Ready")+" · WebAssembly" : ready;
  };
  describeEngine();
  window.addEventListener("luxlanguage", () => {
    speak(player, document.documentElement.lang);
    relabel();
    describeTheme(model, themes);
    describeEngine();
    own.show();
    nameGroups();
    nameFields();
    updatePermalink();
  });
  if (!engine) return;
  function revealPlayer() {
    if (player.hasAttribute("src") && player.getBoundingClientRect().top < 0) player.scrollIntoView({ block: "center" });
  }
  get("preset-list").addEventListener("click", event => {
    if (event.target.closest("button[data-preset]")) revealPlayer();
  });
  get("theme-list").addEventListener("click", event => {
    const tile = event.target.closest(".look");
    if (tile) bringIntoList(get("theme-list"), tile);
  });
  get("source-form").addEventListener("submit", () => {
    const wrong = get("source-form").querySelector("[aria-invalid=true]");
    if (wrong) {
      uncover();
      wrong.focus();
      return;
    }
    const saved = own.add({ url: player.getAttribute("src"), sub: get("subtitle-input").value.trim() || undefined });
    mark();
    openOwn(false);
    saved.focus({ preventScroll: true });
    revealPlayer();
  });
}

for (const list of [get("theme-list"), get("preset-list"), get("own-list")]) fadeEdges(list);
showThemes();
window.addEventListener("luxlanguage", showThemes);
boot().catch(error => {
  get("engine-status").dataset.state = "unavailable";
  get("engine-status").textContent = text("Could not open the demo.")+" "+error.message;
});
