import { LuxPlayer } from "lux";
import "lux/fetch-transport";
import { defineLuxPlayer } from "lux/player-element";
import { loadWasm } from "lux/wasm-loader";

const localHosts = new Set(["localhost", "127.0.0.1", "[::1]"]);

export function playableAddress(value, base) {
  let url;
  try {
    url = new URL(value, base);
  } catch {
    return null;
  }
  if (url.protocol === "https:" || (url.protocol === "http:" && localHosts.has(url.hostname))) {
    return url.href;
  }
  return null;
}

export async function embed({ element, source, engineUrl }) {
  const address = playableAddress(source, location.href);
  if (address === null) {
    throw new Error("Lux plays https addresses, and http addresses only on localhost");
  }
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
  element.src = address;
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
