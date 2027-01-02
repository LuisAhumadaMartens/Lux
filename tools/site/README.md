# Maintaining the Lux website

Run the commands below from `tools/site` with the Node and pnpm versions in `package.json`.

## Change text

Edit the matching key in `content/i18n/en.json`, `es.json` or `ca.json`. The `text` section contains page copy and labels. The `controls` and `browserFallbacks` keys also serve as lookup names for browser scripts, so edit their values. Theme descriptions use the theme ID. Setting group names use the engine group ID.

Edit English guide prose in `../../docs/guides/`, the translated web guide in `content/guides/<language>/web.md`, and policies in `content/policies/<language>/`. Keep the web guide’s code placeholders so the translated pages show the current samples. Guides that use the English article get their translated introductions from `guideSummaries`.

When adding a text key, register it in `src/website/translation-keys.mjs` and provide a value in each language. The build reports the file and key for missing or unknown keys, empty text and incorrect types.

## Add a film

Add an entry to `public/demo/films.json` with a unique lower-case ID, title, quality, HLS and DASH addresses, thumbnail time in seconds, credit and source. Put a 640 × 360 WebP at `public/films/strip/<id>.webp` before building. The demo and inspector read the same catalogue. Update the sample films guide if the film should be described there. Standalone demo presets are in `demo/presets.json`.

## Add a language

Add its ID, browser language tag, social territory, display name and directory to `content/locales.json`. Copy a locale JSON file to `content/i18n/<id>.json` and fill the same keys, including the non-empty guide introductions. Add policy Markdown and the translated web guide under the new language’s directories. Supply any player translations and subtitle tracks separately if those are part of the release.

## Add a theme

Register the theme in `../../themes/index.json` and its own theme directory. Add its description under `themeDescriptions` in every locale file. `content/showcase.json` controls the default theme and featured picture choices. The Pages workflow draws theme previews for the assembled site when built with the engine.

## Add a page

For a guide, add a Markdown file under `../../docs/guides/`, place its slug and label key in `content/guides.json`, and add its label and fallback introductions to the locale files. Use `null` for the English fallback introduction because that page uses the Markdown article.

For another website page, add an Astro view under `src/website/` using `Shell.astro`. Register the route and view in `src/pages/[...route].astro`. Add a header or policy link in `content/navigation.json` when it belongs in the site navigation. Reusable view parts live in `src/website/components/`.

## Check a change

```sh
pnpm run build
node --test scripts/website-content.test.mjs scripts/website-metadata.test.mjs
```

`.github/workflows/pages.yml` shows how the website, demo, playground and API reference are built and assembled.
