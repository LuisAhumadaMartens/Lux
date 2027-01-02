import { engineReady } from "./home.mjs";
import { captionMode, followLanguage, homeFilm, homeSubtitles, matchScreen } from "./home-source.mjs";

const get = id => document.getElementById(id);
const labs = new Map();
const calm = matchMedia("(prefers-reduced-motion: reduce)");
const metadata = 1;
const pageLanguage = () => document.documentElement.lang.split("-")[0];

function chosen(name) {
  return document.querySelector(`input[name="${name}"]:checked`).value;
}

function withTracks(lab, use) {
  if (!lab.player) return;
  const tracks = [...lab.player.getTextTracks()];
  try {
    use(tracks);
  } finally {
    for (const track of tracks) track.dispose();
  }
}

function chooseTrack(lab, language) {
  withTracks(lab, tracks => {
    for (const track of tracks) {
      const mode = track.language === language ? captionMode.showing : captionMode.disabled;
      if (track.mode !== mode) track.mode = mode;
    }
  });
}

function addSubtitles(player, language) {
  for (const subtitle of homeSubtitles) {
    const url = new URL("../films/" + subtitle.file, import.meta.url).href;
    const track = player.addTextTrackFromUrl(url, 0, subtitle.label, subtitle.language);
    track.mode = subtitle.language === language ? captionMode.showing : captionMode.disabled;
    track.dispose();
  }
}

function chooseQuality(lab, height) {
  if (!lab.player) return;
  if (height === "auto") {
    lab.player.clearVideoTrackSelection();
    return;
  }
  const tracks = lab.player.getVideoTracks();
  const current = tracks.find(track => track.selected);
  const wanted = tracks.find(track => track.playable && track.height === Number(height) &&
    track.codecFamily === current?.codecFamily && track.dynamicRange === current?.dynamicRange);
  if (wanted) lab.player.selectVideoTrack(wanted.id);
}

const showEveryMs = 7000;

function showControls(lab) {
  const now = performance.now();
  if (lab.pointed || lab.player.paused || now - lab.shown < showEveryMs) return;
  lab.shown = now;
  const box = lab.element.getBoundingClientRect();
  lab.element.videoElement.dispatchEvent(new PointerEvent("pointermove", {
    bubbles: true, composed: true, pointerType: "mouse",
    clientX: box.left + box.width / 2, clientY: box.top + box.height / 3
  }));
}

const kinds = {
  "live-subtitles": {
    language: () => chosen("track"),
    refresh(lab) {
      withTracks(lab, tracks => {
        const shown = tracks.find(track => track.mode === captionMode.showing)?.language;
        for (const input of document.querySelectorAll('input[name="track"]')) {
          if (input.checked !== (input.value === shown)) {
            input.checked = input.value === shown;
            window.dispatchEvent(new Event("luxchoices"));
          }
        }
      });
      showControls(lab);
    }
  },
  "live-quality": {
    prepare(player) {
      player.setSetting("abr.cap_to_viewport", false);
      player.setSetting("abr.switch_buffer_ms", 1000);
      player.setSetting("abr.default_bandwidth_bps", 6000000);
      player.setSetting("abr.max_height", 1080);
      player.setSetting("buffer.forward_goal_ms", 5000);
    },
    started: lab => chooseQuality(lab, chosen("height")),
    refresh(lab) {
      const { videoWidth, videoHeight } = lab.element.videoElement;
      const time = lab.player.currentTime;
      const range = lab.player.buffered.find(({ start, end }) => start <= time + 0.1 && end >= time);
      get("reading-size").textContent = videoWidth > 0 ? `${videoWidth} × ${videoHeight}` : "–";
      get("reading-ahead").textContent = `${Math.max(0, Math.round((range?.end ?? time) - time))} s`;
      get("reading-stops").textContent = String(lab.stops);
    }
  },
  "live-ads": {}
};

async function open(lab) {
  const engine = await engineReady();
  const { element } = lab;
  const player = engine.createPlayer(element.videoElement);
  player.setSetting("ui.theme.id", get("screen").dataset.theme);
  if (lab.element.id !== "live-quality") player.setSetting("abr.max_height", 720);
  player.setSetting("buffer.forward_goal_ms", 8000);
  lab.kind.prepare?.(player);
  matchScreen(player, matchMedia("(dynamic-range: high)"));
  player.preload = metadata;
  player.muted = true;
  player.loop = true;
  element.attachPlayer(player);
  element.src = homeFilm;
  player.currentTime = Number(element.dataset.start);
  addSubtitles(player, lab.kind.language?.() ?? "");
  lab.engine = engine;
  lab.player = player;
  player.addEventListener("playing", () => {
    lab.begun = true;
    lab.kind.started?.(lab);
  }, { once: true });
  player.addEventListener("waiting", () => {
    if (lab.begun && !player.seeking) lab.stops += 1;
  });
  player.addEventListener("pause", () => {
    if (lab.visible && !lab.ad?.active && !player.ended) lab.stopped = true;
  });
  player.addEventListener("play", () => lab.stopped = false);
  lab.cover.classList.add("gone");
  lab.cover.inert = true;
}

function ready(lab) {
  lab.opening ??= open(lab).catch(error => {
    lab.opening = null;
    lab.problem.textContent = window.luxText("The Lux engine could not load in this browser.");
    lab.problem.hidden = false;
    throw error;
  });
  return lab.opening;
}

async function play(lab) {
  await ready(lab);
  await lab.player.play().catch(() => {});
}

function follow(lab) {
  if (lab.ad?.active) return;
  if (lab.visible) {
    if (navigator.connection?.saveData && !lab.player) return;
    ready(lab).then(() => {
      if (lab.visible && !lab.stopped && !calm.matches) lab.player.play().catch(() => {});
    }, () => {});
  } else if (lab.player && !lab.player.paused) {
    lab.player.pause();
    lab.stopped = false;
  }
}

const watcher = new IntersectionObserver(entries => {
  for (const { target, isIntersecting } of entries) {
    const lab = labs.get(target);
    lab.visible = isIntersecting;
    follow(lab);
  }
}, { threshold: 0.35 });

for (const element of document.querySelectorAll(".live lux-player")) {
  const box = element.closest(".live");
  const lab = {
    element, kind: kinds[element.id], cover: box.querySelector(".cover"), problem: box.querySelector(".problem"),
    player: null, opening: null, visible: false, stopped: false, begun: false, stops: 0, pointed: false, shown: 0
  };
  lab.cover.querySelector("button").onclick = () => play(lab).then(() => element.focus(), () => {});
  box.addEventListener("pointerenter", () => lab.pointed = true);
  box.addEventListener("pointerleave", () => {
    lab.pointed = false;
    lab.shown = performance.now();
  });
  labs.set(element, lab);
  watcher.observe(element);
}

const lab = id => labs.get(get(id));

for (const input of document.querySelectorAll('input[name="track"]')) {
  input.addEventListener("change", () => chooseTrack(lab("live-subtitles"), input.value));
}
for (const input of document.querySelectorAll('input[name="height"]')) {
  input.addEventListener("change", () => chooseQuality(lab("live-quality"), input.value));
}

const adButton = get("ad-toggle");
adButton.addEventListener("click", async () => {
  const ads = lab("live-ads");
  adButton.disabled = true;
  try {
    await play(ads);
    if (!ads.ad) {
      const { createSampleAd } = await import("./sample-ad.mjs");
      ads.ad = createSampleAd({
        element: ads.element,
        createPlayer: ads.engine.createPlayer,
        openLink: () => {},
        onEnd: () => {
          adButton.disabled = false;
          follow(ads);
        }
      });
    }
    if (!ads.ad.start(ads.player, { muted: true, count: 1, skip: true, link: false })) adButton.disabled = false;
  } catch {
    adButton.disabled = false;
  }
});

setInterval(() => {
  for (const item of labs.values()) {
    if (item.visible && item.player) item.kind.refresh?.(item);
  }
}, 500);

window.addEventListener("luxlanguage", () => {
  for (const item of labs.values()) {
    if (!item.player) continue;
    item.element.labels = {};
    withTracks(item, tracks => followLanguage(tracks, document.documentElement.lang));
  }
  if (!lab("live-subtitles").player) {
    document.querySelector(`input[name="track"][value="${pageLanguage()}"]`).checked = true;
    window.dispatchEvent(new Event("luxchoices"));
  }
});
