const scenes = [];
let active = null;

const wanted = () => document.hidden ? null : scenes.findLast(scene => scene.seen && scene.wants()) ?? null;

function pass(next) {
  const before = active;
  active = next;
  before?.stop();
  next?.enter();
}

function choose() {
  const next = wanted();
  if (next === active) return;
  pass(next);
  next?.start();
}

function raise(scene) {
  scenes.splice(scenes.indexOf(scene), 1);
  scenes.push(scene);
}

export function takeTurns({ target, share, element, start, stop, enter = () => {}, wants = () => true }) {
  const scene = { seen: false, taken: false, wants, enter, start, stop };
  scenes.push(scene);
  const take = () => {
    if (active === scene || document.hidden) return;
    raise(scene);
    scene.seen = scene.taken = true;
    pass(scene);
  };
  element.addEventListener("play", () => {
    if (element.player?.paused === false) take();
  });
  element.addEventListener("pause", choose);
  new IntersectionObserver(entries => {
    const { isIntersecting, intersectionRatio } = entries.at(-1);
    scene.taken &&= isIntersecting;
    const seen = isIntersecting && (scene.taken || intersectionRatio >= share);
    if (seen && !scene.seen) raise(scene);
    scene.seen = seen;
    choose();
  }, { threshold: [0, share] }).observe(target);
  return take;
}

document.addEventListener("visibilitychange", choose);
