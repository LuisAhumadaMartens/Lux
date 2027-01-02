# Caption styles

A caption style is a small JSON file that sets the basic look of plain captions: the colour of the text, the edge
around its glyphs, and the box behind it. An app attaches one to a player.
[ADR-0093](../adr/0093-attach-caption-styles-apart-from-themes-and-resolve-them-beneath-author-styling.md) records the
decisions behind this page.

## Caption styles and player themes

A caption style and a [player theme](theme-format.md) are two files with two jobs.

| | Player theme | Caption style |
| --- | --- | --- |
| Styles | The controls, panels, icons, fonts and layout of the player | The text, edge and box of captions |
| File | A theme folder with a `theme.json` manifest, shipped as a `.lux` bundle | One JSON document |
| Selected by | `ui.theme.id` | `text.caption_style.id` |
| Needs | The UI module | Nothing: a player without controls draws captions with it |
| Yields to | Nothing in the media | The caption file's own styling and the device's caption preferences |

Neither depends on the other. Changing the theme leaves the captions as they are, and attaching a caption style
changes no control. A theme may name a caption style to suggest. The app's or the viewer's choice replaces the
suggestion, and a theme works when the player does not hold the style it names.

## What a caption style never replaces

A caption style is the look of a caption that says nothing about its own look. Lux draws each field of a caption
from the first of these that has a value:

1. A caption preference the device requires, or one the app or the viewer set through a `text.*` setting.
2. The styling in the caption file: WebVTT `::cue` rules and classes, TTML and IMSC styles, positioned or coloured
   cues.
3. The attached caption style.
4. The device's caption preferences that it does not require.
5. The bundled default.

So a style never removes a speaker colour that the author wrote, and it never undoes a size, colour or edge that a
viewer needs. With no caption style attached, captions follow the device's caption preferences and then the bundled
default. [Text styling](../architecture/text-styling.md) lists the preferences and their settings.

## The file

```json
{
  "$schema": "https://lux.cat/schemas/caption-style/1/caption-style.schema.json",
  "format": 1,
  "id": "com.example.captions.cinema",
  "name": "Cinema",
  "text": { "colour": "#fff4d6" },
  "outline": { "colour": "#000000", "width": 0.06 },
  "shadow": { "colour": "#00000099", "x": 0.05, "y": 0.05 },
  "background": { "colour": "#00000000", "padding": 0.5, "radius": 0.25 }
}
```

| Member | Required | Value |
| --- | --- | --- |
| `$schema` | No | The address of the schema, for editors |
| `format` | Yes | `1`. A player refuses a format it does not know |
| `id` | Yes | A reverse-DNS identifier of three to eight lower-case labels and at most 128 bytes, unique among the styles a player holds |
| `name` | Yes | The name shown where a person picks a style, 1 to 64 characters |
| `text` | No | `colour`: the colour of text that carries none of its own |
| `outline` | No | `colour` and `width`: a line around every glyph. `width` is 0 to 0.25, and 0 draws none |
| `shadow` | No | One shadow, or a list of one to three. Each has `colour`, `x` and `y`, and optionally `blur`: a copy of every glyph behind it, moved right by `x` and down by `y` and softened by `blur`. With the default `em`, offsets are −0.5 to 0.5 and blur is 0 to 1. With `unit: "px"`, offsets are −32 to 32 and blur is 0 to 64 logical pixels. The optional `opacity` multiplies the colour alpha by a value from 0 to 1. A shadow with no offset and no blur draws none |
| `background` | No | `colour`, and optionally `padding` and `radius`: the box behind the text of a cue. `padding` and `radius` are 0 to 1 |

- A colour is sRGB, written `#rrggbb` or `#rrggbbaa`. The last two digits are the alpha, from `00` for transparent
  to `ff` for opaque. A background of `#00000000` is transparent.
- Lengths are in em of the caption font size, so the box and the edge grow when the viewer enlarges the text.
- A group the file leaves out says nothing: that part of the look comes from the device or from the bundled default.
  `outline` and `shadow` count as one part, the edge. A style with either decides the whole edge, so a style with only
  a shadow draws no outline.
- `blur` is the blur radius of CSS `text-shadow`: the shadow fades out over that distance. A list draws its first
  shadow on top, as CSS does, so a style can put a tight dark shadow over a wide soft one:

  ```json
  "shadow": [
    { "colour": "#000000d9", "x": 0, "y": 0, "blur": 0.111 },
    { "colour": "#000000bf", "x": 0, "y": 0.056, "blur": 0.222 },
    { "colour": "#00000080", "x": 0, "y": 0.111, "blur": 0.667 }
  ]
  ```

- A style has no font and no size. They come from the theme's density and from the viewer's settings.
- A member this page does not list is refused.

The [schema](../../captions/caption-style.schema.json) states the same rules for an editor.

## Validation

A player checks a style when it is registered and refuses it on any error. It reports every problem it finds, up to
32, each with a rule, the JSON pointer of the member and a message.

| Rule | Meaning |
| --- | --- |
| `caption_style.size` | The document is larger than 65536 bytes |
| `caption_style.json` | The text is not one JSON object, repeats a key, is not UTF-8, or nests too deeply |
| `caption_style.format` | `format` is missing or is not `1` |
| `caption_style.id` | `id` is missing or is not a reverse-DNS identifier |
| `caption_style.name` | `name` is missing, empty or longer than 64 characters |
| `caption_style.member` | A member is not part of the format |
| `caption_style.required` | A group lacks a member it needs |
| `caption_style.colour` | A colour is not `#rrggbb` or `#rrggbbaa` |
| `caption_style.value` | A member has the wrong type, or a number is outside its range |
| `caption_style.registry.bundled` | The `id` belongs to a style of the build |
| `caption_style.registry.full` | The player already holds 64 registered styles |
| `caption_style.contrast` | Warning: the text and a background that is at least half opaque differ by less than 4.5 to 1 |

A warning does not refuse a style.

## The styles of the build

Every build holds two styles.

`cat.lux.captions.default`, in [`captions/default.json`](../../captions/default.json), is the look Lux had before
caption styles. The bundled default pairs near-white text with a rounded black box at 72 per cent and uses no edge.

Selecting it differs from selecting nothing. With an empty `text.caption_style.id`, the device's unrequired
preferences fill the look before the default does. With `cat.lux.captions.default` attached, the default's text,
edge and box come first.

`cat.lux.captions.soft`, in [`captions/soft.json`](../../captions/soft.json), is the look of the official themes,
which suggest it: white text with no box and three soft shadows, `0 0 2px` at 85 per cent, `0 1px 4px` at 75 per cent
and `0 2px 12px` at 50 per cent black, at every font size. A player without an official theme keeps the default box.

The player reserves both identifiers for its built-in styles.

## Attaching a style

A player holds the bundled style and up to 64 registered ones. Registering an `id` again replaces that style.

`text.caption_style.id` selects the attached style. It is empty by default. An `id` the player does not hold
attaches nothing, and is attached at once when a style with that `id` is registered, so the order of the two steps
does not matter.

### A theme's suggestion

A theme manifest may name a style with its `captionStyle` member:

```json
{ "captionStyle": "com.example.captions.cinema" }
```

The member is the theme layer of `text.caption_style.id`, as `fit` is of `ui.video.fit`, so the setting's usual order
decides: a value the app or the viewer sets replaces the theme's suggestion, and an empty value there attaches no
style at all. An identifier that is not a reverse-DNS name of three to eight lower-case labels refuses the theme with
`theme.settings.value`. An identifier the player does not hold is accepted and attaches nothing, so a theme works
without the style it names. See the [theme format](theme-format.md).

Umbra resolves the attached style, the device's unrequired preferences and the bundled default into the `style`
member of the [caption document](../architecture/ui-projection.md#the-document), which every renderer reads.

The store, the setting and the `style` member exist today. The desktop player draws from the resolved style
([desktop captions](../architecture/desktop-ui.md#caption-styles)), and `lux-cli --caption-style <file>` registers one.
The registration functions of the C ABI and the SDKs, and the other renderers that draw from `style`, follow in the
issues that ADR-0093 lists; until a renderer moves, it draws the bundled look from the theme's tokens as before.
