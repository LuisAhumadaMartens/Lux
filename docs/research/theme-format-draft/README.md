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

The schema checks structure only. The rules that need the contract are in ADR-0069 and belong to the validator
in `umbra::theme`: that every semantic token, every icon and every required setting is present, that each layout
places every slot exactly once, that every name a section refers to exists, that settings keys are themeable, and
that the contrast pairs pass.

[Theming, video sizing and filters](../theming-sizing-and-filters.md) maps each variant of the maintainer's
prototype to the manifest that expresses it.
