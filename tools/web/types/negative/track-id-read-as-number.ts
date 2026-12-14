import type { LuxPlayer } from "../../../../web/lux.d.ts";

declare const player: LuxPlayer;

player.addEventListener("audiotrackadd", (event) => {
  const trackId: number = event.detail.trackId ?? 0;
  void trackId;
});
