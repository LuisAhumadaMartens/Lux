import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { chromium } from "playwright";
import { picturesOf, screens } from "../src/website/theme-pictures.mjs";
import { websiteThemes } from "../src/website/themes.mjs";
import { openSite } from "./site-under-test.mjs";

const [site, only] = process.argv.slice(2);
if (!site) throw new Error("usage: node scripts/theme-pictures.mjs <folder of the built site, or its address> [missing|theme,theme]");
const { origin, folder, allowFilms, close } = await openSite(site);
const output = join(folder, "themes");
const films = JSON.parse(readFileSync(new URL("../public/demo/films.json", import.meta.url), "utf8"));
const chosen = picturesOf(websiteThemes().map(({ path }) => path)).filter(({ theme }) => {
  if (only === "missing") return !existsSync(join(output, `${theme}.webp`));
  return !only || only.split(",").includes(theme);
});
mkdirSync(output, { recursive: true });
const browser = await chromium.launch();

async function take({ theme, screen, film, time, settings = false }) {
  const { width, height, density, touch = false } = screens[screen];
  const context = await browser.newContext({
    viewport: { width: Math.max(width, 390), height: Math.max(height, 640) }, deviceScaleFactor: 1.5, hasTouch: touch,
  });
  await allowFilms(context);
  const page = await context.newPage();
  await page.goto(origin);
  await page.locator("#screen.started").waitFor();
  await page.evaluate(({ width, height, density, theme, source }) => {
    const element = document.querySelector("#player");
    document.body.replaceChildren(element);
    document.body.style.cssText = "margin:0;background:#000";
    element.dataset.luxDensity = density;
    element.style.cssText = `position:fixed;inset:0 auto auto 0;width:${width}px;height:${height}px;border-radius:0`;
    element.removeAttribute("poster");
    const { player } = element;
    player.setSetting("ui.theme.id", `cat.lux.theme.${theme}`);
    player.setSetting("ui.theme.options", ["controls=always"]);
    player.setSetting("ui.video.fit", "cover");
    player.setSetting("video.preferred_range", "sdr");
    player.preload = 2;
    element.src = source;
  }, { width, height, density, theme, source: films.find(({ id }) => id === film).hls });
  await page.waitForFunction((film) => {
    const { player, videoElement } = document.querySelector("#player");
    return player.duration > (film === "chile" ? 60 : 0) && videoElement.readyState > 0;
  }, film);
  await page.evaluate((time) => {
    const { player } = document.querySelector("#player");
    const tracks = player.getVideoTracks();
    const current = tracks.find((track) => track.selected);
    const sharp = tracks.find((track) => track.playable && track.height === 720 &&
      track.codecFamily === current?.codecFamily && track.dynamicRange === "sdr");
    if (sharp) player.selectVideoTrack(sharp.id);
    for (const track of player.getTextTracks()) {
      track.mode = 0;
      track.dispose();
    }
    player.currentTime = time;
    return player.play();
  }, time);
  await page.waitForFunction((time) => {
    const { player, videoElement } = document.querySelector("#player");
    return player.currentTime > time + 0.4 && videoElement.videoHeight >= 720;
  }, time);
  if (settings) await page.getByRole("button", { name: "Settings", exact: true }).click();
  await page.waitForTimeout(900);
  const shot = await page.screenshot({ clip: { x: 0, y: 0, width, height } });
  const encoder = await context.newPage();
  const image = await encoder.evaluate(async (data) => {
    const bitmap = await createImageBitmap(await (await fetch(`data:image/png;base64,${data}`)).blob());
    const canvas = document.createElement("canvas");
    canvas.width = bitmap.width;
    canvas.height = bitmap.height;
    canvas.getContext("2d").drawImage(bitmap, 0, 0);
    return canvas.toDataURL("image/webp", 0.72).split(",")[1];
  }, shot.toString("base64"));
  const bytes = Buffer.from(image, "base64");
  writeFileSync(join(output, `${theme}.webp`), bytes);
  console.log(`${theme} on ${screen}: ${Math.round(bytes.length / 1024)} KB`);
  await context.close();
}

const queue = [...chosen];
const failures = [];
await Promise.all(Array.from({ length: 4 }, async () => {
  for (let next = queue.shift(); next; next = queue.shift()) {
    await take(next).catch((error) => failures.push(`${next.theme}: ${error.message}`));
  }
}));
await browser.close();
close();
if (failures.length > 0) throw new Error(failures.join("\n"));
