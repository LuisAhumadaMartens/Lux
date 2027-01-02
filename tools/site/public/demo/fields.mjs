const line = ["#ffffff", "#ff0000", "#ffff00", "#00ff00", "#00ffff", "#0000ff", "#ff00ff", "#ff0000", "#000000"];
const between = 100;
const end = (line.length - 1) * between;
const code = /^#?([0-9a-f]{6}|[0-9a-f]{3})$/i;
const channels = colour => [1, 3, 5].map(at => parseInt(colour.slice(at, at + 2), 16));

export function colourAt(place) {
  const part = Math.min(line.length - 2, Math.floor(place / between));
  const [from, to] = [channels(line[part]), channels(line[part + 1])];
  const share = place / between - part;
  return "#"+from.map((value, i) => Math.round(value + (to[i] - value) * share).toString(16).padStart(2, "0")).join("");
}

export function placeOf(colour) {
  const wanted = channels(colour);
  let best = 0;
  let least = Infinity;
  for (let place = 0; place <= end; place++) {
    const away = channels(colourAt(place)).reduce((sum, value, i) => sum + (value - wanted[i]) ** 2, 0);
    if (away < least) [best, least] = [place, away];
  }
  return best;
}

export function readCode(typed) {
  const found = code.exec(typed.trim());
  if (!found) return null;
  const digits = found[1].toLowerCase();
  return "#"+(digits.length === 3 ? digits.replace(/./g, "$&$&") : digits);
}

function fill(slider) {
  const low = Number(slider.min || 0);
  const span = Number(slider.max || 100) - low;
  slider.style.setProperty("--p", String(span > 0 ? (slider.valueAsNumber - low) / span : 0));
}

function dressColour(source, model, text) {
  const key = source.name;
  const label = source.labels[0];
  const box = document.createElement("span");
  const swatch = document.createElement("span");
  const slider = document.createElement("input");
  const entry = document.createElement("input");
  box.className = "colour";
  swatch.className = "swatch";
  Object.assign(slider, { type: "range", className: "rainbow", id: source.id+"-line", min: 0, max: end, step: 4 });
  Object.assign(entry, { type: "text", className: "code", maxLength: 7, autocomplete: "off", spellcheck: false });
  for (const field of [slider, entry]) field.setAttribute("aria-describedby", source.getAttribute("aria-describedby"));
  label.htmlFor = slider.id;
  box.append(swatch, slider, entry);
  source.hidden = true;
  source.before(box);

  function show() {
    const colour = model.get(key).toLowerCase();
    swatch.style.setProperty("--c", colour);
    if (colourAt(slider.valueAsNumber) !== colour) slider.value = String(placeOf(colour));
    slider.setAttribute("aria-valuetext", colour.toUpperCase());
    if (entry !== document.activeElement) entry.value = colour.toUpperCase();
  }

  slider.addEventListener("input", () => model.set(key, colourAt(slider.valueAsNumber)));
  entry.addEventListener("input", event => {
    const colour = entry.value.replace("#", "").length === 6 && readCode(entry.value);
    if (colour) model.set(key, colour);
    else event.stopPropagation();
  });
  entry.addEventListener("change", () => {
    const colour = readCode(entry.value);
    if (colour && colour !== model.get(key).toLowerCase()) model.set(key, colour);
    entry.value = (colour ?? model.get(key)).toUpperCase();
  });
  entry.addEventListener("focus", () => entry.select());
  return {
    show,
    name: () => entry.setAttribute("aria-label", label.textContent+", "+text("colour code"))
  };
}

export function dressFields({ root, model, text }) {
  const sliders = [...root.querySelectorAll("input[type=range]")];
  const colours = [...root.querySelectorAll("input[type=color]")].map(source => dressColour(source, model, text));
  for (const slider of sliders) slider.addEventListener("input", () => fill(slider));
  const show = () => {
    sliders.forEach(fill);
    for (const colour of colours) colour.show();
  };
  const name = () => colours.forEach(colour => colour.name());
  model.subscribe(show);
  show();
  name();
  return name;
}
