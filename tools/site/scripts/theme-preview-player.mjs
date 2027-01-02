import { LuxPlayer } from "lux";
import { LuxUi, LuxUiSection } from "lux/ui-binding";

const frameEveryMs = 90;
const micros = 1_000_000;
const filmSeconds = 54;
const shownAt = 0.4;
const loadedTo = 0.7;
const mirrored = ["controls", "menu", "seek_bar", "modes"];
const shownInAd = new Set(["skip_ad", "ad_learn_more"]);
const hiddenInAd = new Set(["captions", "settings", "pip"]);
const replay = { control_id: 11, name: "replay_centre", kind: "button", role: "button", slot: "leading", visible: true, enabled: true,
  focusable: true, pressed: null, expanded: null, label_key: "control.replay", icon_token: "icon.replay" };

const moments = {
  controls: () => ({}),
  settings: () => ({ menu: true }),
  statistics: () => ({ statistics: true }),
  ad: () => ({ ad: true }),
  ended: () => ({ phase: "ended", position: 1 }),
  loading: () => ({ spinner: true }),
  error: () => ({ phase: "error" }),
};

function scene(moment, main) {
  const wanted = moments[moment]();
  const { player } = main;
  const length = Number.isFinite(player.duration) && player.duration > 0 ? player.duration : filmSeconds;
  const position = wanted.position ?? shownAt;
  return {
    length, position: length * position, ahead: length * Math.max(position, loadedTo), phase: wanted.phase ?? "playing",
    menu: wanted.menu === true, spinner: wanted.spinner === true, ad: wanted.ad === true, statistics: wanted.statistics === true,
  };
}

function controlsOf(own, view) {
  const items = own.items.map((item) => {
    if (view.ad && shownInAd.has(item.name)) return { ...item, visible: true, enabled: true };
    if (view.ad && hiddenInAd.has(item.name)) return { ...item, visible: false };
    if (item.name === "play_pause") {
      const playing = view.phase === "playing";
      return { ...item, enabled: true, icon_token: playing ? "icon.pause" : view.phase === "ended" ? "icon.replay" : "icon.play",
        label_key: playing ? "control.pause" : "control.play" };
    }
    if (item.name === "captions") return { ...item, visible: true, enabled: true };
    return item.visible ? { ...item, enabled: true } : item;
  });
  const others = items.filter(({ name }) => name !== replay.name);
  return { ...own, items: view.phase === "ended" ? [...others, replay] : others };
}

function timeOf(own, view, now) {
  const at = (seconds) => Math.round(seconds * micros);
  const time = {
    ...own, duration_known: true, duration_us: at(view.length), live: false, window_us: [0, at(view.length)],
    buffered_us: [[0, at(view.ahead)]], scrub: null,
    playhead: { position_us: at(view.position), rate: 0, anchor_us: now },
  };
  if (view.ad) time.ad = { position_us: at(5), rate: 0, anchor_us: now, duration_us: at(15) };
  return time;
}

function modesOf(own, view) {
  return {
    ...own, phase: view.phase, spinner: view.spinner, chrome_visible: true, picture_aspect_ratio: { width: 16, height: 9 },
    error: view.phase === "error" ? { code: 1003, retryable: true } : null,
    ad: view.ad ? { ...own.ad, active: true, owner: "ui", phase: "playing", skip: "available", pod_index: 1, pod_size: 2, countdown_seconds: 10 } : own.ad,
  };
}

function filmMenu(main) {
  try {
    return main.ui?.section("menu");
  } catch {
    return undefined;
  }
}

function menuOf(own, main, view) {
  if (!view.menu) return own;
  return { ...own, root: main?.root ?? own.root, open: true, path: [], highlighted: 0 };
}

function section(name, own, main, view, now) {
  if (name === "controls") return controlsOf(own, view);
  if (name === "menu") return menuOf(own, filmMenu(main), view);
  if (name === "seek_bar") return timeOf(own, view, now);
  return modesOf(own, view);
}

export class ThemePreviews {
  constructor(main, { options = () => [], still = () => null } = {}) {
    this.main = main;
    this.options = options;
    this.still = still;
    this.tiles = new Map();
    this.last = 0;
    this.seen = new IntersectionObserver((entries) => {
      for (const { target, isIntersecting } of entries) {
        const tile = this.tiles.get(target);
        if (!tile) continue;
        tile.visible = isIntersecting;
        if (isIntersecting && !tile.element) this.open(tile);
      }
      this.run();
    }, { rootMargin: "120px" });
    this.sized = new ResizeObserver((entries) => {
      for (const { target, contentRect } of entries) {
        target.style.setProperty("--preview-scale", String(contentRect.width / this.tiles.get(target).width));
      }
    });
  }

  show(host, theme, moment = "controls", width = 560) {
    const tile = this.tiles.get(host);
    if (tile) {
      if (tile.moment === moment) return;
      this.close(tile);
      tile.moment = moment;
      if (tile.visible) this.open(tile);
      this.run();
      return;
    }
    this.tiles.set(host, { host, theme, moment, width, visible: false, element: null, key: "" });
    host.inert = true;
    this.sized.observe(host);
    this.seen.observe(host);
  }

  hide(host) {
    const tile = this.tiles.get(host);
    if (!tile) return;
    this.seen.unobserve(host);
    this.sized.unobserve(host);
    this.close(tile);
    this.tiles.delete(host);
  }

  open(tile) {
    const element = document.createElement("lux-player");
    const picture = document.createElement("canvas");
    const player = LuxPlayer.create(this.main.player.module);
    element.setAttribute("controls", "");
    element.lang = document.documentElement.lang;
    picture.width = tile.width;
    picture.height = tile.width * 9 / 16;
    Object.assign(element.style, { width: `${picture.width}px`, height: `${picture.height}px` });
    player.setAppSetting("ui.theme.id", tile.theme);
    player.setAppSetting("ui.keyboard_shortcuts.enabled", false);
    for (const name of ["getStatistics", "getPlaybackReport"]) player[name] = () => this.main.player[name]();
    for (const name of ["audioTracks", "decodingProbes", "committedOutput", "committedOutputReason"]) {
      Object.defineProperty(player, name, { get: () => this.main.player[name] });
    }
    Object.assign(tile, { element, picture, player, view: scene(tile.moment, this.main), key: "", chosen: "" });
    element.uiFactory = (owner, options) => {
      const ui = LuxUi.create(owner, options);
      const read = ui.section.bind(ui);
      ui.section = (name) => mirrored.includes(name) ? section(name, read(name), this.main, tile.view, ui.now()) : read(name);
      return ui;
    };
    tile.host.append(element);
    for (const name of ["videoWidth", "videoHeight"]) {
      Object.defineProperty(element.videoElement, name, { get: () => this.main.videoElement[name] });
    }
    element.videoElement.after(picture);
    Object.assign(picture.style, { position: "absolute", inset: "0", width: "100%", height: "100%" });
    element.attachPlayer(player);
    if (tile.view.statistics) element.statsVisible = true;
  }

  close(tile) {
    if (!tile.element) return;
    tile.element.detachPlayer();
    tile.element.remove();
    tile.player.dispose();
    tile.element = null;
  }

  paint(tile) {
    const video = this.main.videoElement;
    const still = this.still();
    const source = video.readyState >= 2 && video.videoWidth > 0 ? video : still?.complete && still.naturalWidth > 0 ? still : null;
    const { width, height } = tile.picture;
    const context = tile.picture.getContext("2d");
    if (!source) {
      context.clearRect(0, 0, width, height);
      return;
    }
    const across = source.videoWidth ?? source.naturalWidth;
    const down = source.videoHeight ?? source.naturalHeight;
    const scale = Math.max(width / across, height / down);
    context.drawImage(source, (width - across * scale) / 2, (height - down * scale) / 2, across * scale, down * scale);
  }

  refresh(tile) {
    const options = this.options(tile.theme);
    const chosen = options.join();
    if (chosen !== tile.chosen) {
      tile.chosen = chosen;
      tile.player.setAppSetting("ui.theme.options", options);
    }
    tile.view = scene(tile.moment, this.main);
    const key = JSON.stringify([tile.view, filmMenu(this.main)?.version]);
    if (key !== tile.key) {
      tile.key = key;
      const { CONTROLS, MENU, SEEK_BAR, MODES } = LuxUiSection;
      const changed = [CONTROLS, MENU, SEEK_BAR, MODES].reduce((bits, index) => bits | 1 << index, 0);
      try {
        tile.element.ui.section("controls");
        tile.element.ui.dispatchEvent(new CustomEvent("frame", { detail: { changed } }));
      } catch {
        tile.key = "";
      }
    }
    this.paint(tile);
  }

  run() {
    if (this.pending) return;
    this.pending = requestAnimationFrame((now) => {
      this.pending = 0;
      const open = [...this.tiles.values()].filter(({ element, visible }) => element && visible);
      if (open.length === 0) return;
      if (now - this.last >= frameEveryMs) {
        this.last = now;
        for (const tile of open) this.refresh(tile);
      }
      this.run();
    });
  }
}
