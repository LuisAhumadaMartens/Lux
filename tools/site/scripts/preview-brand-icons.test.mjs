import assert from 'node:assert/strict';
import { access, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';

import { androidIcons, withPage } from './generate-brand-icons.mjs';
import {
  androidPreview, applePreviews, cutOutPlay, exportArguments, launcherIcon, looks, parseVector,
  platforms, renditions, sizes, withGlass,
} from './preview-brand-icons.mjs';

const pixel = Buffer.from(
  'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==',
  'base64');

async function temporaryDirectory(t) {
  const directory = await mkdtemp(join(tmpdir(), 'lux-icon-preview-test-'));
  t.after(() => rm(directory, { recursive: true, force: true }));
  return directory;
}

function isPng(data) {
  return data.toString('hex', 0, 8) === '89504e470d0a1a0a';
}

test('switch the glass effect on every layer without changing the source document', async () => {
  const icon = JSON.parse(await readFile(new URL('../../../brand/AppIcon.icon/icon.json', import.meta.url)));
  const original = structuredClone(icon);
  const glass = withGlass(icon, true).groups.flatMap(group => group.layers);
  assert.ok(glass.length >= 2);
  assert.ok(glass.every(layer => layer.glass === true));
  assert.ok(withGlass(icon, false).groups.flatMap(group => group.layers).every(layer => layer.glass === false));
  assert.deepEqual(icon, original);
});

test('pass a tint to the tinted renditions only', () => {
  for (const rendition of renditions) {
    const args = exportArguments({ document: 'a.icon', file: 'a.png', platform: 'iOS', rendition, size: 64 });
    assert.equal(args[0], 'a.icon');
    assert.equal(args[args.indexOf('--rendition') + 1], rendition);
    assert.equal(args[args.indexOf('--width') + 1], '64');
    assert.equal(args.includes('--tint-color'), rendition.startsWith('Tinted'), rendition);
  }
});

test('convert the vector drawable group and remove only the play triangle', () => {
  const vector = parseVector(`<vector>
  <group android:pivotX="10" android:pivotY="20" android:scaleX="0.5" android:scaleY="0.5"
      android:translateX="1" android:translateY="2">
    <path android:pathData="M0,0 L4,0 L4,4 L0,4 Z" android:fillColor="#FFFFFF"/>
    <path android:pathData="M1,1 L3,2 L1,3 Z" android:fillColor="#FFFFFF"/>
  </group>
</vector>`);
  assert.equal(vector.transform, 'translate(11 22) scale(0.5 0.5) translate(-10 -20)');
  assert.deepEqual(cutOutPlay(vector).paths.map(path => path.pathData), ['M0,0 L4,0 L4,4 L0,4 Z']);
  assert.throws(() => cutOutPlay(cutOutPlay(vector)), /exactly one triangular play path/);
  assert.throws(() => parseVector('<vector><path android:pathData="M0,0 Z"/></vector>'), /one group of paths/);
});

test('render the launcher shapes from the generated Android resources', async t => {
  const directory = await temporaryDirectory(t);
  await withPage(async page => {
    await androidPreview(page, directory);
    assert.ok(isPng(await readFile(join(directory, 'android-launcher.png'))));

    await androidIcons(page, directory);
    const read = async name => parseVector(await readFile(join(directory, 'android/res/drawable', name), 'utf8'));
    const mono = await read('lux_monochrome.xml');
    const centreOfPlay = async (vector, tint) => {
      const svg = launcherIcon({ vector, tint, background: '#000000', mask: 'Round' });
      return page.evaluate(async source => {
        const image = new Image();
        image.src = source;
        await image.decode();
        const canvas = document.createElement('canvas');
        canvas.width = canvas.height = 256;
        const context = canvas.getContext('2d');
        context.drawImage(image, 0, 0, 256, 256);
        return [...context.getImageData(131, 129, 1, 1).data];
      }, 'data:image/svg+xml;charset=utf-8,' + encodeURIComponent(svg));
    };
    assert.deepEqual(await centreOfPlay(await read('lux_foreground.xml')), [255, 255, 255, 255]);
    assert.deepEqual(await centreOfPlay(cutOutPlay(mono), '#FF0000'), [0, 0, 0, 255]);
  });
});

test('export every look, platform, rendition and size for the Apple sheets', async t => {
  const directory = await temporaryDirectory(t);
  const requests = [];
  await withPage(page => applePreviews(page, directory, async request => {
    const icon = JSON.parse(await readFile(join(request.document, 'icon.json')));
    const glass = [...new Set(icon.groups.flatMap(group => group.layers).map(layer => layer.glass))];
    assert.equal(glass.length, 1);
    requests.push({ ...request, glass: glass[0] });
    await writeFile(request.file, pixel);
  }));
  assert.equal(requests.length, looks.length * (platforms.length * renditions.length + sizes.length));
  for (const platform of platforms) {
    for (const glass of [false, true]) {
      const found = requests.filter(request =>
        request.platform === platform && request.glass === glass && request.size === 256);
      assert.deepEqual(found.map(request => request.rendition), renditions);
    }
    assert.ok(isPng(await readFile(join(directory, `apple-${platform.toLowerCase()}.png`))));
  }
  assert.deepEqual(requests.filter(request => request.size !== 256).map(request => request.size),
    [...sizes, ...sizes]);
  assert.ok(isPng(await readFile(join(directory, 'apple-sizes.png'))));
  await assert.rejects(access(requests[0].document), { code: 'ENOENT' });
});
