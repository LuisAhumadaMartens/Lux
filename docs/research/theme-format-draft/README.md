# Theme format draft

**Status:** draft for #1660. Nothing reads these files yet.
[ADR-0069](../../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) defines the theme
folder, and the implementation issues that follow it replace this draft with the real contract under `design/`.

| File | Contents |
|------|----------|
| [`theme.schema.json`](theme.schema.json) | JSON Schema, draft 2020-12, for `theme.json`, the manifest at the root of a theme folder |
| [`slate.theme.json`](slate.theme.json) | Two rows, a visible track with a buffer bar, elapsed and total time on the left |
| [`thread.theme.json`](thread.theme.json) | One inline row, a track that rests invisible and wakes on proximity, split time |
| [`harbour.theme.json`](harbour.theme.json) | An edge-flush scrubber under a glass dock, chapter segments, remaining time on the right, an ambient fill, a hybrid mobile layout and two options |

In a real theme each manifest is named `theme.json` and sits beside the `tokens`, `icons` and `decorations`
folders it refers to. Those files are not part of the draft, and the three names are placeholders.

The schema checks the shape of each default and filter stack. A stack is either one to eight built-ins, with
blur allowed only at the head, or one registered effect whose fallback follows the built-in grammar.
When `ui.video.fill.filter` names a stack, look it up in `filters` and validate its value against
`#/$defs/ambientFilterStack`. Repeat this check when a setting or option changes the selected name.
The rules that need the contract are in ADR-0069 and belong to the validator
in `umbra::theme`: that every semantic token, every icon and every required setting is present, that each layout
places every slot exactly once, that every name a section refers to exists, that settings keys are themeable, and
that each served class has a default belonging to it, and that the resolved contrast pairs pass in each output
gamut. Harbour deliberately serves mobile with both `edge` and `hybrid`. Reversing those two keys or packing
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
