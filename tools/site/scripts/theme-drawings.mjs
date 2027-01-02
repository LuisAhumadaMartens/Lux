import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright";
import { languages } from "../src/website/languages.mjs";
import { websiteThemes } from "../src/website/themes.mjs";
import { openSite } from "./site-under-test.mjs";

const [site] = process.argv.slice(2);
if (!site) throw new Error("usage: node scripts/theme-drawings.mjs <folder of the built site, or its address>");
const { origin, folder, allowFilms, close } = await openSite(site);
const file = (path) => fileURLToPath(new URL(path, import.meta.url));
const source = readFileSync(file("./theme-preview-player.mjs"), "utf8");
const widths = { controls: 480, settings: 480, statistics: 560, ad: 480, ended: 480, loading: 480, error: 480 };
const moments = Object.keys(widths);
const browser = await chromium.launch();
setTimeout(() => {
  throw new Error("drawing the themes took longer than three minutes");
}, 180_000).unref();

async function draw({ id, tag }) {
  const page = await (await browser.newContext({ viewport: { width: 1400, height: 900 }, reducedMotion: "reduce" })).newPage();
  page.on("pageerror", (error) => console.error(id, error.message));
  await allowFilms(page.context());
  await page.route("**/demo/theme-preview-player.mjs", (route) => route.fulfill({ body: source, contentType: "text/javascript" }));
  await page.goto(`${origin}demo/?preset=golden-gate-hls`);
  await page.locator("html[data-demo=ready]").waitFor();
  await page.evaluate(async (tag) => {
    document.documentElement.lang = tag;
    const { player } = document.querySelector("#player");
    player.muted = true;
    player.play().catch(() => {});
    while (player.currentTime < 9) await new Promise((resolve) => setTimeout(resolve, 50));
    player.pause();
  }, tag);
  const drawn = {};
  for (const moment of moments) {
    drawn[moment] = await page.evaluate(async ([moment, width]) => {
      const { ThemePreviews } = await import(new URL("../demo/theme-preview-player.mjs", document.querySelector("script[src$='demo/boot.mjs']").src).href);
      const ids = [...document.querySelectorAll("#theme-list button")].map((button) => button.dataset.theme);
      const stage = document.createElement("div");
      stage.style.cssText = "position:fixed;inset:0;z-index:9;display:grid;grid-template-columns:repeat(6,200px);overflow:hidden";
      document.body.append(stage);
      const previews = new ThemePreviews(document.querySelector("#player"));
      const hosts = ids.map((id) => {
        const host = document.createElement("div");
        host.className = "preview";
        stage.append(host);
        previews.show(host, id, moment, width);
        return host;
      });
      await new Promise((resolve) => setTimeout(resolve, 2500));
      const base = new Set();
      const keep = (rules, root) => [...rules].map((rule) => {
        if (rule instanceof CSSKeyframesRule) return "";
        if (rule.selectorText !== undefined) {
          const plain = rule.selectorText.replace(/::?(?:before|after|backdrop|placeholder|-webkit-[\w-]+|-moz-[\w-]+)/g, "");
          try {
            return /:host/.test(plain) || root.querySelector(plain) ? rule.cssText : "";
          } catch {
            return "";
          }
        }
        if (rule.cssRules === undefined) return rule.cssText;
        const inner = keep(rule.cssRules, root).join("");
        return inner && `${rule.cssText.slice(0, rule.cssText.indexOf("{"))}{${inner}}`;
      }).filter(Boolean);
      const pieceOf = (root, frame) => {
        const menu = root.querySelector(".menu");
        const box = menu.getBoundingClientRect();
        const whole = box.width >= frame.width - 1;
        let [left, top, right] = [box.left, box.top, box.right];
        if (whole) {
          const words = document.createTreeWalker(menu, NodeFilter.SHOW_TEXT);
          const boxes = [];
          while (words.nextNode()) {
            const range = document.createRange();
            range.selectNodeContents(words.currentNode);
            const word = range.getBoundingClientRect();
            if (words.currentNode.data.trim() && word.width > 0) boxes.push(word);
          }
          left = Math.min(...boxes.map((word) => word.left)) - 12 * frame.width / width;
          top = Math.min(...boxes.map((word) => word.top)) - 8 * frame.width / width;
          right = Math.max(...boxes.map((word) => word.right)) + 12 * frame.width / width;
        }
        const at = (length) => Math.round(length * width / frame.width);
        return { x: at(left - frame.left), y: at(top - frame.top), width: at(right - left), whole };
      };
      const drawings = [];
      hosts.forEach((host, index) => {
        const element = host.querySelector("lux-player");
        const root = element.shadowRoot;
        for (const rule of keep(root.adoptedStyleSheets[0].cssRules, root)) base.add(rule);
        let css = root.adoptedStyleSheets.slice(1).flatMap((sheet) => [...sheet.cssRules].map((rule) => rule.cssText)).join("");
        const copy = document.createElement("div");
        copy.append(...[...root.childNodes].map((node) => node.cloneNode(true)));
        for (const node of copy.querySelectorAll("video, canvas, slot, script, link, .bottom-shade, [hidden]")) node.remove();
        let count = 0;
        for (const node of copy.querySelectorAll("[style]")) {
          const rules = [...node.style].map((name) => `${name}:${node.style.getPropertyValue(name)}!important`);
          node.removeAttribute("style");
          if (rules.length === 0) continue;
          count += 1;
          node.dataset.s = String(count);
          css += `[data-s="${count}"]{${rules.join(";")}}`;
        }
        for (const node of copy.querySelectorAll("*")) {
          for (const name of node.getAttributeNames()) if (/^(?:aria-label|aria-describedby|aria-controls|on|tabindex$|id$|title$)/.test(name)) node.removeAttribute(name);
        }
        drawings.push([ids[index], copy.innerHTML, css, moment === "settings" ? pieceOf(root, element.getBoundingClientRect()) : undefined]);
        previews.hide(host);
      });
      stage.remove();
      const shared = [...base].join("\n");
      const themes = Object.fromEntries(drawings.map(([id, html, css, piece]) => {
        const set = new Map([...css.matchAll(/(--[\w-]+):((?:[^;{}()]|\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\))*)/g)].map(([, name, value]) => [name, value]));
        const used = new Set();
        const follow = (text) => {
          for (const [name] of text.matchAll(/--[\w-]+/g)) {
            if (used.has(name)) continue;
            used.add(name);
            if (set.has(name)) follow(set.get(name));
          }
        };
        follow(shared.replace(/--[\w-]+\s*:/g, ":"));
        follow(css.replace(/--[\w-]+:(?:[^;{}()]|\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\))*/g, ""));
        const pruned = css.replace(/(--[\w-]+):(?:[^;{}()]|\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\))*;?/g, (whole, name) => used.has(name) ? whole : "");
        return [id, { html, css: pruned, piece }];
      }));
      return { base: [...base], themes };
    }, [moment, widths[moment]]);
  }
  await page.close();
  return { id, drawn };
}

const results = await Promise.all(languages.map(draw));
await browser.close();
close();
const offered = websiteThemes().map(({ id }) => id);
const output = join(folder, "themes/drawn/");
mkdirSync(output, { recursive: true });
for (const { id, drawn } of results) {
  for (const [moment, { base, themes }] of Object.entries(drawn)) {
    const missing = offered.filter((theme) => !themes[theme]?.html);
    if (missing.length > 0) throw new Error(`${moment} in ${id} has no drawing of ${missing.join(", ")}`);
    writeFileSync(`${output}${moment}.${id}.json`, `${JSON.stringify({ width: widths[moment], css: base.join("\n"), themes }).replaceAll(origin, "{site}/")}\n`);
  }
}
console.log(`Drew ${offered.length} themes in ${moments.length} moments and ${results.length} languages.`);
