# Design your own theme

**Status:** you can write a theme, check it, pack it and build it into your own copy of Lux today. The desktop player
draws your colours, sizes, icons and layouts, but not yet [your fonts or a wider gamut than
sRGB](https://github.com/LuisAhumadaMartens/Lux/issues/1758). Drawing your whole theme is still to come on the
[web](https://github.com/LuisAhumadaMartens/Lux/issues/1756),
[iOS](https://github.com/LuisAhumadaMartens/Lux/issues/1759),
[tvOS](https://github.com/LuisAhumadaMartens/Lux/issues/1761),
[Android](https://github.com/LuisAhumadaMartens/Lux/issues/1762) and
[Google TV](https://github.com/LuisAhumadaMartens/Lux/issues/1763). A build with the runtime loader can
[register a bundle while it runs](#register-a-bundle-while-the-player-runs) through the C, web, Swift and Kotlin APIs
or the [desktop window API](../architecture/desktop-ui.md#switching-and-registering-themes).

A Lux theme is a folder of data: a manifest, design tokens and SVG icons. It holds no code, style sheets or markup, so
one theme describes the look on every platform. This guide turns a copy of the Daylight theme into a theme called Dusk,
with a teal accent, a one-row control bar and a rounder play icon.

You need `lux-theme`, the `lux-theme` target of a desktop build of Lux (see [CONTRIBUTING](../../CONTRIBUTING.md)).
The commands below assume it is on your `PATH` and that you run them from the root of the repository.

## Settings-menu style

Set `settingsMenu` in `theme.json` to `panel` for the compact two-level menu, `list` for a full-height
menu with categories and choices in separate columns, `sheet` for the glass sheet, or `drawer` for
the side drawer. Omit it to use `panel`. Declare `requires.contract` as `2` when using this member.
The style applies to settings and to other panels that use the same menu roles.

On web and desktop, each declared [menu animation slot](animating-a-theme.md#slots) enables the menu style's
transition for that event. An omitted slot takes effect immediately. Reduced motion makes all four events immediate.

## Statistics

Every theme shows the same playback statistics and graphs, and viewers open them by holding the settings button. A theme
chooses only what the panel sits on, and whether the settings menu lists it too. Set the two in `theme.json`, as in
`"statistics": { "surface": "glass", "inSettings": true }`:

| `surface` | The panel |
|-----------|-----------|
| `box` | A dark rounded box. This is the default |
| `bare` | Text over a soft shade, with no box |
| `glass` | A blurred, tinted panel with a thin edge. It turns solid where glass is off |
| `corner` | A flat panel flush in the top left corner |

A player narrower than 480 pixels that is not upright uses the same plain fill for every surface. Set `inSettings` to
`true` to add a Statistics row to the settings menu; the web and desktop players draw it. Declare `requires.contract` as
`2` when using this member.

## Error card, notice and "Up next" card

The web and desktop players take the look of the error screen, playback notices and the "Up next" card from
`settingsMenu`. A theme on `requires.contract` 1 keeps the centred
card and the notice at the top left.

| `settingsMenu` | Error | Notice | "Up next" |
|---|---|---|---|
| `panel` | Centred over a dark scrim | A dark card at the top start | A dark card above the bar |
| `sheet` | A glass card over a light scrim | A glass pill at the top centre | A glass card above the bar |
| `drawer` | A drawer at the end side; a bottom sheet on an upright player | Docked to the end edge | A drawer at the end side |
| `list` | Plain text at the end side, with a text button and no icon | Plain text with a soft halo, no icon | Plain text at the end side, with text buttons and no picture |

Contract 3 themes can set `cardStyles.error`, `cardStyles.notice`, `cardStyles.reconnecting` and `cardStyles.endCard`
independently to `panel`, `list`, `sheet` or `drawer`. Omitted styles follow `settingsMenu`; contract 1 themes keep
the built-in error panel and notice box. The reconnecting slot overrides the older `reconnecting` member when set;
otherwise its plain or settings-menu behaviour is unchanged. For example,
`"cardStyles": {"error": "sheet", "notice": "list", "endCard": "drawer"}` gives errors a glass card, notices plain
text and the "Up next" card a drawer.

"Reconnecting…" appears below the spinner while playback waits for the connection. Set
`"reconnecting": "settingsMenu"` in `theme.json` to give the label the menu's notice treatment. A panel uses a dark
card, a sheet uses glass, a drawer uses a solid card and a list uses plain text with a glow. The default `plain` style
uses the standard shadowed label. The web player uses the theme's regular font weight for the `settingsMenu` treatment.
Set `"detailed": true` to add the attempt number and show the code on warning notices. Both members require contract 2.

Players under 480 pixels wide centre every error and "Up next" card and use the compact notice box. Upright players
keep the full layouts, and the "Up next" card lies along their bottom. The icons of the card are the theme's own `error` and `close` icons.

An application can also offer More details on the card, with `ui.error.details`. The error card style decides how
the rows open: a dark box under the buttons (`panel`), inside a taller glass card (`sheet`), further down the same
drawer (`drawer`), or in a second column beside the message (`list`). Under 480 pixels wide they fill the player,
and under 240 pixels the offer is hidden.

## Chapters and typography

A chapter-segmented seek bar shows the current chapter's title in the seek preview, including a chapter that spans the
whole film. The time stays visible for untitled chapters.

The web player measures the clock and fits the bar again when a font such as Inter becomes available after the first layout.

## Start from a copy

```sh
cp -R themes/daylight dusk
```

A theme folder holds these files. `theme.json` is the only one that is required, and anything not listed here is
rejected.

| Path | Holds |
|------|-------|
| `theme.json` | The manifest: identity, tokens, icons, layouts, options and settings |
| `LICENCE`, `preview.svg` | The licence of the folder and a picture of the theme |
| `tokens/<name>.tokens.json` | Design tokens in the DTCG format |
| `icons/<name>.svg`, `decorations/<name>.svg` | Your icons and other vector artwork |
| `fonts/<name>.woff2`, `.otf`, `.ttf`, `.txt` | Bundled font faces and their licence text |

Paths are lower case, apart from `LICENCE`, and use `/`. The [theme folder reference](../architecture/theme-bundle.md)
lists every restriction, and the [theme format reference](../reference/theme-format.md) lists every member of the
manifest.

Each JSON snippet in this guide that changes the manifest holds members of `theme.json`. Merge it in this way: where
both sides hold an object, merge them member by member; anything else, including a list, replaces what was there.

Give your copy its own identity first. The `id` is a reverse domain name that you control, and it never changes for
the life of the theme.

```json title="test/fixtures/theme_design/identity.json"
{
  "id": "com.example.theme.dusk",
  "name": "Dusk",
  "version": "0.1.0",
  "description": "Daylight with a teal accent, a one-row control bar and a rounder play icon."
}
```

Then check it, and check again after each change.

```sh
lux-theme check --strict dusk
```

The copy is accepted. It keeps contrast warnings from the Daylight theme, whose buttons pass the minimum ratio but not the enhanced one.

## Change the accent colour

Tokens name every colour, size and duration that a renderer reads. The Daylight theme keeps its accent and track colours in `tokens/theme.tokens.json` and the rest in three tiers:

- **primitives** are the palette, such as `color.blue.500`;
- **semantic** tokens give a primitive a role, such as `color.accent.played`;
- **component** tokens apply a role to one part of the player, such as `player.seekbar.played`.

A value can be an alias to another token, written `{color.accent.played}`, so changing a semantic token changes every
component that refers to it. Write colours in OKLCH as `[lightness, chroma, hue]`: lightness from 0 to 1, chroma from
0 (grey) upwards, and hue in degrees. Equal steps in lightness look equal, which makes a palette easier to tune than
in hexadecimal. `srgb` and `display-p3` are also accepted. Lux converts each colour to the sRGB, Display P3 or
Rec. 2020 palette that the screen reports.

Later files override earlier ones, so put your changes in a file of your own. Save this one as
`dusk/tokens/accent.tokens.json`:

```json title="test/fixtures/theme_design/accent.tokens.json"
{
  "$schema": "https://www.designtokens.org/schemas/2025.10/format.json",
  "color": {
    "accent": {
      "$type": "color",
      "played": {
        "$value": {
          "colorSpace": "oklch",
          "components": [0.78, 0.13, 185]
        }
      }
    }
  }
}
```

Then add it to the end of the base files in the manifest:

```json title="test/fixtures/theme_design/accent.json"
{
  "tokens": {
    "base": [
      "tokens/primitives.tokens.json",
      "tokens/theme.tokens.json",
      "tokens/semantic.tokens.json",
      "tokens/components.tokens.json",
      "tokens/accent.tokens.json"
    ]
  }
}
```

No contrast pair covers `color.accent.played`, so `lux-theme` does not tell you whether the played part of the scrubber
stands out from the rest. Look at it yourself, in each scheme.

### Schemes and contexts

`schemes` lists `dark`, `light` or both, and the first one is the default. The other files under `tokens.contexts`
apply only when the viewer's situation calls for them:

| Modifier | Contexts with their own files |
|----------|-------------------------------|
| `scheme` | `dark`, `light` |
| `contrast` | `high` |
| `density` | `phone`, `tablet`, `tv` |
| `motion` | `reduced` |
| `dynamic-range` | `hdr` |

Lux applies the base files first, then the option overlays, then the scheme, contrast, density, motion and dynamic
range files in that order. A context file therefore wins over a base file and over an option.

## Change the layout

A layout puts items into rows, and rows into regions. A theme can hold several layouts, and `layoutDefaults` picks one
for each class of player.

| Part | Values |
|------|--------|
| Classes | `desktop`, `mobile`, `tv` |
| Regions | `top`, `centre`, `bottom`, `edge` |
| Items | `progress`, `spacer`, `time_primary`, `time_secondary`, `title`, `slot` |
| Slots | `leading`, `centre`, `trailing`, `top_leading`, `top_trailing` |
| Controls a slot can list | `play_pause`, `mute`, `volume`, `captions`, `settings`, `pip`, `fullscreen`, `live` |

The rules that `lux-theme check` enforces:

- each slot that a layout declares is placed by exactly one `slot` item, and so is its `rest` slot;
- `rest` names the slot that receives the controls you did not list, including the app's own;
- `progress` appears at most once, and at most one item in a row can `grow`;
- the seek bar and the ad controls cannot be listed: `progress` places the seek bar, and the player places the ad
  controls in every layout;
- a layout has at most 3 rows per region and 8 items per row, and a theme has at most 12 layouts.

Keyboard and D-pad focus follow the rows you write, as [theme layouts](../architecture/ui.md#theme-layouts) describes,
so there is no focus order to maintain.

A theme picks where the volume is with two entries in its `settings`. `ui.controls.volume_side` chooses the side of the
bar: `layout`, the default, keeps mute where your layout lists it, and `beside_play` puts it after play.
`ui.controls.volume_direction` chooses how the slider opens: `sideways`, the default, or `upwards`. Together they give
four positions. Leave room in your design for the sideways ones: the time and the seek line, or the mute button itself,
slide over while the slider is open. [Volume](../architecture/ui.md#volume) gives the sizes, the timings and what phones,
tablets and televisions show instead. Upward sliders open sideways in small players and adverts.

A theme picks the answer to a skip with `ui.controls.skip_feedback` in its `settings`. `icon` is the default and plays
the theme's `seek` animation. `number` shows the seconds with their sign, such as +10, and `arrow` shows them inside a
round arrow. Both sit on the side the skip went towards and add up while skips follow each other. They take the material
and size of `ui.controls.centre_play`, so a theme with a `glass` play button gets a glass disc behind them, and their
lines grow with `ui.progress.rest_height_px`. The official themes with a `list` or `drawer` settings menu use
`number`, and those with a `panel` or `sheet` one use `arrow`.

A theme with a `panel` settings menu picks how the quality levels look with `ui.controls.quality_menu`. `list` is the
default: one row for each level, with its bit rate in a `detailed` theme. `bars` draws one bar for each level, from the
lowest to the highest, with Auto and what plays now under them. Only a `detailed` theme offers a codec choice.

`ui.progress.segments` set to `chapters` cuts the seek line at each chapter boundary with a real gap that lets the
picture through: 3 px where `ui.progress.rest_height_px` is up to 5, and 4 px above that. The gap runs through every part
of the line, the cut ends are straight, and the chapter's name heads the time while a finger drags the line. Every
official theme sets it. Cuts are left out near an ad mark, on live streams, during ads and in players under 240 px.

This adds a desktop layout with everything in one row. Phones and televisions keep their existing layouts.

```json title="test/fixtures/theme_design/layout.json"
{
  "layoutDefaults": {
    "desktop": "one_row"
  },
  "layouts": {
    "one_row": {
      "description": "Every control in one row beside the scrubber.",
      "classes": ["desktop"],
      "slots": {
        "leading": ["play_pause", "mute", "volume", "live"],
        "trailing": ["settings", "pip", "fullscreen"]
      },
      "rest": "trailing",
      "regions": {
        "bottom": {
          "surface": "bar",
          "rows": [
            [
              { "item": "slot", "slot": "leading" },
              { "item": "progress", "grow": true },
              { "item": "time_primary" },
              { "item": "slot", "slot": "trailing" }
            ]
          ]
        }
      }
    }
  }
}
```

A `surface` is what a region is drawn on. `bar` is the scrim that the Daylight theme defines under `surfaces`.

## Change an icon

Icons are SVG files on a 24 by 24 grid. You can replace these:

`play`, `pause`, `volume_low`, `volume_off`, `volume_on`, `settings`, `captions`, `captions_on`, `pip`,
`fullscreen_enter`, `fullscreen_exit`, `seek`, `seek_back`, `seek_forward`, `skip_ad`, `spinner`, `error`,
`dot`, `open_external`, `stats`, `copy`, `arrow_up`, `arrow_down`, `arrow_left`, `arrow_right`, `check`,
`chevron`, `back`, `close`.

The AirPlay and Cast buttons are drawn by the platform. An icon you leave out comes from the Lux set, with a warning.

The reader accepts shapes, groups, gradients and clip paths. Paint is `currentColor`, `none` or a gradient in the same
file, and a `data-token` attribute can name a colour token instead. Literal colours, text, images, styles, scripts and
external references are rejected.

Save this as `dusk/icons/play.svg`, over the Daylight icon:

```xml title="test/fixtures/theme_design/play.svg"
<svg viewBox="0 0 24 24"><path d="M 8 5.5 C 8 4.3 9.3 3.6 10.3 4.2 L 19.5 10.3 C 20.7 11.1 20.7 12.9 19.5 13.7 L 10.3 19.8 C 9.3 20.4 8 19.7 8 18.5 Z"/></svg>
```

To animate icons and controls, see [Animating a theme](animating-a-theme.md).

## Offer options

Set the [clock](../architecture/theme-bundle.md#playback-clock), control placement and appearance for your
theme's default look. Declare an option when you
want an app to offer another choice within that look. A switch can use two named values such as `on` and `off`.
Playback policy and accessibility preferences belong to the player. The
[settings ownership inventory](../architecture/settings-ownership.md) lists the presentation values that
still use the shared settings registry.

An option lets an app choose between variants of your theme through `ui.theme.options`. Each value can bring token
files, a clock and theme-layer settings of its own. This one offers the accent in a second colour. Save the colour as
`dusk/tokens/accent-amber.tokens.json`:

```json title="test/fixtures/theme_design/accent-amber.tokens.json"
{
  "$schema": "https://www.designtokens.org/schemas/2025.10/format.json",
  "color": {
    "accent": {
      "$type": "color",
      "played": {
        "$value": {
          "colorSpace": "oklch",
          "components": [0.8, 0.14, 75]
        }
      }
    }
  }
}
```

Then declare the option:

```json title="test/fixtures/theme_design/option.json"
{
  "options": {
    "accent": {
      "description": "The colour of the played part of the scrubber.",
      "values": ["teal", "amber"],
      "default": "teal",
      "tokens": {
        "amber": ["tokens/accent-amber.tokens.json"]
      }
    }
  }
}
```

`lux-theme check` tests contrast with the default value of every option only. `lux-theme compile`, which a build runs
on your theme, tests every combination of values, so compile before you ship:

```sh
lux-theme compile -o dusk.luxc dusk
```

It writes the compiled theme that a player embeds, or rejects the theme and writes nothing. The
[compiled theme reference](../architecture/compiled-and-runtime-themes.md#compiling) lists the limits that only
compiling applies, such as at most 64 combinations of option values.

### The options of the official themes

Every official theme offers two options, so an app can ask the same of any of them. Declare them in your theme too:

| Option | Values, default first | What the other value does |
|--------|-----------------------|---------------------------|
| `controls` | `theme`, `always` | Sets the three `ui.controls.auto_hide_*` delays to 0, so the controls never hide on their own |
| `fill` | `theme`, `ambient` | Sets `ui.video.fill.mode` to `ambient` |

The theme decides the hide delays, the fill mode and the fill colour, so these options are how an app changes the
first two. The default of each option brings no settings, which leaves your look as you wrote it.

## Fit, sizing and fill

A theme can say how the picture sits in the player box. These are defaults: a setting from the app or the viewer wins,
except for `ui.video.fill.mode` and `ui.video.fill.color`, which the theme decides.
No player applies the sizing or fill members of a theme yet
([sizing](https://github.com/LuisAhumadaMartens/Lux/issues/1741),
[fill](https://github.com/LuisAhumadaMartens/Lux/issues/1743)).

| Member or setting | Values |
|-------------------|--------|
| `fit` | `contain` (the default), `cover`, `stretch` |
| `sizing` | `fixed` (the default) or `dynamic`, which follows the picture |
| `aspectRatio` | The box in fixed sizing and the placeholder in dynamic sizing, `16:9` by default |
| `ui.size.dynamic.min_aspect_ratio`, `ui.size.dynamic.max_aspect_ratio` | Limits for dynamic sizing |
| `ui.video.fill.mode` | `solid` or `ambient`, an enlarged, filtered copy of the video behind the picture |
| `ui.video.fill.color` | The colour of a solid fill, usually an alias to a token |
| `ui.video.fill.filter` | The name of the filter stack of an ambient fill |

The first three are members of the manifest. The rest go in `settings`.

### A caption style to suggest

`captionStyle` names a [caption style](../reference/caption-styles.md) for the theme's captions, such as the soft
shadows of the official themes:

```json
{ "captionStyle": "cat.lux.captions.soft" }
```

The app or viewer can select a different style, and required device preferences still win one value at a time. The
suggestion applies when the player holds the named style. A caption style can give each
of up to three shadows a `blur`, the blur radius of CSS `text-shadow`, so white text with no box stays readable over a
bright picture. The size and place of captions come from the theme's `player.captions.font_size` and
`ui.controls.spacing.captions_px`, not from the style.

### Filters

A filter stack is a named list of at most 8 operations, applied in order.

| Operation | Parameters |
|-----------|------------|
| `blur` | `radius_px` 0 to 64, or `radius_percent` 0 to 25 |
| `brightness`, `contrast` | `amount` 0 to 2 |
| `saturate` | `amount` 0 to 3 |
| `tint` | `color`, and `amount` 0 to 1 |
| `vignette`, `opacity` | `amount` 0 to 1 |
| `noise` | `amount` 0 to 0.2 |

`blur` can only be the first operation. The stack of an ambient fill gives its blur as `radius_percent`, a percentage of
the shorter side of the box.

```json title="test/fixtures/theme_design/fill.json"
{
  "sizing": "dynamic",
  "filters": {
    "soft": [
      { "op": "blur", "radius_percent": 8 },
      { "op": "brightness", "amount": 0.6 }
    ]
  },
  "settings": {
    "ui.size.dynamic.min_aspect_ratio": "4:3",
    "ui.size.dynamic.max_aspect_ratio": "21:9",
    "ui.video.fill.mode": "ambient",
    "ui.video.fill.filter": "soft"
  }
}
```

## Contrast and diagnostics

Lux checks pairs of text, control and focus colours in all three palettes and in every context. A theme that fails is
rejected. `lux-theme` applies the same checks that a player applies when it registers a theme.

| Pair | Rejected below | Warning below |
|------|----------------|---------------|
| Text | 4.5:1 | 7:1 |
| Large text (24 px, or 18.66 px bold) | 3:1 | 4.5:1 |
| Graphics, such as the focus ring | 3:1 | no warning |

To see a failure, break a second copy:

```sh
cp -R dusk dusk-faint
```

Save this as `dusk-faint/tokens/faint-time.tokens.json`. It paints secondary text in the colour of the surface behind
it:

```json title="test/fixtures/theme_design/faint-time.tokens.json"
{
  "$schema": "https://www.designtokens.org/schemas/2025.10/format.json",
  "color": {
    "text": {
      "$type": "color",
      "secondary": {
        "$value": "{color.surface.base}"
      }
    }
  }
}
```

Add it to the base files of `dusk-faint/theme.json`:

```json title="test/fixtures/theme_design/faint.json"
{
  "tokens": {
    "base": [
      "tokens/primitives.tokens.json",
      "tokens/theme.tokens.json",
      "tokens/semantic.tokens.json",
      "tokens/components.tokens.json",
      "tokens/accent.tokens.json",
      "tokens/faint-time.tokens.json"
    ]
  }
}
```

```sh
lux-theme check dusk-faint
```

The check fails with `theme.contrast.error`. Each diagnostic reads `severity [rule] where: message`, and a contrast
message names the two tokens, the ratio found and required, the palette, the option values and the contexts. The rule
says where to look:

| Rules that start with | Look at |
|-----------------------|---------|
| `theme.manifest`, `theme.contract` | The identity and required members of `theme.json` |
| `theme.token`, `theme.colour`, `theme.alias` | A token file: a missing token, a wrong type or a broken alias |
| `theme.layout` | A layout or `layoutDefaults` |
| `theme.icon`, `theme.svg`, `theme.decoration` | An SVG file or its entry in the manifest |
| `theme.option`, `theme.settings` | `options` or `settings` |
| `theme.filter`, `theme.surface` | `filters` or `surfaces` |
| `theme.contrast` | Two colours that are too close |
| `theme.path`, `theme.file`, `theme.limit` | A file name, an unexpected file or a size limit |

`--strict` turns every warning except a contrast warning into an error. The official themes are checked that way.

## Check and pack

When the theme passes, pack it into one file and check what you packed:

```sh
lux-theme check --strict dusk
lux-theme pack dusk -o dusk.lux
lux-theme check dusk.lux
```

`pack` normalises the SVG and JSON files and prints the SHA-256 digest of the bundle. Packing the same folder again
gives the same bytes. For a build script, `--json` prints the result as one JSON document:

```sh
lux-theme check --json dusk.lux
```

## Use your theme

Build your folder into Lux with the CMake variable `LUX_THEMES`, which lists the theme folders a build embeds. You need
the tools that [CONTRIBUTING](../../CONTRIBUTING.md) lists for a desktop build.

```sh
cmake --preset release -DLUX_BUILD_TESTS=OFF -DLUX_THEMES="dusk;themes/daylight"
cmake --build --preset release
```

The build compiles `dusk` with `lux-theme` and stops if the theme is rejected. The list replaces the official themes,
and its first folder is the default, so this player starts with Dusk and also holds Daylight. It takes folders, not
`.lux` bundles. CMake remembers the list in the build directory; configure with `-ULUX_THEMES` to embed the official
themes again. [Embedding themes](../architecture/theme-bundle.md#embedding-themes-in-the-build) covers cross builds.

Two settings choose what a player draws from what it embeds:

- `ui.theme.id` is the `id` of a manifest, such as `cat.lux.theme.daylight`. Empty selects the default theme.
- `ui.theme.options` is a list of `name=value` entries, such as `accent=amber`.

Use the active theme's declarations when offering choices in an app. Omitting an entry selects its declared
default. A well-formed entry for a name absent from the theme is retained without applying it. An invalid
value for a declared name or a duplicate selection for that name fails theme resolution.

The desktop player draws its default theme when it does not embed the `id` it is given; `lux_ui_create` in the C API
fails instead. To see your theme, play a file with the [`lux-cli`](lux-cli.md) of this build.

Keep the `.lux` file and its source. [Signing a theme](signing-a-theme.md) describes how you will publish releases from
Lux 1.0.

## Register a bundle while the player runs

A tool that edits or previews themes can give a `.lux` bundle to a running player instead of building it in. This needs
a build of Lux configured with `-DLUX_THEME_RUNTIME_LOADER=ON`, which links the theme parser into the player
([compiled and runtime themes](../architecture/compiled-and-runtime-themes.md) lists what that costs). The npm package
and the default web, Apple and Android builds leave it out. Such a player registers nothing and reports
`theme.registry.unavailable`.

The steps are the same everywhere:

1. Register the bytes of the bundle. The player checks them as `lux-theme check` does.
2. Set `ui.theme.id` to the identifier of the theme. A UI that is already open changes without stopping playback.
3. Read the theme report. It says whether the operation worked and lists every diagnostic. Before there is a UI, it
   describes the registration, and creating the UI writes a new one.

Registering the same `id` again replaces the theme, at once if the settings already select it, so you can register each
saved bundle of a theme you are editing. A lower `version` needs an explicit downgrade, and the `id` of a theme that
the build holds needs an explicit change of publisher. You can also pass the digest of the bundle, as the 64
hexadecimal digits that `pack` prints after `sha256:`, and a bundle that differs is refused. When
`ui.theme.signature` is `required`, every registration is refused, because Lux does not verify signatures yet.

In C, the report is JSON text:

```c title="test/c_api/theme_guide_sample.c"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

static void PrintThemeReport(lux_handle player) {
  size_t size = 0;
  char* report = NULL;
  if (lux_theme_read_report(player, NULL, &size) !=
      LUX_STATUS_BUFFER_TOO_SMALL) {
    return;
  }
  report = malloc(size);
  if (report != NULL &&
      lux_theme_read_report(player, report, &size) == LUX_STATUS_OK &&
      fwrite(report, 1, size, stdout) == size) {
    putchar('\n');
  }
  free(report);
}

int UseDuskTheme(lux_handle player, const uint8_t* bundle, size_t bundle_size) {
  static const char kKey[] = "ui.theme.id";
  static const char kDusk[] = "com.example.theme.dusk";
  lux_theme_registration registration = {0};
  uint8_t registered = 0;
  int selected = 0;
  registration.struct_size = sizeof(registration);
  registration.bundle = bundle;
  registration.bundle_size = bundle_size;
  if (lux_theme_register(player, &registration, &registered) == LUX_STATUS_OK &&
      registered != 0) {
    selected = lux_settings_set(player, kKey, sizeof(kKey) - 1, kDusk,
                                sizeof(kDusk) - 1) == LUX_STATUS_OK;
  }
  PrintThemeReport(player);
  return selected;
}
```

On the web, `registerTheme` returns the report:

```js title="web/samples/theme_guide_sample.mjs"
export function useTheme(player, bundle) {
  const registration = player.registerTheme(bundle);
  if (!registration.registered) {
    return registration;
  }
  player.setSetting("ui.theme.id", registration.id);
  return player.getThemeReport();
}
```

In Swift:

```swift title="tools/apple/swiftpm-consumer/Tests/LuxConsumerTests/ThemeGuideSample.swift"
import Foundation
import LuxConsumer

@MainActor
func useTheme(_ bundle: Data, on player: LuxPlayer) throws -> LuxThemeReport? {
    let registration = try player.registerTheme(bundle)
    guard registration.registered == true else {
        return registration
    }
    try player.setSetting(registration.id, for: LuxSettings.uiThemeId)
    return try player.themeReport
}
```

In Kotlin:

```kotlin title="antumbra/android/core/src/test/kotlin/com/example/themes/ThemeGuideSample.kt"
package com.example.themes

import cat.lux.core.LuxPlayer
import cat.lux.core.LuxThemeReport
import cat.lux.settings.LuxSettings

fun useTheme(player: LuxPlayer, bundle: ByteArray): LuxThemeReport? {
    val registration = player.registerTheme(bundle)
    if (registration.registered != true) {
        return registration
    }
    player.setSetting(LuxSettings.UI_THEME_ID, registration.id)
    return player.themeReport
}
```
