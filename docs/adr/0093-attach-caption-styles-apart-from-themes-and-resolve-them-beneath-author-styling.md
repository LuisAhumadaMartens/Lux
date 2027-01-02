# 0093 — Attach caption styles apart from themes and resolve them beneath author styling

- **Status:** Accepted on merge
- **Date:** 2026-12-29
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2465

## Context

The basic look of a plain caption is its text colour, the edge of its glyphs and the box behind it. Until now that
look came from the player theme. The desktop renderer read `color.text.primary`, `color.surface.scrim`,
`spacing.small` and `radius.small`; the web layer read `player.captions.text` and `player.captions.window`, which
alias the same two colours; and each renderer kept its own padding and radius. A theme that changed the colour of its
controls changed the captions with it, and an app could not change one without the other.

The maintainer decided that caption styling is its own feature
([#2465](https://github.com/LuisAhumadaMartens/Lux/issues/2465)): a caption style is attached apart from the player
theme, a theme may name one to suggest, and neither depends on the other. Styling carried by the caption file keeps
working, and the device's caption preferences win where the platform requires it. The order is: the device
preferences where required, then the author's styling, then the attached caption style, then the device default.

Three things were undecided.

1. **Where the order is applied.** [ADR-0035](0035-text-cue-model-styling-and-ass-renderer.md) made the viewer's
   explicit choices win field by field over the author. `ResolveCaptionPreferences` does that once in Umbra, and every
   renderer applies the result over the author's runs. The layers beneath the author had no owner: each renderer held
   its own defaults.
2. **What "the device default" is.** `CaptionPreferences` carries only the values the platform says must replace the
   author's. Media Accessibility also holds values the viewer chose with "use content if available". They are
   meant for captions that carry no styling, and no port reported them.
3. **How a style reaches a player** on the C++ surface, the C ABI, the web SDK and the Swift and Kotlin SDKs, and how
   a theme suggests one without depending on it.

## Decision drivers

- One implementation of the order, in Umbra. A renderer gains one rule and no state.
- A caption style can never remove the author's styling or a required device preference.
- The same way to register and select as run-time themes
  ([ADR-0080](0080-register-run-time-themes-with-the-player-and-follow-the-theme-settings-live.md)), so an integrator
  learns one pattern.
- A style is data from outside the app: bounded, validated, with every refusal reported.
- The default look is today's look.
- State belongs to a player, never to the process.

## Considered options

For the order:

1. **Umbra resolves one complete base look and publishes it beside the preferences.** A renderer draws the required
   preference, else the author's value, else the base look.
2. **Each renderer merges the four layers.** The frame would carry the style and the device default as two more
   optional sets.
3. **Umbra writes the resolved colours into every run.** A renderer would merge nothing.

For the attachment:

1. **Register with the player, select through a setting**, as themes do.
2. **A setting that holds the whole document.**
3. **One attach call that holds a single style.**

For the theme's suggestion:

1. **A manifest member that writes the selecting setting in the theme's settings layer.**
2. **A theme carries a caption style inside its folder.**

## Decision

Chosen options: **1, 1 and 1.**

### The format

A caption style is one JSON document of at most 65536 bytes. `captions/caption-style.schema.json` is its schema and
the [caption styles reference](../reference/caption-styles.md) describes every member.

- `format` is `1`, and a player refuses a format it does not know. `id` is a reverse-DNS identifier with the pattern
  of a theme identifier. `name` is shown where a person picks a style.
- `text` has a `colour`. `outline` has a `colour` and a `width`. `shadow` has a `colour` and the offsets `x` and
  `y`. `background` has a `colour` and optionally a `padding` and a corner `radius`.
- A colour is sRGB as `#rrggbb` or `#rrggbbaa`. A background with an alpha of `00` is transparent.
- Lengths are in em of the caption font size, so a box grows with the size the viewer chose. The desktop renderer
  already scaled its padding with that size.
- Every group is optional. A group a style leaves out falls to the next layer. `outline` and `shadow` are one unit,
  the edge: a style that has either decides the whole edge, and a width or an offset of 0 says that there is none.
- A member the format does not name is refused, as in a theme manifest. A shadow is a hard copy of the glyphs: the
  desktop rasteriser draws no blur, and a member that one renderer cannot draw is left for a later format.
- A style holds no font, image, URL or script, so it needs no signature.

The validator reports every problem of a document with a rule, the JSON pointer of the member and a message, up to
32 diagnostics. A document is refused on any error. `caption_style.contrast` is a warning: the text and a background
that is at least half opaque differ by less than 4.5 to 1.

`captions/default.json` is the one bundled style, `cat.lux.captions.default`. It is today's look: text `#f8fafc`,
no edge, and a box of black at 72 per cent with a padding of 0.667 em and a radius of 0.333 em, which are 8 and 4
pixels at the 12-pixel caption size of the desktop. A bundled style is complete, so it ends every fallback. It is
compiled into Umbra from that file.

### The order

Umbra resolves two values for a renderer.

- **`preferences`**, as before: a value the app or the viewer set explicitly through a `text.*` setting, else the
  value the platform requires. Each member is absent when nothing must replace the author's value.
- **`style`**, new: the complete base look. For each field it is the attached caption style, else the device
  default, else the bundled style. `ResolveCaptionAppearance` computes it.

A renderer draws, for each field, the `preferences` member when it is set, else the author's value when the cue
carries one, else the `style` member. That is the order the maintainer set, and a renderer holds no default of its
own.

The fields of `style` resolve one at a time:

| Field | Attached style | Device default | Bundled |
| --- | --- | --- | --- |
| Text colour | `text.colour` | Text colour and opacity, each over the bundled value | `text.colour` |
| Edge | `outline` and `shadow` as one unit | The edge style, as `edge_style` | None |
| Background colour | `background.colour` | Background colour and opacity, each over the bundled value | `background.colour` |
| Padding and radius | `background.padding`, `background.radius`, each alone | None | The bundled box |
| Window | None | Window colour and opacity over transparent black | Transparent |
| Font family and size scale | None | The family and the scale | `default` and 1 |

- A device default edge keeps the five names of `CaptionEdgeStyle`, because `raised` and `depressed` paint two
  colours and renderers already draw them. `style` therefore has either `edge_style` or `outline` and `shadow`,
  never both.
- A device colour without an opacity keeps the alpha beneath it, and an opacity replaces the alpha. This is what
  the desktop renderer does with a required colour.
- `text.style_source` set to `settings` ignores the device default, as it ignores the required platform values.
- A caption style has no window, font or size: the issue lists none of them, and a viewer who needs a larger or a
  different font says so through the device or through the `text.*` settings.

### The device default in the port contract

`CaptionPreferences` gains a member `defaults` of the new type `CaptionDefaults`: font family, size scale, text,
background and window colour and opacity, and edge style, each optional. A port fills a field of `defaults` with a
value the viewer chose and the platform does not require, and leaves a field empty when the platform has no such
value. A value is never in both sets. The member is additive and defaults to empty, so `kApiVersion` is unchanged
and a port that fills nothing keeps today's behaviour. The observer already carries the whole structure, so a change
of a default reaches Umbra the way a change of a required value does.

- **Apple and the macOS desktop port** read Media Accessibility. A value with the behaviour "use value" stays
  required. A value with "use content if available" moves from being dropped to `defaults`.
- **Android** has no such distinction: what the viewer set in `CaptioningManager` stays required.
- **Web, Linux and Windows** report nothing, so the bundled style is their device default.

### Registration and selection

A player holds its caption styles in a `CaptionStyleStore`: the bundled style and up to 64 registered ones.

- `Register` validates a document and holds it under its `id`. Registering an `id` again replaces the style, so an
  author sees each saved file. The `id` of a bundled style is refused (`caption_style.registry.bundled`), and a 65th
  style is refused (`caption_style.registry.full`). A refused document changes nothing.
- `text.caption_style.id` selects. It is a `live` setting for the integrator, empty by default. An empty value
  attaches nothing, so captions follow the device. An `id` the player does not hold attaches nothing either, and is
  attached at once when it is registered, in either order.
- The store belongs to the player's caption frame projector, which exists without the UI module. A style needs no
  theme and no controls.

The public surfaces wrap the store and add no rule, as ADR-0080 did for themes:

- **C ABI.** `lux_caption_style_register(player, json, json_size, &registered)` and
  `lux_caption_style_read_report(player, json, &json_size)`. `LUX_STATUS_OK` means the call ran and `registered` says
  whether the player holds the style. The report is canonical JSON with `operation` (`registration` or `selection`),
  `registered`, `applied`, `id` and `diagnostics`, each with `severity`, `rule`, `member` and `message`. A selection
  of an `id` the player does not hold reports `caption_style.selection.unknown`. There is one report slot for each
  player, apart from the theme report. Both functions are additions, so `LUX_C_API_VERSION` stays 1.
- **Web.** `LuxPlayer.registerCaptionStyle(json)` and `LuxPlayer.getCaptionStyleReport()`.
- **Apple and Android.** The Swift and Kotlin SDKs wrap the two functions.
- **Desktop.** `DesktopWindow::RegisterCaptionStyle` returns the report as a C++ value, and the window resolves
  `style` with the same function for the cues it draws.

### The caption frame

The caption document gains `style` after `preferences`: `id` (the attached style or `null`), `text`, `edge_style`,
`outline` (`{colour, width}` or `null`), `shadow` (`{colour, x, y}` or `null`), `background`
(`{colour, padding, radius}`), `window`, `font_family` and `font_size_scale`. Colours are `#rrggbbaa`. Every member
is present, so a renderer needs no fallback. The document's version changes when `style` changes, so a renderer that
repaints on a new version follows a registration or a selection without new state.

### What a theme may do

A theme names a caption style with the manifest member `captionStyle`, which holds an `id`. The contract maps it to
`text.caption_style.id` in the theme's settings layer, as `fit` maps to `ui.video.fit`. The integrator's and the
viewer's layers lie above that layer, so the member is a suggestion. An `id` the player does not hold attaches
nothing, so a theme works without the style and a style works without the theme.

The tokens `player.captions.text` and `player.captions.window` leave the theme contract when the renderers read
`style`. `player.captions.font_size` stays: the size of a caption belongs to the density of the theme and to the
viewer's scale, and a caption style has no size.

## Consequences

**Positive**
- The order lives in two functions of Umbra and is tested there. A renderer gains one rule.
- An app changes the captions without a theme, and a theme without the captions.
- A viewer's unforced device choices are followed for the first time, beneath the author's styling.
- An integrator who knows how to register a theme knows how to register a caption style.

**Negative / costs**
- The captions stop following the theme's colours. A theme whose `color.text.primary` or scrim differs from the
  bundled style draws different captions once its renderer reads `style`, and the high-contrast scheme no longer
  changes them. The device's caption preferences are the accessibility path for captions.
- Lengths in em match today's pixels at the default density only. At the television density the padding becomes 12
  pixels where the token gave 16, so the goldens of the renderers are recorded again when they move.
- The web layer draws its box around each run with no padding and no radius today. It takes the bundled box when it
  moves, which changes its look to the desktop's.
- The ABI grows by two functions.

**Follow-ups**
- The registration functions on the C ABI, the web SDK and the Swift and Kotlin SDKs, with the report.
- The desktop renderer and the web layer read `style`; `DesktopWindow::RegisterCaptionStyle`.
- The Apple renderer reads `style`; the Apple and macOS ports fill `defaults`.
- The `captionStyle` manifest member, and the removal of the two caption colour tokens.

## Pros and cons of the options

### Umbra resolves one complete base look
- Good, because the four layers become two values and a renderer's rule is one line longer.
- Good, because the layers beneath the author are tested once, without a renderer.
- Bad, because the frame carries a second set of look values beside `preferences`.

### Each renderer merges the four layers
- Good, because the frame only reports facts.
- Bad, because four renderers would each implement the order, and the desktop and the web layer already differ in
  how they merge two layers.

### Umbra writes the resolved colours into every run
- Good, because a renderer merges nothing.
- Bad, because the box, the window and the edge belong to a cue and not to a run, and because a required
  background preference removes the author's run backgrounds, which a renderer must still tell apart.

### Register with the player, select through a setting
- Good, because the setting stays the single source of the selection, so permalinks, stored values and the settings
  panel need no second path.
- Good, because a theme's suggestion is a value in a lower settings layer and needs no mechanism of its own.
- Bad, because the outcome of a selection is read in a second call.

### A setting that holds the whole document
- Good, because no function is added.
- Bad, because a setting has no place to report why a document was refused, a theme cannot name a style, and a
  document in a permalink or in stored user values is copied wherever the setting goes.

### One attach call that holds a single style
- Good, because it is the smallest surface.
- Bad, because a viewer cannot choose among styles, and a theme has nothing to name.

### A manifest member that writes the selecting setting
- Good, because the theme and the style stay independent files with independent lifetimes.

### A theme carries a caption style inside its folder
- Good, because one file delivers both.
- Bad, because it makes the caption look part of the theme again, which the maintainer ruled out.

## References

- [ADR-0035](0035-text-cue-model-styling-and-ass-renderer.md),
  [ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md),
  [ADR-0080](0080-register-run-time-themes-with-the-player-and-follow-the-theme-settings-live.md),
  [ADR-0087](0087-move-captions-around-visible-ui.md)
- [Caption styles](../reference/caption-styles.md), [UI projection](../architecture/ui-projection.md),
  [Port contract](../architecture/port-contract.md)
- #2465
