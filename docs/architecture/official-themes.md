# Official themes from one base

The theme format has no inheritance, so each official theme must be a complete folder. Most of what the official themes
hold is the same in all of them. `tools/design/official_themes/` keeps that shared part once, with a short recipe for
each theme, and `tools/design/generate_themes.py` writes the complete folders under `themes/`. A generated folder does
not refer to its sources. It is packed, compiled, copied and checked like any other theme.

Every folder under `themes/` is generated. `dawn` comes first in `themes/index.json` and is the default look.

| Path under `tools/design/official_themes/` | Contents |
|------|----------|
| `base/theme.json` | The parts of the manifest that every theme shares: token files, icons, animations and settings |
| `base/tokens/`, `base/icons/`, `base/LICENCE` | Files copied into every theme |
| `base/layouts/<name>.json` | One arrangement of the controls. A recipe chooses one by name |
| `base/defaults.json` | The value of every trait that a recipe does not mention |
| `recipes/<name>.json` | What one theme changes |
| `recipe.schema.json` | The traits a recipe can hold, with their types and bounds |

The base names the official themes' own font order. `typography.font_family.ui` is the primitive
`typography.font_family.player`, which is `["system"]`, so the player's text never takes the page's font, and
`typography.font_weight.regular` is 500. The web uses `Inter, -apple-system, BlinkMacSystemFont, "Segoe UI",
sans-serif`. The desktop uses the Inter font embedded by the UI module. Captions keep their own rule.

## Change the base

1. Edit the files under `base/`.
2. Run the commands below, with the path of a built `lux-theme`. The second one also packs and compiles the themes.
3. Record the screenshots again and look at them. A change to the base reaches every generated theme.
4. Commit the sources, the folders, the `.lux` and `.luxc` files and the screenshots together.

```sh
python3 tools/design/generate_themes.py
python3 tools/design/check_themes.py --tool build/debug/antumbra/apps/lux-theme/lux-theme --update
```

`python3 tools/design/generate_themes.py --check` writes nothing. It fails when a generated file is missing, differs or
does not belong to the theme, and CI runs it.

If only one theme needs a change, change its recipe. If a second theme needs the same change, it belongs in the base,
as a trait with a default.

## Captions

The base manifest's `captionStyle` suggests the [soft caption style](../reference/caption-styles.md#the-styles-of-the-build)
for every official theme. The style draws white captions with no box and three soft shadows.
`player.captions.font_size` sets the initial size at 18 pixels. The compact sizes are 15 pixels in the first step and in
upright players, 13 pixels under 480 pixels, and 12 pixels in the smallest step. While the controls show,
`spacing.captions_px` sets the distance from the lower edge. When the controls hide, the distance is 24 pixels or
12 pixels under 480 pixels of player width. Device requirements and explicit choices from the app or viewer still apply.

## Add a recipe

1. Create `recipes/<name>.json`, with the file name in lower case. `name`, `version` and `description` are required.
2. Add only the traits that differ from `base/defaults.json`.
3. Add `cat.lux.theme.<name>` with the path `<name>` to `themes/index.json`.
4. Run the two commands above and record the screenshots of the new theme.

The screenshots come from the `update_theme_goldens` target on desktop, from `LUX_UPDATE_GOLDENS=1` with
`tools/site/scripts/player-element-theme-golden.browser.test.mjs` on the web, and from
`tools/apple/update_theme_goldens.py` on Apple platforms. Each theme is recorded in the schemes that its manifest lists.

Every build embeds all the themes in `themes/index.json`, and the web demo lists them. Their common data is
[stored once](compiled-and-runtime-themes.md#the-compiled-format), so one more theme adds between 2 and 3 KB, or
about 0.1 KB after compression. A build that needs fewer themes sets [`LUX_THEMES`](theme-bundle.md#embedding-themes-in-the-build).

## Traits

A recipe can hold a value that no player draws yet. It is stored with the theme's exact number, and the generator uses
it once the format can carry it. The last column names the issue that adds the missing part. A change to a trait marked
*not drawn* leaves the generated folder as it is, and a test checks that this list is exact.

| Trait | Default | Meaning | State |
|-------|---------|---------|-------|
| `layout` | `two_rows` | A file in `base/layouts/` | Drawn |
| `bar.rest_px` | 4 | Height of the bar at rest and with the pointer near | Drawn |
| `bar.awake_px` | 8 | Height of the bar under the pointer | Drawn |
| `bar.rest_opacity` | 0 | Strength of the unplayed part at rest | Drawn |
| `bar.near_opacity` | 0.2 | Strength of the unplayed part with the pointer near | Drawn |
| `bar.knob` | `awake` | When the knob shows | Drawn |
| `bar.loaded` | `false` | Whether the loaded part shows | Drawn |
| `bar.chapters` | `true` | Whether the bar is cut at chapters | Drawn as a real gap on web and desktop ([#3067](https://github.com/LuisAhumadaMartens/Lux/issues/3067)) |
| `time.mode` | `combined` | Both times together, or one on each side | Drawn |
| `time.separator` | `/` | Sign between the two times | Drawn |
| `time.text_px` | 13.5 | Size of the times and of the text in the built-in menu | Drawn |
| `spacing.side_px` | 20 | From the controls to the side edges | Drawn |
| `spacing.bottom_px` | 14 | From the controls to the lower edge | Drawn |
| `spacing.gap_px` | 16 | Between the parts of a row | Drawn |
| `spacing.buttons_px` | 20 | Between the buttons on the right | Drawn |
| `spacing.rows_px` | 12 | Between two rows of controls | Drawn |
| `spacing.captions_px` | 78 | From the captions to the lower edge while the controls show | Drawn |
| `glass` | `never` | Whether the controls sit on glass | Drawn |
| `accent` | `#ffffff` | Colour of the played part | Drawn |
| `ad_accent` | `#ffffff` | Colour of the played part of an ad | Not drawn ([#2941](https://github.com/LuisAhumadaMartens/Lux/issues/2941)) |
| `play_button` | `bare` | What the big play button sits on | Drawn |
| `shade.height` | 0.42 | Height of the bottom shade, as a part of the player's height | Drawn, except behind glass |
| `shade.smallest_height` | 0.6 | The same in a player narrower than 240 pixels | Drawn, except behind glass |
| `shade.rest_opacity` | 1 | Strength of the bottom shade until the pointer is near | Drawn, except behind glass |
| `settings` | `panel` | Style of the settings menu | `panel` and `list` drawn; the other styles use the built-in menu ([#2875](https://github.com/LuisAhumadaMartens/Lux/issues/2875)) |
| `skip` | `arrow` | Look of the skip feedback | Drawn |
| `quality` | `list` | How a `panel` settings menu draws the quality levels | Drawn |
| `volume` | `sideways` | Direction in which the volume slider opens | Drawn |
| `volume_side` | `layout` | Side of the bar that holds the volume | Drawn |
| `details` | `false` | Whether the theme shows technical facts | Detailed themes show the HDR pill when both dynamic ranges are playable. The settings menu lists statistics ([#2744](https://github.com/LuisAhumadaMartens/Lux/issues/2744)). |

*Drawn* means on the web and on desktop. The Apple and Android players take the colours, sizes, icons, and layout of a
theme, and draw one state of the bar over a flat shade with their own distances between controls.

The margins and gaps measure from the icon, not from its larger touch target. On the web and on desktop the values under
`spacing` are settings, and the two players place the icons with them. The generator also writes a padding token from
`spacing.side_px`, less the part of the target beyond the icon, for the players that do not read those settings and for
ad breaks.

Buttons are exactly `spacing.button_gap_px` apart. A player narrower than 620 pixels limits that gap to 16 pixels, and one
narrower than 480 pixels to 14. An upright player always uses 16. With touch the gap is at least 23 pixels, and exactly
20 in a player narrower than 480 pixels that is not upright. A touch target never moves a button. Where two targets
would overlap, they meet in the middle of the space between them.

On a TV the sizes are one and a half times as large, and phones and tablets use a touch target of up to 48 pixels. Both
come from the density files in `base/tokens/`.
