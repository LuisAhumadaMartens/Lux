import { LuxPlayer } from "lux";
import { loadWasm } from "lux/wasm-loader";

export class EngineUnavailableError extends Error {
  constructor(message, options) {
    super(message, options);
    this.name = "EngineUnavailableError";
  }
}

export function variantLabel(variant) {
  return variant.threaded ? "threaded" : "single-threaded";
}

export async function loadEngine({
  settings = {},
  video = null,
  environment = {},
  base = import.meta.url,
  importModule = (url) => import(url),
} = {}) {
  const artifacts = {
    "lux-single.js": new URL("./engine/lux_web_bindings.mjs", base).href,
  };
  try {
    await import("lux/fetch-transport");
    const loaded = await loadWasm({
      artifacts,
      settings: { threading: "single", useWorker: settings.useWorker ?? true },
      environment,
      instantiate: async (url, variant) => {
        const { default: create } = await importModule(url);
        return { module: await create(), variant };
      },
    });
    return {
      player: LuxPlayer.create(loaded.module, video === null ? {} : { video }),
      createPlayer: (element) => LuxPlayer.create(loaded.module, { video: element }),
      variant: loaded.variant,
      label: variantLabel(loaded.variant),
    };
  } catch (error) {
    throw new EngineUnavailableError("The playback engine could not be loaded", { cause: error });
  }
}
