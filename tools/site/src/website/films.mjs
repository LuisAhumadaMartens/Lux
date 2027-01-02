import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { repositoryRoot } from "../docs.mjs";

const publicFile = (path) => join(repositoryRoot, "tools/site/public", path);
const required = ["id", "title", "quality", "hls", "dash", "pictureAt", "credit", "source"];

export const filmPicture = (id) => `films/strip/${id}.webp`;

export function checkFilms(films, hasPicture) {
  const ids = new Set();
  for (const film of films) {
    for (const field of required) {
      if (film[field] === undefined || film[field] === "") {
        throw new Error(`films.json: ${film.id ?? "a film"} has no "${field}"`);
      }
    }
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
