# lux-theme

`lux-theme` is the command-line tool that theme authors and build systems run. It is built from `umbra::theme`, so it applies exactly the checks that the player applies when it registers a theme ([ADR-0069](../../../docs/adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md)).

```sh
lux-theme check [--strict] [--json] <folder|bundle>
lux-theme pack [--strict] [--json] [-o <file>] <folder>
```

## check

`check` accepts a theme folder or a `.luxtheme` bundle. It validates the files and the manifest against the contract, resolves the theme in every context combination and tests every contrast pair in the sRGB, Display P3 and Rec. 2020 palettes.

- An error rejects the theme and the exit status is 1.
- A warning is reported and the exit status is 0.
- With `--strict`, every warning except a contrast warning becomes an error. This is the mode in which the official themes are checked. A contrast warning never becomes an error. The notice that further diagnostics are not listed (`theme.diagnostics.truncated`) is treated in the same way, because only contrast diagnostics follow the manifest checks.

Checking a packed bundle and checking its folder give the same diagnostics.

## pack

`pack` runs the same checks on a folder, then writes the canonical bundle:

- every SVG file is normalised: shapes become paths made of absolute move, line, cubic curve and close commands, numbers use their shortest exact form and attributes are sorted;
- JSON files are written in the canonical form of RFC 8785;
- the bundle is one canonical JSON document, so packing a folder twice gives byte-identical files.

`pack` prints the SHA-256 digest of the bundle as `sha256:<hex>`, followed by the output path. Without `-o`, it writes `<id>-<version>.luxtheme` in the current directory. Nothing is written when the theme is rejected.

Font subsetting and sanitising are added to `pack` later, and `verify` follows with theme signatures.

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

`pack` adds `output` and `digest` when it succeeds. Without `--json`, diagnostics go to standard error, one per line, and the result goes to standard output.

## Exit status

| Status | Meaning |
| --- | --- |
| 0 | The theme is accepted. |
| 1 | The theme is rejected. |
| 2 | A usage or input error: unknown option, missing path, or a bundle given to `pack`. |

## Host binary

The tool is a host binary. CI uploads a copy for each desktop platform as the `lux-theme-<platform>` artefact, so a cross-compiling build can set `LUX_THEME_TOOL` to a host copy.
