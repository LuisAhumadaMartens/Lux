# Official themes from one base

The theme format has no inheritance, so each official theme must be a complete folder. Most of what the official themes
hold is the same in all of them. `tools/design/official_themes/` keeps that shared part once, with a short recipe for
each theme, and `tools/design/generate_themes.py` writes the complete folders under `themes/`. A generated folder does
not refer to its sources. It is packed, compiled, copied and checked like any other theme.

`themes/classic/`, `themes/inline/` and `themes/edge/` are not generated.

| Path under `tools/design/official_themes/` | Contents |
|------|----------|
| `base/theme.json` | The parts of the manifest that every theme shares: token files, icons, animations and settings |
| `base/tokens/`, `base/icons/`, `base/LICENCE` | Files copied into every theme |
| `base/layouts/<name>.json` | One arrangement of the controls. A recipe chooses one by name |
| `base/defaults.json` | The value of every trait that a recipe does not mention |
| `recipes/<name>.json` | What one theme changes |
| `recipe.schema.json` | The traits a recipe can hold, with their types and bounds |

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
| `bar.rest_px` | 4 | Height of the bar at rest | Desktop only ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `bar.awake_px` | 8 | Height of the bar under the pointer | Web only ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `bar.rest_opacity` | 0 | Strength of the unplayed part at rest | 0 makes the bar wake when the pointer is near. The strength drawn is always `bar.near_opacity` ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `bar.near_opacity` | 0.2 | Strength of the unplayed part with the pointer near | Drawn |
| `bar.knob` | `awake` | When the knob shows | Desktop only ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `bar.loaded` | `false` | Whether the loaded part shows | Drawn at rest on desktop; always drawn on the web and while awake ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `bar.chapters` | `false` | Whether the bar is cut at chapters | Set in the theme, but no player draws it ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `time.mode` | `combined` | Both times together, or one on each side | Drawn |
| `time.separator` | `/` | Sign between the two times | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `time.text_px` | 13.5 | Size of the times and the menu text | Drawn |
| `spacing.side_px` | 20 | From the controls to the side edges | Drawn |
| `spacing.bottom_px` | 14 | From the controls to the lower edge | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `spacing.gap_px` | 16 | Between the parts of a row | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `spacing.buttons_px` | 20 | Between the buttons on the right | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `glass` | `never` | Whether the controls sit on glass | `awake` is drawn as `always` ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `accent` | `#ffffff` | Colour of the played part | Drawn |
| `ad_accent` | `#ffffff` | Colour of the played part of an ad | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `play_button` | `bare` | What the big play button sits on | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `shade_rest_opacity` | 1 | Strength of the bottom shade until the pointer is near | Not drawn ([#2900](https://github.com/LuisAhumadaMartens/Lux/issues/2900)) |
| `settings` | `panel` | Style of the settings menu | Not drawn ([#2875](https://github.com/LuisAhumadaMartens/Lux/issues/2875)) |
| `skip` | `arrow` | Look of the skip feedback | Not drawn ([#2875](https://github.com/LuisAhumadaMartens/Lux/issues/2875)) |
| `volume` | `sideways` | Direction in which the volume slider opens | Not drawn ([#2875](https://github.com/LuisAhumadaMartens/Lux/issues/2875)) |
| `details` | `false` | Whether technical facts show in the controls | Not drawn ([#1686](https://github.com/LuisAhumadaMartens/Lux/issues/1686)) |

The players centre a 22 pixel icon in a larger touch target. The generator subtracts that difference from
`spacing.side_px`, so that the icon, and not its target, sits at the theme's margin.

On a TV the sizes are one and a half times as large, and phones and tablets use a touch target of 48 pixels. Both come
from the density files in `base/tokens/`.
