import { mkdir, readFile, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { languages, translator } from '../src/website/languages.mjs';
import { socialImageFile, socialImageSize } from '../src/website/metadata.mjs';
import { siteUrl } from '../src/site.mjs';
import { withPage } from './generate-brand-icons.mjs';

const assets = new URL('../public/', import.meta.url);
const cats = ['perch', 'sphinx', 'walk'];

async function dataUrl(path, type) {
  const data = await readFile(new URL(path, assets));
  return `data:${type};base64,${data.toString('base64')}`;
}

function card({ font, logo, artwork, tag, tagline }) {
  return `<!doctype html><html lang="${tag}"><style>
    @font-face { font-family: "Open Sans"; src: url(${font}); font-weight: 300 800; }
    body { margin: 0; width: ${socialImageSize.width}px; height: ${socialImageSize.height}px; overflow: hidden;
      display: flex; flex-direction: column; align-items: center; justify-content: space-between;
      background: #10131A; color: #FFFFFF; font: 400 26px "Open Sans"; }
    .logo { height: 250px; margin-top: 36px; }
    h1 { margin: 0; font-size: 46px; font-weight: 600; }
    .cats { display: flex; align-items: flex-end; gap: 72px; height: 150px; }
    .cats img { max-height: 150px; max-width: 190px; }
    p { margin: 0 0 24px; color: #8FB8FF; }
  </style><body>
    <img class="logo" src="${logo}" alt="">
    <h1>${tagline}</h1>
    <div class="cats">${artwork.map((source) => `<img src="${source}" alt="">`).join('')}</div>
    <p>${siteUrl.host}</p>
  </body></html>`;
}

export async function generateSocialImages(root) {
  const font = await dataUrl('fonts/open-sans/OpenSans.ttf', 'font/ttf');
  const logo = await dataUrl('brand/lux-on-dark.svg', 'image/svg+xml');
  const artwork = await Promise.all(cats.map((cat) => dataUrl(`brand/cat-${cat}.svg`, 'image/svg+xml')));
  await withPage(async (page) => {
    await page.setViewportSize(socialImageSize);
    for (const { id, tag } of languages) {
      const tagline = translator(id)('Open-source video player');
      await page.setContent(card({ font, logo, artwork, tag, tagline }));
      await page.evaluate(async () => {
        await document.fonts.ready;
        await Promise.all([...document.images].map((image) => image.decode()));
      });
      const path = join(root, socialImageFile(id));
      await mkdir(dirname(path), { recursive: true });
      await writeFile(path, await page.screenshot());
    }
  });
}
