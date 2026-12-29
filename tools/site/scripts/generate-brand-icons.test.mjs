import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { promisify } from 'node:util';

function dimensions(data) {
  assert.equal(data.toString('hex', 0, 8), '89504e470d0a1a0a');
  return [data.readUInt32BE(16), data.readUInt32BE(20)];
}

test('generate platform resources from the brand vectors', async t => {
  const directory = await mkdtemp(join(tmpdir(), 'lux-brand-icons-'));
  t.after(() => rm(directory, { recursive: true, force: true }));
  const script = fileURLToPath(new URL('./generate-brand-icons.mjs', import.meta.url));
  await promisify(execFile)(process.execPath, [script, '--output', directory]);
  const read = path => readFile(join(directory, path));
  const readJSON = async path => JSON.parse(await read(path));

  await t.test('publish square web icons with relative manifest URLs', async () => {
    const { scope, start_url, icons } = await readJSON('web/manifest.webmanifest');
    assert.equal(scope, './');
    assert.equal(start_url, './');
    assert.deepEqual(icons.map(icon => icon.purpose), ['any', 'any', 'maskable']);
    for (const icon of icons) {
      assert.match(icon.src, /^icon-[\w-]+\.png$/);
      const image = await read('web/' + icon.src);
      assert.equal(dimensions(image).join('x'), icon.sizes);
      assert.equal(image[25], 2, 'app icons are opaque RGB PNGs');
    }
    assert.deepEqual(dimensions(await read('web/apple-touch-icon.png')), [180, 180]);
  });

  await t.test('export the same adaptive favicon as the site and brand kit', async () => {
    const favicon = await read('web/favicon.svg');
    for (const source of ['../public/favicon.svg', '../public/brand/favicon.svg']) {
      assert.deepEqual(favicon, await readFile(new URL(source, import.meta.url)));
    }
    assert.doesNotMatch(favicon.toString('utf8'), /<(?:circle|ellipse|rect)\b/);
  });

  await t.test('encode a multi-resolution Windows icon from the Linux PNG set', async () => {
    const icon = await read('windows/lux.ico');
    assert.equal(icon.readUInt16LE(2), 1);
    assert.equal(icon.readUInt16LE(4), 7);
    for (const [index, size] of [16, 24, 32, 48, 64, 128, 256].entries()) {
      const entry = 6 + index * 16;
      assert.equal(icon[entry] || 256, size);
      assert.equal(icon[entry + 1] || 256, size);
      const start = icon.readUInt32LE(entry + 12);
      const image = icon.subarray(start, start + icon.readUInt32LE(entry + 8));
      assert.deepEqual(dimensions(image), [size, size]);
      assert.deepEqual(image, await read(`linux/hicolor/${size}x${size}/apps/lux.png`));
    }
  });

  await t.test('embed the 64 px desktop icon PNG in the C++ source data', async () => {
    const source = await read('desktop/window_icon.inc');
    const bytes = Buffer.from([...source.toString().matchAll(/0x([a-f0-9]{2})/g)]
      .map(match => Number.parseInt(match[1], 16)));
    assert.deepEqual(bytes, await read('linux/hicolor/64x64/apps/lux.png'));
    assert.deepEqual(dimensions(bytes), [64, 64]);
  });

  await t.test('generate a 32-bit Google Play listing icon within the size limit', async () => {
    const icon = await read('android/play-store-icon.png');
    assert.deepEqual(dimensions(icon), [512, 512]);
    assert.equal(icon[24], 8);
    assert.equal(icon[25], 6);
    assert.ok(icon.length <= 1024 * 1024);
  });

  await t.test('keep the Android themed layer separate from the API 26 icon', async () => {
    const adaptive = await read('android/res/mipmap-anydpi-v26/ic_launcher.xml');
    const themed = await read('android/res/mipmap-anydpi-v33/ic_launcher.xml');
    const mono = await read('android/res/drawable/lux_monochrome.xml');
    assert.doesNotMatch(String(adaptive), /monochrome/);
    assert.match(String(themed), /<monochrome android:drawable="@drawable\/lux_monochrome"/);
    assert.deepEqual([...new Set(String(mono).match(/#[0-9A-F]{6}/g))], ['#FFFFFF']);
  });

  await t.test('keep both Android layers inside the 66 dp safe circle', async () => {
    for (const name of ['foreground', 'monochrome']) {
      const vector = String(await read(`android/res/drawable/lux_${name}.xml`));
      const group = vector.match(/<group\b[^>]*>/)[0];
      const attribute = name => Number(group.match(new RegExp(`android:${name}="([^"]+)"`))[1]);
      const [pivotX, pivotY, scaleX, scaleY, translateX, translateY] =
        ['pivotX', 'pivotY', 'scaleX', 'scaleY', 'translateX', 'translateY'].map(attribute);
      const paths = [...vector.matchAll(/<path android:pathData="([^"]+)"[^>]*>/g)];
      assert.ok(paths.length > 0);
      const number = String.raw`[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?`;
      const vertex = new RegExp(`^([ML])(${number}),(${number})$`);
      for (const [element, path] of paths) {
        const stroke = Number(element.match(/android:strokeWidth="([^"]+)"/)?.[1] ?? 0);
        const strokeRadius = stroke * Math.max(scaleX, scaleY) / 2;
        const commands = path.split(/\s+/);
        assert.equal(commands.pop(), 'Z', `${name} path must close`);
        assert.ok(commands.length >= 3, `${name} path must have at least three vertices`);
        for (const [index, command] of commands.entries()) {
          const match = command.match(vertex);
          assert.ok(match, `${name} unsupported vertex command ${command}`);
          const [, operation, x, y] = match;
          assert.equal(operation, index === 0 ? 'M' : 'L');
          const dx = (Number(x) - pivotX) * scaleX + pivotX + translateX - 54;
          const dy = (Number(y) - pivotY) * scaleY + pivotY + translateY - 54;
          assert.ok(Math.hypot(dx, dy) + strokeRadius <= 33, `${name} vertex ${x},${y}`);
        }
      }
    }
  });

  await t.test('keep the Apple TV artwork and its opaque backplate in different layers', async () => {
    const catalog = 'tvos/Assets.xcassets/App Icon & Top Shelf Image.brandassets';
    const { assets } = await readJSON(catalog + '/Contents.json');
    assert.deepEqual(assets.map(asset => asset.size), ['400x240', '1280x768', '1920x720', '2320x720']);
    const stack = catalog + '/App Icon.imagestack';
    const { layers } = await readJSON(stack + '/Contents.json');
    assert.deepEqual(layers.map(layer => layer.filename), ['Foreground.imagestacklayer', 'Background.imagestacklayer']);
    for (const [index, layer] of layers.entries()) {
      const svg = (await read(`${stack}/${layer.filename}/Content.imageset/image.svg`)).toString('utf8');
      assert.match(svg, /^<svg [^>]*width="400" height="240" viewBox="0 0 400 240">/);
      assert.equal(svg.includes('<rect '), index === 1);
      assert.equal(svg.includes('<polygon '), index === 0);
    }
  });

  await t.test('publish the shared editable Apple icon with both vector layers', async () => {
    const packagePath = 'apple/AppIcon.icon';
    const iconFile = await read(packagePath + '/icon.json');
    const source = new URL('../../../brand/AppIcon.icon/', import.meta.url);
    assert.deepEqual(iconFile, await readFile(new URL('icon.json', source)));
    const icon = JSON.parse(iconFile);
    assert.equal(icon['supported-platforms'].squares, 'shared');
    const layers = icon.groups.flatMap(group => group.layers);
    assert.deepEqual(layers.map(layer => layer['image-name']), ['Play.svg', 'Prism.svg']);
    for (const layer of layers) {
      const asset = 'Assets/' + layer['image-name'];
      assert.deepEqual(await read(packagePath + '/' + asset), await readFile(new URL(asset, source)));
    }
  });
});
