# Theme format draft

**Status:** draft for #1660. Nothing reads these files yet.
[ADR-0069](../../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) defines the theme
folder, and the implementation issues that follow it replace this draft with the real contract under `design/`
and the official themes under `themes/`.

| File | Contents |
|------|----------|
| [`theme.schema.json`](theme.schema.json) | JSON Schema, draft 2020-12, for `theme.json`, the manifest at the root of a theme folder |
| [`slate.theme.json`](slate.theme.json) | Two rows, a visible track with a buffer bar, elapsed and total time on the left; animations for showing and hiding the controls, a play and pause morph and a spinner, each with a reduced-motion variant where it moves |
| [`thread.theme.json`](thread.theme.json) | One inline row, a track that rests invisible and wakes on proximity, split time, dynamic sizing; no animation and no font, which is the smallest valid theme |
| [`harbour.theme.json`](harbour.theme.json) | An edge-flush scrubber under a glass dock, chapter segments, remaining time on the right, an ambient fill, a hybrid mobile layout and two options; `cover` fit at 21:9, a bundled font, and animations that use a spring, a stagger, a morph between `from` and `to`, a dash offset, a clip morph, a token colour and gradient stops |

In a real theme each manifest is named `theme.json` and sits beside the `tokens`, `icons`, `decorations` and
`fonts` folders it refers to. Those files are not part of the draft, and the three names, like the font name
Example Sans, are placeholders.

The schema checks the shape of each default and filter stack. A stack is either one to eight built-ins, with
blur allowed only at the head, or one registered effect whose fallback follows the built-in grammar.
When `ui.video.fill.filter` names a stack, look it up in `filters` and validate its value against
`#/$defs/ambientFilterStack`. Repeat this check when a setting or option changes the selected name.
The rules that need the contract are in ADR-0069 and belong to the validator
in `umbra::theme`: that every semantic token and required setting is present, that each layout places each of
its declared slots and its rest slot exactly once, that every name a section refers to exists, that settings keys are
themeable, that each served class has a default belonging to it, and that the resolved contrast pairs meet the threshold of
their role in each output gamut. The same holds for the newer sections: that an animation's targets belong to its
slot, that morph sources have matching topology, that keyframe offsets rise from 0 to 1, that a transition's
delay and duration total at most 2000 ms, that a target drawn at the end of a transition ends at rest, that no
animation flashes more than three times in a second, that a loop's colour keyframes keep their contrast, that a
theme has at most four font faces in total, that every font passes the sanitiser and its limits, and that a
`fontFamily` token ends with `system`. A missing replaceable icon uses embedded artwork with a warning. The strict
check requires official themes to supply it. An option overlay may set
`ui.video.fit`, `ui.size.mode` and `ui.size.aspect_ratio`; only the manifest's own `settings` may not repeat
them. Harbour deliberately serves mobile with both `edge` and `hybrid`. Reversing those two keys or packing
the folder must still select `hybrid` for an empty mobile override.

| Filter example | Expected result |
|----------------|-----------------|
| Blur followed by seven pointwise operations | Accept at the eight-operation limit |
| One effect with that list as its fallback | Accept with or without a registration |
| Harbour's `ambient` stack used directly or as an effect fallback | Accept for ambient fill and glass |
| Harbour's `frost` or `frost_refracted` selected as the ambient filter | Reject both selections. Their 24 logical pixel blur is valid only for glass |
| Tint then blur, two blurs, or either sequence inside a fallback | Reject because a blur can occur only at the head |
| An effect beside any other operation, including a second effect | Reject because substitution replaces a whole stack |
| An empty fallback, a ninth built-in or an effect inside a fallback | Reject |

[Theming, video sizing and filters](../theming-sizing-and-filters.md) maps each variant of the maintainer's
prototype to the manifest that expresses it.

The schema accepts all three manifests. The table gives examples of changes to a manifest and their expected results.

| Case | Expected result |
|------|-----------------|
| Either route ID as an icon, decoration or path or clip source | Reject |
| A route style with tint and size token references, as in Slate | Accept. The resolver checks colour and dimension types |
| A route style with artwork, an animation or an unknown route ID | Reject |
| Either component of `aspectRatio` greater than 10000 | Reject |
| No `icons` section, or an empty one | Accept; the contract's default icon set fills in, with warnings |
| No `fit`, `sizing` or `aspectRatio`, no `fonts`, or no `animations` | Accept; the defaults apply and nothing animates |
| `fit`, `sizing` or `aspectRatio` outside its values, or its settings key repeated in `settings` | Reject |
| A pre-release version such as `1.0.0-rc.1` | Accept |
| A version with build metadata or a leading zero | Reject |
| A slot outside the contract, or a preset name where an animation belongs | Reject: there are no presets |
| A transition over 2000 ms, a loop under 250 ms, or a direction on a transition | Reject |
| One keyframe, seventeen keyframes or seventeen tracks | Reject |
| A value outside its property's bound, a path string in place of an icon name, or a colour that is not a token | Reject |
| A raster property such as a blur or a channel offset, an expression, or an unknown track member | Reject |
| An easing by CSS name, a Bézier abscissa outside 0 to 1, or a spring without damping | Reject |
| A Bézier curve that overshoots, or a morph between `from` and `to` | Accept |
| A reduced variant that moves, lasts over 200 ms, or loops faster than 1000 ms | Reject |
| A font without a licence or a licence file, with another file type, an address or a path that leaves the folder | Reject |
| Five faces in a family, three families, a family keyed `inherit` or `system`, or a weight over 1000 | Reject |
