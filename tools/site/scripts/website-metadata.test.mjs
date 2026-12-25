import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { existsSync, readFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';

import { guides } from '../src/website/guides.mjs';
import { languages, translator } from '../src/website/languages.mjs';
import {
  descriptionLimit,
  pageMetadata,
  socialImageAlt,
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
  assert.equal(content(metadata, 'og:image'), 'https://lux.cat/social/es.png');
  assert.equal(content(metadata, 'og:image:alt'), translator('es')(socialImageAlt));
  assert.equal(content(metadata, 'twitter:card'), 'summary_large_image');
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
    'An open-source media player with an HTMLMediaElement-shaped API. It plays HLS, DASH and media files on the web and desktop. Mobile and TV playback is in development.';
  for (const lang of ['es', 'ca']) {
    for (const key of [...policyLinks.map(([, label]) => label), home, socialImageAlt]) {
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

test('one social image is drawn for each language at the announced size', async (t) => {
  const root = await mkdtemp(join(tmpdir(), 'lux-social-'));
  t.after(() => rm(root, { recursive: true, force: true }));
  await generateSocialImages(root);
  const images = await Promise.all(languages.map(({ id }) => readFile(join(root, socialImageFile(id)))));
  for (const image of images) {
    assert.equal(image.readUInt32BE(16), socialImageSize.width);
    assert.equal(image.readUInt32BE(20), socialImageSize.height);
  }
  assert.equal(new Set(images.map((image) => image.toString('base64'))).size, languages.length);
});
