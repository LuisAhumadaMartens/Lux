# lux-theme

**Package and product names may change before 1.0.0.** The first package publication is at 1.0.0.
See the [package publication policy](../../../docs/adr/0041-releases-and-package-publication.md#before-100).

`lux-theme` is the command-line tool that theme authors and build systems run. It is built from `umbra::theme`, so it applies exactly the checks that the player applies when it registers a theme ([ADR-0069](../../../docs/adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md)).

```sh
lux-theme check [--strict] [--json] <folder|bundle>
lux-theme pack [--strict] [--json] [-o <file>] <folder>
lux-theme compile [--strict] [--json] [-o <file>] <folder|bundle>
lux-theme import-lottie [--json] --slot <slot> [--colour <#rrggbb>=<token>]... -o <folder> <file.json>
lux-theme verify [--json] [--signature <file>] [--trust <file>] <bundle>
```

## check

`check` accepts a theme folder or a `.lux` bundle. It validates the files and the manifest against the contract, resolves the theme in every context combination and tests every contrast pair in the sRGB, Display P3 and Rec. 2020 palettes.

- An error rejects the theme and the exit status is 1.
- A warning is reported and the exit status is 0.
- With `--strict`, every warning except a contrast warning becomes an error. This is the mode in which the official themes are checked. A contrast warning never becomes an error. The notice that further diagnostics are not listed (`theme.diagnostics.truncated`) is treated in the same way, because only contrast diagnostics follow the manifest checks.

Checking a packed bundle and checking its folder give the same diagnostics.

## pack

`pack` runs the same checks on a folder, then writes the canonical bundle:

- every SVG file is normalised: shapes become paths made of absolute move, line, cubic curve and close commands, numbers use their shortest exact form and attributes are sorted;
- JSON files are written in the canonical form of RFC 8785;
- the bundle is one canonical JSON document, so packing a folder twice gives byte-identical files.

`pack` prints the SHA-256 digest of the bundle as `sha256:<hex>`, followed by the output path. Without `-o`, it writes `<id>-<version>.lux` in the current directory. Nothing is written when the theme is rejected.

For fonts, `pack` also does the following:

- every font face is checked and rewritten by the OpenType Sanitizer, its hinting is removed, and it is subset with HarfBuzz to the manifest's `unicodeRanges` (by default Basic Latin, Latin-1 Supplement and General Punctuation), keeping the `features` the manifest lists and always `tnum`, so a face is stored the same on every run;
- a font whose copyright or licence name record, or `licenceFile`, declares a reserved font name that the subset still carries gets the warning `theme.font.reserved_name`: the SIL Open Font License treats subsetting as modification, so rename the font first;
- with `--strict`, the faces of the theme must total at most 128 KiB after subsetting, the budget for official themes (`theme.limit.fonts.official`).

`check` applies the same rewrite to a folder, so it reports what `pack` would report.

## compile

`compile` runs the same checks, resolves every combination of the theme's option values, palettes and contexts and writes the data that a player embeds. Without `-o`, it writes `<id>-<version>.luxc` in the current directory. Nothing is written when the theme is rejected, or when it has more than 64 combinations of option values. [Compiled and runtime themes](../../../docs/architecture/compiled-and-runtime-themes.md) describes the output.

## import-lottie

`import-lottie` converts the shape layers of a Lottie file into the animation of one slot, for authors who draw in a tool that exports Lottie. It is optional and runs only on the author's machine: the player never contains a Lottie reader, and a layering test fails if a player target links the converter.

It reads transform, opacity, path, trim, fill, stroke and gradient keyframes, and writes `animation.json` and any decorations under the folder given with `-o`. The file holds `slot`, `animation` and `decorations`, for the author to copy into `theme.json`. A Lottie colour needs a `--colour` mapping to a colour token. Expressions, images, text, effects, mattes, masks, time remapping, layer parenting and hold keyframes are rejected, with one diagnostic for each feature and its place in the file. Nothing is written when the file is rejected.

The [animation guide](../../../docs/guides/animating-a-theme.md#from-lottie) describes the layer names and the rules for morphing paths.

The guides to [theme icons](../../../docs/guides/theme-icons.md) and
[theme fonts](../../../docs/guides/theme-fonts.md) show what an author writes.

## verify

`verify` checks the signature of a packed bundle offline, with the verifier that the player uses, and says who published it ([theme signatures](../../../docs/architecture/theme-signatures.md)). It does not validate the theme; `check` does that.

```sh
lux-theme verify cat.example.theme.dusk-1.2.0.lux
```

- Without `--signature`, the signature is the file beside the bundle with `.sigstore.json` added to its name.
- Without `--trust`, the trust snapshot is the one this build of the tool embeds. `--trust` names another snapshot file. Until the production snapshot exists (#1772), the embedded one is the test snapshot, which trusts Sigstore's staging instance and not the public one.

A verified bundle prints one line: the state (`verified` or `lux_official`), the publisher as it is shown, its identity and the signing time. A bundle whose signature is broken prints the diagnostic `theme.signature.<reason>`. A signature that cannot be evaluated, because its authority is not in the snapshot or its form is not one the tool reads, reports `unverified` with the reason `issuer_unknown` or `unsupported`. The status is 0 only when the bundle is verified.

## Machine-readable output

With `--json`, the tool prints one JSON document on standard output and nothing on standard error:

```json
{
  "command": "check",
  "diagnostics": [
    {
      "file": "theme.json",
      "member": "/icons/play",
      "message": "the theme omits play; the embedded artwork draws it",
      "rule": "theme.icon.omitted",
      "severity": "warning"
    }
  ],
  "errors": 0,
  "input": "themes/dusk",
  "ok": true,
  "strict": false,
  "warnings": 1
}
```

`pack` adds `output` and `digest` when it succeeds, and `import-lottie` adds `output`. `verify` adds `state`, `identity`, `publisher`, `reason` and `signedAt`, which are empty when they do not apply. Without `--json`, diagnostics go to standard error, one per line, and the result goes to standard output.

## Exit status

| Status | Meaning |
| --- | --- |
| 0 | The theme is accepted, or `verify` found a verified signature. |
| 1 | The theme is rejected, or `verify` found no verified signature. |
| 2 | A usage or input error: unknown option, missing path, a missing `--slot` or `-o`, a bundle given to `pack`, or a file that `verify` cannot read. |

## Host binary

The tool is a host binary, and a cross-compiling build sets `LUX_THEME_TOOL` to a host copy. Each release attaches one for Linux x64 and one for macOS arm64 as [release assets](../../../docs/architecture/theme-bundle.md#release-assets), and CI uploads the ones it builds as `lux-theme-<platform>` artefacts.
