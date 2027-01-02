import { showcase } from "./content.mjs";

export const { screens } = showcase;
const { chosen, spare } = showcase;

export function picturesOf(themes) {
  const wanted = new Set(themes);
  const gone = chosen.find(({ theme }) => !wanted.has(theme));
  if (gone) throw new Error("The homepage shows a theme that does not exist: " + gone.theme);
  const known = new Set(chosen.map(({ theme }) => theme));
  return [...chosen, ...themes.filter((theme) => !known.has(theme)).map((theme, index) => ({ theme, ...spare[index % spare.length] }))];
}
