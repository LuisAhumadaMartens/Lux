const sceneWidth = 1100;
const closeUp = 380;
const wholeScene = 860;
const realSizes = {
  medium: [640, 360],
  small: [426, 240],
  mini: [320, 180],
  tiny: [240, 135],
  phone: [390, 219.375, "phone"],
  sideways: [844, 390, "phone"],
  tablet: [1024, 640, "tablet"],
  tv: [1280, 720, "tv"],
};
const between = (from, to, part) => from + (to - from) * part;
const within = (value, low, high) => Math.min(Math.max(value, low), high);

const arrowKeys = { up: "ArrowUp", right: "ArrowRight", down: "ArrowDown", left: "ArrowLeft", back: "Escape", ok: "Enter" };

export const unitOf = place => place === "tv" ? 1.5 : 1;

const personMs = 1000;

export function guardFocus(element, allowed = () => false) {
  let person = -Infinity;
  let chosen = false;
  for (const type of ["pointerdown", "keydown"]) {
    document.addEventListener(type, event => {
      if (event.isTrusted) person = performance.now();
    }, { capture: true, passive: true });
  }
  const inside = element.shadowRoot;
  inside.addEventListener("focusin", event => {
    const before = event.relatedTarget;
    const outside = before && before !== element && !inside.contains(before);
    if (performance.now() - person < personMs) chosen = true;
    if (chosen || !outside && allowed()) return;
    if (outside) before.focus({ preventScroll: true });
    else event.target.blur();
  });
  element.addEventListener("focusout", () => chosen = false);
  return () => {
    if (!chosen && !allowed()) inside.activeElement?.blur();
  };
}

const menuLagMs = 120;

export function createMenu(ui) {
  let wanted = false;
  let askedAt = -Infinity;
  let asked = null;
  const isOpen = () => {
    const now = ui();
    if (now && asked === now && performance.now() - askedAt < menuLagMs) return wanted;
    return now?.section("menu").open ?? false;
  };
  return {
    get open() {
      return isOpen();
    },
    set(open) {
      if (!ui() || isOpen() === open) return false;
      wanted = open;
      asked = ui();
      askedAt = performance.now();
      asked.dispatch("OPEN_MENU");
      return true;
    },
  };
}

export function televisionUi(made) {
  const report = made.reportPresentationAvailable.bind(made);
  made.reportPresentationAvailable = mode => report(mode, false);
  const read = made.section.bind(made);
  made.section = name => name === "modes" ? { ...read(name), presentation: "fullscreen" } : read(name);
  return made;
}

export function createPlaces({ stage, element, player, ui, rebuild, steady = false }) {
  const screen = stage.querySelector(".screen");
  const scene = stage.querySelector(".scene");
  const onTv = () => stage.dataset.size === "tv";
  let spot = null;

  function settle() {
    const size = stage.dataset.size;
    const width = stage.clientWidth;
    const far = within((width - closeUp) / (wholeScene - closeUp), 0, 1);
    const narrow = width < 620;
    stage.toggleAttribute("data-narrow", narrow);
    const tall = steady ? narrow ? 1.1 : 0.5625 : size === "phone" ? between(1.1, 0.5625, far) : size === "tv" && narrow ? 1.42 : 0.5625;
    stage.style.setProperty("--tall", tall);
    const height = width * tall;
    let real = realSizes[size];
    let place = [0, 0, 1];
    if (real) {
      const page = scene.getBoundingClientRect();
      const drawn = page.width / sceneWidth;
      const inScene = node => {
        const box = node.getBoundingClientRect();
        return { x: (box.x - page.x) / drawn, y: (box.y - page.y) / drawn, width: box.width / drawn, height: box.height / drawn };
      };
      const drawing = scene.querySelector(`[data-place="${size}"]`);
      const slot = drawing.querySelector(".slot");
      const hole = inScene(slot);
      const target = inScene(drawing.querySelector("[data-focus]") ?? slot);
      const near = Math.min(width * 0.9 / target.width, height * 0.9 / target.height);
      const zoom = near ** (1 - far) * (width / sceneWidth) ** far;
      const camera = (start, length, room, whole) => {
        const margin = Math.min(room * 0.05, (room - length * zoom) / 2);
        const wanted = room / 2 - between(start + length / 2, whole / 2, far) * zoom;
        const inView = within(wanted, margin - start * zoom, room - margin - (start + length) * zoom);
        return within(inView, Math.min(room - whole * zoom, 0), 0);
      };
      const x = camera(target.x, target.width, width, sceneWidth);
      const y = camera(target.y, target.height, height, sceneWidth * tall);
      scene.style.transform = `translate(${x}px,${y}px) scale(${zoom})`;
      place = [x + hole.x * zoom, y + hole.y * zoom, hole.width * zoom / real[0]];
    } else {
      const large = Math.max(width, 854);
      real = [large, large * 9 / 16];
      place = [0, (height - width * 9 / 16) / 2, width / large];
    }
    screen.style.width = real[0] + "px";
    screen.style.height = real[1] + "px";
    screen.style.transform = `translate(${place[0]}px,${place[1]}px) scale(${place[2]})`;
  }

  function prepare() {
    const wanted = onTv() ? "on" : "auto";
    if (player().getSetting("ui.spatial_navigation") === wanted) return false;
    player().setSetting("ui.spatial_navigation", wanted);
    return true;
  }

  let still;

  function move(size) {
    if (!steady || stage.dataset.size === size) return;
    clearTimeout(still);
    const ratio = unitOf(size) / unitOf(stage.dataset.size);
    const { width, height, transform } = getComputedStyle(screen);
    const { a, e, f } = new DOMMatrix(transform);
    stage.classList.remove("moving");
    screen.style.width = parseFloat(width) * ratio + "px";
    screen.style.height = parseFloat(height) * ratio + "px";
    screen.style.transform = `translate(${e}px,${f}px) scale(${a / ratio})`;
    void screen.offsetWidth;
    stage.classList.add("moving");
    still = setTimeout(() => stage.classList.remove("moving"), 920);
  }

  function show(size) {
    move(size);
    stage.dataset.size = size;
    element.setAttribute("data-lux-density", realSizes[size]?.[2] ?? "desktop");
    settle();
    if (player() && prepare()) rebuild();
  }

  const dress = made => onTv() ? televisionUi(made) : made;

  const actions = {
    settings: () => ui().dispatch("OPEN_MENU"),
    play: () => ui().dispatch("TOGGLE_PLAY"),
    louder: () => ui().dispatch("VOLUME_STEPS", { argument: 1 }),
    quieter: () => ui().dispatch("VOLUME_STEPS", { argument: -1 }),
    mute: () => player().muted = !player().muted,
  };

  function press(name) {
    const inside = element.shadowRoot;
    const root = inside.querySelector(".root");
    if (!inside.activeElement) (spot?.isConnected && spot.checkVisibility() ? spot : root).focus({ preventScroll: true });
    const at = inside.activeElement ?? root;
    if (actions[name]) {
      actions[name]();
      element.showControls();
    } else if (name === "ok" && at.localName === "button") at.click();
    else at.dispatchEvent(new KeyboardEvent("keydown", { key: arrowKeys[name], bubbles: true, composed: true, cancelable: true }));
    spot = inside.activeElement;
  }

  for (const type of ["pointerdown", "mousedown"]) {
    stage.addEventListener(type, event => {
      if (event.target.closest("[data-remote]")) event.preventDefault();
    });
  }

  return { dress, onTv, prepare, press, settle, show, watch: () => new ResizeObserver(settle).observe(stage) };
}
