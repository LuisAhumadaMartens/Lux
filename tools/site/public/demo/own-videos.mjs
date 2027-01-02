import { WEBSITE_ICONS } from "../generated/icons/icons.mjs";
import { sourceKind } from "./state.mjs";

const key = "lux.videos";
const most = 12;
const plain = /^(?:master|index|main|manifest|playlist|stream|video)\.\w+$/i;

export function titleOf(address) {
  const url = new URL(address);
  const parts = url.pathname.split("/").filter(Boolean).map(part => {
    try { return decodeURIComponent(part); } catch { return part; }
  });
  const last = parts.at(-1);
  return (last && plain.test(last) ? parts.at(-2) : last) || url.hostname;
}

export function readVideos(storage) {
  try {
    const saved = JSON.parse(storage.getItem(key));
    return saved.filter(({ url }) => /^https?:/.test(url) && URL.canParse(url)).slice(0, most);
  } catch {
    return [];
  }
}

export function addVideo(videos, video) {
  const before = videos.find(({ url }) => url === video.url);
  return [{ picture: before?.picture, ...video }, ...videos.filter(({ url }) => url !== video.url)].slice(0, most);
}

export function ownVideos({ list, section, player, storage, text, open }) {
  let videos = readVideos(storage);

  function save() {
    try { storage.setItem(key, JSON.stringify(videos)); } catch {}
  }

  function mark() {
    for (const button of list.querySelectorAll(".film-play")) button.setAttribute("aria-pressed", String(button.dataset.url === player.getAttribute("src")));
  }

  function showPicture(button, source) {
    if (typeof source !== "string" || !source.startsWith("data:image/")) return;
    const picture = new Image();
    picture.src = source;
    picture.alt = "";
    button.prepend(picture);
  }

  function tile(video) {
    const item = document.createElement("li");
    const button = document.createElement("button");
    const line = document.createElement("div");
    const name = document.createElement("div");
    const title = document.createElement("strong");
    const remove = document.createElement("button");
    const kind = sourceKind(video.url);
    item.className = "film";
    button.type = remove.type = "button";
    button.className = "film-play";
    button.dataset.url = video.url;
    button.setAttribute("aria-label", text("Play")+" "+titleOf(video.url));
    button.innerHTML = WEBSITE_ICONS.film;
    showPicture(button, video.picture);
    line.className = "film-line";
    name.className = "film-name";
    title.textContent = titleOf(video.url);
    title.title = video.url;
    name.append(title);
    if (kind === "hls" || kind === "dash") {
      const badge = document.createElement("span");
      badge.className = "badge";
      badge.textContent = kind.toUpperCase();
      name.append(badge);
    }
    remove.className = "bin";
    remove.innerHTML = WEBSITE_ICONS.remove;
    remove.title = text("Remove")+" "+titleOf(video.url);
    remove.setAttribute("aria-label", remove.title);
    button.addEventListener("click", () => open(video));
    remove.addEventListener("click", () => {
      const next = item.nextElementSibling ?? item.previousElementSibling;
      videos = videos.filter(({ url }) => url !== video.url);
      save();
      item.remove();
      section.hidden = videos.length === 0;
      (next?.querySelector(".film-play") ?? document.getElementById("own-open")).focus({ preventScroll: true });
    });
    line.append(name, remove);
    item.append(button, line);
    return item;
  }

  function show() {
    list.replaceChildren(...videos.map(tile));
    section.hidden = videos.length === 0;
    mark();
  }

  function keepPicture(url) {
    const video = player.videoElement;
    if (player.getAttribute("src") !== url || video.readyState < 2 || video.videoWidth === 0) return;
    const button = [...list.querySelectorAll(".film-play")].find(item => item.dataset.url === url);
    if (!button || button.querySelector("img")) return;
    const frame = document.createElement("canvas");
    frame.width = 480;
    frame.height = 270;
    const scale = Math.max(480 / video.videoWidth, 270 / video.videoHeight);
    const [width, height] = [video.videoWidth * scale, video.videoHeight * scale];
    try {
      frame.getContext("2d").drawImage(video, (480 - width) / 2, (270 - height) / 2, width, height);
      const picture = frame.toDataURL("image/jpeg", 0.72);
      videos = videos.map(item => item.url === url ? { ...item, picture } : item);
      showPicture(button, picture);
    } catch {
      return;
    }
    save();
  }

  new MutationObserver(mark).observe(player, { attributeFilter: ["src"] });
  player.videoElement.addEventListener("loadeddata", () => {
    const url = player.getAttribute("src");
    if (videos.some(item => item.url === url && !item.picture)) setTimeout(() => keepPicture(url), 1500);
  });
  show();
  return {
    show,
    has: url => videos.some(item => item.url === url),
    add(video) {
      videos = addVideo(videos, video);
      save();
      show();
      return list.querySelector(".film-play");
    }
  };
}
