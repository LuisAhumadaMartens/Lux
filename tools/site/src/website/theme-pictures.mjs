export const screens = {
  laptop: { width: 640, height: 400, density: "desktop" },
  television: { width: 672, height: 378, density: "tv" },
  tablet: { width: 560, height: 420, density: "tablet", touch: true },
  phone: { width: 520, height: 240, density: "phone", touch: true },
  upright: { width: 300, height: 640, density: "phone", touch: true },
};

const chosen = [
  { theme: "dawn", screen: "laptop", film: "golden-gate", time: 9 },
  { theme: "comet", screen: "upright", film: "chile", time: 86 },
  { theme: "opal", screen: "television", film: "chile", time: 99 },
  { theme: "spectrum", screen: "tablet", film: "golden-gate", time: 38, settings: true },
  { theme: "haze", screen: "phone", film: "chile", time: 77 },
  { theme: "eclipse", screen: "laptop", film: "chile", time: 93, settings: true },
  { theme: "aurora", screen: "upright", film: "golden-gate", time: 47 },
  { theme: "daylight", screen: "television", film: "golden-gate", time: 4 },
  { theme: "lantern", screen: "tablet", film: "chile", time: 86, settings: true },
  { theme: "laser", screen: "phone", film: "golden-gate", time: 40 },
  { theme: "horizon", screen: "laptop", film: "chile", time: 78 },
  { theme: "glimmer", screen: "upright", film: "chile", time: 47 },
  { theme: "beam", screen: "television", film: "golden-gate", time: 47, settings: true },
  { theme: "meridian", screen: "tablet", film: "chile", time: 69 },
  { theme: "lumen", screen: "phone", film: "golden-gate", time: 10 },
  { theme: "firefly", screen: "laptop", film: "golden-gate", time: 39 },
  { theme: "twilight", screen: "upright", film: "golden-gate", time: 8 },
];

const spare = [
  { screen: "laptop", film: "golden-gate", time: 9 },
  { screen: "upright", film: "chile", time: 86 },
  { screen: "television", film: "golden-gate", time: 47 },
  { screen: "tablet", film: "chile", time: 99 },
  { screen: "phone", film: "golden-gate", time: 38 },
];

export function picturesOf(themes) {
  const wanted = new Set(themes);
  const gone = chosen.find(({ theme }) => !wanted.has(theme));
  if (gone) throw new Error("The homepage shows a theme that does not exist: " + gone.theme);
  const known = new Set(chosen.map(({ theme }) => theme));
  return [...chosen, ...themes.filter((theme) => !known.has(theme)).map((theme, index) => ({ theme, ...spare[index % spare.length] }))];
}
