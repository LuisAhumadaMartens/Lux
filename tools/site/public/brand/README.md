# Lux artwork

Luis Ahumada Martens · [GitHub](https://github.com/LuisAhumadaMartens)

Every SVG carries the creator’s name and profile in its metadata. Preserve the metadata when optimising the files.

## GitHub README

Place the artwork in a directory called `brand` beside the repository README. To use the banner with all three cats, paste the following into the README.

```html
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./brand/banner-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./brand/banner-light.svg">
  <img src="./brand/banner-light.svg" width="1280" alt="Lux with three blue cats">
</picture>
```

For a compact header, use the transparent logo.

```html
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./brand/lux-on-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./brand/lux-on-light.svg">
  <img src="./brand/lux-on-light.svg" width="180" alt="Lux">
</picture>
```

## Files

- `lux-*` combines the blue cat and the wordmark. `symbol-*` and `wordmark-*` contain each separately.
- Use `on-light` for ink on a pale background and `on-dark` for white on a dark one. The split versions work with theme switches controlled by a website.
- The `adaptive` files and `favicon.svg` use the viewer’s colour preference where supported.
- The individual cats are Perch (02), Sphinx (13) and Walk (26A).

## Typography

The lettering uses Open Sans at 75% width and weight 600, with 0.025 em added between each pair of letters. The SVGs contain outlines and require no font installation. The site uses Open Sans at regular width and weight 400 with 0 em spacing for body copy.

Open Sans is copyright 2020 The Open Sans Project Authors. The included [SIL Open Font Licence](OFL.txt) covers the font. [Open Sans source](https://github.com/googlefonts/opensans/tree/bd7e37632246368c60fdcbd374dbf9bad11969b6).
