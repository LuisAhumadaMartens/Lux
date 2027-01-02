import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname } from "node:path";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright";
import { filmPicture } from "../src/website/films.mjs";

const [origin, only] = process.argv.slice(2);
if (!origin) throw new Error("usage: node scripts/film-pictures.mjs <site origin> [film,film]");
const file = (path) => fileURLToPath(new URL(`../public/${path}`, import.meta.url));
const films = JSON.parse(readFileSync(file("demo/films.json"), "utf8"))
  .filter(({ id }) => only ? only.split(",").includes(id) : !existsSync(file(filmPicture(id))));
const browser = await chromium.launch();
setTimeout(() => {
  throw new Error("the films took longer than two minutes");
}, 120_000).unref();
for (const film of films) {
  const page = await browser.newPage({ viewport: { width: 640, height: 360 } });
  page.setDefaultTimeout(30_000);
  await page.goto(`${origin}demo/?preset=${film.id}-hls`);
  await page.locator("html[data-demo=ready]").waitFor();
  const image = await page.evaluate(async (time) => {
    const { player, videoElement } = document.querySelector("#player");
    player.muted = true;
    player.setSetting("video.preferred_range", "sdr");
    player.setSetting("abr.cap_to_viewport", false);
    player.currentTime = time;
    player.play().catch(() => {});
    await new Promise((resolve) => {
      const wait = setInterval(() => {
        if (player.currentTime < time + 0.2 || videoElement.videoHeight < 540) return;
        clearInterval(wait);
        resolve();
      }, 50);
    });
    const canvas = document.createElement("canvas");
    canvas.width = 640;
    canvas.height = 360;
    const scale = Math.max(640 / videoElement.videoWidth, 360 / videoElement.videoHeight);
    const width = videoElement.videoWidth * scale;
    const height = videoElement.videoHeight * scale;
    canvas.getContext("2d").drawImage(videoElement, (640 - width) / 2, (360 - height) / 2, width, height);
    return canvas.toDataURL("image/webp", 0.8).split(",")[1];
  }, film.pictureAt);
  const output = file(filmPicture(film.id));
  mkdirSync(dirname(output), { recursive: true });
  writeFileSync(output, Buffer.from(image, "base64"));
  console.log(film.id);
  await page.close();
}
await browser.close();
