import { LuxPlayer } from "../../web/lux.mjs";

const mediaEvents = [
  "loadstart", "progress", "suspend", "abort", "error", "emptied", "stalled",
  "loadedmetadata", "loadeddata", "canplay", "canplaythrough", "playing",
  "waiting", "seeking", "seeked", "ended", "durationchange", "timeupdate",
  "play", "pause", "ratechange", "resize", "volumechange", "warning",
];
const numericActions = new Set([
  "set_src", "seek", "advance", "set_rate", "set_volume", "set_muted",
  "set_loop", "set_autoplay",
]);
const playRejections = new Set(["NotAllowedError", "NotSupportedError", "AbortError"]);
const preloadAuto = 2;
const encoder = new TextEncoder();

function parseTrace(fileName, source) {
  const headers = new Map();
  const steps = [];
  let pending;
  for (const [index, raw] of source.split("\n").entries()) {
    const line = raw.trim();
    if (line === "") {
      continue;
    }
    const where = `${fileName} line ${index + 1}`;
    const colon = line.indexOf(":");
    if (colon < 0) {
      throw new Error(`${where}: expected a key and value`);
    }
    const key = line.slice(0, colon).trim();
    const value = line.slice(colon + 1).trim();
    const words = value === "" ? [] : value.split(/\s+/u);
    if (key === "step") {
      if (pending !== undefined) {
        throw new Error(`${where}: previous step has no expectation`);
      }
      const [action, argument] = words;
      const takesNumber = numericActions.has(action);
      if (words.length !== (takesNumber ? 2 : 1) ||
          (takesNumber && !Number.isFinite(Number(argument)))) {
        throw new Error(`${where}: invalid step "${value}"`);
      }
      pending = { action, argument: takesNumber ? Number(argument) : 0 };
    } else if (key === "expect") {
      if (pending === undefined) {
        throw new Error(`${where}: expectation has no step`);
      }
      steps.push({ ...pending, expected: words });
      pending = undefined;
    } else if (key === "scenario" || key === "provenance" || key === "ignore") {
      if (headers.has(key)) {
        throw new Error(`${where}: duplicate ${key}`);
      }
      headers.set(key, value);
    } else {
      throw new Error(`${where}: unknown key "${key}"`);
    }
  }
  if (pending !== undefined) {
    throw new Error(`${fileName}: last step has no expectation`);
  }
  if (headers.get("scenario") !== fileName.replace(/\.trace$/u, "") ||
      !/^(html-spec|chrome-recorded)\s/u.test(headers.get("provenance") ?? "") ||
      steps.length === 0) {
    throw new Error(`${fileName}: expected matching scenario, provenance and steps`);
  }
  const ignore = new Set((headers.get("ignore") ?? "").split(/\s+/u).filter(Boolean));
  return { ignore, steps };
}

function checkDriver(status, action) {
  if (status !== 0) {
    throw new Error(`driver ${action} failed with status ${status}`);
  }
}

function allocate(module, size) {
  const pointer = module._malloc(size);
  if (pointer === 0) {
    throw new RangeError("Unable to allocate conformance driver memory");
  }
  return pointer;
}

function createDriver(module) {
  const pointer = allocate(module, 8);
  try {
    checkDriver(module._lux_conformance_driver_create(pointer), "create");
    return module.HEAPU64[pointer >>> 3];
  } finally {
    module._free(pointer);
  }
}

function driverStep(module, driver, action, argument = 0) {
  const bytes = encoder.encode(action);
  const pointer = allocate(module, bytes.length);
  try {
    module.HEAPU8.set(bytes, pointer);
    checkDriver(module._lux_conformance_driver_step(driver, pointer, bytes.length, argument), action);
  } finally {
    module._free(pointer);
  }
}

function runStep(player, drive, playResults, { action, argument }) {
  switch (action) {
    case "set_src":
      drive(action, argument);
      player.src = "https://example.test/media.mp4";
      break;
    case "set_src_empty":
      player.src = "";
      break;
    case "open":
    case "fail_open":
    case "decode_error":
    case "preroll":
    case "presenting":
    case "complete_seek":
    case "advance":
      drive(action, argument);
      break;
    case "seek":
      drive(action);
      player.currentTime = argument;
      break;
    case "finish_playback":
      player.preload = preloadAuto;
      drive(action);
      break;
    case "play":
      void player.play().then(() => playResults.push("result:ok"), (error) => {
        const rejected = error instanceof DOMException && playRejections.has(error.name);
        playResults.push(rejected ? "result:rejected" : `result:${error}`);
      });
      break;
    case "pause":
      player.pause();
      break;
    case "load":
      player.load();
      break;
    case "set_rate":
      player.playbackRate = argument;
      break;
    case "set_volume":
      player.volume = argument;
      break;
    case "set_muted":
      player.muted = argument !== 0;
      break;
    case "set_loop":
      player.loop = argument !== 0;
      break;
    case "set_autoplay":
      player.autoplay = argument !== 0;
      break;
    case "observe":
      break;
    default:
      throw new Error(`unknown action "${action}"`);
  }
}

function finishEventTurn() {
  return new Promise((resolve) => {
    const { port1, port2 } = new MessageChannel();
    port1.onmessage = () => {
      port1.close();
      port2.close();
      resolve();
    };
    port2.postMessage(null);
  });
}

function compare(kind, expected, actual) {
  if (expected.length !== actual.length || expected.some((word, index) => word !== actual[index])) {
    throw new Error(`${kind} expected [${expected.join(" ")}] but observed [${actual.join(" ")}]`);
  }
}

export async function replayApiConformance(module, fileName, source) {
  const { ignore, steps } = parseTrace(fileName, source);
  const driver = createDriver(module);
  let player;
  try {
    let playerHandle;
    const sdkModule = new Proxy(module, {
      get(target, name) {
        if (name !== "_lux_player_create") {
          return Reflect.get(target, name);
        }
        return (config, output) => {
          const status = target._lux_player_create(config, output);
          if (status === 0) {
            playerHandle = target.HEAPU64[output >>> 3];
          }
          return status;
        };
      },
    });
    player = LuxPlayer.create(sdkModule);
    checkDriver(module._lux_conformance_driver_attach(driver, playerHandle), "attach");
    const events = [];
    const playResults = [];
    for (const name of mediaEvents) {
      if (!ignore.has(name)) {
        player.addEventListener(name, (event) => events.push(event.type));
      }
    }
    const drive = (action, argument) => driverStep(module, driver, action, argument);
    for (const [index, step] of steps.entries()) {
      try {
        runStep(player, drive, playResults, step);
        await finishEventTurn();
        const isResult = (word) => word.startsWith("result:");
        compare("events", step.expected.filter((word) => !isResult(word)), events.splice(0));
        compare("play results", step.expected.filter(isResult), playResults.splice(0));
      } catch (error) {
        throw new Error(`${fileName} step ${index + 1} (${step.action}): ${error.message}`, { cause: error });
      }
    }
  } finally {
    try {
      player?.dispose();
    } finally {
      checkDriver(module._lux_conformance_driver_destroy(driver), "destroy");
    }
  }
}
