import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { z } from "astro/zod";
import { checkContent, text } from "./content.mjs";
import { repositoryRoot } from "../docs.mjs";

const publicFile = (path) => join(repositoryRoot, "tools/site/public", path);
const https = z.url({ protocol: /^https$/ });
const filmSchema = z.strictObject({
  id: text,
  title: text,
  quality: text,
  hls: https,
  dash: https,
  pictureAt: z.number().nonnegative(),
  credit: text,
  source: https
});
const required = Object.keys(filmSchema.shape);

export const filmPicture = (id) => `films/strip/${id}.webp`;

export function checkFilms(films, hasPicture) {
  const ids = new Set();
  const entries = checkContent("films.json", z.array(z.record(z.string(), z.unknown())).min(1), films);
  for (const film of entries) {
    for (const field of required) {
      if (film[field] === undefined || film[field] === "") {
        throw new Error(`films.json: ${film.id ?? "a film"} has no "${field}"`);
      }
    }
    checkContent(`films.json: ${film.id}`, filmSchema, film);
    if (!/^[a-z0-9-]+$/.test(film.id) || ids.has(film.id)) {
      throw new Error(`films.json: "${film.id}" must be a unique name of small letters, digits and hyphens`);
    }
    ids.add(film.id);
    if (!hasPicture(film.id)) {
      throw new Error(`films.json: ${film.id} has no picture; run node scripts/film-pictures.mjs`);
    }
  }
  return films;
}

export function websiteFilms() {
  const films = JSON.parse(readFileSync(publicFile("demo/films.json"), "utf8"));
  return checkFilms(films, (id) => existsSync(publicFile(filmPicture(id))));
}
