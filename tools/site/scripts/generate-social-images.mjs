import { mkdir, readFile, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { languages, translator } from '../src/website/languages.mjs';
import { socialCards, socialImageFile, socialImageSize } from '../src/website/metadata.mjs';
import { preRelease, siteUrl } from '../src/site.mjs';
import { withPage } from './generate-brand-icons.mjs';

const assets = new URL('../public/', import.meta.url);
const pictures = { home: ['dawn'], demo: ['lantern'], themes: ['dawn', 'beam', 'lantern', 'spectrum'], docs: [] };
const cats = { home: 'perch', demo: 'sphinx', themes: 'walk', docs: 'perch' };
const sample = `<span>&lt;lux-player</span>
  <b>src</b>="film.m3u8"
  <b>controls</b><span>&gt;
&lt;/lux-player&gt;</span>`;

async function dataUrl(path, type) {
  const data = await readFile(new URL(path, assets));
  return `data:${type};base64,${data.toString('base64')}`;
}

function card({ font, logo, cat, screens, kind, tag, headline, line, badge }) {
  return `<!doctype html><html lang="${tag}"><style>
    @font-face { font-family: "Open Sans"; src: url(${font}); font-weight: 300 800; font-stretch: 75% 100%; }
    * { box-sizing: border-box; margin: 0; }
    body { width: ${socialImageSize.width}px; height: ${socialImageSize.height}px; overflow: hidden; position: relative;
      color: white; font: 400 27px/1.45 "Open Sans"; background: #070b14; }
    body::before { content: ""; position: absolute; inset: 0;
      background: radial-gradient(ellipse 620px 480px at 78% 52%, #1a4fd066, transparent), radial-gradient(ellipse 420px 340px at 96% 20%, #7b3fe04d, transparent); }
    body::after { content: ""; position: absolute; inset: 0; mask: linear-gradient(90deg, #000, transparent 55%);
      background: radial-gradient(circle, #2f8fff59 1.6px, transparent 2px) 10px 10px/27px 27px; }
    main { position: absolute; z-index: 2; inset: 0 auto 0 64px; width: 500px; display: flex; flex-direction: column; justify-content: center; }
    .logo { height: 76px; align-self: flex-start; margin-bottom: 34px; }
    h1 { font-size: ${headline.length > 30 ? 54 : 64}px; line-height: 1.12; font-weight: 700; letter-spacing: -.02em; text-wrap: balance; }
    p { margin-top: 22px; color: #b3bfd4; }
    footer { display: flex; align-items: center; gap: 18px; margin-top: 34px; font-weight: 600; }
    footer span { padding: 5px 16px; border-radius: 99px; background: #0058e0; font-size: 21px; }
    .stage { position: absolute; z-index: 1; left: 624px; top: 128px; width: 660px; height: 412px; }
    .screen { position: absolute; inset: 0; border: 9px solid #111a2b; outline: 1px solid #2b3a55; border-radius: 26px; overflow: hidden; background: #0c1424; box-shadow: 0 30px 80px #000a; }
    .screen img { width: 100%; height: 100%; object-fit: cover; display: block; }
    .themes .stage { display: grid; grid-template: 1fr 1fr / 1fr 1fr; gap: 20px; left: 584px; width: 720px; height: 440px; }
    .themes .screen { position: static; border-width: 6px; border-radius: 20px; }
    .cat { position: absolute; height: 118px; left: 40px; top: -113px; z-index: 3; }
    pre { padding: 62px 44px; font: 600 33px/1.75 ui-monospace, Menlo, monospace; color: #9fe0b5; }
    pre span { color: #6fb6ff; } pre b { color: #d6b3ff; font-weight: 600; }
  </style><body class="${kind}">
    <main><img class="logo" src="${logo}" alt=""><h1>${headline}</h1><p>${line}</p>
      <footer>${siteUrl.host}${badge ? `<span>${badge}</span>` : ''}</footer></main>
    <div class="stage">
      ${screens.map((source) => `<div class="screen"><img src="${source}" alt=""></div>`).join('') || `<div class="screen"><pre>${sample}</pre></div>`}
      <img class="cat" src="${cat}" alt="">
    </div>
  </body></html>`;
}

export async function generateSocialImages(root) {
  const font = await dataUrl('fonts/open-sans/OpenSans.ttf', 'font/ttf');
  const logo = await dataUrl('brand/lux-on-dark.svg', 'image/svg+xml');
  await withPage(async (page) => {
    await page.setViewportSize(socialImageSize);
    for (const [kind, { headline, line }] of Object.entries(socialCards)) {
      const cat = await dataUrl(`brand/cat-${cats[kind]}.svg`, 'image/svg+xml');
      const screens = await Promise.all(pictures[kind].map((name) => dataUrl(`themes/${name}.webp`, 'image/webp')));
      for (const { id, tag } of languages) {
        const t = translator(id);
        await page.setContent(card({ font, logo, cat, screens, kind, tag, headline: t(headline), line: t(line), badge: preRelease && t('Pre-release') }));
        await page.evaluate(async () => {
          await document.fonts.ready;
          await Promise.all([...document.images].map((image) => image.decode()));
        });
        const path = join(root, socialImageFile(id, kind));
        await mkdir(dirname(path), { recursive: true });
        await writeFile(path, await page.screenshot({ type: 'jpeg', quality: 86 }));
      }
    }
  });
}
