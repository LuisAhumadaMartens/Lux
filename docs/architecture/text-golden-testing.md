# Text rendering golden tests

Caption image goldens run through the desktop renderer's offscreen SDL GPU path
in `test/antumbra/desktop_ui/` (target `desktop_ui_golden_test`, CTest label
`golden`). The renderer uses the bundled Inter Regular font at
`antumbra/desktop_ui/fonts/Inter-Regular.ttf`; its SIL Open Font License is
next to the font. Each test fixes its viewport, media time and cue data.

## Corpus

Format goldens run input through the production parsers and routing code
before the renderer draws it. The text fixtures are in
`test/antumbra/desktop_ui/captions/`.

- WebVTT sidecar, an HLS WebVTT segment with `X-TIMESTAMP-MAP` after the
  33-bit MPEG-TS timestamp rollover, `wvtt` tracks in progressive and
  fragmented MP4, and a placement sidecar with a top line, a narrow cue that
  wraps at a percentage-based line
  position, and two competing bottom cues, one spanning two lines. The HLS case
  checks fixed media times before, during, and after the mapped cue. A second
  test uses the production source router to resolve a relative subtitle
  playlist from a multivariant playlist and skip the rendition's initial
  gap. Both tests share the same reference frame.
  A DASH WebVTT adaptation set shares the styled sidecar reference and checks
  cue times in the second segment. Both MP4 layouts use the production demuxer
  and source router. They share one reference for the positioned cue and check
  its start and expiry between empty samples.
- A WebVTT sidecar whose `STYLE` block colours the whole cue, a `.alert` class
  and a voice. A second case loads the same file with
  `text.webvtt.enable_style_blocks` off and shows unstyled text.
- SubRip sidecars and a Matroska track with two overlapping UTF-8 cues.
  The production source router delivers both Matroska cues. A reference
  captures the first cue alone and a second captures both at the start of
  the overlap. Each cue expires independently according to its block duration.
- An IMSC image document (`imsc_image.ttml`, produced by `generate_imsc_image.py`) with an embedded PNG that has
  opaque, half-transparent and fully transparent regions. The sidecar and the `stpp` tracks in progressive and
  fragmented MP4 share the same reference. Each case checks that the bitmap is active from one second up to
  three seconds, compares it with the reference on SDL_GPU and Metal, and verifies that it clears at expiry.
  The reference captures the bitmap scaled into its region with clearance for the visible controls.
- IMSC text sidecars and `stpp` tracks in progressive
  and fragmented MP4. Both MP4 layouts route the opening sample through the
  production demuxer. They share images for two cue starts and check the
  gap between the cues and the expiry of both cues. The sidecar region
  goldens capture two simultaneous cues at origins set by named styles,
  then the lower cue alone after the upper cue expires.
- ASS sidecars with script-resolution font scaling, event margins, explicit
  positioning, inline colour and size changes, style reset, line breaks, and
  hard spaces. A two-line golden checks style-level underlining and inline
  overrides that turn underlining off and back on. A second placement golden
  shows the viewer's text colour overriding the author's dialogue colours. A
  mixed-direction golden checks the visual order of Latin text and two
  differently coloured Arabic glyphs in left-to-right and right-to-left
  dialogue. It uses the existing synthetic attachment font for the Arabic
  glyphs and bundled Inter for the Latin text. A Japanese sidecar uses a
  test-only font to cover kanji, hiragana, and Japanese punctuation. Its second
  cue switches from bundled Inter to the attached Japanese face using an inline
  font override, then resets to Inter in the same line. An Arabic and Hebrew
  sidecar uses real Noto Sans subsets: the first cue checks joined Arabic forms
  and the second a Hebrew line with an embedded Latin run in bundled Inter.
  An SSA sidecar covers legacy alignment at three points in a fade. A fallback
  case checks that unsupported drawings, karaoke, and transforms produce a
  parser warning and leave only the caption text visible in its original style.
  The Matroska ASS golden captures two overlapping dialogues styled by the codec
  private header.
  The test checks that block timestamps and durations set the active intervals.
  It also checks the cue IDs derived from read order and preserves a comma in
  the dialogue text. A second Matroska fixture captures the custom glyph from
  an attached test font and the bundled face used when the next dialogue
  requests a missing family. The fallback also raises a text warning.
- CEA-608 pop-on, roll-up and paint-on, and CEA-708 windows, decoded from
  `cc_data` bytes by `CeaDecoder` and `CaptionCueTimeline`, including a 608
  pop-on with two indented rows. The timed sequences cover a hidden pop-on
  page before its reveal, a two-row roll-up that scrolls out its oldest line,
  and paint-on text that grows until an erase command clears it. The 708
  sequence places two windows at different anchors. It checks that a hidden
  window stays invisible until shown, that hiding and showing it preserves its
  text, and that deleting the first window leaves the second visible until
  it too is deleted. Each checkpoint checks the active cue text exactly and
  compares the rendered frame with a reference image.
- CEA-608 and CEA-708 carried in H.264 and HEVC SEI messages in MPEG-TS,
  progressive MP4, and fragmented MP4. The goldens reuse the player conformance
  fixture in `test/umbra/player/`. The production source router demuxes the media
  and builds the `CC1` and `SERVICE1` tracks. The renderer captures each
  track separately at a fixed time when both are active. The two codecs
  share the reference images for each container. The enlarged text ensures
  the image comparison detects a missing two-letter caption.

Style goldens draw one cue with one display preference at a time: text colour,
text opacity, background colour, background opacity, window colour, window
opacity, the four edge styles, font size scale, position offset and captions
disabled. The edge goldens enlarge the text to 2.5 times and clear the
background so that the edge is several pixels wide and visible against the
frame. A right-to-left cue covers direction handling, and two vertical cues, one in each direction, cover
sideways text drawn in columns.

Two style-source goldens resolve preferences through `ResolveCaptionPreferences`
with a platform text colour and size scale and an explicit user text colour.
With `text.style_source` set to `platform`, the platform size scale applies. With
`settings`, the platform values are ignored. Both keep the explicit colour. A
font-family golden loads the Matroska ASS fixture with an attached font, sets
`text.font_family`, and shows that the preference replaces the author's attached
face with the bundled one while keeping the author's colour.

Layout goldens draw one bottom-placed cue under each caption layout setting.
With controls avoidance on and the controls visible, the cue sits above the
control band. With avoidance off, the same cue is drawn behind the controls. A
safe area of 80 per cent with the controls hidden moves the cue 10 per cent of
the viewport height above the bottom edge.

An ASS golden draws plain, bold, italic and bold italic runs in one line and a bold style whose override returns to
regular text. The bundled font has one regular face, so the renderer synthesises both styles.

WebVTT and SubRip sidecars combine plain and underlined runs. The IMSC text
fixture checks an inline underline reset in the sidecar and in both MP4 layouts.

`tools/conformance/manifest.py` checks the registered cases. Every golden must
exist, be exercised by a test in `caption_golden_test.cc`,
`attachment_font_test.cc` or `caption_style_golden_test.cc` and be registered,
and the registered style keys must match the vocabulary.

### Pinned W3C IMSC render cases

The offline SDL GPU and Metal cases use the
[W3C IMSC1 corpus at `b7f88fee6a181126931a254408440f38d8985224`](https://github.com/w3c/imsc-tests/tree/b7f88fee6a181126931a254408440f38d8985224/imsc1/ttml)
already stored under `test/umbra/text/`. The production TTML parser supplies
the cues and the desktop renderer draws them with the controls hidden. The
standard caption tolerance below applies to every frame.

| Vector | Checkpoints | Reference |
| --- | --- | --- |
| `Origin002` | 0.5 s at 480 × 300 | The black region starts 10% across and 15% down, with the white label left-aligned inside it. The checked-in imscJS 1.1.5 projection supplies the expected origin, extent, and text. Inter supplies the glyphs. |
| `four-active-regions-001` | 0.5 s at the default viewport | The imscJS projection supplies four regions, each half the frame wide and high, with `start` or `end` text alignment and `before` or `after` block alignment. The committed reference draws the four labels as separate cues anchored by their own edges to the vector's numbers: left or right edge at 0% or 100% of the frame, top or bottom edge at 0% or 100%. These cues carry no region, so the reference does not use the region alignment under test, and the player's frame is compared with it. |
| `altText1` | 0.5 s, 1 s and 9 s at 320 × 240 | The imscJS projection places the original 160 × 120 bitmap at (80, 60) from 1 s until 9 s. Pasting the independently decoded bitmap at that position on the clear frame reproduces the visible reference pixel for pixel. The first and last checkpoints share the clear reference. |
| `aspectRatio3` | 0.5 s and 1 s at 320 × 120 | The root is 160 × 120 with `ittp:aspectRatio="4 3"`, so imscJS 1.1.5 fits a 160 × 120 root container centred in the frame, at (80, 0). The one region fills the root, and the original `aspectRatio3-img.png` is drawn at its own size on the clear frame. |
| `aspectRatio4` | 0.5 s and 1 s at 320 × 90 | The root is 160 × 90 with `ittp:aspectRatio="16 9"`, so the root container is 160 × 90 at (80, 0), and the original `aspectRatio4-img.png` is drawn there at its own size. |
| `aspectRatio6` | 0.5 s and 1 s at 320 × 120 | The root is 160 × 120 with no aspect ratio, so imscJS fills the frame with the root container, and the region's background image is stretched to 320 × 120. The reference scales the original `aspectRatio6-img.png` to the whole frame with bilinear sampling. |
| `displayAspectRatio003` | 0.5 s and 1 s at 320 × 120 | IMSC 1.1 `ttp:displayAspectRatio="4 3"` on a 160 × 120 root. The reference is built as for `aspectRatio3`, with the same original image. |
| `displayAspectRatio004` | 0.5 s and 1 s at 320 × 90 | IMSC 1.1 `ttp:displayAspectRatio="16 9"` on a 160 × 90 root. The reference is built as for `aspectRatio4`, with the same original image. |
| `BasicTimeContainment001` | 4.5 s and 5.5 s at the default viewport | The two `par` spans last 5 s and 10 s. The reference is a document with no time containment: one paragraph from 0 s to 5 s holding both sentences joined by a space, and one from 5 s to 10 s holding the second sentence. Each checkpoint has its own reference on either side of the change. |
| `WritingMode002` | 0.5 s at the default viewport | The region fills the frame with a black background and `rltb` text. The reference is a hand-built left-to-right cue in the same full-frame region, right-aligned, with the lines in their visual order, so the comma of the second line stands at its left. It is anchored to the region's top left because the default `displayAlign` is `before`. |
| `LineHeight001` | 0.5 s at the default viewport | The reference is the same two-line paragraph with no `tts:lineHeight`, because `normal` is the initial value. |
| `TextDecoration001` | 0.5 s at the default viewport | The reference is the same paragraph with no `tts:textDecoration`, because `none` is the initial value. |
| `DisplayAlign001` | 0.5 s at the default viewport | The region fills the frame with a black background and `displayAlign="before"`. The reference is a hand-built cue in that region whose block start is placed at 0% with line snapping off, so it does not use `displayAlign`. |
| `Padding001` | 0.5 s at the default viewport | The root is 320 × 240 and the blue region is 200 × 100 with 20 px padding and a 70% font size. The reference is a hand-built cue at 6.25% across and 8.33% down, 50% wide, in a region 62.5% wide and 41.67% high, with the green span background and a font size of 70% of one cell (4.67% of the root height), all worked out from the vector's pixel values without padding. |
| `textEmphasis001` to `textEmphasis003` | 0.5 s at the default viewport | Reviewed renderer frames. The checked-in imscJS projections give each run's mark style, symbol and position. Every marked character, and no space, carries its mark, filled or open, as a circle, dot or sesame; `outside` marks sit above the first line and below the second, or right of the first column and left of the second in `tbrl`. The bundled fonts have no glyphs for these vectors' Japanese text, so the base characters draw as boxes. |
| `textEmphasis004` | 0.5 s to 7.5 s, once a second | Reviewed renderer frames, one for each of the vector's eight paragraphs. `before` marks are right of a `tbrl` column, left of a `tblr` column and above horizontal text; `after` marks are on the other side. Only the word in the marked span carries marks. |
| `shear001` to `shear003` | 0.5 s, and once a second to 5.5 s for `shear001` | Reviewed renderer frames. Each paragraph slants by 0.9 degrees for each per cent of `tts:shear`, as imscJS draws it: horizontal text leans right for a positive value and vertical text slants along its column. Text upright in the projection stays upright. |
| `image001` | 0.5 s and 1 s at 480 × 360 | The root is 1920 × 1080 px with `ttp:displayAspectRatio="16 9"`, so the root container is 480 × 270, centred at (0, 45). The region's origin `640px 736px` and extent `640px 120px` give a 160 × 30 rectangle at (160, 229). The reference scales the independently decoded `image001-img.png` (640 × 120) into that rectangle on the clear frame with bilinear sampling. The picture ends at 1 s, when the frame equals the clear one again. |
| `nested-region-001` | 0.5 s at the default viewport, with an implicit end of 10 s | The vector has no end time, so the test supplies one. The reference is two hand-built cues with white text, `Bottom Region` in a black region and `Top Region` in a blue one, each region 16.7% across and 66.7% × 20% of the frame, at 60% and 20% down, with the text anchored to the region's bottom left as `displayAlign="after"` asks. Neither holds the paragraph's own text, which belongs to no region. The vector authors no font size, so both sides use the player's caption size, not the `1c` of its 60 × 20 cell grid. One label covers less of the frame than the tolerance allows to differ, so each region is also compared on its own crop. |
| `Color001` | 0.5 s at the default viewport | The plain paragraph with every run set to opaque red by hand. The control is the plain paragraph. |
| `BackgroundColor001` | 0.5 s at the default viewport | The plain paragraph with an opaque green (`#008000`) background set on its run by hand. The control has no background. The vector authors the colour on the `div`, and the player paints block backgrounds behind the text, as the [TTML parser guide](ttml-parser.md) describes. |
| `TextAlign001` | 0.5 s at the default viewport | The plain paragraph in a box as wide as the frame, with its text right-aligned by hand. The control is the plain paragraph, which is centred. |
| `Direction001` | 0.5 s at the default viewport | The plain paragraph, because `ltr` is the initial value. The control is the same paragraph set right-to-left and right-aligned. |
| `Display001`, `Visibility001` | 0.5 s at the default viewport | The plain paragraph, because `display="auto"` and `visibility="visible"` are the initial values. The control paints nothing. |
| `Opacity001` | 0.5 s at the default viewport | A hand-built cue in a red region that fills the frame, with white text at full alpha. The control has the region and text at half alpha. |
| `FontFamily001` | 0.5 s at the default viewport | Three hand-built runs with the `monospace` family on the middle one. The test loads the monospace face through a fake system font provider. The control names no family, so it draws every word in the bundled face. |
| `FontSize001` | 0.5 s at 640 × 480 | The plain paragraph with `24px` set to 5% of the frame height by hand, which is 24 px of the 480 px default root. The other words keep the player's caption size. The control gives every word that size. |
| `FontStyle001`, `FontWeight001` | 0.5 s at the default viewport | Three hand-built runs with italic or bold on the first and last and neither on the middle one. The control is regular throughout. |
| `cellresolution-001` | 0.5 s at the default viewport | A hand-built cue in the region at 10% across and down, 80% wide and high, anchored to its bottom and centred, with white text on black at a tenth of the frame height, one cell of the vector's ten rows. The control uses one of the fifteen default rows. |
| `Extent001` | 0.5 s at the default viewport | A hand-built two-line cue in a blue region that fills the frame. The control has a region half as wide and high. |
| `lengthRootContainerRelative001` | 0.5 s at the default viewport | A hand-built cue in a black region at the top left, half the frame wide and high. The control's region fills the frame. |
| `position001` | 0.5 s to 61.5 s, once a second, at the default viewport | Each of the 62 regions is 60% × 20% with centred white text on black. The origins are the ones in the checked-in imscJS projection, written out in the test, and each reference is a hand-built cue at that origin, rendered in the same run and not committed. For every origin but the top left, a control left at the top left must fail. |

The styling and layout vectors from `Color001` to `position001` take the plain paragraph, where one is named, from the
same text in a document with no styling. Because one short line covers very little of a frame, each of these cases also
compares a crop around the painted captions, and checks that the control named in the table falls outside the tolerance
on that crop.

The emphasis and shear frames are not derived independently of the renderer: they were checked by eye against the
projection before they were committed, and a change to how marks or shear are drawn needs them reviewed again.

`DisplayAlign001` and `WritingMode002` showed that a horizontal cue in an
authored region with no origin, no padding and the default `before` alignment
was placed like an unpositioned WebVTT cue, at the bottom of the frame. The
parser now anchors such a cue to the top left of the frame, which is the
region's default origin, as the [TTML parser guide](ttml-parser.md) describes. A cue
with no region still uses the player's default placement at the bottom of the
frame (centred, unless the document authors another `textAlign`, which `TextAlign001` showed was ignored), where imscJS draws it at the top of the root container, so the
`BasicTimeContainment001`, `LineHeight001` and `TextDecoration001` references
keep that default and check only the property under test.

The remaining pinned text and image vectors have no corpus-derived desktop
frame comparisons. The
[TTML parser tests](ttml-parser.md) document the separate structural coverage.

### Japanese test font

`noto_sans_jp_subset.ttf` is the Noto Sans JP Regular 2.004 subset served by the
[Google Fonts request for the fixture text](https://fonts.googleapis.com/css?family=Noto+Sans+JP&text=%E6%97%A5%E6%9C%AC%E8%AA%9E%E3%81%AE%E5%AD%97%E5%B9%95%E3%80%81%E6%98%A0%E5%83%8F%E3%80%82).
The committed copy has SHA-256
`caed5113b22d4c065a4561df106e2eba8fb4698ea98537ac394c533f3f2dc729`.
The subset retains the Noto Sans JP name and the Adobe copyright notice. The
[SIL Open Font License](../../test/antumbra/desktop_ui/captions/noto_sans_jp_OFL.txt)
accompanies the fixture. Only the golden test loads this font.

### Arabic and Hebrew test fonts

`noto_sans_arabic_subset.ttf` (Noto Sans Arabic Regular 2.012, SHA-256
`737d66f8e1c4a2d9c6e63d4746dc16e3bb1c8de499a6abcefce6cc8ac69f5899`) and
`noto_sans_hebrew_subset.ttf` (Noto Sans Hebrew Regular 3.001, SHA-256
`8db062a001a161a208c9ba86f0b0b6230a2c8bfa94032be9d823fea58320a914`) are the
subsets served by the Google Fonts requests for the fixture text, for
[Noto Sans Arabic](https://fonts.googleapis.com/css?family=Noto+Sans+Arabic) and
[Noto Sans Hebrew](https://fonts.googleapis.com/css?family=Noto+Sans+Hebrew)
with the `text` parameter set to the words in `rtl_scripts.ass`. Each keeps the
Noto name and the Noto Project Authors copyright notice. The licences are
[`noto_sans_arabic_OFL.txt`](../../test/antumbra/desktop_ui/captions/noto_sans_arabic_OFL.txt) and
[`noto_sans_hebrew_OFL.txt`](../../test/antumbra/desktop_ui/captions/noto_sans_hebrew_OFL.txt).
Only the golden test loads these fonts.

### Monospace test font

`noto_sans_mono_subset.ttf` (SHA-256
`9ccc4dceefd642a84f4f17de81db72fb4272f48e4c08f5361b0f599a1769965a`) holds the printable ASCII characters of Noto Sans
Mono Regular 2.015. It was cut from the
[unhinted face](https://github.com/notofonts/notofonts.github.io/blob/main/fonts/NotoSansMono/unhinted/ttf/NotoSansMono-Regular.ttf)
(SHA-256 `b08581eed23b186c88738cebd46f40773650fbf8abc985d439a1642b6886af20`) with HarfBuzz 15.2.0:

```sh
hb-subset NotoSansMono-Regular.ttf --unicodes=U+0020-007E --layout-features='' --no-hinting \
  --output-file=noto_sans_mono_subset.ttf
```

It keeps the Noto name and the Noto Project Authors copyright notice. The licence is
[`noto_sans_mono_OFL.txt`](../../test/antumbra/desktop_ui/captions/noto_sans_mono_OFL.txt). Only the tests load this
font.

## WebVTT placement matrix

Golden images cannot cover every cue setting, so `unit_test.cc` also checks the
box positions that the desktop compositor computes against an independent
reference of the WebVTT rendering rules. The tests parse real WebVTT cues and
compare the painted box with the reference within one pixel.

- `WebVttSingleCueBoxesFollowTheSpecificationMatrix` covers every combination of
  computed position (automatic, 0, 20, 50, 70 and 100 per cent), position
  alignment (automatic, line-left, centre and line-right), size (100, 60 and
  30 per cent) and text alignment (start, left, centre, end and right) at two
  viewport widths. The cue box is as wide as the size setting. The painted text
  box sits inside it according to the text alignment, not the position
  alignment.
- `WebVttCueLinesFollowTheSpecificationMatrix` covers snapped lines counted from
  the top and the bottom and percentage lines with each line alignment.
- `WebVttOverlapFollowsTheCueBoxesAndNotTheTextWidth` checks that two cues
  collide when their size boxes overlap, even if their text does not, and stay
  on one line when the boxes only touch.

`webvtt_spec_layout_test.cc` in the Umbra text tests checks the layout engine
without the compositor. It carries a literal transcription of the WebVTT
processing rules for horizontal cues: the snap-to-lines step loop with its
direction switch, and the closest clear position for percentage lines. Three
generated matrices of 300 scenarios each compare it with `LayoutCaptions` within
one pixel: snapped lines from -8 to 4 with one to three lines per cue,
percentage lines with every line alignment, and the two mixed, with up to five
cues competing in one viewport. A fixed seed makes every run identical. Vertical
writing modes are not in the matrices, because the rules for negative lines in
vertical cues are ambiguous and the browsers disagree.

Overlap avoidance uses the cue box for WebVTT cues. Other formats keep using the
painted text box.

## Regression proof

`OnePixelLayoutShiftFailsWithDiffArtefacts` renders the WebVTT sidecar case with
the cue moved by one pixel. The comparison must fail against the committed
golden, and the actual and difference images must be written. The test removes
them afterwards so CI artefacts only contain real failures.

## Not yet covered

The following cases remain outside the golden corpus.

- Golden frames of the `serif` and `sans-serif` families and of the viewer's
  font family preference. Unit tests check which face each one selects.
- Upright vertical text. The vertical goldens cover sideways Latin text in both
  directions. The Japanese golden covers horizontal text, because the desktop
  has no fallback font for the bundled face, and unit tests cover upright
  advances, orientation runs and wrapping at character boundaries.
- Right-to-left scripts other than Arabic and Hebrew.
- Animated ASS karaoke and transforms.

## Stability

Goldens are compared with a tolerance and the text is shaped and rasterised on
the CPU, so Metal and Vulkan runs share references. Before merging a change to
this corpus, run `--gtest_repeat=20` on the target. The twenty-consecutive-CI-run
criterion can only be observed on the hosted runners after the cases have landed
on `main`.

Images are RGB PNG files. A pixel counts as different when any channel differs
by more than 24. A frame fails when more than 0.4 per cent of its pixels exceed
that threshold or when the mean channel difference exceeds 0.5. On failure the
test writes the rendered image and a red-on-black difference image under
`build/debug/test/antumbra/desktop_ui/actual/`. The CI build job uploads these
files with its reports.

To update a reference, inspect the rendered output from a failed test. Run the
focused case with `LUX_UI_GOLDEN_UPDATE=1`, review the changed PNG, and run
the complete `golden` label. Do not update references to make a regression
pass. The conformance manifest records text format, source and style-key
coverage.

Linux address-sanitizer CI keeps the lavapipe driver loaded for GPU tests via
`LUX_LAVAPIPE_LIBRARY`. This retains the driver's process-lifetime state and
its symbols through the leak check; leak detection remains enabled.
