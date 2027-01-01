# Theme icons

A theme can replace the artwork of every Lux control. This guide covers which icons you can replace, the SVG that is
accepted, how an icon takes its colour and how to name the parts that an animation moves. The contract behind it is
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), "Icons and decorations".

**Status:** `lux-theme` checks and packs theme icons as described here. No player draws them yet: the renderers still
draw their own artwork.

## Try the examples

The files in this guide go on top of a copy of the official [Daylight theme](../../themes/daylight/theme.json), which
already lists an icon file for every replaceable icon. Copy `themes/daylight`, give the theme your own `id`, replace
the files and check the folder with [`lux-theme`](../../antumbra/apps/lux-theme/README.md):

```sh
lux-theme check --strict my-theme
lux-theme pack --strict -o my-theme.luxtheme my-theme
```

The Daylight theme reports some contrast warnings. A warning does not reject a theme.

## Which icons you can replace

The `icons` member of `theme.json` maps an icon name to a file, such as `"volume_on": "icons/volume-on.svg"`. Names
use underscores. File names are lower case and sit directly under `icons/`.

| Name | Shows |
|------|-------|
| `play`, `pause` | The play control |
| `volume_on`, `volume_low`, `volume_off` | The volume level and mute |
| `fullscreen_enter`, `fullscreen_exit` | The full-screen control |
| `captions` | The captions control |
| `settings` | The settings menu |
| `pip` | Picture-in-Picture |
| `seek`, `seek_back`, `seek_forward` | Seeking and step-seek feedback |
| `skip_ad` | Skipping an advertisement |
| `open_external` | A link that leaves the player |
| `spinner` | Loading and buffering |
| `error` | An error message |
| `dot` | A small marker |

If your theme leaves one out, the player uses the Lux artwork for it, and `lux-theme check` reports the warning
`theme.icon.omitted`. With `--strict`, which official themes must pass, the warning is an error. A name that is not in
the table is `theme.icon.unknown`.

The statistics button that the web element adds has no name in the table and always shows the Lux drawing.

## The SVG you can use

An icon is one SVG file with a `viewBox`. Draw it on a 24 by 24 grid so that it lines up with the icons you do not
replace.

| Allowed | Names |
|---------|---|
| Elements | `svg`, `g`, `path`, `rect`, `circle`, `ellipse`, `line`, `polyline`, `polygon`, `defs`, `linearGradient`, `radialGradient`, `stop`, `clipPath` |
| Fill | `fill`, `fill-rule`, `fill-opacity`, `opacity` |
| Stroke | `stroke`, `stroke-width`, `stroke-linecap`, `stroke-linejoin`, `stroke-miterlimit`, `stroke-dasharray`, `stroke-dashoffset`, `stroke-opacity` |
| Paint values | `currentColor`, `none`, or a gradient in the same file, written `url(#id)` |
| Clipping | `clip-path`, `clip-rule`, `clipPathUnits` |
| Structure | `viewBox`, `xmlns`, `id`, `data-token`, the geometry of each shape and the placement of each gradient |

A gradient stop takes `offset`, `stop-opacity`, and either `stop-color="currentColor"` or `data-token`. Everything else
is rejected with `theme.svg.invalid`, including text, images, filters, masks, patterns, `style`,
`transform`, scripts, animation elements, links and literal colours. Export with transforms applied and styles written
as attributes. An icon can hold up to 4,096 path commands; past that it is `theme.svg.limit`. `lux-theme pack` rewrites
shapes as paths, so the packed file does not look like the one you drew.

## Colour

Paint with `currentColor` and the icon follows the colour of its control, in every scheme and contrast level. This
spinner fades from nothing to the control colour along a gradient:

```xml title="test/themes/guide/icons/icons/spinner.svg"
<svg viewBox="0 0 24 24">
  <defs>
    <linearGradient id="tail" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0" stop-color="currentColor" stop-opacity="0"/>
      <stop offset="1" stop-color="currentColor"/>
    </linearGradient>
  </defs>
  <circle id="arc" cx="12" cy="12" r="9" fill="none" stroke="url(#tail)" stroke-width="3" stroke-dasharray="42 15"/>
</svg>
```

To paint one shape or gradient stop with a particular colour, name a colour token of the contract in `data-token`:

```xml title="test/themes/guide/icons/icons/error.svg"
<svg viewBox="0 0 24 24">
  <circle id="ring" cx="12" cy="12" r="10" fill="none" stroke="currentColor" stroke-width="2"/>
  <rect id="stem" x="11" y="6" width="2" height="8" data-token="color.accent.played"/>
  <circle id="point" cx="12" cy="17" r="1.25" data-token="color.accent.played"/>
</svg>
```

The token changes with the scheme like every other colour. `lux-theme` does not yet check that the name is a colour
token, and it runs no contrast test on colours named this way, so check both yourself.

## Parts that animations move

Give a shape an `id` and it becomes a **part**. An animation can then move it on its own as `icon.<id>`. This volume icon
has three:

```xml title="test/themes/guide/icons/icons/volume-on.svg"
<svg viewBox="0 0 24 24">
  <path id="speaker" d="M 3 9 L 7 9 L 12 5 L 12 19 L 7 15 L 3 15 Z"/>
  <path id="near" d="M 15 8 C 17 10 17 14 15 16" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"/>
  <path id="far" d="M 18 5 C 22 9 22 15 18 19" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"/>
</svg>
```

An `id` is unique within its file. [Animating a theme](animating-a-theme.md) lists the slots that can target an icon
and the properties a track can change.

## AirPlay and Cast

The platform draws the AirPlay and Cast buttons, because their glyphs and connection states belong to it. A theme
cannot supply `airplay` or `cast` artwork: the manifest entry is `theme.icon.route`, and a file of that name is
`theme.svg.invalid`. No shape can use either name as its `id`.

You can tint and size the buttons with `routeControls`. These are members to add to `theme.json`:

```json title="test/themes/guide/icons/theme.patch.json"
{
  "id": "cat.example.theme.icons",
  "name": "Icon examples",
  "routeControls": {
    "airplay": {
      "tint": "{color.control.foreground}",
      "activeTint": "{color.control.foreground}",
      "size": "{target.minimum}"
    }
  }
}
```

`tint` and `activeTint` name colour tokens, and `size` names a dimension token greater than zero. Renderers apply what
their platform supports and keep its minimum hit area. Both tints need a 3:1 contrast against
`color.control.background` in every scheme, or the theme is rejected with `theme.contrast.error`.
