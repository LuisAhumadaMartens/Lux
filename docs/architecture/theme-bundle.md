# Theme folders and bundles

`umbra::theme` is the first step of the resolver in [ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md): it
reads a theme folder or a `.lux` bundle, applies the limits and the content rules, and reports what it found.
`ValidateTheme` then checks the manifest against the theme contract, `ThemeResolver` resolves the tokens, and
`umbra/theme/projection.h` turns the resolved theme into the sections that the C ABI publishes. The headers are
engine-internal and are not installed.

## Reading and writing

| Function | Does |
|----------|------|
| `ReadFolder(folder, diagnostics)` | Reads a stable build input directory. Rejects symbolic links at the root and inside the folder. |
| `UnpackBundle(bundle, diagnostics)` | Reads a bundle into the same set of files and checks it. |
| `PackBundle(files, diagnostics)` | Checks a set of files and writes the canonical bundle. |
| `BundleDigest(provider, bundle)` | Returns the SHA-256 digest of the bundle bytes as lower-case hexadecimal, through the port's `CryptoProvider`. |
| `CheckFiles(files, diagnostics)` | Returns true when the set of files passes validation. |
| `ValidateTheme(files, diagnostics)` | Returns true when `theme.json` and the token files it names satisfy the contract. Run it on files that `CheckFiles` accepted. |

Build tooling reads a folder from a checkout that stays fixed during the read. At runtime the player receives bundle
bytes. The folder reader visits only the root and its four declared subdirectories.

A set of files is a map from relative path to content. A diagnostic has a severity, a rule name such as
`theme.limit.files`, the file, the member inside the file when there is one, and a message. A list holds up to 100
diagnostics, followed by one warning, `theme.diagnostics.truncated`. An error found after the list is full takes the
place of the newest warning in it, so a rejected theme always lists an error. The return value reports validation failure
even when the diagnostic list is full.

## The bundle format

A bundle file has the extension `.lux`, which stands for Lux User eXperience: it carries the whole look and feel of
the player, from tokens and layouts to icons, fonts and animations. GitHub Linguist maps `.lux` to the Lux programming
language, so `.gitattributes` leaves these files out of the language statistics and never converts their line endings.

A bundle is one JSON document in the canonical form of [RFC 8785](https://www.rfc-editor.org/rfc/rfc8785):

```json
{"bundle":1,"files":{"theme.json":{"id":"cat.example.dusk","name":"Dusk","version":"1.0.0"},"fonts/face.woff2":"AAH//iB3"}}
```

- `bundle` is the format number, 1.
- `files` maps each relative path to its content. A JSON file (`theme.json` and every `tokens/*.tokens.json`) is
  stored as the JSON value itself. A font (`fonts/*.woff2`, `.otf` or `.ttf`) is a padded base64 string. Every other
  file is a string of UTF-8 text.
- Because JSON files are stored as values, two folders that differ only in the order of keys, in whitespace, or in the
  spelling of a number produce the same bundle and the same digest. A JSON file read back from a bundle is its
  canonical text.
- Numbers are rounded to IEEE 754 binary64 and written with the shortest decimal significand that rounds back to
  the same value. Overflow is rejected with `theme.json.number`. The byte limit applies to both the source and
  canonical file contents.
- A bundle that is valid but not canonical unpacks with the warning `theme.bundle.canonical`, because its digest
  does not identify the theme's content.

## What is allowed

| Path | Content |
|------|---------|
| `theme.json`, `LICENCE`, `preview.svg` | At the root only. `theme.json` is required. |
| `tokens/<name>.tokens.json` | DTCG token files, directly under `tokens/`. |
| `icons/<name>.svg`, `decorations/<name>.svg` | SVG text, directly under the directory. |
| `fonts/<name>.woff2`, `.otf`, `.ttf`, `.txt` | Font faces and their licence text. |

Anything else is rejected. A raster image, markup, a style sheet, a script, a shader or an unknown file has its own
rule (`theme.file.raster`, `theme.file.markup`, `theme.file.script`, `theme.file.shader`, `theme.file.unknown`).

A path is relative, uses `/`, and is lower case. The only exception is the root file `LICENCE`. A path cannot be empty,
have an empty or `.` segment, contain `..`, start with `/` or a drive letter, contain a backslash, start a segment with
a dot, or use a character outside `a-z`, `0-9`, `.`, `_` and `-`. The rules are `theme.path.empty`, `segment`,
`parent`, `absolute`, `backslash`, `case`, `hidden` and `character`.

No string in a JSON file may look like an address: `scheme://`, a leading `//`, or the schemes `data:`, `javascript:`,
`file:`, `blob:`, `mailto:`, `tel:`, `about:`, `http:`, `https:` and `ftp:`. The diagnostic names the file and the
member as a JSON Pointer (`theme.json.address`).
The one exception is a `$schema` member at the root of a JSON file whose value starts with `https://`. Editors read it and the player never fetches it.

## SVG icons and decorations

Folder reads, packing and unpacking validate every SVG file, including the preview. The engine can also call
`ReadSvgIcon` to obtain the view box and nodes in document order. Each node records its parent and validated
attributes. Shapes carry absolute move, line, cubic, and close commands. A shape's `id` identifies its part.
The default fill uses the current control colour. A shape or gradient stop can name a colour with `data-token`.
`ThemeResolver` rejects a name that is not a colour token of the contract (`theme.icon.token` or
`theme.decoration.token`), because a resolved theme could not paint it. `ReadSvgIcon` checks only the spelling.

The root requires a `viewBox` with positive width and height. The reader accepts groups, paths, rectangles,
circles, ellipses, lines, polylines, polygons, definitions, linear and radial gradients, stops, and clip paths.
Shape coordinates use finite numbers in view-box units. Paint accepts `currentColor`, `none` and a local gradient
such as `url(#accent)`. Clip references must resolve to a clip path in the same file. IDs are unique and clip
references must be acyclic. The reader checks references after reading all nodes, so a definition may follow its use.
It rejects other elements and attributes, literal colours, external references, and XML declarations.

Each icon has a budget of 4096 source path commands and 4096 normalised commands across all shapes, including
clip geometry. Quadratic segments convert directly to cubics. Elliptical arcs use cubic Hermite interpolation
with a step size derived from the major radius to keep interpolation error below 0.01 view-box units.
The points computed for an arc are rounded to nine decimal places, so every platform packs the same bytes.
Coordinates written in the file are kept exactly.
The bundle checker reports the file and either `theme.svg.invalid` or `theme.svg.limit`.
The `airplay` and `cast` glyphs belong to the platform.

## Rasterising icons

`RasteriseIcon` draws a parsed icon into an 8-bit coverage bitmap of at most 1024 by 1024 pixels. It is the first
step of the desktop coverage atlas: the renderer rasterises each icon once when a theme activates, at the physical
size it needs. The view box maps to the bitmap with uniform scale and is centred, as `preserveAspectRatio` would.

Curves flatten to polylines within 0.01 pixels. Fills sample 32 sub-scanlines per pixel row and integrate horizontal
coverage exactly on each, so an edge that crosses a pixel contributes its covered fraction and no antialiasing filter
is involved. Both fill rules apply, and a shape can fill, stroke or do both.

A stroke has a width, butt, square or round caps, mitre, round or bevel joins, a mitre limit, a dash array and a dash
offset. A mitre beyond the limit falls back to a bevel. Dashes follow the path length, a closed path merges its first
and last dash, and a zero-length dash with round caps draws a dot. A dash pattern that needs more than a million
vertices fails with `kResourceExhausted`.

Each stroked path or dash becomes one outline ring, plus one ring for each round or square cap. The ring runs forward
along one offset side and back along the other. The outer side of a join follows the mitre tip, the chord or the arc.
The inner side passes through the path vertex, so that the edges inside the stroke cancel and the winding number at
every point equals the sum of the segment quadrilaterals and join wedges that cover it. The ring therefore fills their
union without holes at any curvature. Where a join turns less than a right angle and both neighbouring segments are
long enough for the offset sides to meet within their nearer half, the inner side takes that meeting point instead of
the path vertex. This removes only area that both neighbouring quadrilaterals already cover.

The scan keeps the active edges ordered from one sub-scanline to the next with an insertion sort. Edges that cross
heavily would make that quadratic, so after eight moves for each edge it sorts the sub-scanline from scratch.

Linear and radial gradients use `objectBoundingBox` or `userSpaceOnUse` units, any spread method and a focal point.
Because the bitmap holds coverage only, a gradient contributes its stop opacity and not its colour; the renderer
tints the coverage with the token colour. A gradient in bounding-box units on a shape with an empty bounding box
paints nothing, as in SVG.

A clip path is the union of its shapes under the clip rule, in user-space or bounding-box units, and clips nest.
Opacity on a group applies to the group as one layer. Separate shapes composite with source-over.

The rasteriser is deterministic and never reads a clock or thread state. It bounds nesting, vertices and total work,
and returns `kInvalidArgument` for out-of-range geometry or sizes and `kResourceExhausted` beyond a budget. The
`theme_svg_fuzzer` target rasterises every icon it can read.

## Validation against the contract

`ValidateTheme` reads `theme.json` and the token files it names, and compares them with the contract in
[`design/contract/contract.json`](../../design/contract/contract.json). CMake embeds that file in `umbra::theme` when it
configures, so the validator and the contract cannot drift apart. An overload takes a `Contract` so that tests can
present another contract version. A diagnostic names its rule and the member of `theme.json`, or the token file and
token path. It returns false when it reports an error. A warning does not change the result.

| Area | Rules |
|------|-------|
| Identity and versions | `theme.manifest.required`, `member`, `type`, `json`, `format`, `id`, `name`, `version`, `schemes`; `theme.contract.requires` and `theme.contract.newer` reject a `requires.contract` above the player's version, while an older one passes |
| Tokens | `theme.token.missing` names a semantic token absent from the merged base files; `theme.token.type` and `theme.token.value` check each semantic token in every file against its contract type and range; `theme.token.alias` flags an alias to an unknown token; `theme.token.context` and `theme.token.sources` check the token sources; `theme.file.missing` and `theme.file.reference` check every referenced file |
| Playback clock | `theme.clock` reports invalid playback clock modes or cycles. |
| Settings | `theme.settings.key` names a key that is not themeable; `theme.settings.member` rejects `ui.video.fit`, `ui.size.mode` and `ui.size.aspect_ratio` in `settings`; `theme.settings.required`, `value` and `limit`; `theme.option.*` check option names, declared values, defaults and overlays |
| Layouts | `theme.layout.class`, `slots`, `slot`, `rest`, `region`, `item`, `control`, `unplaceable`, `limit`, `surface`, `name` and `defaults`; `theme.layout.progress` allows progress once; `theme.layout.grow` allows one growing item in a row; `theme.layout.placement` requires each declared slot and the rest slot exactly once |
| Filter stacks | `theme.filter.length`, `operation`, `member`, `parameter`, `range`, `colour`, `name`, `limit`, `stack`; `theme.filter.blur.position` and `blur.unit`; `theme.filter.effect.stack`, `nested`, `fallback`, `name` and `parameters`; `theme.filter.unknown` and `ambient` check the stack that `ui.video.fill.filter` names, in `settings` or in an option overlay |
| Animations | `theme.animation.slot`, `member`, `type`, `timing`, `track`, `target`, `property`, `stop`, `stagger`, `origin`, `keyframe`, `value`, `easing`, `reduced`, `tv`, `bottom_height`, `source`, `topology`, `morph.limit` and `rest` check the structure, the bounds and the references of each slot's animation; the resolver adds `theme.animation.token`, `flash` and `contrast` |
| Settings menu | `theme.menu.style` reports an unknown or wrongly typed `settingsMenu`. Menu transition tracks follow the slot rules below. |
| Playback cards | `theme.card.style` reports an unknown slot or wrongly typed value in `cardStyles`. |
| Statistics | `theme.statistics` reports an unknown or wrongly typed member of `statistics`. |
| Icons and assets | `theme.icon.unknown` and `route` reject names outside the replaceable set; `theme.icon.omitted` warns when a theme leaves out a replaceable icon in its declared contract version; `theme.icon.required` replaces that warning when `ValidationOptions::official` is set; `theme.icon.token` and `theme.decoration.token` reject a `data-token` that names no colour token of the contract; `theme.surface.*`, `theme.decoration.*` and `theme.route.*` check the other sections |
| Fonts | `theme.font.name`, `family`, `licence`, `licence_file`, `faces`, `face`, `weight`, `style`, `ranges`, `features`, `member` and `limit` check the `fonts` section against the schema: at most two families and four faces in total, an SPDX licence expression, a licence text file with content, and face files that the theme contains; `theme.file.missing` names a missing file. |

Token ranges follow the contract: opacity from 0 to 1, a layer not below 0, a dimension of at least 0 in `px` or
`rem`, a duration of at most the contract's transition limit, cubic Bézier abscissas from 0 to 1, a font weight from 1
to 1000, a shadow of up to eight layers, and a font family that lists bundled font keys of the manifest's `fonts`
section, `inherit` and `system` and ends with `system`. A family that names an installed font such as `Helvetica`,
names a key the theme does not bundle or does not end with `system` is a `theme.token.value` error, in a token
file, in a base token reached through an alias and in an override. `umbra::theme::ResolveFontOrder` turns a family
into the order the renderers use: bundled fonts the theme declared and the sanitiser accepted, then the inherited
font, then the system font, which is always last. Setting values are checked for their shape, and `fit`, `sizing`, the
aspect ratios and the fill mode are checked against their values. The settings registry checks the remaining
settings when the theme layer is applied.

The validator checks the font family token and the `fonts` section; the font files are checked as described under Fonts, and
animations as described under Animations. Colour mapping and contrast are checked by the resolver described below. The test corpus in
`tools/design/theme_contract_cases.json` also drives the validator: every case the schema accepts must produce no
error, apart from a layout that declares a rest slot and never places it, which the validator rejects by design.

## Fonts

`ValidateTheme` checks the shape of the `fonts` section. The files themselves are checked by the font sanitiser, which
is separate because it needs the OpenType Sanitizer ([OTS](https://github.com/khaledhosny/ots)) and a theme without
fonts never needs it. The pieces, all in `umbra::theme`:

| Piece | Does |
|-------|------|
| `FontSanitiser` | The interface of one check-and-rewrite step. `CreateOpenTypeSanitiser()` returns the OTS-based implementation from the `umbra::theme_font_sanitiser` library, which exists when the build has the `ots` port. |
| `LoadThemeFonts(files, sanitiser, diagnostics)` | Returns the families a runtime theme may use, each face carrying the sanitiser's output bytes and never the stored bytes. A face that fails drops its whole family with a warning that names the failing rule, and the theme still loads. A null sanitiser skips every family with the warning `font_sanitiser_unavailable`. `ThemeFonts::Keys()` is the set that `ResolveFontOrder` takes as accepted keys. |
| `RewriteThemeFonts(files, sanitiser, mode, encoder, subsetter, diagnostics)` | Replaces each face in a set of files with the sanitiser's output. A face that fails is an error. In pack mode a non-empty `subsetter` callback first subsets each face. `.woff2` faces are written back as WOFF2 through the `encoder` callback. |

A sanitiser call takes the stored bytes and a mode. The checks run in this order, and the first failure names its rule:

| Order | Check | Rule |
|-------|-------|------|
| 1 | The face is at most 256 KiB as stored, before anything reads it. | `theme.font.size` |
| 2 | The bytes are a TrueType, OpenType or WOFF2 font. Collections and WOFF 1 are not accepted. | `theme.font.format` |
| 3 | The font is at most 1 MiB unpacked. For WOFF2 this is the size its header declares, which the decoder also enforces. | `theme.font.unpacked` |
| 4 | At run time, the font has no `fpgm`, `prep` or `cvt ` table. | `theme.font.hinting` |
| 5 | OTS accepts the font and rewrites it. Its first error message is kept. | `theme.font.sanitiser` |
| 6 | The rewrite has at most 2048 glyphs and is at most 1 MiB. | `theme.font.glyphs`, `theme.font.unpacked` |
| 7 | The `OS/2` table does not forbid embedding: `fsType` has neither restricted-licence (0x0002) nor bitmap-only (0x0200) set. | `theme.font.embedding` |
| 8 | At run time, no glyph carries instructions. | `theme.font.hinting` |

The pack mode, used by `lux-theme`, does not reject hinting. It drops the three tables through OTS's table action, then
removes the instructions of every simple and composite glyph, rewrites `glyf` and `loca` in the long format, and runs
the result through OTS again, so the stored font is the sanitiser's own output. `lux-theme check` applies the pack
rules to a folder and the run-time rules to a `.lux` bundle, because a bundle is what a player registers. The
stored size of all faces together is limited by `theme.limit.fonts`, and the packer reports `theme.font.size` when a
rewritten face grows past its limit.

Subsetting is the one step that needs HarfBuzz, so it sits behind the `FontSubsetter` callback and `umbra::theme`
never links the library. `lux-theme` supplies the callback from `font_subsetter.cc`, which links HarfBuzz's subsetter
and is the only target in the repository that does. The packer subsets each face, after the sanitiser has accepted it
and before the sanitiser checks the result again, to the manifest's `unicodeRanges` (by default Basic Latin, Latin-1
Supplement and General Punctuation). It keeps the layout features the family lists in `features` and always `tnum`, drops
hinting, and keeps only the English name records that identify the font. The output of one input is the same bytes on
every run. The checks add three rules:

| Rule | Severity | Meaning |
|------|----------|---------|
| `theme.font.subset` | Error | HarfBuzz could not subset the face. |
| `theme.font.ranges` | Error | A range in `unicodeRanges` ends before it starts. |
| `theme.font.reserved_name` | Warning | The font's copyright or licence name record, or the family's `licenceFile`, declares a reserved font name and the subset still uses that name in its family, full or PostScript name. The SIL Open Font License treats subsetting as modification, so the font has to be renamed before it is packed. `--strict` turns the warning into an error. |
| `theme.limit.fonts.official` | Error, `--strict` only | The faces of the theme total more than 128 KiB after subsetting. |

The layering check keeps HarfBuzz's subsetter out of every player binary: the `forbidden` section of
[`tools/layering/allowlist.json`](../../tools/layering/allowlist.json) fails the target-graph test when any Umbra, Penumbra or
`lux::` target reaches `harfbuzz::harfbuzz-subset`.

`font_sfnt.h` holds the small sfnt reader and writer behind these checks: the table directory of an sfnt or WOFF2 file,
the glyph count, the embedding flags, the glyph-instruction scan and strip, and `BuildSfnt`. It reads only what the
checks need, with every offset and length bounds-checked.

OTS is built from the overlay port in [`cmake/ports/ots`](../../cmake/ports/ots), with the Graphite tables off. It is
part of the `desktop` vcpkg feature, so `lux-theme` always has it. The `LUX_THEME_FONTS` CMake option, on by default
for the desktop port and native builds with the runtime loader, selects the `theme-fonts` vcpkg feature for other ports and requires the `ots` package. The
WebAssembly build leaves it off to meet the [size budget](../research/theming-sizing-and-filters.md).
Desktop and web renderers read the checked faces from the theme feed.

## Reading layouts

`ReadLayouts` in `umbra/theme/layout.h` turns the validated `layouts` and `layoutDefaults` members into a `LayoutSet`:
each layout's classes, slots, rest slot and regions in the contract order `top`, `centre`, `bottom`, `edge`.
`ThemeResolver::Layouts` returns the set of the theme it loaded. `LayoutSelector::Select` picks a layout for a class
and keeps the previous one when it fails. `umbra::ui` places controls in the selected layout; see
[Theme layouts](ui.md#theme-layouts).

### Narrow players

The desktop and web chrome measure the player itself in logical or CSS pixels. The thresholds are cumulative.

| Player width | Content controls |
| --- | --- |
| Under 620 px | Picture-in-picture moves into settings. The live seek bar gets its own row. |
| Under 480 px | Captions leave the bar, the elapsed clock drops the total, and an open settings menu fills the player. |
| Under 340 px | The clock and volume controls leave the bar. Mute moves into settings. |
| Under 240 px | The player keeps centre play, fullscreen and a passive 3 px progress line. |

At the threshold itself the wider layout still applies. Settings use the current theme's menu surface and hold focus
on resize. A scrollable menu fades over its last 36 px while it has more items below. The shared defaults live in
`tools/design/generate_theme_ids.py`, which generates the desktop and web width constants. The ad band follows
[ADR-0042](../adr/0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md). Below 240 px, Lux hides its
optional Learn more action. Ad status, available skip and the provider’s input region remain available.

## Animations

`animations` in `theme.json` follows ADR-0069's "Animation". The validator reads each slot with the bounds of the
contract (`animations.limits`, the property lists and the slot table in `contract.json`) and checks the references that
the schema cannot:

- **Targets.** A target is `icon`, `icon.<part>`, `decoration.<name>`, `region.<name>`, `items`, `knob`, `track` or
  `preview`, and its kind must be one the slot allows. A part must exist in at least one icon of the slot, as the
  theme's own file or the embedded artwork. A decoration must be one the theme declares and a region one the contract
  names. `path`, `trim`, `dash_offset`, `clip`, `fill`, `stroke` and the gradient stop properties act on vector content
  only, so they take `icon`, `icon.<part>` or `decoration.<name>`. Two tracks may not animate the same property of one
  target.
- **Morphs.** The values of a `path` track are icons the theme may replace or decorations, and those of a `clip` track
  are decorations. `from` and `to` stand for the icons of the slot, and `volume` accepts nothing else. All sources of
  one track must have matching topology: the same parts by `id` (or by position when a shape has none) and, for each
  part, the same subpaths, the same number of segments in each and the same closure. A part has at most 256 segments
  (`theme.animation.morph.limit`).
- **Rest.** A transition ends at rest, with full opacity, no offset, a scale of 1, a rotation that is a multiple of
  360 degrees, an untrimmed stroke, no dash offset and the outline of that state's icon, wherever the state it reaches
  draws the target. A reversible slot (`playPause`, `captionsToggle`, `fullscreenToggle` and `scrub`) is checked at
  both ends, because playing it backwards reaches the first state. A forwards slot (`controls.show`, `volume`,
  `error`) is checked at its end only. `controls.hide`, `seek` and every loop have no end state to check, and the
  `preview` of `scrub` is not drawn before scrubbing. Colour keyframes are not checked against the target's own token,
  which depends on the renderer.
- **Television.** Contract 3 adds a `tv` variant to playback slots. It has the timing and track rules of the base
  animation. Each renderer looks for the variant when playback requests television motion and falls back to the base
  animation. A bottom or edge `translate` track can share the bottom region's height using `bottom_height`.
- **Reduced motion.** A `reduced` variant may animate `opacity`, `fill`, `stroke` and `stop_color` only. A transition
  lasts at most 200 ms and a loop at least 1000 ms.

On web and desktop, `menu.open`, `menu.page`, `menu.choice` and `menu.close` enable the matching transitions for
`settingsMenu`. When a slot is absent, its event takes effect immediately. Reduced motion disables all four menu slots.

The resolver publishes `ResolvedTheme::animations` for the selection's motion context. In the `reduced` context a slot
that has a `reduced` variant plays it, and a slot without one is absent, which means the player shows the end state or
the static icon. The normal motion context also stores the resolved `tv` variant when supplied. Compiled themes
keep it in the existing animation section with the same projection schema and compiled format.
Each resolved animation holds explicit values:

| Part | Resolved form |
|------|---------------|
| Offsets | Every keyframe keeps its offset. The easing of a keyframe shapes the segment to the next keyframe |
| Easing | `linear`, a cubic Bézier as four numbers (a motion token is read from the resolved tokens and must be a `cubicBezier`), or the samples of a spring |
| Spring | The unit step response of the mass, spring and damper, over the time it takes the envelope to fall below one thousandth, sampled at 64 evenly spaced points and rounded to six decimal places. The last sample is exactly 1, and an under-damped spring overshoots |
| Colour tracks | Each segment is sampled along the OKLCH path between the two token colours (shortest hue arc, progress clamped to 0 to 1) and mapped into the selected palette. Segments are split until linear interpolation of the encoded values stays within ΔEOK 0.01 at seven points inside each part, which keeps it within the 0.02 the ADR allows, alpha included. An easing that cannot be sampled within that tolerance is `theme.animation.colour`. The easing is folded into the samples, so a colour keyframe is always linear |
| Stagger | The track keeps `stagger_ms`. Target *n* starts *n* times that later, and the player caps the total at 400 ms (`kMaxTotalStaggerMs`) |

Two checks need the tokens, so they run in the resolver for every context. A keyframe that names a token that is
missing or has the wrong type is `theme.animation.token`. A flash is a pair of opposing changes of at least 0.1 in
opacity or in relative luminance. An animation that flashes more than three times in any second, counting the repeated
passes of a loop and the back and forth of an alternating loop, is `theme.animation.flash`. A colour keyframe of a loop
must reach 3:1 against `color.surface.base` in all three palettes, with its alpha composited over that surface, because a loop has no end state at rest
(`theme.animation.contrast`).

### Reference vectors

Renderers play the resolved form with different animation engines, so `test/fixtures/theme_animation_vectors.json`
states what that form means at fixed times. Its `animations` member is an animation section that covers every slot
and every property, and `reduced.animations` holds the variants of the reduced motion context. A renderer decodes
both with its own section reader.

Each entry of `samples` names a context, a slot, a track by position, a target index for stagger, the time since the
start in milliseconds and the direction. It gives the expected position within the animation and the value there:
`numbers` for one or two numbers, `colour` as four channels, or `from`, `to` and `mix` for a morph or a clip.
`tolerance` is the largest difference allowed. A renderer that cannot reproduce a value through its animation engine
evaluates that track itself.

## Resolving a theme

`ThemeResolver` in `umbra/theme/resolver.h` implements steps 3 and 4 of ADR-0069's "One resolver" for tokens.
`ThemeResolver::Create` validates the folder, loads its token files once and then resolves the default option tuple in
every context combination the theme offers (each declared scheme, contrast normal and high, each density, motion normal
and reduced, dynamic range standard and HDR). It returns no resolver when validation or any of those resolutions
reports an error, and keeps warnings in the diagnostics.

A `Selection` names the contexts, the `ui.theme.options` entries, the integrator's token overrides and the palette the
display and renderer support. `Resolve` returns an immutable `ResolvedTheme`, or nothing with diagnostics. `Select`
resolves and then publishes it as `Current()`. A selection that fails leaves the previous snapshot in place.

| Step | Rule |
|------|------|
| Contract defaults | A component token the theme does not define takes the semantic token named by its `defaultAlias` in `contract.json` |
| Overlays | Base files in order, then one overlay per declared option in ascending ASCII order of the option name, then the `scheme`, `contrast`, `density`, `motion` and `dynamic-range` overlays in that order. A later file wins token by token. Each overlay selects only the files of the chosen value, and `contrast`, `motion` and `dynamic-range` select `high`, `reduced` and `hdr` only when active |
| Options | An entry is `name=value`. An undeclared option is kept with no effect. A declared option that is omitted takes its default. A repeated declared option is `theme.option.duplicate`, a value outside the list `theme.option.value` and a malformed entry `theme.option.entry` |
| Overrides | An integrator override is JSON text for a token of the contract and is checked like a theme value (`theme.override.unknown`, `json` and `value`). It replaces the theme's value |
| Aliases | `{path}` references are followed through the merged table, including inside shadow layers, within 16 hops (`theme.alias.chain`, `theme.alias.cycle`, `theme.token.alias`) |
| Colour | Hexadecimal strings and `srgb`, `display-p3` and `oklch` objects are read within the ADR's ranges (`theme.colour.invalid`) and mapped to the sRGB, Display P3 and Rec. 2020 palettes |

### Colour mapping

`umbra/theme/colour.h` follows ADR-0069's "Colour output and contrast". It converts through CIE XYZ (D65) in binary64
with the matrices of CSS Color Module Level 4. Display P3 uses the sRGB transfer function, and Rec. 2020 a power of
2.4. A colour outside a destination gamut is mapped by the binary search of that module with local MINDE, with ΔEOK
0.02 and epsilon 0.0001, and clipped within 0.000075 of a boundary. A lightness of 0 or 1 gives black or white. Channels are rounded to
five decimal places, with ties to even, and alpha is preserved. The test vectors come from
`tools/design/color_gamut.py`, whose transfer function for Rec. 2020 is swapped for the power of 2.4. The snapshot holds
the one palette of the selection, and every value a renderer receives is in it.

### Contrast

`contract.json` lists the pairs. Each pair is checked in all three palettes whatever palette the snapshot uses, on the
final rounded values: both colours become extended encoded sRGB without clipping, a translucent background is composited
over its backdrop and the foreground over the background, then relative luminance gives the ratio. A pair whose
background is translucent and names no backdrop is `theme.contrast.backdrop`. The video shows through a translucent
backdrop, so the pair is measured over a black and a white frame and the lower ratio counts. The button pairs name
`color.surface.scrim`, the shade that controls without a surface of their own sit on.

Both focus rings, `color.focus.ring` and the `player.focus.ring` that renderers draw around the focused control, are
`graphic` pairs against `color.surface.base` and `color.surface.elevated`. A theme whose ring is lost against either
surface is therefore rejected.

| Role | Error below | Warning below |
|------|-------------|---------------|
| `text` | 4.5:1 | 7:1 |
| `large_text` at 24 px, or 18.66 px at weight 700 or more, resolved from the pair's `fontSize` and `fontWeight` tokens | 3:1 | 4.5:1 |
| `large_text` below that size | 4.5:1 | 7:1 |
| `graphic` | 3:1 | none |
| `exempt` | not checked | not checked |

An error is `theme.contrast.error` and a warning `theme.contrast.warning`; a warning never rejects a theme. The message
names the two tokens and the backdrop, the ratio found, the ratio required, the palette, the effective option values and
the contexts. The ADR vector, `oklch(76% 0.27 220)` over `#484848`, gives 4.556, 4.554 and 4.451, so the selection is
rejected on every device because the Rec. 2020 palette fails.

### Route controls

The `routeControls` map of the manifest is resolved with the tokens, after every overlay and override. A `tint` or
`activeTint` must refer to a colour token and a `size` to a dimension token greater than zero; anything else is
`theme.route.type`, and a reference to a token the selection does not define is `theme.token.alias`. Each resolved tint
is then checked as a `graphic` pair, at 3:1 in all three palettes, against `color.control.background`, the fill of the
control bar that the platform button sits on. The message names the member and the
background, and a failure rejects the selection like any other contrast error.

## Playback clock

A theme that declares `clock` or supplies a clock option specifies `requires.contract: 2` or higher.
The clock gives the initial format and the optional activation sequence.

```json
{
  "mode": "elapsed_total",
  "cycle": ["elapsed_total", "elapsed_remaining"]
}
```

The modes are `elapsed_total`, `elapsed_remaining`, `split_total`, `split_remaining` and `remaining`.
The list can contain each mode once. Omit the list or use an empty list to disable cycling. The theme layout
provides the primary and secondary labels for a split display.

An option can declare a `clock` map keyed by its values. Each entry replaces both the mode and the cycle when
selected. The resolver applies options in ascending order by name. Within the manifest or a single option value,
an explicit clock takes precedence over the old clock settings.

Older bundles use `settings["ui.time.mode"]` and the optional `settings["ui.time.toggle"]`. The resolver
normalises both forms to the same compiled representation. The UI reads the clock from its active theme feed.
The settings registry retains the legacy keys for compatibility. To change the clock from an app, use a clock
option declared by the active theme.

## Theme-layer settings

`ResolvedTheme::settings` holds the values the theme layer of the settings registry takes from the theme: the
manifest members `fit`, `sizing` and `aspectRatio` under the keys the contract names (`ui.video.fit`,
`ui.size.mode` and `ui.size.aspect_ratio`), the entries of `settings`, and the `settings` overlay of the value each
option has in the selection, which wins over the theme's own value. A member the theme leaves out has no entry, so
the lower layers decide. A `ThemeFeed` hands the entries over as JSON, from compiled data as well as from a resolver.
`Store::ReplaceThemeJson` reads them by each setting's type and passes them to `Store::ReplaceTheme`, and an integrator
or user value outranks them key by key, except for a
[setting the theme owns](settings-ownership.md#what-the-registry-enforces), as [settings](settings.md) describes. The desktop window installs the layer
when it opens a theme. The C ABI installs it when `lux_ui_create` attaches a UI, so the web, Apple and Android players
follow the same settings, and `lux_ui_destroy` removes it. The playback clock follows the active theme feed.

The fill keys `ui.video.fill.mode` and `ui.video.fill.color` are `required`, so `ReplaceTheme` rejects a theme that omits
either, and `ui.video.fill.filter` is optional. The colour is a token reference or a literal colour. The component token
`player.video.backdrop` is the reference the registry defaults to; it aliases the semantic token
`color.surface.backdrop`, and the official themes set that to black, because no layer below the theme has a black of
its own. Umbra resolves a reference against the tokens of the active selection and the palette in force, and
hands the player an 8-bit sRGB colour for each colour token, so a palette change updates the fill at once. The C ABI and
the desktop window share these colours, the theme's filter stacks and the request for reduced decoration with the
player each time they select the theme or change its contexts.

The shared colours, and the colours inside the shared filter stacks, always come from the theme's sRGB palette, whatever
palette the renderer draws with. A compiled theme reads them from its sRGB variant, and a run-time theme resolves that
palette as well, so both fill the video with the same colour.

## Projecting a theme

`ResolvedTheme` also holds the icons: `ThemeResolver::Create` resolves every replaceable icon of the contract, from the
theme or from the embedded set, and reads it with `ReadSvgIcon`, so a theme with an unreadable icon is not accepted
(`theme.icon.resolve` and `theme.icon.invalid`). The icons do not depend on the selection and a snapshot shares them.
The decorations are read and shared in the same way, and an unreadable one is `theme.decoration.invalid`.

A snapshot also holds the theme's surfaces and filter stacks. Each colour in them follows its alias through the token
table of the selection, so overlays and integrator overrides reach a surface, and is then mapped into the selected
palette. A reference to a token that the selection does not define, or to a token that is not a colour, rejects the
selection (`theme.token.alias` or `theme.colour.invalid`), so registration finds it.

`umbra/theme/projection.h` serialises a `ResolvedTheme` into the five bodies of the theme sections of the
[C ABI](ui-projection.md#theme-sections): `ProjectTheme` returns the palette, tokens, icons, animations and surfaces as
canonical JSON, and `WrapSection` adds the leading `version` and `schema`. A `ThemeFeed` in `umbra/theme/feed.h` is the
abstract source that the UI handle of the C ABI and the desktop renderer hold: it selects a palette and contexts, and a
layout for a class. `MakeThemeFeed` builds the one that owns a `ThemeResolver`, and a compiled theme gives another that
links no resolver code.

## Default icons

The icon catalogue in `design/icons/icons.json` is embedded in `umbra::theme` at configure time, the same way as the
contract. `EmbeddedIcons` parses it once into one SVG document per replaceable icon on the contract's 24-unit grid, and
rejects a catalogue with a repeated name, path data that is not plain, or a shape the SVG reader refuses. A test checks
that the embedded set is exactly the contract's replaceable set and that no route icon (`airplay`, `cast`) has artwork.

`ResolveIcons` returns one `ResolvedIcon` for every replaceable icon in the contract. An icon the theme declares in the
`icons` member resolves to the theme's own file and is marked `from_theme`. Every other icon resolves to embedded
artwork. `ValidateTheme` reports a `theme.icon.omitted` warning for icons in the theme's declared contract version.
An icon added by a later contract uses the embedded fallback without a warning.
Contract 3 lets themes replace the Replay icon used by the centre and bar controls. The desktop atlas also fills missing
version 2 icons in older compiled themes. Route icons belong to the platform, and `theme.icon.route` rejects a theme
that supplies one.

The strict check for official themes is `ValidateTheme` with `ValidationOptions::official` set: a replaceable icon the
theme omits is then a `theme.icon.required` error instead of a `theme.icon.omitted` warning. The `--strict` mode of the
future `lux-theme check` command sets that option.

## Playback error presentation

Web and desktop use a centred blocking panel as the default error presentation. The playback projection
supplies the catalogue code and retry flag. The UI catalogue supplies a heading and advice for codes
1001, 1002, 1006, 1010, 3001, 4001 and 5001, with generic wording for other codes. The panel uses its
own contrast-safe shade and text colours. The token generator writes the default panel metrics and
colours for both renderers. Theme icons remain available through the existing icon inventory.

Retry appears for retryable errors, and fullscreen adds an exit. Copying the code puts the `LUX-xxxx` code on the
clipboard, followed by the rows of the details while they are open.

When the application sets `ui.error.details`, an error with recorded details also offers More details. The rows
are the error name and reason from the catalogue, then whatever was recorded of the server reply, the server
host, the attempts and the codec. A path, query, fragment, token or user name never reaches them.

Contract 3 themes can choose the error and notice presentations independently in `cardStyles`. Each slot
accepts `panel`, `list`, `sheet` or `drawer`. An omitted slot follows the settings menu style. Contract 1
themes keep the built-in error panel and notice box. Both the runtime and compiled theme feeds carry explicit
styles in [`theme_animations`](ui-projection.md#theme_animations).

### Touch, focus and paired actions

`ui.controls.touch_menu_cover_below_px` sets the exclusive landscape
width below which a touch panel or sheet covers the controls.
`ui.controls.touch_menu_inset_px` sets its vertical inset. A full-width
menu leaves twice that inset below it, so the picture remains visible.

`ui.touch.picture_tap` chooses `controls` or `play_pause`. A double tap
on either side retains the playback state from before the tap. A mouse
click on the picture toggles playback.

`ui.touch.play_button` chooses `centre`, `bar` or `both` after touch
input. Players under 240 logical pixels use the centre control. From 240
through 339 the bar is used. The bar also covers ad breaks, statistics
and Up next. A theme with `ui.controls.centre_play = "none"` uses the bar
when space allows. The centre remains actionable under the loading ring
and the bar supplies the accessible button when both are visible.

`ui.focus.style` chooses `fill` or `ring` for keyboard focus on a
computer. Tab and arrow navigation in menus reveal focus. Pointer presses
hide it. Television navigation uses filled focus.

The optional `ui.compact.*` settings let themes choose the compact
treatments. The official themes enable `replay`, `statistics`,
`settings_menu`, `messages` and `ad_actions`. At widths from 240 through
339 pixels these settings apply to landscape players. `statistics`
also selects 12-pixel text for the landscape statistics panel below
480 pixels. The player applies the same geometry on web and desktop.

- `replay` centres Replay, fades out the seek line and removes the
  control glass at the end. Up next and TV retain the bar Replay.
- `settings_menu` reduces the width of the category column or aligns the
  sheet or drawer title with Close.
- `messages` uses text-only notices, holds back subtitles during
  playback messages and keeps Back visible when error details scroll.
- `reconnect_in_bar` places reconnecting text between the bar buttons
  when `messages` is enabled. `reconnect_bar_bottom_px` sets the bottom inset
  of that row. Daylight uses 14 pixels and Opal uses the 22-pixel default.
- `ad_actions` keeps the player-owned ad controls in one row and uses
  text for Skip.
- `touch_seek_captions` hides subtitles while a finger is on the seek
  line. Laser and Beam enable it.

Omitting these settings retains the original treatments, including for
themes written for earlier contracts.

`ui.controls.main_action` chooses the reading `end` or `start` of an
action pair. The default is `end`. Place the main and quiet buttons in the
same row, mirror the row with the locale, and give initial focus to the
main button. Directional focus follows the physical positions. Plug-ins
drawing their own buttons should read the effective setting each time
they lay out the pair. On the web, call `orderActionPair(main, quiet)` on
the player with two sibling buttons in a flex or grid row to apply the
effective order and keep the main button first in the tab sequence. Native
player surfaces use the shared action-pair ordering helper before placing
the row in the locale's reading direction.

### Notices

A notice is a small card at the top left of the player, mirrored for right-to-left locales on desktop. It holds the
error icon, one line of text and a dismiss button, and it stays clear of the controls. It loses its button under 340
logical pixels wide and on a television, and its icon under 240. It arrives over 200 ms and leaves over 120 ms, and
moves at once when reduced motion is on. The token generator writes its default sizes and colours for both renderers.
[ADR-0103](../adr/0103-time-playback-notices-in-the-shared-ui.md) records which warnings it shows and for how long.

A dropped connection has two notices of its own, one while the loaded part still plays and one when the connection is
back. When the buffer runs out first, the picture dims and "Reconnecting…" stands under the spinner until data
arrives or the error card takes over. The optional `reconnecting` member defaults to `plain`. The `settingsMenu` value
gives the label the corresponding notice treatment and sets `themed_reconnecting` in the resolved
`theme_animations` section. The web player uses the theme's regular font weight in this treatment.

A theme with `"detailed": true` adds the code to a notice about a warning and the number of the running attempt under
"Reconnecting…". Both members require contract 2.

### Seek previews and fonts

With chapter segments enabled, the seek preview uses the title of the chapter at the pointed time, including a single
chapter that spans the whole film. The preview shows the time alone for an untitled chapter. On web, late font loading
triggers another measurement of the clock and control bar.

## Official themes

Official themes live in `themes/<name>/`, and `themes/index.json` lists them in order. The file holds `format`, which
is `1`, and `themes`, a list of objects with exactly an `id` and a `path`. The first entry is the default look. The
`id` is the reverse-DNS identifier of the theme and `path` is a lower-case folder name under `themes/`.
`python3 tools/design/check_themes.py` rejects an index that is malformed, lists a folder that does not exist, lists
a theme twice, or disagrees with the `id` in a manifest. It also rejects a folder under `themes/` that the index
does not list. With `--tool` it runs `lux-theme check --strict` on every listed theme and fails on any error. A
contrast warning does not fail the check.

Each official theme also has a committed bundle, `themes/<name>.lux`, which is what `lux-theme pack --strict`
writes for the folder, and a committed compiled theme, `themes/<name>.luxc`, which is what `lux-theme compile --strict`
writes. `check_themes.py` fails when a listed theme has no such file or a file has no listed folder, and with `--tool`
it packs and compiles every folder again and fails when the committed bytes differ, as the generated settings and
tokens do. `python3 tools/design/check_themes.py --tool <lux-theme> --update` rewrites both after an edit to a theme.

Every official theme is generated. [Official themes from one base](official-themes.md) explains how to change what
they share and how to add one; their folders are never edited by hand. The first folder of `themes/index.json`,
`themes/dawn/`, is the default theme. When a player's `ui.theme.id` names a theme that no build or application holds,
such as an identifier an application saved before that theme was removed, the player draws the default theme and the
selection report says that the request was not applied.

A token source stays beside the theme that owns it. The DTCG resolver document that the token generator reads is
the build input `tools/design/tokens.resolver.json`, because a theme folder holds only token files.

## Embedding themes in the build

The CMake cache variable `LUX_THEMES` holds the theme folders a build embeds. Left unset it lists the folders of
`themes/index.json` in order, so a release carries every official theme. The first folder is the build's default
theme, which a UI selects when `ui.theme.id` is empty. Setting it to another list replaces the official themes. An
empty list fails configuration when `LUX_BUILD_UI` is on, because a target with a renderer needs a theme.

`lux_embed_themes` in `cmake/LuxThemes.cmake` turns the list into the static library `umbra::embedded_themes`. A player
embeds [compiled themes](compiled-and-runtime-themes.md), not bundles. The build takes the committed `.luxc` file of an
official folder as it is, so an ordinary build runs no tool. Any other folder is compiled at build time with
`lux-theme compile`; a cross build passes a host copy as `LUX_THEME_TOOL`, and a configuration that has no tool fails
with that advice. A folder with no `theme.json` or no `id`, or two folders with one `id`, fail configuration. The
library stores data that several themes have in common once, and `EmbeddedThemes()` returns the themes in list order
([shared data](compiled-and-runtime-themes.md#the-compiled-format)).

`ThemeLibrary` in `umbra/theme/library.h` takes those entries with `AddEmbedded`, keeps their order and reports each as
`PublisherState::kEmbedded`. `Open` reads the compiled theme, chooses the variant that the option entries and the
palette name, and returns a `ThemeFeed`. Option entries are accepted and refused by the same rules as in the resolver.
An empty identifier opens the default theme. An unknown identifier gives `theme.library.unknown`, a repeated or empty
entry `theme.library.embedded`, data that cannot be read `theme.library.compiled`, and a refused selection returns its
diagnostics. `lux_ui_create` opens the theme that `ui.theme.id` and `ui.theme.options` name, and fails with
`LUX_STATUS_INVALID_ARGUMENT` when the build does not embed it.

Bundles that an app registers at run time are held by the
[theme registry](compiled-and-runtime-themes.md#the-theme-registry).

## Release assets

Publishing a GitHub release starts `.github/workflows/release-themes.yml`, which attaches these files to it:

| Asset | Contents |
|-------|----------|
| `<id>-<version>.lux` | One for each theme of `themes/index.json`, named from the `id` and `version` of its manifest. |
| `lux-theme-linux-x64.tar.gz`, `lux-theme-macos-arm64.tar.gz` | The host tool, the licence of Lux and the licence of each third-party library on its link line. |
| `theme-assets.sha256` | The SHA-256 digest of every file above, in the format that `sha256sum --check` reads. |

A bundle asset is the committed `themes/<folder>.lux`, byte for byte. Before anything is attached,
`tools/design/theme_release.py` packs and compiles every folder again with `--strict`, compares the results with the
committed bundle and compiled theme, runs `lux-theme check --strict` on every asset and fails if a file is missing or
unexpected. The bundles are not signed; signing starts at Lux 1.0.

The host tools are built from the tagged commit. The Linux one is built on Ubuntu 26.04 with the C++ and GCC runtime
libraries linked in, so it needs the C library of that release or a compatible later one. There is no Windows host
tool, because Lux has no Windows desktop port to build it from.

A pull request or a push to `main` that changes the workflow or the script does a dry run, which builds and checks the
assets and attaches nothing. A pull request builds the macOS tool only with the `full-ci` label. A maintainer can also
start a dry run by hand on any branch or tag, and it leaves the files in the `theme-release` workflow artefact.

## Limits

| Limit | Value | Rule |
|-------|-------|------|
| Files | 512 | `theme.limit.files` |
| Bytes of all files apart from fonts | 1 MiB | `theme.limit.size` |
| One font face as stored | 256 KiB | `theme.limit.font` |
| All font faces as stored | 512 KiB | `theme.limit.fonts` |
| JSON nesting, containers inside containers | 32 | `theme.json.limit` |
| Members of one JSON object or items of one array | 4096 | `theme.json.limit` |
| Tokens (objects with a `$value`) in all token files | 4096 | `theme.limit.tokens` |
| Aliases followed from one token | 16 | `theme.alias.chain` |
| Alias cycle | none | `theme.alias.cycle` |
| One bundle as received | 8 MiB | `theme.bundle.size` |

Every limit accepts the value itself and rejects one past it. An alias is a token whose `$value` is a string such as
`{color.accent}`. A token's path is the names of its groups joined by dots. Each token file is checked together with
`tokens/base.tokens.json`, in which the file's own tokens win, so an overlay that closes a cycle through the base is
caught.

## Shared JSON reader

`umbra::base::ParseJson` is the reader behind the theme module and the content steering manifest. It enforces the
nesting and member limits, rejects duplicate member names and text that is not UTF-8, and retains numeric literals for
exact integer reads by content steering. `SerializeCanonicalJson` sorts members by UTF-16 code unit, writes numbers
in their canonical form, and escapes strings only where JSON requires it.

## Conformance corpus

[`design/contract/corpus`](../../design/contract/corpus) holds theme folders with the diagnostics each must produce, so
that the runtime validator, `lux-theme` and the playground check one set of cases. `base` is a valid theme. Each
directory under `cases` describes one theme as a change to `base`:

- `files` holds the files to add or replace, under their paths in the theme folder. It is absent when the case changes
  no file.
- `expected.json` has a `description`, a `delete` list of paths to remove from the copy of `base`, `official` (the
  strict check for official themes), and `diagnostics`: every diagnostic the case must report, each with `severity`,
  `rule`, `file` and `member`. Messages are not part of the corpus. A case with no diagnostics must pass, and
  `theme.icon.omitted` warnings are not listed.

`base` passes every contrast check, so a case with no diagnostics is accepted by `lux-theme check` as well as by the
validator. Under `--strict`, which is how `lux-theme` checks an official theme, a missing icon is reported as
`theme.icon.omitted` instead of `theme.icon.required`.

A consumer copies `base`, applies the case and checks the folder. The corpus has no case whose paths differ only in
letter case, because common file systems cannot hold both. The path rules for upper case are covered by the bundle
tests.

## Tests

`umbra_theme_unittests` and the `Json` tests of `umbra_base_unittests` cover each limit at the limit and one past it,
each path and file rule, round trips, canonical output, and a folder on disk. The font tests build small TrueType
fonts in memory, validate the `fonts` section, and run the real sanitiser on them and on the Noto subsets of the caption
tests (`umbra_theme_font_sanitiser_tests`). The manifest tests validate the three
example manifests of the contract, each rule above, and the schema case corpus. The corpus tests read every case
from a folder on disk, compare its diagnostics with the expected ones, and pack and unpack each valid case. The
`lux-theme` tests run `check --json` on every case and compare the diagnostics the same way, and
`web_theme_check_wasm_test` does so for the [theme checker of the playground](../apps/web-demo.md#theme-checker). The corpus tests also
give every case that is not an official one to `ThemeResolver::Create`, which must accept exactly the cases without
diagnostics. The colour tests compare the mapping with reference vectors, and the resolver tests cover every rule in
the sections above. The `theme_bundle_fuzzer`, `theme_colour_fuzzer`, `theme_compiled_fuzzer`,
`theme_font_fuzzer`, `theme_manifest_fuzzer`, `theme_resolver_fuzzer` and `theme_svg_fuzzer` targets are described in
the [fuzz README](../../test/fuzz/README.md).

The library tests in `umbra_theme_unittests` cover default selection, identifiers, rejected entries and corrupt data,
and the compiled theme tests check every option value and palette against the resolver, the refusals and the format.
`umbra_embedded_themes_unittests` links a library built from the Daylight theme and a copy of it with another
identifier. It checks the order, that the second theme is selectable, that the embedded bytes are the committed compiled
theme, and that the embedded theme and the committed bundle loaded with `LoadThemeBundle` give equal section bodies.
The `lux_themes_selection.*` CTest cases run `test/build/themes/select_themes.cmake` for the default list, an explicit
list and an empty list with and without a renderer.
