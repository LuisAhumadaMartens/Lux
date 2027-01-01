# WebVTT file-parsing conformance

`test/umbra/player/webvtt_wpt_expectations.toml` lists every case in the web-platform-tests
[`webvtt/parsing/file-parsing`](https://github.com/web-platform-tests/wpt/tree/master/webvtt/parsing/file-parsing)
directory as either passed or excluded. Passed cases run the complete upstream `.vtt` input, kept verbatim in
`test/umbra/player/webvtt_wpt_inputs.h`, through `WebVttParser` and check the assertions that `TextCue` can express.
Excluded cases carry a reason that points back to this page. The tracking issue is
[#424](https://github.com/LuisAhumadaMartens/Lux/issues/424).
The copied inputs are test data from web-platform-tests, which is distributed under the 3-clause BSD licence.

## Parser behaviour

The parser follows the block collection algorithm of the WebVTT specification.

- A line containing `-->` is a timing line only as the first line of a block, or as the second line when the first line
  held no arrow. The first line then becomes the cue identifier. Any other arrow line ends the current block and starts
  the next one, so a malformed cue never absorbs its neighbours.
- A block whose timing line is malformed is discarded together with its identifier. The identifier is never attached to
  a later cue.
- `STYLE` and `REGION` blocks are recognised when the keyword line carries only trailing whitespace and no timing line
  appears in the block. A timing line on the second line makes the block a cue whose identifier is the keyword.
- Timestamps use the specification grammar: two-digit minutes and seconds, an optional hours field of any digit count, and
  exactly three fractional digits. Text after the end timestamp is read as cue settings.
- Cue timings and settings are separated by space, tab, and form feed.
- A cue whose end precedes its start is parsed and reported. `LoadTextTrackPayload` drops such cues, which can never
  become active, and keeps the rest of the track.
- A single leading byte-order mark is removed, including when it arrives split across `Feed` calls, and each NUL byte
  becomes U+FFFD before line splitting. A second byte-order mark makes the signature invalid.
- `position` and `size` accept only a percentage from `0%` to `100%`. A `position` setting with an invalid alignment is
  ignored as a whole. An invalid `vertical`, `align` or `size` value leaves the earlier value in place.

## STYLE blocks

`WebVttResult::styles` holds every `::cue` rule from the `STYLE` blocks, one entry per rule. When the first cue is
emitted, the parser compiles the rules collected so far and applies them to the cue text of that cue and of every later
cue. A `STYLE` block after the first cue stays in the result and does not change cue styling. The setting
`text.webvtt.enable_style_blocks` turns the whole mechanism off.

The supported subset follows what `StyledTextRun` can express.

- Selectors: `::cue`, and `::cue(...)` holding a comma-separated list of compound selectors. A compound selector is an
  optional type (`b`, `i`, `u`, `c`, `v` or `lang`) followed by any number of `.class`, `[voice="name"]` and
  `[lang="code"]` parts. Rules with other selectors, such as `#id`, pseudo-classes, descendant combinators, `ruby`,
  `rt` and `::cue-region`, are skipped. A `c` type matches a run inside a `<c>` span, and `lang` matches a run with a
  language.
- Properties: `color` and `background-color` (names, `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`, `rgb()` and `rgba()`),
  `font-weight`, `font-style`, and `text-decoration` or `text-decoration-line` for underlining. Other properties are
  ignored. `background-color` sets the box behind the matching runs.
- Cascade: a rule with a more specific selector wins over a less specific one, and later rules win between equal ones.
  Author rules override the emphasis implied by `<b>`, `<i>` and `<u>`.
- At most 4096 rules are compiled for one document.

The viewer's caption preferences still override the author colours, as for every other format.

## Cue text

The cue-text tokeniser follows the specification.

- A tag runs from `<` to the next `>`, or to the end of the cue text when there is none, so a caption that needs a
  literal `<` writes `&lt;`.
- A tag name ends at the first full stop or white space. Every known tag keeps its classes, so `<v.loud Fred>` has the
  voice `Fred` and the class `loud`.
- Voice and language annotations lose leading and trailing white space, collapse inner runs to one space and decode
  character references.
- `<rt>` opens only directly inside `<ruby>`.
- An end tag closes only the innermost open tag of the same name. `</ruby>` also closes an open `rt`.
- A timestamp applies to all the text after it, including text outside the tag that held it.

Character references cover numeric references that end with `;`, `&lrm;`, `&rlm;` and every name that HTML also accepts
without a semicolon: `&amp;`, `&lt;`, `&gt;`, `&quot;` and the Latin-1 names such as `&nbsp;`, `&copy;` and `&eacute;`.
A name ending with `;` that is not in this set stays as written. The rest of the HTML table is not carried, to keep the
WebAssembly modules within their size budget.

### Cue-text conformance

`test/umbra/player/webvtt_cue_text/` holds the five data files of the web-platform-tests
[`webvtt/parsing/cue-text-parsing`](https://github.com/web-platform-tests/wpt/tree/4ad746aa56904f76f7ae069c404c66de1e30564d/webvtt/parsing/cue-text-parsing/dat)
corpus, unchanged, with their 3-clause BSD licence. `WebVttWptCueTextTest` parses every case, turns the upstream tree into
styled runs and a ruby annotation, and compares the result with the parser's. The pinned commit and file hashes are in
`test/umbra/player/webvtt_cue_text_expectations.toml`, which also gives a reason for each case in one of two lists:

- `projected`: the comparison passes, but the cue model cannot hold the whole upstream tree. `StyledTextRun` has no
  element for a span without text or attributes, `TextCue::ruby_annotation` joins all annotation text without its base
  or styling, and a timestamp with no text after it has no run to carry it.
- `excluded`: the result differs from the upstream tree. The test fails if an excluded case starts to match.

## Boundaries of the cue model

The cases below cannot be asserted exactly because `TextCue` is not the browser `TextTrackCue` object.

| Upstream assertion | Lux boundary |
|---|---|
| Cue `id` equals a string | `TextCue::id` is a 64-bit value derived from the identifier, the start time, and the cue ordinal. Tests check that an identified cue differs from the same cue without an identifier. |
| Cue `position` or `size` is `auto` | `TextCue` stores resolved numeric values. Tests check that rejected settings leave the defaults in place. |
| `vertical` is `lr` or `rl` | `TextCue::vertical` is a flag and does not record the direction. |
| Cue `region` is a `VTTRegion` object | `TextCue::region` is the identifier. `WebVttResult::regions` holds the parsed records. A cue that names a defined region and has automatic line, size 100% and horizontal writing also gets the region rectangle in `TextCue::region_x_percent` to `region_height_percent` (the height is six percent per line) and `TextCue::region_mode` is `kScrollUp` for `scroll:up` and `kStacked` otherwise. A cue naming an undefined region, or one with a line, size or vertical setting, keeps the identifier and the mode `kPlaced`. |
| `line` is `auto`, or equals `Number.MIN_VALUE` | `TextCue::line` has no `auto` state, and the decimal parser does not preserve subnormal magnitudes. |
| `document.styleSheets` | Style blocks are retained in `WebVttResult::styles`, and cue text is styled from them (see [STYLE blocks](#style-blocks)). There is no DOM style sheet list. |
