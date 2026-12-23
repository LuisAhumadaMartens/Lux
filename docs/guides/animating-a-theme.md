# Animating a theme

**Status:** this guide describes the format decided in
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md). The theme engine is
not built yet, so nothing here runs today. The
[theme schema and example manifests](../../design/contract/README.md) are the nearest thing to try.

A Lux theme animates through data in `theme.json`. You describe keyframes over vector properties, and the player
plays them. There is no script, no expression and no ready-made effect: Lux gives you slots and primitives, and
the animation is yours to design. The official themes are made the same way, from the same primitives, in their
own folders.

## Slots

A slot is a moment the player can animate. The player decides when a slot plays, and your theme decides what
plays. Give a slot one animation, or leave it out and nothing animates there.

| Slot | Kind | Plays when | What you can target |
|------|------|------------|---------------------|
| `controls.show` | transition | The controls appear | `region.top`, `region.centre`, `region.bottom`, `region.edge`, and `items` for the items inside them |
| `controls.hide` | transition | The controls hide | The same |
| `loading` | loop | A source is loading before its first frame | `icon` (the `spinner` icon), `icon.<part>`, `decoration.<name>` |
| `buffering` | loop | Playback has stalled | The same |
| `playPause` | transition | The play control changes between `play` and `pause` | `icon`, `icon.<part>` |
| `volume` | transition | The volume control changes among `volume_on`, `volume_low` and `volume_off` | `icon`, `icon.<part>` |
| `captionsToggle` | transition | Captions are turned on or off | `icon`, `icon.<part>` |
| `fullscreenToggle` | transition | The player enters or leaves full screen | `icon`, `icon.<part>` |
| `seek` | transition | A step seek by key, button or double tap | `icon` (the `seek_back` or `seek_forward` feedback icon), `icon.<part>`, `decoration.<name>` |
| `scrub` | transition | Scrubbing starts or ends | `knob`, `track`, `preview` |
| `error` | transition | An error message appears | `icon` (the `error` icon), `icon.<part>`, `region.centre` |

A **transition** plays once, and a **loop** repeats for as long as its state lasts. Each transition has a
direction:

- `controls.show` and `controls.hide` are two animations, and each plays forwards.
- `playPause`, `fullscreenToggle`, `captionsToggle` and `scrub` play forwards for the first change (play to
  pause, entering full screen, captions on, scrubbing starts) and backwards for the opposite one.
- `volume` plays forwards for every change among its three icons.
- `seek` and `error` play forwards each time. For a seek backwards the player mirrors horizontal offsets.

**End at rest.** At both ends of a transition, anything still on screen must look as it does when nothing is
moving: full opacity, no offset, a scale of 1, a rotation that is a multiple of 360 degrees, the outline of
that state's icon, an untrimmed stroke and its own token colours. Something that is not on screen in that state,
such as the hidden controls or the time preview after scrubbing, can end anywhere. `lux-theme check` reports a
track that breaks this.

AirPlay and Cast draw their own connection states. Their glyphs expose no parts to tracks, and `airplay` and
`cast` cannot supply path or clip geometry.

A **part** is a shape in an icon's SVG file that has an `id`. `icon.arc` targets the shape with `id="arc"`.

## Primitives

A **track** animates one property of one target through 2 to 16 keyframes.

| Property | Value of a keyframe | Bound |
|----------|---------------------|-------|
| `opacity` | A number | 0 to 1 |
| `translate` | `[x, y]`, as fractions of the target's box | −2 to 2 |
| `scale` | `[x, y]` factors | 0 to 4 |
| `rotate` | Degrees | −1080 to 1080 |
| `path` | The name of an icon or decoration whose outline the target takes | See [Morphing](#morphing-between-two-icons) |
| `trim` | `[start, end]`, as fractions of a stroke's length | 0 to 1 |
| `dash_offset` | An offset along a dashed stroke, in view box units | −1000 to 1000 |
| `clip` | The name of a decoration to clip the target with | Same rule as `path` |
| `fill`, `stroke` | A colour token such as `{color.accent.played}` | Interpolated in OKLCH |
| `stop_color` | A colour token, for the gradient stop given by `stop` | Interpolated in OKLCH |
| `stop_offset` | The position of the gradient stop given by `stop` | 0 to 1 |

`scale` and `rotate` turn about the centre of the target's box unless the track sets `origin`.

Every primitive acts on vector artwork. There is no blur, no channel offset and no other pixel effect in an
animation. A colour is always a token, never a literal value, so it follows the scheme and the contrast rules.
In a loop, every colour keyframe must keep the contrast its target needs.

## Timing

- `duration_ms` is the length of a transition, or of one pass of a loop.
- `delay_ms` waits before a transition starts.
- Each keyframe has `at`, from 0 to 1, a `value` and an optional `easing` towards the next keyframe.
- An easing is `"linear"`, a cubic Bézier curve as four numbers, a motion token such as
  `{motion.easing.standard}`, or a spring: `{"spring": {"stiffness": 320, "damping": 24, "mass": 1}}`. A spring
  shapes the one segment from its keyframe to the next.
- `stagger_ms` on a track that targets several things, such as `items`, starts each one that much later than
  the one before, up to 400 ms after the first.
- A loop can set `"direction": "alternate"` to run one pass forwards and the next backwards.

## Worked examples

These are small on purpose. They show how the primitives fit together, not what your theme should look like.

### Showing the controls

The bottom region fades in and rises by a quarter of its height.

```json
"controls.show": {
  "duration_ms": 180,
  "tracks": [
    { "target": "region.bottom", "property": "opacity",
      "keyframes": [{ "at": 0, "value": 0 }, { "at": 1, "value": 1 }] },
    { "target": "region.bottom", "property": "translate",
      "keyframes": [{ "at": 0, "value": [0, 0.25], "easing": "{motion.easing.standard}" },
                    { "at": 1, "value": [0, 0] }] }
  ],
  "reduced": {
    "duration_ms": 120,
    "tracks": [
      { "target": "region.bottom", "property": "opacity",
        "keyframes": [{ "at": 0, "value": 0 }, { "at": 1, "value": 1 }] }
    ]
  }
}
```

### Morphing between two icons

The play icon becomes the pause icon, and the player runs the same track backwards for pause to play.

```json
"playPause": {
  "duration_ms": 200,
  "tracks": [
    { "target": "icon", "property": "path",
      "keyframes": [{ "at": 0, "value": "play", "easing": [0.2, 0, 0, 1] },
                    { "at": 1, "value": "pause" }] }
  ]
}
```

A morph needs two icons with **matching topology**: the same parts by `id`, and in each pair of parts the same
number of subpaths, each with the same number of segments, open or closed alike. A play triangle and two pause
bars do not match as drawn. Draw the triangle as two shapes that meet, each with four corners, and they do.
`lux-theme check` names the first part that differs. A morphing part can have up to 256 segments.

In `path` and `clip` keyframes, `from` and `to` stand for the icon being left and the icon being reached. The
`volume` slot has three icons, so it accepts only those two names:

```json
"volume": {
  "duration_ms": 180,
  "tracks": [
    { "target": "icon", "property": "path",
      "keyframes": [{ "at": 0, "value": "from" }, { "at": 1, "value": "to" }] }
  ]
}
```

### Drawing a stroke in a loop

A spinner turns, and its arc grows and shrinks as it goes.

```json
"loading": {
  "duration_ms": 1200,
  "tracks": [
    { "target": "icon", "property": "rotate",
      "keyframes": [{ "at": 0, "value": 0, "easing": "linear" }, { "at": 1, "value": 360 }] },
    { "target": "icon.arc", "property": "trim",
      "keyframes": [{ "at": 0, "value": [0, 0.1] }, { "at": 0.5, "value": [0, 0.75] },
                    { "at": 1, "value": [0, 0.1] }] }
  ],
  "reduced": {
    "duration_ms": 1600,
    "direction": "alternate",
    "tracks": [
      { "target": "icon", "property": "opacity",
        "keyframes": [{ "at": 0, "value": 1 }, { "at": 1, "value": 0.4 }] }
    ]
  }
}
```

### A spring with a stagger

The items of the controls grow into place one after another, each on a spring.

```json
{ "target": "items", "property": "scale", "stagger_ms": 24,
  "keyframes": [{ "at": 0, "value": [0.8, 0.8],
                  "easing": { "spring": { "stiffness": 320, "damping": 24, "mass": 1 } } },
                { "at": 1, "value": [1, 1] }] }
```

### Changing a colour

Colours move along a path in OKLCH, so a change between two hues does not pass through grey.

```json
{ "target": "icon.underline", "property": "stroke",
  "keyframes": [{ "at": 0, "value": "{color.text.secondary}" },
                { "at": 1, "value": "{color.accent.played}" }] }
```

## Reduced motion

When a person asks their device for less motion, a slot plays its `reduced` variant if you wrote one, and
nothing otherwise: a transition jumps to its end, and a loop shows the still icon. You cannot switch this off.

A `reduced` variant may only change `opacity`, `fill`, `stroke` and `stop_color`. As a transition it lasts at
most 200 ms, and as a loop its period is at least 1000 ms. Write one for `loading` and `buffering`, so that
waiting still looks different from a stopped player.

## Limits

| Limit | Value |
|-------|-------|
| Animations in a slot | 1 |
| Tracks in an animation | 16 |
| Keyframes in a track | 2 to 16 |
| A transition's delay and duration together | 2000 ms |
| One pass of a loop | 250 ms to 10 s |
| `stagger_ms` | 200 ms a step, 400 ms in all |
| Flashes, each a pair of opposing changes of opacity or lightness, in any animation | 3 in any second |
| Segments in a morphing part | 256 |

Three more rules keep an animation from getting in a person's way:

- Animation moves what is drawn. The control's place in the layout, its hit target and its focus ring stay where
  they are, so a control works from the first frame of its animation.
- Drawing is clipped to the player.
- On a device that is short of memory, saving power or running hot, and whenever a video frame arrives late
  during an animation, the player skips to the end of transitions and shows still icons for loops.

## From Lottie

If you draw in a tool that exports Lottie, `lux-theme import-lottie` turns one export into the animation of one slot.
It runs on your machine. The player never contains a Lottie runtime.

```sh
lux-theme import-lottie --slot playPause -o my-theme play-pause.json
```

The command writes `my-theme/animation.json`, and any decorations the animation needs under `my-theme/decorations/`.
Copy the `animation` member into `animations.playPause` of `theme.json`, and the entries of `decorations` into the
`decorations` member, then run `lux-theme check` on the theme. The converter does not edit your manifest.

What it reads:

- Shape layers with a transform (opacity, rotation, scale and position), path keyframes, trim paths, fills,
  strokes and gradients, and their easing curves.
- The composition's frame rate and in and out points set `duration_ms`. A keyframe's time becomes `at`.
- Name a layer for what it animates: `icon`, `items`, `knob`, `track`, `preview`, `region.<name>`,
  `decoration.<name>`, or the `id` of a part of the icon. Two layers cannot animate the same target.
- Name each path of a morphing layer with the `id` of its part.
- Position keyframes become `translate` as fractions of the composition, measured from the layer's resting position.
  A layer turns about its position, which becomes `origin` when it is not the centre.

A path animation becomes a `path` track. The first and last keyframe refer to the icons of the slot (`play` and
`pause` for `playPause`, `from` and `to` for `volume`), so your theme must draw those icons with the same outline as
the Lottie file. Every other keyframe becomes a decoration called `morph_<layer>_<n>`. A closed Lottie path with *n*
points has *n* segments, because its last segment returns to the first point. Draw the matching icon with that
closing segment written out.

A Lottie colour is a literal value, and a theme colour is always a token. Map each colour with `--colour`:

```sh
lux-theme import-lottie --slot loading --colour '#ff3b30={color.accent.played}' \
  --colour '#ffffff={color.text.primary}' -o my-theme loading.json
```

A colour with no mapping is an error that names the colour.

The converter refuses what a theme cannot play, and each error names the feature and where it is in the file:

| Feature | Rule |
|---------|------|
| Expressions | `lottie.expression` |
| Image, text, solid, null, audio, camera and precomposition layers, and image assets | `lottie.layer.type`, `lottie.assets` |
| Effects | `lottie.effects` |
| Mattes and masks | `lottie.matte`, `lottie.mask` |
| Time remapping, layer start times and time stretch | `lottie.time_remap`, `lottie.layer.timing` |
| Layer parenting and separate position dimensions | `lottie.parent`, `lottie.position.split` |
| Hold keyframes | `lottie.keyframe.hold` |
| Animated group transforms, rectangles, ellipses and stars | `lottie.group.transform`, `lottie.shape.geometry` |

The converter does not write a `reduced` variant. Add one by hand, as described in
[Reduced motion](#reduced-motion).

## See also

- [ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), which defines
  the theme folder and the rules above
- [Theme contract, schema and examples](../../design/contract/README.md)
- [Accessibility](accessibility.md), for how reduced motion reaches the player on each platform
