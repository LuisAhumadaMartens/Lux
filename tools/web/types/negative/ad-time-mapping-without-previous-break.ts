import type { LuxPlayer } from "../../../../web/lux.d.ts";

declare const player: LuxPlayer;

player.setAdTimeMapping({
  contentTimeForStreamTime: (streamTime: number) => streamTime,
  streamTimeForContentTime: (contentTime: number) => contentTime
});
