import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { existsSync, readFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';

import { preRelease } from '../src/site.mjs';
import { guideFallbacks, guides } from '../src/website/guides.mjs';
import { languages, translator } from '../src/website/languages.mjs';
import {
  alternates,
  descriptionLimit,
  pageMetadata,
  socialCards,
  socialImageFile,
  socialImageSize,
  summarise,
} from '../src/website/metadata.mjs';
import { policies, policyFile, policyLinks } from '../src/website/policies.mjs';
import { generateSocialImages } from './generate-social-images.mjs';

const content = (metadata, key) =>
  metadata.meta.find((tag) => tag.name === key || tag.property === key)?.content;

test('a summary keeps short text and cuts long text at a sentence or a word', () => {
  assert.equal(summarise('  One\n line.  '), 'One line.');
  const sentences = summarise('A'.repeat(120) + '. ' + 'B'.repeat(120) + '.');
  assert.equal(sentences, 'A'.repeat(120) + '.');
  const words = summarise('word, '.repeat(60));
  assert.ok(words.endsWith('word…'), words);
  assert.ok(words.length <= descriptionLimit);
});

test('a page names itself, its address and its social image in its own language', () => {
  const metadata = pageMetadata({ lang: 'es', path: 'privacy/', title: 'Privacidad', description: 'Texto.' });
  assert.equal(metadata.title, 'Privacidad · Lux');
  assert.equal(metadata.canonical, 'https://lux.cat/es/privacy/');
  assert.equal(content(metadata, 'description'), 'Texto.');
  assert.equal(content(metadata, 'og:url'), metadata.canonical);
  assert.equal(content(metadata, 'og:locale'), 'es_CL');
  assert.deepEqual(
    metadata.meta.filter((tag) => tag.property === 'og:locale:alternate').map((tag) => tag.content),
    ['en_GB', 'ca_ES'],
  );
  assert.equal(content(metadata, 'og:image'), 'https://lux.cat/social/home-es.jpg');
  assert.equal(content(metadata, 'og:image:alt'), 'Lux · Reproductor de video de código abierto');
  assert.equal(content(metadata, 'twitter:card'), 'summary_large_image');
});

test('the home title says what Lux is and that it is a pre-release', () => {
  for (const { id } of languages) {
    const { title } = pageMetadata({ lang: id, path: '', title: 'Home', description: 'Text.' });
    const t = translator(id);
    assert.equal(title, ['Lux', t('Open-source video player'), ...(preRelease ? [t('Pre-release')] : [])].join(' · '));
  }
});

test('a guide that is still in English points search engines to the English page', () => {
  const page = { lang: 'es', path: 'guides/ads/', title: 'Anuncios', description: 'Texto.' };
  assert.equal(pageMetadata({ ...page, original: true }).canonical, 'https://lux.cat/guides/ads/');
  assert.equal(pageMetadata(page).canonical, 'https://lux.cat/es/guides/ads/');
  assert.ok(guideFallbacks.has('/es/guides/ads/'));
  assert.ok(!guideFallbacks.has('/es/guides/web/') && !guideFallbacks.has('/guides/ads/'));
});

test('every page is announced in each language with a default', () => {
  assert.deepEqual(alternates('guides/ads/', guideFallbacks), []);
  assert.equal(alternates('guides/web/', guideFallbacks).length, 4);
  assert.deepEqual(alternates('demo/'), [
    { hreflang: 'en', href: 'https://lux.cat/demo/' },
    { hreflang: 'es', href: 'https://lux.cat/es/demo/' },
    { hreflang: 'ca', href: 'https://lux.cat/ca/demo/' },
    { hreflang: 'x-default', href: 'https://lux.cat/demo/' },
  ]);
});

test('a page without a description fails the build', () => {
  assert.throws(() => pageMetadata({ lang: 'en', path: 'x/', title: 'X' }), /Missing description for en\/x\//);
});

test('every guide has its own description in every language, never the pre-release notice', async () => {
  for (const { id } of languages) {
    const pages = await guides(id);
    const descriptions = pages.map((page) => summarise(page.description));
    for (const [index, description] of descriptions.entries()) {
      const name = id + '/' + pages[index].slug;
      assert.ok(description.length > 40, name + ': ' + description);
      assert.doesNotMatch(description, /^(Status:|Package and product names)|\*\*|`|\]\(/, name);
    }
    assert.equal(new Set(descriptions).size, descriptions.length, id);
  }
});

test('every policy is published in every language with the same sections', async () => {
  const sections = (slug, lang) =>
    readFileSync(policyFile(slug, lang), 'utf8').split('\n').filter((line) => line.startsWith('## ')).length;
  for (const { id } of languages) {
    const pages = await policies(id);
    assert.deepEqual(pages.map((page) => page.slug), policyLinks.map(([slug]) => slug));
    for (const page of pages) {
      assert.ok(page.title, id + '/' + page.slug);
      assert.ok(page.description, id + '/' + page.slug);
      assert.match(page.article, /<h1/);
      assert.equal(sections(page.slug, id), sections(page.slug, 'en'), id + '/' + page.slug);
    }
  }
});

test('the footer labels and page descriptions are translated', () => {
  const home =
    'Lux is a free, open-source video player for HLS, DASH, MP4 and WebM, with themes, subtitles, ads and live streams. It runs on the web, Mac and Linux.';
  for (const lang of ['es', 'ca']) {
    for (const key of [...policyLinks.map(([, label]) => label), home, ...Object.values(socialCards).flatMap(({ headline, line }) => [headline, line])]) {
      assert.notEqual(translator(lang)(key), key, lang + ': ' + key);
    }
  }
});

test('the files a policy links on this site are published', async () => {
  for (const { id } of languages) {
    for (const { article } of await policies(id)) {
      for (const [, href] of article.matchAll(/href="\/([^"]+\.[a-z]+)"/g)) {
        assert.ok(existsSync(new URL('../public/' + href, import.meta.url)), href);
      }
    }
  }
});

function jpegSize(image) {
  let at = 2;
  while (image[at + 1] < 0xc0 || image[at + 1] > 0xc3) at += 2 + image.readUInt16BE(at + 2);
  return { width: image.readUInt16BE(at + 7), height: image.readUInt16BE(at + 5) };
}

test('each card is drawn for each language at the announced size and small enough for a chat', async (t) => {
  const root = await mkdtemp(join(tmpdir(), 'lux-social-'));
  t.after(() => rm(root, { recursive: true, force: true }));
  await generateSocialImages(root);
  const files = Object.keys(socialCards).flatMap((kind) => languages.map(({ id }) => socialImageFile(id, kind)));
  const images = await Promise.all(files.map((file) => readFile(join(root, file))));
  for (const [index, image] of images.entries()) {
    assert.deepEqual(jpegSize(image), socialImageSize, files[index]);
    assert.ok(image.length < 300_000, files[index] + ': ' + image.length);
  }
  assert.equal(new Set(images.map((image) => image.toString('base64'))).size, files.length);
});
