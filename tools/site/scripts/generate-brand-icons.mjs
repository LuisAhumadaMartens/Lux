import { mkdir, readFile, writeFile } from 'node:fs/promises';
import { dirname, join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { chromium } from 'playwright';

const brand = new URL('../../../design/brand/', import.meta.url);
const background = '#10131A';
const info = { author: 'xcode', version: 1 };
const mark = await readFile(new URL('lux-mark.svg', brand), 'utf8');
const outlinedMark = await readFile(new URL('lux-mark-light-outline.svg', brand), 'utf8');
const mono = await readFile(new URL('lux-mark-mono.svg', brand), 'utf8');

function icon(svg, width = 690, height = width, plate = 'square', scale = 1) {
  const inset = 24;
  const artwork = svg ? svg.slice(svg.indexOf('>') + 1, svg.lastIndexOf('</svg>')) : '';
  const markPosition = `translate(${width / 2} ${height / 2}) scale(${height * scale / 690}) translate(-483.5 -498)`;
  const rectangle = plate === 'mac'
    ? `<rect x="${inset}" y="${inset}" width="${width - 2 * inset}" height="${height - 2 * inset}" rx="145" fill="${background}"/>`
    : `<rect width="${width}" height="${height}" fill="${background}"/>`;
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${width} ${height}">${plate === 'none' ? '' : rectangle}<g transform="${markPosition}">${artwork}</g></svg>`;
}

async function output(root, name, data) {
  const path = join(root, name);
  await mkdir(dirname(path), { recursive: true });
  await writeFile(path, data);
}

function json(root, name, data) {
  return output(root, name, JSON.stringify(data, null, 2) + '\n');
}

async function withPage(run) {
  const browser = await chromium.launch();
  try {
    return await run(await browser.newPage());
  } finally {
    await browser.close();
  }
}

async function png(page, svg, width, height = width, opaque = false) {
  await page.setViewportSize({ width, height });
  await page.setContent(`<style>body{margin:0}img{display:block;width:100vw;height:100vh}</style>
    <img src="data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}" alt="">`);
  await page.locator('img').evaluate(image => image.decode());
  return page.screenshot({ omitBackground: !opaque });
}

async function webIcons(page, root) {
  const icons = [
    { src: 'icon-192.png', sizes: '192x192', type: 'image/png', purpose: 'any' },
    { src: 'icon-512.png', sizes: '512x512', type: 'image/png', purpose: 'any' },
    { src: 'icon-maskable-512.png', sizes: '512x512', type: 'image/png', purpose: 'maskable' },
  ];
  for (const { src, sizes, purpose } of icons) {
    const size = Number(sizes.split('x')[0]);
    const scale = purpose === 'maskable' ? 0.85 : 1;
    await output(root, src, await png(page, icon(mark, 690, 690, 'square', scale), size, size, true));
  }
  await output(root, 'apple-touch-icon.png', await png(page, icon(mark), 180, 180, true));
  await json(root, 'manifest.webmanifest', {
    name: 'Lux', short_name: 'Lux', start_url: './', scope: './',
    display: 'standalone', background_color: background, theme_color: background, icons,
  });
}

export function generateWebIcons(root) {
  return withPage(page => webIcons(page, root));
}

async function appleIcons(page, root) {
  const ios = join(root, 'ios/Assets.xcassets');
  const mac = join(root, 'macos/Assets.xcassets');
  await json(ios, 'Contents.json', { info });
  await json(mac, 'Contents.json', { info });
  await output(ios, 'AppIcon.appiconset/icon-1024.png', await png(page, icon(mark), 1024, 1024, true));
  await json(ios, 'AppIcon.appiconset/Contents.json', {
    images: [{ idiom: 'universal', platform: 'ios', size: '1024x1024', filename: 'icon-1024.png' }], info,
  });
  const images = [];
  for (const size of [16, 32, 128, 256, 512]) {
    for (const scale of [1, 2]) {
      const pixels = size * scale;
      const filename = `icon-${size}@${scale}x.png`;
      await output(mac, `AppIcon.appiconset/${filename}`, await png(page, icon(mark, 690, 690, 'mac'), pixels));
      images.push({ idiom: 'mac', size: `${size}x${size}`, scale: `${scale}x`, filename });
    }
  }
  await json(mac, 'AppIcon.appiconset/Contents.json', { images, info });
}

async function tvImages(page, root, sizes, svg, opaque) {
  const images = [];
  for (const [width, height, scale] of sizes) {
    const filename = `image@${scale}x.png`;
    await output(root, filename, await png(page, svg, width, height, opaque));
    images.push({ idiom: 'tv', scale: `${scale}x`, filename });
  }
  await json(root, 'Contents.json', { images, info });
}

async function tvIcons(page, root) {
  const catalog = join(root, 'tvos/Assets.xcassets');
  const brandAssets = join(catalog, 'App Icon & Top Shelf Image.brandassets');
  await json(catalog, 'Contents.json', { info });
  const assets = [];
  for (const [name, width, height, sizes] of [
    ['App Icon', 400, 240, [[400, 240, 1], [800, 480, 2]]],
    ['App Icon - App Store', 1280, 768, [[1280, 768, 1]]],
  ]) {
    const filename = name + '.imagestack';
    const layers = ['Foreground', 'Background'];
    const stack = join(brandAssets, filename);
    await json(stack, 'Contents.json', { layers: layers.map(layer => ({ filename: layer + '.imagestacklayer' })), info });
    for (const layer of layers) {
      const folder = join(stack, layer + '.imagestacklayer');
      const front = layer === 'Foreground';
      await json(folder, 'Contents.json', { info });
      await tvImages(page, join(folder, 'Content.imageset'), sizes,
        icon(front ? mark : null, width, height, front ? 'none' : 'square'), !front);
    }
    assets.push({ idiom: 'tv', role: 'primary-app-icon', size: `${width}x${height}`, filename });
  }
  for (const [width, role] of [[1920, 'top-shelf-image'], [2320, 'top-shelf-image-wide']]) {
    const filename = role + '.imageset';
    await tvImages(page, join(brandAssets, filename), [[width, 720, 1], [width * 2, 1440, 2]],
      icon(mark, width, 720), true);
    assets.push({ idiom: 'tv', role, size: `${width}x720`, filename });
  }
  await json(brandAssets, 'Contents.json', { assets, info });
}

async function androidVector(page, svg) {
  const paths = await page.evaluate(svg => {
    const doc = new DOMParser().parseFromString(svg, 'image/svg+xml');
    return [...doc.querySelectorAll('polygon')].map(polygon => {
      const attr = name => polygon.getAttribute(name) ?? polygon.parentElement.getAttribute(name);
      const points = attr('points').split(/\s+/);
      const path = 'M' + points.join(' L') + ' Z';
      const fill = `android:fillColor="${attr('fill')}"`;
      const stroke = attr('stroke')
        ? ` android:strokeColor="${attr('stroke')}" android:strokeWidth="${attr('stroke-width')}" android:strokeLineJoin="round"`
        : '';
      return `    <path android:pathData="${path}" ${fill}${stroke}/>`;
    });
  }, svg);
  return `<vector xmlns:android="http://schemas.android.com/apk/res/android"
    android:width="108dp" android:height="108dp" android:viewportWidth="108" android:viewportHeight="108">
  <group android:pivotX="483.5" android:pivotY="498" android:scaleX="0.10" android:scaleY="0.10"
      android:translateX="-429.5" android:translateY="-444">
${paths.join('\n')}
  </group>
</vector>
`;
}

async function androidIcons(page, root) {
  const res = join(root, 'android/res');
  const listingIcon = await page.evaluate(async svg => {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 512;
    const image = new Image();
    image.src = `data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}`;
    await image.decode();
    canvas.getContext('2d').drawImage(image, 0, 0, canvas.width, canvas.height);
    return canvas.toDataURL('image/png').split(',')[1];
  }, icon(mark));
  await output(root, 'android/play-store-icon.png', Buffer.from(listingIcon, 'base64'));
  await output(res, 'drawable/lux_foreground.xml', await androidVector(page, mark));
  await output(res, 'drawable/lux_monochrome.xml', await androidVector(page, mono));
  await output(res, 'values/lux_icon.xml', `<resources><color name="lux_icon_background">${background}</color></resources>\n`);
  for (const api of [26, 33]) {
    const monochrome = api === 33 ? '\n  <monochrome android:drawable="@drawable/lux_monochrome"/>' : '';
    await output(res, `mipmap-anydpi-v${api}/ic_launcher.xml`, `<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
  <background android:drawable="@color/lux_icon_background"/>
  <foreground android:drawable="@drawable/lux_foreground"/>${monochrome}
</adaptive-icon>
`);
  }
}

function ico(images) {
  const header = Buffer.alloc(6 + images.length * 16);
  header.writeUInt16LE(1, 2);
  header.writeUInt16LE(images.length, 4);
  let offset = header.length;
  for (const [index, { size, data }] of images.entries()) {
    const entry = 6 + index * 16;
    header[entry] = header[entry + 1] = size === 256 ? 0 : size;
    header.writeUInt16LE(1, entry + 4);
    header.writeUInt16LE(32, entry + 6);
    header.writeUInt32LE(data.length, entry + 8);
    header.writeUInt32LE(offset, entry + 12);
    offset += data.length;
  }
  return Buffer.concat([header, ...images.map(({ data }) => data)]);
}

async function desktopIcons(page, root) {
  const images = [];
  for (const size of [16, 24, 32, 48, 64, 128, 256, 512]) {
    const data = await png(page, outlinedMark, size);
    await output(root, `linux/hicolor/${size}x${size}/apps/lux.png`, data);
    if (size <= 256) {
      images.push({ size, data });
    }
  }
  await output(root, 'windows/lux.ico', ico(images));
}

async function compareOriginals(page, directory) {
  let changed = false;
  for (const variant of ['prism', 'deep', 'flat', 'wireframe']) {
    const name = `lux-cat-${variant}.svg`;
    const original = await readFile(join(directory, name), 'utf8');
    const cleaned = await readFile(new URL(name, brand), 'utf8');
    for (const size of [1024, 64]) {
      const same = (await png(page, original, size)).equals(await png(page, cleaned, size));
      console.log(`${name} at ${size} px: ${same ? 'pixel-identical' : 'render differs'}`);
      changed ||= !same;
    }
  }
  if (changed) {
    throw new Error('The cleaned vectors changed the rendered artwork');
  }
}

async function main() {
  const { values } = parseArgs({ options: {
    output: { type: 'string' },
    'original-dir': { type: 'string' },
  } });
  if (!values.output && !values['original-dir']) {
    throw new Error('Specify --output for icon generation or --original-dir for comparison');
  }
  await withPage(async page => {
    if (values['original-dir']) {
      await compareOriginals(page, values['original-dir']);
    }
    if (values.output) {
      const root = resolve(values.output);
      await appleIcons(page, root);
      await tvIcons(page, root);
      await androidIcons(page, root);
      await desktopIcons(page, root);
      await webIcons(page, join(root, 'web'));
      await output(root, 'web/favicon.svg', outlinedMark);
    }
  });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  await main();
}
