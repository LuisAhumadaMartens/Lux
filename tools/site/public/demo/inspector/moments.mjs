import { LuxUi, LuxUiSection, LuxUiViewSection } from "lux/ui-binding";

export const startAt = 13;

const heldStates = {
  loading: { phase: "playing", spinner: true },
  error: { phase: "error", spinner: false, chrome_visible: false, error: { code: 1003, retryable: true } },
};

export function inspectorMoments({ element, dress, getPlayer, getEngine, chosen, choose }) {
  let ui;
  let held = null;
  let ad;
  let turn = 0;

  function createUi(owner, options) {
    ui = dress(LuxUi.create(owner, options));
    const read = ui.section.bind(ui);
    ui.section = name => {
      const own = read(name);
      if (name === "modes" && held) return { ...own, ...held };
      if (name === "animation" && held?.spinner) return { ...own, loops: [{ slot: "loading" }] };
      return own;
    };
    return ui;
  }

  function hold(state) {
    held = state;
    if (!ui) return;
    ui.section("controls");
    const changed = 1 << LuxUiSection.MODES | 1 << LuxUiSection.CONTROLS | 1 << LuxUiViewSection.ANIMATION;
    ui.dispatchEvent(new CustomEvent("frame", { detail: { changed } }));
  }

  function known(player) {
    if (player.duration > 0) return Promise.resolve();
    return new Promise(resolve => player.addEventListener("loadedmetadata", resolve, { once: true }));
  }

  async function enter(moment) {
    const player = getPlayer();
    const mine = ++turn;
    ad?.cancel();
    hold(heldStates[moment] ?? null);
    element.statsVisible = moment === "statistics";
    await known(player);
    if (mine !== turn) return;
    if (moment === "ended") {
      player.currentTime = player.duration - 0.2;
      player.play().catch(() => {});
    } else if (player.ended || player.currentTime < 1) {
      player.currentTime = startAt;
      await player.play().catch(() => {});
      player.pause();
    }
    if (moment === "ad") {
      await startAd(mine);
    }
    if (mine !== turn) return;
    if (ui.section("menu").open !== (moment === "settings")) ui.dispatch("OPEN_MENU");
    element.showControls();
  }

  async function startAd(mine) {
    const { createSampleAd } = await import("../sample-ad.mjs");
    if (mine !== turn) return;
    ad ??= createSampleAd({
      element,
      createPlayer: getEngine().createPlayer,
      openLink: href => window.open(href, "_blank", "noopener"),
      onEnd: reason => {
        if (reason === "cancelled" || chosen("moment") !== "ad") return;
        choose("moment", "controls");
      }
    });
    ad.start(getPlayer(), { muted: true, count: 2, skip: true, link: true });
  }

  return { createUi, enter, get ui() { return ui; } };
}
