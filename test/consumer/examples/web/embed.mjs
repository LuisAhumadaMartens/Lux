import { LuxPlayer } from "lux";
import "lux/fetch-transport";
import { defineLuxPlayer } from "lux/player-element";
import { loadWasm } from "lux/wasm-loader";

export async function embed({ element, source, engineUrl }) {
  defineLuxPlayer();
  const loaded = await loadWasm({
    artifacts: { "lux-single.js": engineUrl },
    settings: { threading: "single" },
    instantiate: async (url, variant) => {
      const { default: create } = await import(url);
      return { module: await create(), variant };
    },
  });
  const player = LuxPlayer.create(loaded.module, { video: element.videoElement });
  element.attachPlayer(player);
  element.src = source;
  return player;
}

const element = document.querySelector("lux-player");
if (element !== null) {
  const source = new URL(location.href).searchParams.get("src");
  if (source !== null) {
    const engineUrl = new URL("./engine/lux_web_bindings.mjs", import.meta.url).href;
    embed({ element, source, engineUrl }).catch((error) => {
      console.error("Lux could not start", error);
    });
  }
}
