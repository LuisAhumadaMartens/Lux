const scenes = [];
let active = null;
let pending = null;

function raise(scene) {
  scenes.splice(scenes.indexOf(scene), 1);
  scenes.push(scene);
}

function pass(next) {
  if (next === active) return;
  const before = active;
  active = next;
  before?.stop();
  if (before && !before.presented() && !before.background()) before.suspend();
  next?.start();
}

function preferred() {
  return scenes.findLast(scene => scene.presented()) ??
    scenes.findLast(scene => scene.eligible() && scene.wants());
}

function cancel() {
  const request = pending;
  pending = null;
  if (request?.playing && active !== request.scene) request.scene.suspend();
}

function choose() {
  if (active && !active.presented() && !active.background() && (!active.eligible() || !active.wants())) pass(null);
  for (const scene of scenes) {
    if (scene !== active && !scene.presented() && !scene.background() && scene !== pending?.scene) scene.suspend();
  }
  const next = preferred();
  if (pending && (!pending.valid() || !pending.explicit && pending.scene !== next)) cancel();
  if (!pending && next && next !== active && next.wants()) void attempt(next);
}

async function attempt(scene, explicit = false) {
  if (pending?.scene === scene && !explicit) return;
  const minimum = scene.selected || explicit && !scene.inView(scene.share) ? 0 : scene.share;
  const valid = () => {
    if (scene.presented()) return true;
    if (scenes.some(other => other.presented())) return false;
    return scene.inView(minimum) &&
      (explicit || scene.eligible() && scene.wants());
  };
  if (!valid()) return;
  cancel();
  const request = { scene, explicit, valid, playing: false };
  pending = request;
  try {
    await scene.ready(explicit);
    if (pending !== request || !valid()) return;
    request.playing = true;
    await scene.element.play();
    if (pending !== request || !valid() || scene.element.player?.paused !== false) return;
    if (explicit) {
      scene.intent = "visitor";
      scene.selected = true;
      raise(scene);
    }
    scene.started();
    pass(scene);
    return true;
  } catch (error) {
    if (pending !== request || !valid()) return;
    scene.intent = "refused";
    scene.refuse(error);
  } finally {
    if (pending === request) {
      pending = null;
      choose();
    }
  }
}

export function takeTurns({ target, share, element, ready, auto = () => false, look = () => {}, warm = () => {},
  start = () => {}, stop = () => {}, started = () => {}, refuse = () => {}, background = () => false }) {
  const scene = {
    share, element, ready, start, stop, started, refuse, background,
    seen: false, selected: false, intent: null, pausedByPage: false,
    presented: () => !!element.presentation && element.presentation !== "inline",
    inView(minimum) {
      if (document.hidden) return false;
      const { left, right, top, bottom, width, height } = target.getBoundingClientRect();
      const across = Math.min(right, innerWidth) - Math.max(left, 0);
      const down = Math.min(bottom, innerHeight) - Math.max(top, 0);
      return across > 0 && down > 0 && across * down >= minimum * width * height;
    },
    eligible: () => !document.hidden && (scene.seen || scene.selected),
    wants: () => scene.intent === "visitor" || scene.intent === null && auto(),
    suspend(action = () => element.pause()) {
      if (element.player?.paused !== false) return false;
      scene.pausedByPage = true;
      action();
      return true;
    },
  };
  scenes.push(scene);

  element.addEventListener("play", () => {
    if (element.player?.paused !== false) return;
    scene.pausedByPage = false;
    if (scene === pending?.scene || scene === active && scene.wants()) return;
    if (!scene.presented() && (!scene.inView(0) || scenes.some(other => other.presented()))) {
      scene.suspend();
      return;
    }
    scene.intent = "visitor";
    scene.selected = true;
    raise(scene);
    cancel();
    scene.started();
    pass(scene);
  });
  element.addEventListener("pause", () => {
    if (scene.pausedByPage || element.player?.paused === false) return;
    scene.intent = "paused";
    if (pending?.scene === scene) cancel();
    choose();
  });
  element.addEventListener("ended", () => {
    scene.intent = "paused";
    choose();
  });
  element.addEventListener("presentationchange", choose);
  new IntersectionObserver(entries => {
    const { isIntersecting, intersectionRatio } = entries.at(-1);
    const seen = isIntersecting && intersectionRatio >= share;
    if (seen && !scene.seen) {
      raise(scene);
      warm();
    }
    if (seen !== scene.seen) look(seen);
    scene.seen = seen;
    if (!isIntersecting) scene.selected = false;
    choose();
  }, { threshold: [0, share] }).observe(target);

  return {
    owns: () => active === scene && (scene.presented() || scene.inView(scene.selected ? 0 : share)),
    play: () => attempt(scene, true),
    resume: () => active === scene && scene.wants() && attempt(scene),
    suspend: scene.suspend,
    pause() {
      scene.intent = "paused";
      if (pending?.scene === scene) cancel();
      scene.suspend();
      choose();
    },
    update: choose,
  };
}

document.addEventListener("visibilitychange", choose);

export function sceneLoader(load, problem) {
  const message = "The Lux engine could not load in this browser.";
  let opening;
  let state;
  const translate = () => problem.textContent = window.luxText(message);
  window.addEventListener("luxlanguage", () => {
    if (state === "failed" || state === "retrying") translate();
  });
  return (retry = false) => {
    if (retry && state === "failed") {
      state = "retrying";
      opening = null;
    }
    opening ??= load(retry).then(value => {
      state = "ready";
      problem.hidden = true;
      return value;
    }, error => {
      state = "failed";
      translate();
      problem.hidden = false;
      throw error;
    });
    return opening;
  };
}
