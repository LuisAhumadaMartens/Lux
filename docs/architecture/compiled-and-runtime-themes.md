# Compiled and runtime themes

A player can get its look in two ways. **Compiled themes are the recommended way to ship Lux.** At build time
`lux-theme` reads, validates and resolves the chosen themes, and the player receives only finished values. Loading a
theme at run time stays supported as an opt-in, for tools that need it
([ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), "Compiled themes by
default").

| | Compiled theme (default) | Runtime theme (`LUX_THEME_RUNTIME_LOADER=ON`) |
|---|---|---|
| Theme parser, validator and SVG normaliser in the player | None | Linked |
| Size of the web player | The finished values only | About 100 KB of gzip output more |
| Start-up | Copies finished text | Unpacks, parses, validates and resolves first |
| Untrusted input on the device | None | The whole theme |
| Errors | At build time, from `lux-theme` | On the device, when the theme is loaded |
| Option values, palettes and contexts | Every combination, resolved ahead of time | Resolved on demand |

Use the runtime loader for local theme authoring with instant preview, for content management systems and visual
editors that preview a theme while it changes, and for integrations that accept the costs above on purpose. Everything
Lux itself shows, including the demo player, the sample apps and the documentation examples, uses compiled themes; the
only exception is a page or tool whose purpose is editing or previewing themes.

Both ways use the same resolver: `lux-theme` runs it at build time and the runtime loader runs it on the device. A
compiled theme therefore gives the same section bodies as the same theme loaded at run time, except that the
[fonts section](ui-projection.md#theme_fonts) can encode a face differently.

## Compiling

```sh
lux-theme compile [--strict] [--json] [-o <file>] <folder|bundle>
```

`compile` runs the checks of `check`, rewrites the theme's fonts as `pack` does, resolves the theme and writes one
`.luxc` file. It resolves every combination of
the theme's option values in the sRGB, Display P3 and Rec. 2020 palettes and in every context: each scheme of the
theme, both contrasts, each density of the contract, both motion settings and both dynamic ranges. Without `-o` the
file is `<id>-<version>.luxc` in the current directory. Nothing is written when the theme is rejected. A theme with more
than 64 combinations of option values cannot be compiled and is reported as `theme.compile.options`. The limit of eight
schemes and eight densities is `theme.compile.contexts`, and a section body over 1 MiB is `theme.compile.size`.

A build does this for you. `LUX_THEMES` lists the theme folders to embed, and the official themes have committed
`themes/<name>.luxc` files, so an ordinary build runs no tool
([embedding themes](theme-bundle.md#embedding-themes-in-the-build)).

The file also holds the theme's layouts, so a player picks the layout of its UI class from compiled data. A compiled and
a runtime theme answer a renderer's context report in the same way: a scheme that the theme lacks falls back to its
first one, and a density outside the contract is refused.

## The runtime loader

`LUX_THEME_RUNTIME_LOADER` is off by default. When it is on, the player links `umbra::theme`, which holds the bundle
reader, the validator and the resolver, and `LoadThemeBundle` in `umbra/theme/runtime_loader.h` turns
a `.lux` bundle into the same theme feed that a compiled theme gives. An app registers a bundle with
`lux_theme_register` ([UI projection](ui-projection.md#switching-and-registering-themes)). In a build without the
option that call registers nothing, reports `theme.registry.unavailable` and answers `LUX_STATUS_UNSUPPORTED`.

## The theme registry

`ThemeRegistry` in `umbra/theme/registry.h` holds the bundles an app registers beside the themes of the build, one for
each `id`. It is an object of its owner, with no process-wide state, and it is used from one sequence.

`Register` runs these steps and changes nothing when one of them fails:

1. When the request names a digest, the SHA-256 digest of the bundle bytes must equal it. The registry hashes before it
   parses, so a bundle that was altered is never read.
2. When the request requires a signature, as `ui.theme.signature` set to `required` does, the bundle is refused:
   Lux does not verify signatures yet.
3. The bundle is unpacked and validated, and its default option tuple is resolved in every context combination, so a
   contrast error in any of them refuses the theme.
4. The identity rules of ADR-0069 are applied. A registered bundle is replaced by an equal or higher version. A lower
   one needs an explicit downgrade. Precedence is that of Semantic Versioning 2.0.0.
5. With `LUX_THEME_FONTS`, the registry checks each declared font with the OpenType Sanitizer and keeps the
   rewritten faces for feeds opened from that registration. A rejected family gives a warning and the theme still
   loads. Without the sanitiser, each declared family gives the warning `font_sanitiser_unavailable` and the feed
   has no bundled faces. Embedded themes use the faces checked and stored at build time.

A theme that the build embeds counts as another publisher than any registered bundle, so a bundle with its `id` needs an
explicit change of publisher. A compiled theme records no version, so none is compared with it. A registered theme is
reported as `PublisherState::kUnverified`.

`Open` returns the feed of a registered or embedded theme. Each feed holds its own reference to the theme it was opened
from, so replacing or refusing a bundle does not change a feed that a player is showing. A host swaps feeds only when
opening and selecting the new one succeeds.

| Rule | Meaning |
|------|---------|
| `theme.registry.digest` | The digest differs, or no provider can compute it |
| `theme.registry.signature` | A signature is required |
| `theme.registry.publisher` | The bundle would replace a theme of the build |
| `theme.registry.version` | The version is lower than the registered one |
| `theme.registry.unknown` | No theme has the identifier that `Open` was given |

Validation reports its own rules, as `lux-theme check` does.

## The theme store

`ThemeStore` in `umbra/theme/store.h` is what a UI asks for its theme
([ADR-0080](../adr/0080-register-run-time-themes-with-the-player-and-follow-the-theme-settings-live.md)). It takes
the themes of the build as an argument and has two forms:

| | `MakeEmbeddedThemeStore` | `MakeRuntimeThemeStore` |
|---|---|---|
| Library | `umbra::theme_runtime` | `umbra::theme` |
| Opens | The compiled themes of the build | Those and the registered bundles |
| Registers | Nothing: `theme.registry.unavailable` | Through the theme registry |

A selection names an identifier, option entries, a palette and whether a signature is required. An empty identifier
selects the default theme. When a signature is required, the runtime store opens only the themes of the build: a
registered bundle is refused with `theme.registry.signature`, and an identifier that a bundle replaced opens the theme
the build embeds. `NeedsSignature` tells a UI whether the theme it draws is such a bundle, so that it can leave it when
the policy changes.

The C ABI keeps one store for each player and links the form that matches `LUX_THEME_RUNTIME_LOADER`. A UI that cannot
draw the selected theme because it has no layout for the UI's class reports `theme.selection.layout`.

A default build reads compiled data through `umbra::theme_runtime`. The desktop UI also links `umbra::theme_icons`,
which holds the built-in icons, the SVG reader and the icon rasteriser, but no theme parser. The
`lux_theme_player.no_theme_parser` test links a player and fails when a symbol of the parser is in it.

## The compiled format

The file is read by the player that was built to embed it and is not a distribution format. It carries its format
number and the projection schema, and a player refuses another one. All numbers are unsigned 32-bit little-endian, and
a text is its length followed by its bytes.

1. The four bytes `LUXC`, the format number, the projection schema, the number of sections that the resolver projects,
   which leaves out fonts, and the positions of the fragments (8) and of the structure (9 to 11) in the file.
2. The theme identifier.
3. The number of options, then for each option, in order of name, its name, its values, the position of its default and
   whether it only sets settings. Such an option is followed by one text for each value: the JSON members that the
   value gives to the settings it controls, each with its leading comma.
4. The schemes, then the densities, each a count and that many texts.
5. The settings: one text for each combination of the values of the other options, ordered with the last option changing
   fastest. Each is a JSON object of the values the theme layer takes from the theme under that combination, without the
   settings that a settings-only option controls and without its closing brace. The player appends the members of the
   chosen values and the brace. An option that would leave the object empty is not treated as settings-only.
6. The layouts: for each its name, classes, slots (name and controls), rest slot and regions (name, surface and rows of
   items, each a kind, a slot name and a grow flag), then the default layout of each class, in order of class.
7. The body of the [fonts section](ui-projection.md#theme_fonts) as one text of at most 1 MiB, which is empty for a
   theme without fonts. Fonts do not vary with the selection, so they are stored once.
8. The number of fragments, then the fragments. A section body is split after every `},`, and equal fragments are stored
   once.
9. The number of chunks, then for each chunk its length and fragment positions. A chunk is eight consecutive fragments of
   a body, and equal chunks are stored once.
10. The number of bodies, then for each body its length and chunk positions. Equal bodies are stored once.
11. The number of variants, then for each variant one body position for each of the token, icon, animation and surface
    sections. The reader builds the palette section itself from the selection, with the serialiser the projection uses.
    Variants are ordered by the values of the other options, the last option changing fastest, and then by palette, scheme,
    contrast, density, motion and dynamic range.

Contexts differ in a few tokens, so sharing fragments keeps the data small.

An option only sets settings when the compiler finds that changing it leaves each section as it was, that each value
gives the settings it controls the same text in every combination, and that no earlier such option controls them. Such
an option adds no variants, so it costs a few bytes. The limit of 64 combinations still counts it.

Themes share most of their fragments too. When a build embeds several themes, `cmake/LuxEmbedThemes.cmake` stores each
fragment that two of them hold once, in one table, and each theme refers to it by position. Themes with the same
structure use one copy of it. The player reads both where they are and copies nothing. A `.luxc` file is always
complete, and the reader refuses one that refers to shared data. The twenty official themes take about 220 KB, and
about 30 KB after gzip compression.

The `theme_compiled_fuzzer` target covers the reader.
