import { unified } from '@astrojs/markdown-remark';
import sitemap from '@astrojs/sitemap';
import starlight from '@astrojs/starlight';
import { defineConfig, passthroughImageService } from 'astro/config';
import rehypeMermaid from 'rehype-mermaid';
import { mkdir, readFile, writeFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { assembleStyles } from './scripts/assemble-styles.mjs';
import { applyPolicy, documentationPolicy } from './scripts/content-security-policy.mjs';
import { generateWebIcons } from './scripts/generate-brand-icons.mjs';
import { sidebar } from './src/docs.mjs';
import { generateSocialImages } from './scripts/generate-social-images.mjs';
import { latinRanges, subsetFont } from './scripts/subset-font.mjs';
import { encodeWoff2 } from './scripts/woff2.mjs';
import { translator } from './src/website/languages.mjs';
import { socialImageTags } from './src/website/metadata.mjs';
import { remarkRepositoryLinks } from './src/remark-repository-links.mjs';
import { guideFallbacks } from './src/website/guides.mjs';
import { hiddenPages, repository, repositoryBranch, siteLanguage, sitePath, siteUrl } from './src/site.mjs';

async function generateWebFont(output) {
  const font = await readFile(new URL('./public/fonts/open-sans/OpenSans.ttf', import.meta.url));
  const directory = new URL('./fonts/open-sans/', output);
  await mkdir(directory, { recursive: true });
  await writeFile(new URL('./OpenSans.woff2', directory), encodeWoff2(subsetFont(font, latinRanges)));
}

export default defineConfig({
  prefetch: { prefetchAll: false },
  site: siteUrl.href,
  base: sitePath,
  trailingSlash: 'always',
  image: { service: passthroughImageService() },
  markdown: {
    processor: unified({
      remarkPlugins: [[remarkRepositoryLinks, { base: sitePath, repository, branch: repositoryBranch }]],
      rehypePlugins: [[rehypeMermaid, { strategy: 'inline-svg', colorScheme: 'light' }]],
    }),
  },
  integrations: [
    sitemap({ filter: (page) => !hiddenPages.some((path) => new URL(page).pathname.endsWith(path)) && !guideFallbacks.has(new URL(page).pathname) }),
    starlight({
      title: 'Lux',
      description: translator('en')('documentationDescription'),
      favicon: '/favicon.svg',
      logo: {
        light: '../../brand/lux-mark-light-fill.svg',
        dark: '../../brand/lux-mark.svg',
        alt: '',
      },
      plugins: [{
        name: 'lux-brand-icons',
        hooks: {
          'config:setup': ({ command, updateConfig, addIntegration }) => {
            if (command !== 'build') return;
            updateConfig({
              head: [
                { tag: 'script', attrs: { src: sitePath + 'menus.js', defer: true } },
                { tag: 'style', content: '@media(prefers-reduced-motion:no-preference){@view-transition{navigation:auto}}' },
                { tag: 'link', attrs: { rel: 'apple-touch-icon', href: sitePath + 'apple-touch-icon.png' } },
                { tag: 'link', attrs: { rel: 'manifest', href: sitePath + 'manifest.webmanifest' } },
                ...socialImageTags('en', 'docs').map((attrs) => ({ tag: 'meta', attrs })),
              ],
            });
            addIntegration({
              name: 'lux-brand-icons',
              hooks: {
                'astro:build:done': async ({ dir }) => {
                  await assembleStyles(dir);
                  await generateWebIcons(fileURLToPath(dir));
                  await generateSocialImages(fileURLToPath(dir));
                  await generateWebFont(dir);
                  await applyPolicy(fileURLToPath(dir), documentationPolicy);
                },
              },
            });
          },
        },
      }],
      components: { Search: './src/components/Search.astro' },
      locales: { root: { label: 'English', lang: siteLanguage } },
      social: [{ icon: 'github', label: 'GitHub', href: repository }],
      sidebar: sidebar(),
      customCss: ['./src/styles/site.css'],
      disable404Route: true,
    }),
  ],
});
