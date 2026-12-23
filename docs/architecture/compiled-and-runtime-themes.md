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
| Option values and palettes | Every combination, resolved ahead of time | Resolved on demand |

Use the runtime loader for local theme authoring with instant preview, for content management systems and visual
editors that preview a theme while it changes, and for integrations that accept the costs above on purpose. Everything
Lux itself shows, including the demo player, the sample apps and the documentation examples, uses compiled themes; the
only exception is a page or tool whose purpose is editing or previewing themes.

Both ways use the same resolver: `lux-theme` runs it at build time and the runtime loader runs it on the device. A
compiled theme therefore gives the same section bodies as the same theme loaded at run time.

## Compiling

```sh
lux-theme compile [--strict] [--json] [-o <file>] <folder|bundle>
```

`compile` runs the checks of `check`, resolves the theme for every combination of its option values in the sRGB,
Display P3 and Rec. 2020 palettes, and writes one `.luxc` file. Without `-o` the file is
`<id>-<version>.luxc` in the current directory. Nothing is written when the theme is rejected. A theme with more than
64 combinations of option values cannot be compiled and is reported as `theme.compile.options`.

A build does this for you. `LUX_THEMES` lists the theme folders to embed, and the official themes have committed
`themes/<name>.luxc` files, so an ordinary build runs no tool
([embedding themes](theme-bundle.md#embedding-themes-in-the-build)).

The resolved contexts are the dark scheme at desktop density with normal contrast, full motion and standard dynamic
range, which is what a player selects today. A player that switches contexts needs them added to the compiled data.

## The runtime loader

`LUX_THEME_RUNTIME_LOADER` is off by default. When it is on, the player links `umbra::theme`, which holds the bundle
reader, the validator and the resolver, and `LoadThemeBundle` in `umbra/theme/runtime_loader.h` turns
a `.luxtheme` bundle into the same theme feed that a compiled theme gives. No public API registers a runtime theme
yet, so a build with the option on behaves as before until one does.

A default build reads compiled data through `umbra::theme_runtime`. The desktop UI also links `umbra::theme_icons`,
which holds the built-in icons, the SVG reader and the icon rasteriser, but no theme parser. The
`lux_theme_player.no_theme_parser` test links a player and fails when a symbol of the parser is in it.

## The compiled format

The file is read by the player that was built to embed it and is not a distribution format. It carries its format
number and the projection schema, and a player refuses another one. All numbers are unsigned 32-bit little-endian, and
a text is its length followed by its bytes.

1. The four bytes `LUXC`, the format number, the projection schema and the number of sections.
2. The theme identifier.
3. The number of options, then for each option, in order of name, its name, its values and the position of its default.
4. The number of section texts, then the texts. Equal section bodies are stored once.
5. The number of variants, then for each variant one text position per section. Variants are ordered by the values of
   the options, the last option changing fastest, and then by palette.

The `theme_compiled_fuzzer` target covers the reader.
