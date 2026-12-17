import type { LuxPlayer } from "../../../../web/lux.d.ts";

declare const player: LuxPlayer;

player.setAdRestrictionListener((restriction) => {
  const rateChange = restriction.kind === "playback-rate";
  void rateChange;
});
