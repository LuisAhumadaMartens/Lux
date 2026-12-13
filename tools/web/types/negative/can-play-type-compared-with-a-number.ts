import type { LuxPlayer } from "../../../../web/lux.d.ts";

declare const player: LuxPlayer;

const supported: boolean = player.canPlayType("video/mp4") === 2;
void supported;
