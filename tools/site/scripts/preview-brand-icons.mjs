import { execFile } from 'node:child_process';
import { access, cp, mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs, promisify } from 'node:util';

import { androidIcons, withPage } from './generate-brand-icons.mjs';

const run = promisify(execFile);
const iconDocument = new URL('../../../brand/AppIcon.icon/', import.meta.url);

export const looks = [
  { name: 'Regular', glass: false },
  { name: 'Liquid Glass', glass: true },
];
export const platforms = ['iOS', 'macOS'];
export const renditions = ['Default', 'Dark', 'TintedLight', 'TintedDark', 'ClearLight', 'ClearDark'];
export const sizes = [512, 180, 64, 32, 16];

const themes = [
  { name: 'Themed, light', background: '#D3E3FD', tint: '#0B57D0' },
  { name: 'Themed, dark', background: '#1F3760', tint: '#D3E3FD' },
];

export function withGlass(icon, glass) {
  const copy = structuredClone(icon);
  for (const layer of copy.groups.flatMap(group => group.layers)) {
    layer.glass = glass;
  }
  return copy;
}

export function exportArguments({ document, file, platform, rendition, size }) {
  const tint = rendition.startsWith('Tinted') ? ['--tint-color', '0.25', '--tint-strength', '0.75'] : [];
  return [document, '--export-image', '--output-file', file, '--platform', platform,
    '--rendition', rendition, '--width', String(size), '--height', String(size), '--scale', '1', ...tint];
}

function attributes(element) {
  return Object.fromEntries([...element.matchAll(/android:(\w+)="([^"]*)"/g)]
    .map(([, name, value]) => [name, value]));
}

export function parseVector(xml) {
  const group = xml.match(/<group\b[^>]*>/);
  const paths = [...xml.matchAll(/<path\b[^>]*\/>/g)].map(([element]) => attributes(element));
  if (!group || paths.length === 0) {
    throw new Error('Expected a vector drawable with one group of paths');
  }
  const { pivotX, pivotY, scaleX, scaleY, translateX, translateY } = attributes(group[0]);
  const transform = `translate(${Number(translateX) + Number(pivotX)} ${Number(translateY) + Number(pivotY)}) `
    + `scale(${scaleX} ${scaleY}) translate(${-pivotX} ${-pivotY})`;
  return { transform, paths };
}

export function cutOutPlay({ transform, paths }) {
  const kept = paths.filter(({ pathData }) => pathData.split('L').length !== 3);
  if (kept.length !== paths.length - 1) {
    throw new Error('Expected exactly one triangular play path');
  }
  return { transform, paths: kept };
}

function vectorMarkup({ transform, paths }, tint) {
  const body = paths.map(({ pathData, fillColor, strokeColor, strokeWidth, strokeLineJoin }) => {
    const stroke = strokeColor
      ? ` stroke="${tint ?? strokeColor}" stroke-width="${strokeWidth}" stroke-linejoin="${strokeLineJoin}"`
      : '';
    return `<path d="${pathData}" fill="${tint ?? fillColor}"${stroke}/>`;
  });
  return `<g transform="${transform}">${body.join('')}</g>`;
}

function squircle() {
  const axis = value => (54 + 36 * Math.sign(value) * Math.sqrt(Math.abs(value))).toFixed(3);
  const points = Array.from({ length: 128 }, (_, index) => {
    const angle = index / 128 * 2 * Math.PI;
    return `${axis(Math.cos(angle))},${axis(Math.sin(angle))}`;
  });
  return `<path d="M${points.join(' L')} Z"/>`;
}

const masks = {
  Round: '<circle cx="54" cy="54" r="36"/>',
  Squircle: squircle(),
};

export function launcherIcon({ vector, background, tint, mask }) {
  return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="18 18 72 72">'
    + `<clipPath id="mask">${masks[mask]}</clipPath><g clip-path="url(#mask)">`
    + `<rect width="108" height="108" fill="${background}"/>${vectorMarkup(vector, tint)}</g></svg>`;
}

async function sheet(page, columns, rows) {
  const heading = columns.map(column => `<th>${column}</th>`).join('');
  const body = rows.map(({ label, cells }) => `<tr><th>${label}</th>${cells.map(({ source, size }) =>
    `<td><img src="${source}" width="${size}" height="${size}" alt=""></td>`).join('')}</tr>`).join('');
  await page.setContent(`<style>
    body{margin:0;width:max-content;font:16px system-ui,sans-serif;color:#fff}
    table{padding:16px;border-spacing:20px;background:linear-gradient(135deg,#4a5568,#a0aec0)}
    th{font-weight:600;text-shadow:0 1px 3px #000;white-space:nowrap}
    td{text-align:center;vertical-align:middle}
    img{display:inline-block}
  </style><table><tr><th></th>${heading}</tr>${body}</table>`);
  await page.evaluate(() => Promise.all([...document.images].map(image => image.decode())));
  return page.locator('table').screenshot();
}

export async function applePreviews(page, output, exportImage) {
  const work = await mkdtemp(join(tmpdir(), 'lux-icon-preview-'));
  try {
    const icon = JSON.parse(await readFile(new URL('icon.json', iconDocument)));
    const documents = [];
    for (const [index, look] of looks.entries()) {
      const document = join(work, `look-${index}.icon`);
      await cp(iconDocument, document, { recursive: true });
      await writeFile(join(document, 'icon.json'), JSON.stringify(withGlass(icon, look.glass), null, 2) + '\n');
      documents.push({ ...look, document });
    }
    let renders = 0;
    const render = async (document, platform, rendition, size) => {
      const file = join(work, `render-${renders++}.png`);
      await exportImage({ document, file, platform, rendition, size });
      return { source: 'data:image/png;base64,' + (await readFile(file)).toString('base64'), size };
    };
    for (const platform of platforms) {
      const rows = [];
      for (const { name, document } of documents) {
        const cells = [];
        for (const rendition of renditions) {
          cells.push(await render(document, platform, rendition, 256));
        }
        rows.push({ label: name, cells });
      }
      await writeFile(join(output, `apple-${platform.toLowerCase()}.png`), await sheet(page, renditions, rows));
    }
    const rows = [];
    for (const { name, document } of documents) {
      const cells = [];
      for (const size of sizes) {
        cells.push(await render(document, 'iOS', 'Default', size));
      }
      rows.push({ label: name, cells });
    }
    await writeFile(join(output, 'apple-sizes.png'), await sheet(page, sizes.map(size => `${size} px`), rows));
  } finally {
    await rm(work, { recursive: true, force: true });
  }
}

export async function androidPreview(page, output) {
  const work = await mkdtemp(join(tmpdir(), 'lux-icon-preview-'));
  try {
    await androidIcons(page, work);
    const read = name => readFile(join(work, 'android/res', name), 'utf8');
    const background = (await read('values/lux_icon.xml')).match(/#[0-9A-F]{6}/)[0];
    const colour = parseVector(await read('drawable/lux_foreground.xml'));
    const mono = parseVector(await read('drawable/lux_monochrome.xml'));
    const variants = [
      { label: 'Colour', vector: colour, background },
      ...themes.map(theme => ({ ...theme, label: theme.name, vector: mono })),
      ...themes.map(theme => ({ ...theme, label: `${theme.name}, cut-out proposal`, vector: cutOutPlay(mono) })),
    ];
    const columns = Object.keys(masks).flatMap(mask => [256, 48].map(size => ({ mask, size })));
    const rows = variants.map(({ label, ...variant }) => ({
      label,
      cells: columns.map(({ mask, size }) => ({
        source: 'data:image/svg+xml;charset=utf-8,' + encodeURIComponent(launcherIcon({ ...variant, mask })),
        size,
      })),
    }));
    await writeFile(join(output, 'android-launcher.png'),
      await sheet(page, columns.map(({ mask, size }) => `${mask}, ${size} px`), rows));
  } finally {
    await rm(work, { recursive: true, force: true });
  }
}

async function findIconComposer() {
  if (process.platform !== 'darwin') {
    return undefined;
  }
  try {
    const { stdout } = await run('xcode-select', ['--print-path']);
    const tool = join(stdout.trim(), '../Applications/Icon Composer.app/Contents/Executables/ictool');
    await access(tool);
    return tool;
  } catch {
    return undefined;
  }
}

async function main() {
  const { values } = parseArgs({ options: { output: { type: 'string' } } });
  if (!values.output) {
    throw new Error('Specify --output for the preview images');
  }
  const output = resolve(values.output);
  await mkdir(output, { recursive: true });
  const tool = await findIconComposer();
  await withPage(async page => {
    await androidPreview(page, output);
    if (tool) {
      await applePreviews(page, output, request => run(tool, exportArguments(request)));
    } else {
      console.log('Skipped the Apple previews: Icon Composer needs macOS with Xcode');
    }
  });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  await main();
}
