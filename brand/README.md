# Lux brand artwork

The maintainer supplied four versions of the same cat geometry. The prism mark is the source
for the generated app icons. The repository banners and documentation headers use the
circle-free mark with a dark play triangle on light backgrounds and a white triangle on
dark backgrounds. The [web favicon](../tools/site/public/favicon.svg) uses the same
triangle colours in a simplified mark for small sizes.

| Source | Use under review | Original bytes | Cleaned bytes |
| --- | --- | ---: | ---: |
| `lux-cat-prism.svg` | Primary mark and badge | 8,329 | 5,577 |
| `lux-cat-deep.svg` | Darker treatment for print and light surfaces with a plate | 8,329 | 5,577 |
| `lux-cat-flat.svg` | Flat facet treatment | 8,329 | 5,577 |
| `lux-cat-wireframe.svg` | Loading artwork with proposed edge animation and a fade to prism | 9,226 | 6,499 |

The [badge](lux-badge.svg) reproduces the supplied prism artwork. The [master mark](lux-mark.svg)
removes the plate. Reserve the bare master for dark backgrounds, where its white play triangle
stays visible.

On white, compare the [dark-filled triangle](lux-mark-light-fill.svg) with the
[outlined white triangle](lux-mark-light-outline.svg). The thicker dark fill is clearer at
small sizes. The [small-size proposal](lux-mark-small.svg) uses the flat blue and replaces
the internal facets with a continuous silhouette. The [monochrome proposal](lux-mark-mono.svg)
uses that silhouette and a single fill. The Android themed layer uses this silhouette as a
tintable mask. The desktop menu bar and small favicon can use it after visual approval.

Prism covers the following sRGB colours, reported in OKLCH. The product accent is close to the
mid-bright blues in the mark, especially `#1E94FF`. It contrasts with the plate by 6.02:1
and with that facet by 1.01:1. Use the accent on the surrounding dark surface when it needs
to read distinctly from the artwork.

| Colour | OKLCH |
| --- | --- |
| Darkest prism blue `#0E3799` | `oklch(38.1% 0.166 263.4)` |
| Mid prism blue `#1D63ED` | `oklch(54.6% 0.219 262.0)` |
| Near-accent facet `#1E94FF` | `oklch(66.1% 0.186 251.9)` |
| Lightest prism blue `#70D0FF` | `oklch(81.7% 0.112 231.6)` |
| Accent `#0096FF` | `oklch(66.2% 0.187 249.8)` |
| Plate `#10131A` | `oklch(18.7% 0.015 266.8)` |
| Ring `#222A3A` | `oklch(28.5% 0.032 263.9)` |
| Flat blue `#0F62FE` | `oklch(55.7% 0.243 262.0)` |
| Flat seams `#0B0D11` | `oklch(15.9% 0.009 264.3)` |
| Wireframe edges `#5CB2FF` | `oklch(74.3% 0.140 247.9)` |
| Play triangle `#FFFFFF` | `oklch(100% 0 0)` |

## Generate platform assets

From the repository root, using the existing documentation-site Node, Playwright and Chromium setup:

```sh
node tools/site/scripts/generate-brand-icons.mjs --output build/brand-icons
```

- **iOS, iPadOS and macOS** use the shared [Icon Composer document](AppIcon.icon/icon.json)
  in `apple/AppIcon.icon`. Add the package to the app target in Xcode and set its app icon
  name to `AppIcon`. The cat and play triangle are separate vector layers on the dark fill.
  Icon Composer provides the dark, tinted and clear appearances, and Xcode generates the
  fallback icon resources for older operating systems.
  For an existing app target, replace its previous `AppIcon` set with the package and
  keep the other assets in its catalogue. Generate into a fresh output directory to
  avoid retaining the earlier iOS and macOS catalogues alongside the package.
- **tvOS** uses separate front and back parallax layers, plus standard and wide top-shelf images
  in `tvos/Assets.xcassets`. Every image is an SVG, which Xcode rasterises at each scale. Select
  `App Icon & Top Shelf Image` as the asset set name. The catalogue comes from
  [`tools/apple/tv_icons.py`](../tools/apple/tv_icons.py), so generating it also needs Python 3.
  The Swift sample app draws the same catalogue when it
  [prepares its resources](../antumbra/apps/apple-sample/README.md#build-and-run).
- **Android** uses `@mipmap/ic_launcher` with a colour foreground and a dark background
  from `android/res`. Android 13 and later also get the monochrome layer. Use
  `android/play-store-icon.png` for the [Google Play listing](https://developer.android.com/distribute/google-play/resources/icon-design-specifications).
- **Windows** uses `windows/lux.ico` and **Linux** uses `linux/hicolor` with the outlined mark.
- **Web** uses the adaptive favicon, `apple-touch-icon.png` and the progressive web app manifest in `web/`.
  The documentation build writes the same files to the site root.

## Preview the icons

```sh
node tools/site/scripts/preview-brand-icons.mjs --output build/brand-previews
```

The command writes `android-launcher.png`, which masks the generated Android layers to the
round and squircle launcher shapes at 256 and 48 pixels. The themed rows use two example
palettes, since a device takes its colours from the wallpaper. They show the shipped
monochrome layer, where the play triangle merges into the cat, beside a proposal that leaves
the triangle cut out.

On macOS with Xcode, the command also asks Icon Composer's `ictool` to render the Apple icon
twice, as committed and with Liquid Glass switched on for every layer. `apple-ios.png` and
`apple-macos.png` show six appearances, and `apple-sizes.png` shows the default appearance from
512 to 16 pixels. The committed icon keeps the regular look until the maintainer chooses.

## Verify the cleaned vectors

To verify the cleaned facets against supplied vectors, pass their directory as
`--original-dir`. Chromium renders each pair at 1024 and 64 pixels and compares the PNG output.
The originals already had stroke-free white triangles on prism, deep, and flat.
Wireframe retains the white outline and its original join. The few two-decimal coordinates preserve the original anti-aliasing along the joins.
