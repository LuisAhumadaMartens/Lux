# Desktop UI renderer

[ADR-0030](../adr/0030-desktop-graphics-audio-and-ui-renderer.md) gives the desktop port its own UI renderer. This page
describes what #98 builds: a renderer that draws the [headless UI machine](ui.md)'s ViewModel as an overlay on the
video plane, on the same SDL_GPU device as video ([desktop video output](desktop-video.md)). Code comments are not used
in Lux, so these rules live here.

The code is in `antumbra/desktop_ui/` (target `lux::desktop_ui`, namespace `lux::desktop_ui`). It links
`umbra::ui`, `umbra::player_ui`, `umbra::theme`, the embedded themes and the desktop port, so Umbra stays free of
platform headers. It is built when
`LUX_PORT` is `desktop` and `LUX_BUILD_UI` is on.

## Frame flow

```text
 SDL event ─► InputTranslator ─► UiDriver::Dispatch ─► player effects ─► PlayerUiAdapter ─► Player
                                        │ ├─ timers ─► player control runner ─► TimerFired
                                        │ └─ host effects ─► DesktopWindow (fullscreen)
                                        │
                                        ▼ TakeSnapshot() at frame start
 ViewModel ─► ComputeLayout ─► Compose ─► DrawList ─► UiOverlayBuilder ─► OverlayFrame ─► presenter overlay pass
   style ───────────┘             ▲
   playhead, hover, fade, time ───┘
```

- `DesktopUi::Frame(now_us)` takes the latest snapshot from the driver, computes the layout in logical pixels,
  composes the draw list and hands it to the overlay builder. It returns whether anything still animates, so a frame loop
  can sleep when the video is paused and nothing moves.
- `Compose` is a pure function of the ViewModel, the layout, the style, the frame time, the pointer's hover and
  press state and the chrome's fade value. It reads no clock and no GPU state, so its output is deterministic.
- The playhead is extrapolated per frame with `position + rate × (t − anchor)`, clamped to the seekable window,
  as ADR-0028 specifies. The seek bar therefore moves smoothly at 120 and 144 Hz without a snapshot per refresh.
- On macOS, the opt-in fullscreen slide applies a resistive vertical offset to the video placement. The presenter
  clips the translated picture to the fixed target; reduced motion leaves it at rest.
- `UiOverlayBuilder` implements `penumbra::desktop::OverlaySource`. It turns the draw list into an `OverlayFrame`
  (vertices, batches and atlas updates) and includes no GPU header, so any presenter can draw it. `DesktopUi` passes
  it to `Presenter::SetOverlaySource`; the presenter calls `BuildOverlay` once per `Present` after it has acquired
  the target, validates the frame with `ValidateOverlayFrame` and draws the batches inside the same render pass after
  the video. The presenter owns the `ui` shaders, the pipeline, the vertex buffer and the two atlas textures, as
  [desktop presenters](desktop-presenters.md#the-overlay) describes. A frame that fails validation fails that
  `Present` and draws no overlay. A repository check (`tools/ui/check_literals.py`) rejects any `SDL_gpu` include or
  `SDL_GPU` type in the C++ and Objective-C++ sources and headers under `antumbra/desktop_ui/`. Caption commands
  precede the controls in the UI draw list. The developer overlay belongs after the UI.

## Draw list

The draw list is backend-neutral. Its primitives are rounded rectangles with an optional border, coverage icons, glyphs
push and pop of a clip rectangle, and push and pop of a motion (a transform and an opacity for what is drawn between
them). An icon command may carry a reshaped drawing. Coordinates are logical pixels; the overlay builder multiplies by the window's pixel
density. `DrawList::Describe()` prints it as text, which the tests use for determinism.

Images are in ADR-0030's list of primitives but M1 draws none, so there is no image command yet.

## Text

- `TextShaper` loads the bundled font into HarfBuzz and shapes a string into glyph indices with advances in em units.
  It turns on `tnum`, so digits have equal widths and the clock does not jitter. A label is shaped as one run in the
  catalogue's direction, which is how the mirrored pseudo-locale works without a bidi library (ADR-0030).
- `FontFace` loads the same bytes into FreeType and rasterises one glyph at a pixel size, unhinted, so that glyph
  shapes and HarfBuzz advances agree.
- `GlyphAtlas` packs those bitmaps into a 1024 by 1024 `R8` atlas on the CPU with shelf packing and tracks the dirty
  rectangle. The overlay builder sends that rectangle to the presenter as an atlas update, or the whole atlas after the
  first frame and after a reset. A glyph is keyed by face, glyph index and pixel size, where the pixel size is the
  logical size times the pixel density. When the atlas is full the builder resets it and rebuilds the frame once.
- Glyph origins are rounded to whole device pixels.

ASS and SSA captions can use fonts attached to the playing Matroska file. The shaper and rasteriser use the same face for each glyph. Changing the attachment set resets the atlas. See [desktop font selection](ass-subset-renderer.md#desktop-font-selection).

The system interface font is Inter Regular 4.1 under the SIL Open Font License, embedded at build time by
`cmake/LuxEmbedBlob.cmake`. All three weight tokens use the one regular file; a variable font is a follow-up.

The desktop renderer reads the `typography.font_family.ui` token and the checked faces from the theme feed.
For each bundled family in the token it chooses the face closest to regular text. It opens the face in memory
with HarfBuzz and FreeType. Packed WOFF2 faces expand to sfnt within the 1 MiB limit before shaping.

The `inherit` entry uses the font the app registers with `DesktopUi::SetInterfaceFont`. The `system` entry uses
Inter until the port supplies a replacement with `DesktopUi::SetSystemFont`. Passing an empty vector removes the
app's choice. Changing the font stack resets the glyph atlas and takes effect on the next frame.

A character missing from one face falls through to the next. Each shaped glyph carries the identity of its face,
so the overlay rasterises it from the same bytes the shaper used. This applies to chrome text, menus and captions.

Timecodes always request the `tnum` feature. `TextShaper::ShapeClock` then sets every digit in a cell as wide as the
widest digit of the font, centred, so a font without tabular figures still gives the clock the same width from `0:00`
to `9:59` and from `10:00` to `59:59`. The layout reserves the clock width with the same call. When the first font has
no digits the cell comes from the next face in the stack that supplies them.

Caption runs that ask for bold or italic text draw with a synthetic style when the face that shapes them has no such
style. This applies to the bundled font and to an attached face whose style flags differ from the request. The
rasteriser shears the outline by about 12 degrees for italic and emboldens it by one 24th of the em size for bold, so
advances and line breaks are unchanged. The style is part of each glyph command and of the glyph atlas key, so a bold,
an italic and a regular glyph of the same size are cached separately and a style change redraws a paused caption. An
attached face that already has the requested style is drawn as it is. Interface labels never use synthetic styles.

### System fallback fonts

A character that neither the interface font nor the system font holds is shaped by a face from the port's
[`SystemFontProvider`](port-contract.md#system-fallback-fonts). `DesktopUi::SetSystemFontProvider` sets it, and the
desktop window passes the provider of its port. Captions, menus and track names all use it. Without a provider the
character draws the missing glyph.

- **Choice.** `SystemFallback` takes the first candidate that opens and holds the character, and keeps the face for
  later characters of the same language. Variation selectors and joiners stay with the character before them.
- **Language.** `DesktopUi::SetCaptionCues` carries the language of each cue's track, which also reaches HarfBuzz.
  An untagged cue or label with kana is read as Japanese and one with Hangul as Korean, so that its Han characters
  take the same face.
- **Limits.** Subtitle text is untrusted, so one provider is asked about at most 1,024 characters and opens at most
  32 faces. A character past either limit draws the missing glyph.

The system font is the operating system's own data, so it is parsed without the allocation budget that
[attached fonts](ass-subset-renderer.md#desktop-font-selection) have.

## Icons

`IconCoverageAtlas` draws the active theme's icons into an `R8` coverage atlas when the overlay builder first
meets a display density, when the density changes and when a theme is activated through `UiOverlayBuilder::SetIcons`.
Each icon is rasterised from its SVG with `umbra::theme::RasteriseIcon`, which accepts cubic curves, strokes with
caps, joins and dashes, linear and radial gradients and clip paths. The default set is the contract's embedded
icons, which `DefaultIconSet` returns. A cell is the 24-unit grid at a whole number of pixels per unit plus a padding
of transparent pixels, laid out eight to a row. The pixels per unit are two for each whole step of the display
density, up to a density of four, so an icon is never magnified. `UiOverlayBuilder::RedrawIcon` redraws a single cell
for an animated part and uploads only that rectangle. A theme that lacks an icon is rejected and the previous atlas
stays in use. The fragment shader reads the coverage directly. `IconFromToken` maps the ViewModel's `icon_token`
strings to atlas cells and falls back to a dot. The source paths, generated platform assets and
verification are described in [shared icons](shared-icons.md).

## Theme animations

The renderer plays the transitions and loops that the active theme resolves for each animation slot of
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md). The ViewModel decides what
starts, in which direction and whether it jumps to its end. The renderer only evaluates the tracks for the frame it is
drawing, from the time the start carries, so a late frame skips ahead instead of slowing the animation down.

- **Slots.** `DesktopUi::SetTheme` decodes the theme's animations, icons and decorations and writes `animated_slots` and
  `reduced_animation_slots` into the driver's configuration, so the driver publishes starts only for slots the theme
  animates. A change of the system motion preference selects the theme again.
- **State.** `ThemeAnimator` keeps the running transitions and the loop. A start with `at_end` set, or the `give_way`
  flag, drops the transition, so the same frame shows the end state. So does a start issued for one motion preference
  that arrives after the renderer has installed the tracks of the other.
- **Moving a whole target.** Opacity, translation, scale and rotation of a region, the items, an icon, the knob or the
  track are applied to the finished vertices. Nothing is rasterised again, and layout boxes, hit targets and focus
  rings do not move.
- **Reshaping a drawing.** Morphs, trims, dash offsets, clips, gradient stops and the motion of one part of an icon
  change the drawing. `PoseShape` builds the posed SVG and the overlay builder rasterises it into one of 16 spare cells
  of the icon atlas. When a frame needs more, an icon whose layers do not all fit is drawn at rest and a decoration
  that does not fit is left out.
- **Colour.** A `fill` or `stroke` track recolours only that paint. A drawing with several colours is split into layers
  that keep its paint order.
- **Sources.** The reserved `from` and `to` sources are the icons the start names, exchanged when it plays backwards. A
  start that names none takes the slot's own icons.
- **Ads.** No seek feedback is drawn during an ad, and controls that are moving are clipped to the ad band.
- **Controls.** A theme that animates `controls.show` or `controls.hide` replaces the built-in fade for that direction.
  A region the animation does not target appears at once.
- **Spinner and seek.** A `loading` or `buffering` loop draws the theme's spinner icon in place of the dots. A `seek`
  animation draws the seek icon and its decorations over the video, a quarter of the width from the side it seeks
  towards.

Under [playback pressure](#window-and-driver), animations give way. A running transition shows its end state on the
next frame, and a loading or buffering loop holds the theme's spinner icon without moving it. Both play again once the
pressure clears.

Two parts of the format have no effect on desktop yet. No time preview is drawn, so `preview` tracks do nothing. The
atlas holds coverage only, so a `stop_color` track changes the stop's opacity and not its colour.

`theme_animation_benchmark` measures one frame with twelve animating icons; see
[performance budgets](performance-budgets.md#theme-animation).

The desktop tests read the [animation reference vectors](theme-bundle.md#reference-vectors) and compare the sampler
with every entry. They also put that section into the `laser` theme and, for every slot, draw it playing, skipped,
giving way part of the way through and with reduced motion. A captions button registered by the test stands in for
`captionsToggle`, because the default controls have none. They also publish loading, playing and buffering to a
recording accessibility bridge, and check that the accessibility tree and announcements are the same with and without
reduced motion.

## Shaders

`penumbra/desktop/video/shaders/ui.vert.hlsl` and `ui.frag.hlsl` go through the same SDL_shadercross pipeline and drift
check as the video shaders ([Shaders](desktop-video.md#shaders)). One pipeline draws everything. Each vertex carries a
position, a texture coordinate, a colour, the shape (half size, radius, border width), a border colour, a local
position and a kind. The kind selects a rounded box (a signed-distance rectangle with a one pixel anti-aliased edge and
an inner border), a glyph (coverage from the glyph atlas) or an icon (coverage from the icon atlas). The output is
premultiplied alpha, and the blend is `ONE`, `ONE_MINUS_SRC_ALPHA`. Colours are encoded sRGB values, written
to the encoded `SDR` target like the video, with no conversion. A colour of a wider palette lies outside 0 to 1 in
one or more channels ([palette and gamut](#palette-and-gamut)). Clip rectangles are scissor rectangles, so the draw
list is split into one draw call per clip change.

## Layout

`ComputeLayout` places the controls from the ViewModel and the style alone, in logical pixels. One row packer serves
every theme layout:

- The ViewModel's `layout` section carries the active theme layout: the `top`, `centre`, `bottom` and `edge` regions,
  their rows and each row's items. The packer places `bottom` above `edge`, `top` at the top of the window and
  `centre` in the middle. Every row is at least `target.minimum` high. Without an active layout the packer uses the
  built-in arrangement, the seek bar in the top row of a bottom band and the controls below it.
- Within a row, the item that grows splits it into a start side and an end side; a row without a growing item grows
  its progress item. A growing progress item takes the width that is left. A centre row without one is centred, and
  an `edge` row that holds only progress runs the whole width with its track on the bottom edge.
- The progress track follows the [progress section](ui.md#progress-track-time-display-and-idle-state). An awake track
  shows the unplayed line, the buffered ranges, the played range and the ad markers. A resting track shows nothing for
  `ui.progress.rest = hidden`, and leaves out the buffered ranges for `line`. The knob is drawn when `ui.progress.knob`
  is `always`, or is `awake` and the track is; a resting track that is hidden has no knob either. With
  `ui.controls.idle = progress` the track stays at full opacity when the other controls hide, and a progress item that
  shared its region with other rows then moves down to where the remaining rows are. The renderer reports
  `PointerTrackDistance` in logical pixels on every pointer movement, zero anywhere in the seek bar's hit target.
  Thumbnail previews are not drawn yet.
- With `spacing` in the `layout` section, `BarSpacingFor` turns the values of the theme into the distances for the
  window, with the limits of small windows, portrait, touch and television. The icons then sit at the margins and their
  targets reach beyond them by the distances in [the shared interface](ui.md). `ButtonTarget` and `SeekTarget` end a
  target in the middle of the space to its neighbour, or at the lower edge of the window. Outside television,
  the seek bar's target is `SeekArea`: the awake track with 14 logical pixels above and below for a pointer, and 26
  above and 14 below by touch. A bar between two rows has 12 above and 16 below by touch, and an `edge` bar 14 above by
  pointer and 46 by touch, with nothing below. Buttons win where they overlap it, and a finger press keeps the larger
  grab area around the track. At rest, `WholePixels` in `compose.cc` moves the edges of
  the drawn track to whole pixels of the display, as a browser does. An `edge` row lies on the lower edge, and its track
  grows upwards. During an ad break `AdBarSizesFor` derives the distances of the ad bar from them.
- `Layout::captions` holds the height of the captions for the size of the window when the theme sets `captions_px`. The
  painter counts a strip of that height along the lower edge as occupied, so the text of a
  caption rests on top of it and its background box reaches a little below
  ([ADR-0087](../adr/0087-move-captions-around-visible-ui.md)). The targets of the bottom controls no longer count then,
  only what they draw.
- `Layout::centre_play` holds the centre play button for the size of the window. It is not among the controls, so hit
  testing for hover, keyboard traversal and the accessibility tree never return it. `InputTranslator` toggles playback
  when a press on the picture ends inside it.
- With round ad marks, `CutTrackForAds` finds the gaps, and `CutBarCommand` draws each bar of the track with concave ends
  at them. The dots then sit in the gaps, and `ThemedChromeMotion` fades them with the track.
- A glass panel has rounded corners. The overlay builder draws its backdrop as a fan of triangles that follows the
  corners and its tint and fallback as rounded boxes.
- The shadow of a glass panel is a mesh of rings around the panel. The opacity of each vertex is that of a blurred box, and
  nothing is drawn inside the panel, so the shadow never darkens the glass.
- With `shadows`, each icon and clock is drawn 13 times at small offsets under the control. The opacities add up to
  that of one soft shadow, so the shadow needs no blur pass or extra texture.
- A layout with both `time_primary` and `time_secondary` splits the clock according to the active theme's clock mode.
  A layout with only one of them shows the whole time text in that item. Click or tap either label to advance through
  the cycle on an on-demand clock with a known duration. The elapsed-only label in a small player is read-only.
  The `title` item draws nothing yet, because the ViewModel carries no title.
- A region that names a surface is painted as the theme's surface says: `solid` and `scrim` in the surface's colour,
  `none` not at all and `glass` as [glass](desktop-video.md#glass-surfaces). Glass is off, and the surface takes its
  solid fallback colour, unless `ui.surface.glass.enabled` is `true`. It also takes it under the low-memory profile or
  memory pressure and in the high-contrast context. Over a
  [protected picture](desktop-video.md#protected-pictures) the UI still sends the glass and the presenter draws its
  fallback, from the first encrypted sample that the player holds. The overlay builder gives each glass surface
  three quads in the motion of its region, a backdrop, a tint and a fallback, and builds the last two as it builds
  the box of a solid surface, so the fallback has one shape and one colour whoever chooses it.
  A region that names no surface the theme defines is painted with the scrim.
- During an ad break, the rectangle above the band is reserved for provider UI. The layout exposes that rectangle,
  pointer input there is not translated into player input, and its overlap check verifies that each visible control
  stays clear. The ad position and countdown occupy the top row of the band. When that row holds controls, such as in
  a layout with one row of buttons, the band gains an empty row above it for them. The ad controls that the layout lists
  join the last bottom row.
- On window creation the first SDL preferred language determines the layout direction. In a right-to-left layout
  the leading controls start at the right edge and the trailing controls sit on the left. Both sliders increase to
  the left. Their hit targets, played and buffered ranges, ad markers and thumbs use the same coordinate system.
  The integrator can set `ui.controls.rtl_layout` to `menus-only` to keep the bar left to right.
- The play, pause, seek, skip-ad and speaker icons retain their orientation in both modes. Each clock keeps its
  digits in reading order.
- The volume slider follows [Volume](ui.md#volume): the theme's side and direction, its lengths and its look. It takes no
  space in the control row until it opens. TV layouts omit it from the layout and focus order. A window too narrow for
  it keeps the mute button only, and leaves the slider out of keyboard focus and the accessibility tree; the arrow keys
  still change the volume. The pointer target reaches past the painted line.
- The [narrow-player thresholds](theme-bundle.md#narrow-players) apply before packing the remaining controls and
  building their focus order. The clock reserves the width of its widest text. When a row does not fit, a row that
  holds the progress item and buttons first
  gives the progress item its own row above them, because that item is never narrower than three targets, or one with
  the `spacing` of a theme. Next the clock is dropped, and the controls that still do not fit
  wrap onto further rows in their focus order. The space above and below the band shrinks before a row leaves the
  window.
- The `centre` region stays in the middle only while it clears the `top` rows above it and the band below it. In a
  shorter window its controls move to the start of the first `bottom` row that holds buttons, which then wraps as any
  other row, so play/pause stays at the leading end.
- The official themes are audited in `theme_audit_test.cc`: every desktop layout, on demand, live and in an ad break,
  in each catalogue locale and in windows from 1920 by 1080 down to 320 by 180 and 360 by 640. Keyboard traversal
  reaches every control, each is drawn inside the window at `target.minimum` or larger, has its catalogue string as
  its accessible name and shows the focus ring. A one-line English caption covers no control while the controls show.
  Every settings entry can be reached, and the dark-scheme ring stands out at least 3:1 from the bar over a black
  picture. Smaller windows are not covered.
- The error panel is centred over the picture. Its heading, advice and copyable error code stay within the
  viewport and use a compact layout in short windows. The retry button appears when the projection marks
  the error as retryable. The fullscreen exit
  remains reachable by pointer, keyboard and the accessibility tree.
- With `ui.error.details`, More details sits after the retry button in the focus order and `ArrangeErrorDetails` in
  `error_details_layout.cc` places the rows. Escape closes them before it leaves full screen. The alert's
  description carries the open rows.
- A theme's menu style chooses the card of the error and of the notice, as the
  [theme guide](../guides/designing-a-theme.md#error-card-notice-and-up-next-card) lists. `PlaceError` and `PlaceNotice` in
  `layout.cc` place them, and the numbers come from `tools/design/error_defaults.py` and `notice_defaults.py`,
  which the web player reads too. A themed error fades in for 160 ms while its card arrives for 220 ms; reduced
  motion shows it at once.
- A list notice in a landscape player under 480 px has 14 px side insets and a 10 px top inset. Under 340 px
  the landscape layout hides the diagnostic code and Dismiss button. Portrait list notices use 18 px insets
  and keep the code and Dismiss button when the theme and input mode allow them.
- The spinner is eight dots on a circle at the centre of the window. A theme can set its size. A theme with a
  centre play button draws [the loading ring](#the-loading-ring) instead.

### The loading ring

In a theme with a centre play button, the loading and buffering ring stands exactly where the triangle of the big play
button is, with the same centre and the same drawing area of 24 units. In those units the ring has radius 7, a line of
2.4, round ends and an arc of 288°.

| Player width | Drawing area | Ring height | Line | Centre |
|---|---|---|---|---|
| 620 and up, or upright | 72 (Laser and Beam 60) | 49 (41) | 7.2 (6) | 50% |
| 480 to 620 | 54 | 37 | 5.4 | 50% |
| 340 to 480 | 52 | 36 | 5.2 | 41% |
| 240 to 340 | 42 | 29 | 4.2 | 37%, or 28% where the bar is tall |
| Under 240 | 36 | 25 | 3.6 | 46%, where the small play button is |

With a disc (Lantern, Haze, Opal, Firefly and Daylight) the drawing area is 36, 30, then 28 below 480 px. From 240 to
340 px there is no big play button, and the bar is tall in Opal and, while a live stream can rewind, in the glass themes
and Horizon. The player works that out from the layout: a glass bar with two rows, or a live stream that can rewind with
a glass bar or three rows.

- A theme with a disc keeps the same disc behind the ring. When play turns into loading the disc neither moves nor
  blinks; only the drawing inside changes, in 0.16 s. Without a disc, the ring and its still soft shadow fade in
  together in 0.16 s, and out again the same way.
- The ring turns once a second, and once every 3 seconds with reduced motion. Only the ring turns; its shadow stays
  still.
- "Reconnecting…" stands 10 px below the ring, or below its disc in a theme with one, and the ring does not move for
  it. At widths of at least 340 px and less than 620 px, landscape players with a glass control bar place the attempt
  number on the same line with a 7 px gap. With statistics open, the ring still moves to the free side.
- The wait before the ring appears, `ui.spinner.delay_ms`, is unchanged.

`loading_ring.cc` places the ring (`PlaceLoadingRing`), `reconnect_layout.cc` puts the status below it, and
`compose.cc` draws the disc, the shadow and the ring.

## States

| State | What is drawn |
|-------|---------------|
| Playing, paused | The band, with buffered ranges, the played part and a thumb on hover, focus or scrub; play or pause, mute and fullscreen buttons, the volume popup and the clock |
| On-demand video ended | A full-window shade, in place of the bottom shade, and Replay in the centre and in the bar. In short windows the centre button needs space clear of the controls |
| Ended with a next video | The above and the "Up next" card |
| Live stream finished | The full-window shade and "This live stream has ended", with Replay only if the stream could rewind |
| Buffering, loading | The spinner after `ui.spinner.delay_ms`, plus the controls |
| Error | The centred error panel with its icon, localised heading and advice, and the available actions |
| Controls hidden | Nothing, so the video is untouched |

Click or tap either Replay button, or activate it from the keyboard.
Both use the same circular icon and the shared playback action.
Replay uses built-in theme defaults for the shade, centre placement, and entrance motion.
A theme with a disc or glass centre play button puts Replay on the same disc, with the smaller glyph. A solid theme
surface named `replay-disc` overrides the disc colour.
While a post-roll ad is active, the ad overlay takes over from Replay.

### Up next

The application names the next video with `DesktopWindow::SetNextVideo`. The shared UI owns the eight-second
countdown, its cancellation and the focus moves; the window keeps the title, duration and picture, and on
`PlayNextRequested` offers the video to the handler of `SetPlayNextHandler` before loading the source itself. A load
destroys the presenter, so a frame drawn from the display refresh leaves host effects queued for the next
`RenderFrame`. The countdown holds while a menu is open or during a scrub. The card uses the values of `ui/up_next.json`, the same ones
as the web element:

| Window width | Card |
|--------------|------|
| 620 and wider | Panel with thumbnail and countdown ring, above the bar at its end side, with the centre Replay button |
| Under 620 | The same panel without the centre Replay button |
| Under 480 | Centred text and buttons, no thumbnail |
| Under 340 | Also no duration and no seek bar |
| Under 240 | The title and Play now |

The theme's `settingsMenu` sets the look from 480 pixels, as it does for error cards:

| `settingsMenu` | Card |
|----------------|------|
| `panel` | The panel above |
| `sheet` | A wider glass panel |
| `drawer` | The full height at the end side: the picture over the text and buttons, narrower under 620 |
| `list` | Plain text over a scrim at the end side, with text buttons and no picture |

The card rests `CaptionPlacement::card` above the lower edge, the height of the theme's captions, and 6 pixels more in an
upright window. The drawer under 620 pixels ends its content there. A theme without `captions_px` keeps two rows of
targets free.

A full-height card lies under the control bar, so the bar keeps its clicks. On an upright themed player the card lies
along the bottom in every style from 240 pixels, and the centre Replay button keeps its full size at 38% of the
height. In other players under 480 pixels every style is the centred text; `list` keeps its text buttons. On a television Play now is dimmed until it has focus, and
the focused button turns white and grows. A theme without `settingsMenu` keeps the panel.

The card slides in and the line of a finished live stream rises, unless motion is reduced. The card stays when the
rest of the chrome is hidden, and clicks on it never reach the video. `lux-cli` offers a next video with `--next` and
`--next-title`.

The chrome fades with `motion.duration.medium` and `motion.easing.standard`, and the spinner turns once every
three `motion.duration.long`. In reduced motion mode those durations are zero, so the chrome appears and disappears
at once and the spinner stays still.

## Settings menu

The settings button appears when the UI machine has a menu tree with at least one entry, and it opens a panel above the
control band. `UiDriver` builds the tree from the player's tracks (`BuildPlayerMenu` in `umbra/ui/player_menu.h`, shared with every
renderer) and sends `SetMenu` whenever an audio or video track is added, removed or changed and when a source starts
loading:

- **Audio** lists `Player::audio_tracks()` and appears when there are at least two. The track label, or its language
  and then its id when the label is empty, is the text, and the enabled track is marked.
- **Quality** lists `Player::video_tracks()` and appears when there are at least two. It starts with **Auto**, then one
  choice per representation labelled by height (`720p`). Representations of equal height add their bitrate
  (`720p (2.5 Mbps)`). The driver remembers a manual choice, so **Auto** is marked until a representation is chosen and
  again after **Auto** is chosen.

Track names come from the stream and cannot be localised, so those rows use the `menu.literal` message with the name
as its `text` argument. The `menu.audio`, `menu.quality` and `menu.quality.auto` messages are localised.

A `MenuChoice` effect ends in the driver, which calls `PlayerUiAdapter`, which calls `Player::SelectAudioTrack`, `Player::SelectVideoTrack` (which disables ABR for the video
type) or `Player::ClearVideoTrackSelection` (which resumes it). The ids are `audio:<id>`, `quality:track:<id>` and
`quality:auto`, parsed by `ParsePlayerMenuChoice` in `umbra/ui/player_menu.h`.

A theme whose `settingsMenu` is `panel` gets the panel of the design from the `SettingsPanel` class of `menu_layout.cc`:

- It has the sizes of the [web player](web-player-element.md): rows of 29 pixels and headers of 32, both 42 with touch and
  1.5 times as high on a television, 286 pixels wide and 16 pixels from the side of the window. Below 480 pixels it fills
  the window with mouse input. In a landscape window below 480 pixels, a tap opens a full-width panel from the top
  and leaves 20 pixels of picture below. The panel has 12-pixel corners, or 10 below 340 pixels. In an upright window,
  the panel spans the width and hides the controls and captions while open.
  A tap opens a landscape panel or sheet over the controls and captions below the theme's width cutoff. The official
  themes use a cutoff of 800 pixels and an inset of 10 pixels above and below. Full-width touch menus combine the
  two insets below the menu. The theme can set both values.
- A submenu row shows its value and a chevron icon, a page has a back icon, and a check marks the choice. The icons are
  those of the theme.
- The panel shows its lower fade when more than 6 pixels of content remain below the visible area.
- The driver lists Quality, Audio, Subtitles and Speed in that order (`UiConfig::themed_menu`). In an upright window
  Mute follows them, because the bar has no volume button there.
- An official theme has the bar of `ViewportControls::kUpright` in a window that is higher than wide, from 240 pixels.
  It leaves out the volume and picture-in-picture buttons and shows the time at every width. A bar of one row
  shows the elapsed time alone, unless its theme puts the two times apart or the progress bar at the edge. Its progress
  bar and bottom shade look as they do with the pointer near the bar, whether or not there is a pointer.
- The speeds are 0.5×, 1×, 1.25×, 1.5× and 2×. Another speed that an app has set, such as 0.75×, has a row of its own
  while it is in use. While the sound is off, the Mute row says "Unmute", so it is a plain menu item without a checked
  state. Both apply to every theme with a menu style, on the web too.
- `MenuRowTextOf` (`menu_values.cc`) gives each row its text, as on the web: "Auto, 1080p" with an HDR tag for Quality,
  "Auto, HDR" for Picture, and the tags 4K and HD on the quality page.
- `MenuMotion` (`menu_motion.cc`) compares the layout of each frame with the last one and gives the painter a `MenuPose`.
  The motion has the times and distances of `web/menu_motion.mjs`: the panel grows out of the settings button, pages
  slide in from their side, a new check mark grows, and controls and captions that the panel covers fade with it. It
  does not run with reduced motion, during an ad or beside an error.
- When the rows do not fit, the panel takes all the room that it may, and the row after the last whole one shows as far
  as it fits. At the end of the list, the row before the first whole one does.
- After a click or a tap no row has a focus ring until a key is pressed. On a television the current row is always white.

A theme whose `settingsMenu` is `list` gets the two columns of the
[web player](web-player-element.md) from `PlaceListMenu` (`menu_list.cc`), with the same sizes, motion and navigation:

- The panel is the whole viewport, so the controls and the captions that it covers leave. A click beside the two
  columns does nothing, and the close button, Back or the settings shortcut closes the menu.
- Category rows and choice rows have their own accessibility identifiers, `kAccessibleMenuCategoryBase` and
  `kAccessibleMenuItemBase`, so that a screen reader can tell the columns apart. The shown category reports itself as
  expanded.
- The desktop player ships one weight of its font, so it thickens the chosen rows synthetically. The other rows keep
  the regular weight, where the web player uses a medium one.

A theme whose `settingsMenu` is `sheet` or `drawer` shows every section at once (`menu_sheet.cc`), with the sizes
and the motion of the [web player](web-player-element.md). The sheet is blurred glass above the bar where the renderer
draws glass surfaces, and the drawer covers the whole height of the end side. Each choice is one node of the
accessibility tree, named by its section and its label.

Themes without a style get the built-in menu, and so do the panels of plug-ins under a `panel` theme. For that
`PlaceMenu`
(`menu_layout.cc`) places the panel in logical pixels from the style alone:

- The panel's trailing edge lines up with the settings button and its bottom edge sits `spacing.small` above the band.
  Rows are `target.minimum` high. The width fits the widest row and is capped at the window width minus the margins.
- A submenu starts with a pinned row that carries a back marker and the submenu's name. The rows that follow scroll so
  that the highlighted row stays visible when the window is too short for all of them.
- A submenu row ends with a chevron and shows the selected choice as secondary text. A selected choice gets an accent
  dot at the start. The chevrons are `›` and `‹`, which HarfBuzz mirrors in right-to-left text, and every row mirrors
  its start and end in the mirrored locale.
- No panel is placed during an ad break, which closes the menu in the UI machine.

`PaintMenu` (`menu_paint.cc`) draws the elevated surface with the subtle border, the hover or keyboard highlight, the
selected dot, the labels and the chevrons, all scaled by the chrome fade. The hovered row takes the highlight from the
keyboard-highlighted row while the pointer is over the panel.

`InputTranslator` handles the pointer on the panel. Releasing the button on the row where it was pressed sends
`MenuPick` (or `MenuBack` for the back row). A press on the video outside the panel closes the menu with `OpenMenu` and
does not toggle playback, and a press on a control activates that control. The wheel over the panel moves the
highlight instead of changing the volume. Keyboard and D-pad input use the UI machine's menu navigation.

### App panels

Call `DesktopWindow::ShowPanel` on the player's control sequence. For example, a chapter picker can use the
current theme's settings surface, option rows and Back button.

```cpp
using lux::desktop_ui::PanelItem;
using lux::desktop_ui::PanelItemKind;
PanelItem chapters;
chapters.id = "chapters";
chapters.label = "Chapters";
chapters.kind = PanelItemKind::kPage;
PanelItem opening;
opening.id = "opening";
opening.label = "Opening";
opening.selected = true;
chapters.children.push_back(opening);
PanelItem credits;
credits.id = "credits";
credits.label = "Credits";
chapters.children.push_back(credits);
const bool shown = window.ShowPanel(chapters);
```

Register a handler with `DesktopWindow::SetPanelChoiceHandler`. Choosing Credits calls the handler with
`"chapters"` and `"credits"`. The app can then seek to the corresponding chapter. The callback receives each
selection on the player's control sequence. A toggle stays open so the app can show its updated state.
If the app replaces the panel while a viewer is pressing a row, the viewer must press the row again.
A screen-reader action from the previous panel is also discarded, even if a new choice occupies the same row.
The app supplies labels in the viewer's language. An ad break dismisses the panel.

## Styling and the literal lint

`StyleOf` turns a theme's tokens into the renderer's style, reading each token by its generated identifier
(`lux/design_tokens/theme_ids.h`). The renderer uses no generated token values. Everything it draws takes its colours,
spacing, radii, type sizes, durations and easing from the style, and its icons from the theme. Hover, pressed, focus and disabled states use the
`player.button.*` token states, the focus ring uses `player.focus.ring` and the seek bar uses `player.seekbar.*`.
`DesktopUiOptions` takes a `ThemeFeed` and the contexts to show, and the renderer decodes the token and icon section
bodies that the other renderers receive (`umbra/theme/section_decode.h`). A compiled theme and a runtime theme are
therefore drawn by the same code, and changing a theme changes the screenshot with no renderer change. The tests prove this with an override of `player.seekbar.played`.
The volume slider takes its thickness from the theme's seek line and its colour from the played part. The window opens the theme that `ui.theme.id` names and the desktop layout that
`ui.layout.desktop` names.
[Switching and registering themes](#switching-and-registering-themes) says what happens when a name is unknown.

### Palette and gamut

[ADR-0082](../adr/0082-composite-the-desktop-overlay-in-extended-srgb-and-let-each-target-offer-its-gamut.md) decides
how the renderer chooses among a theme's sRGB, Display P3 and Rec. 2020 palettes. Both GPU paths composite in encoded
sRGB, and a target that stores values outside 0 to 1 can show more than sRGB.

- **The offer.** A presenter puts the widest gamut it can show in `OverlayTargetInfo::gamut` each time it asks for an
  overlay: the narrower of the display's gamut and what the target stores
  ([what each target offers](desktop-presenters.md#overlay-gamut)).
- **The switch.** `UiOverlayBuilder` hands the target's description to its before-build hook. `DesktopUi::FollowTarget`
  compares the gamut with the last one, selects the matching palette on the theme feed, rebuilds the style and
  composes the frame again before the overlay is built, so a frame is never drawn from two palettes. A palette the
  feed refuses leaves the previous one in place.
- **The colours.** `StyleOf` takes the palette and converts every colour with `umbra::theme::ToExtendedSrgb`. The sRGB
  palette is returned unchanged, so an sRGB target draws what it always drew. In the Display P3 palette, a colour
  outside sRGB keeps a negative or greater-than-one channel, and a colour inside sRGB differs from the sRGB palette
  by less than 0.0001, the rounding of the palette.
- **The fill.** The video fill is an 8-bit sRGB colour in the port contract, so `DesktopWindow` shares the theme with
  the player again after a palette change and the fill stays within sRGB.

`lux-cli --evidence` writes a `palette` line at the end of a windowed run that names the palette of the last frame.

`DesktopWindow` also installs the theme's settings as the player's
[theme layer](theme-bundle.md#theme-layer-settings) whenever it opens a theme, so integrator and user values still
outrank them except for the [settings the theme owns](settings-ownership.md#what-the-registry-enforces), and clears
the layer when the window is destroyed. A theme whose settings the store refuses is drawn
with no theme layer and a logged warning.

### Switching and registering themes

`DesktopWindow` holds one `umbra::theme::ThemeStore` and follows the rules of
[switching and registering themes](ui-projection.md#switching-and-registering-themes), as
[ADR-0080](../adr/0080-register-run-time-themes-with-the-player-and-follow-the-theme-settings-live.md) decides. A
change of `ui.theme.id`, `ui.theme.options` or `ui.theme.signature` takes effect at the next frame, or at once when
`LatestThemeReport` is called. A selection that fails keeps the drawn theme and says why in the report. The pipeline is
not touched, so playback continues. A change of `ui.layout.desktop` alone selects another layout of the drawn theme,
and an unknown name selects its default layout.

`applied` in the report says whether the operation attached what it asked for, as it does in the C ABI. It does not
say what the window draws. A registration that is refused, such as a lower version of the drawn theme without the
downgrade flag, and a selection that fails, such as a malformed option for the drawn theme, report `applied` false
with the `id` of the theme that the window still draws in its earlier state.

A theme that is switched in is resolved in the palette that the target is using, so a switch on a Display P3 target
stays in Display P3 ([palette and gamut](#palette-and-gamut)).

The window differs from the C ABI in three ways:

- A window cannot refuse to exist, so at creation an unusable theme falls back to the default theme as an unknown one
  does, with `applied` false in the report and a logged warning.
- `RegisterTheme` takes the themes into the window, not into the player.
- The call returns the report as a `ThemeReport` value.

`RegisterTheme` needs a build with `LUX_THEME_RUNTIME_LOADER`; any other build reports `theme.registry.unavailable`.
`lux-cli` shows a switch during playback in its [evidence log](playback-evidence.md#scenario) with a `theme` scenario
step. A window that is not in front draws nothing on macOS, so frame drops can be judged only from a run whose window
is visible.

`tools/ui/check_literals.py` fails when `layout.cc`, `compose.cc`, `style.cc`, `animation.cc`, `menu_layout.cc` or `menu_paint.cc` contain a hexadecimal
or colour literal, a colour built from numbers, or a number other than 0, 1, 2, 3, 0.5 and 2.0 (as ratios and
structure, not sizes). Counts that are not styles, such as the spinner's dot count and the atlas sizes, are in
`structure.h`. The lint also rejects generated token values (`design_tokens.h`, its resolver and its `lux_token_`
fields) anywhere under `antumbra/desktop_ui/`. CTest runs the lint as `desktop_ui_literal_lint`, and
`desktop_ui_literal_lint.unit` tests the lint.

## Input

`InputTranslator` normalises SDL events into ADR-0028 inputs. Coordinates are logical window coordinates, so HiDPI
needs no conversion.

| Event | Input |
|-------|-------|
| Mouse motion | `PointerActivity`, and `PointerEntered` or `PointerLeft` when the pointer crosses the band |
| Left button down on a button | Records the press; the release over the same button sends `Activate` |
| Left button on the seek bar | `ScrubBegin`, then `ScrubMove` on motion and `ScrubEnd` on release |
| Left button on the volume slider | `SetVolume` on press and on motion |
| Left click on the video | `TogglePlay` by default |
| Finger on or near the seek bar | `ScrubBegin` at contact, `ScrubMove` on motion and `ScrubEnd` at the last held position |
| Tap on the video | `ToggleControls` on release, or `SeekSteps` for an enabled double tap |
| Mouse wheel | `VolumeSteps` or `SeekSteps` on an enabled line, or a menu move over settings |
| Trackpad scroll that starts on the seek bar | `ScrubBegin`, `ScrubMove` and `ScrubEnd`, from the playhead |
| Left button on a settings row, released over the same row | `MenuPick`, or `MenuBack` for the back row |
| Left button on the video or the scrim outside an open settings panel | `OpenMenu`, which closes it, and no `TogglePlay` |
| Key down | The shared keyboard map (`KeyToIntent`) from the SDL keycode; keys with Ctrl, Alt or Cmd are left to the app |

A drag of the seek bar or the volume slider also ends when a release never arrives: at the first mouse
move without the left button, which changes nothing; at a right click; and when the window loses focus,
is hidden or minimised, or the mouse is removed. The value stays at the last held place, so the seek bar
sends `ScrubEnd`. SDL captures the mouse while a button is held and does not report a lost capture, and the
desktop player has no page to leave, so neither of those two cases exists here.

The themed seek bar shows where a click would go. Its solid part is where playback is, and a soft part in the
played colour at 50% runs from the dot to the pointer, over the empty and buffered parts. Behind the dot, the
solid part ends at the pointer. The soft part grows out of the dot in 170 ms with a cubic ease-out, follows the
pointer, and slides back when the pointer leaves. A press, a skip or another jump glides the dot in the same
time, from where it is drawn. A held dot stays under the pointer. Touch, the television layout and ads have no
soft part, and nothing glides with reduced motion or during an ad. `LineMotion` in `line_pointing.cc` holds
these rules.

The first pointer to press owns the gesture until it ends. SDL supplies logical coordinates in
synthetic mouse events, then sends a finger event to distinguish release from cancellation. The
finger grab area extends 30 logical pixels from the top of the track, 18 from its bottom, and 12
past either end. Other controls, menu interactions, and the provider's reserved area keep their
own targets. Within the provider's reserved area, movement leaves the playhead where it was and release
cancels the scrub. The bar and its time otherwise follow the finger's horizontal position on contact and
throughout the drag, including when the finger leaves the bar. The bar stays awake during the drag and returns
to the theme's resting behaviour on release. The track height follows the theme throughout.
The grab area also applies to a visible resting bar when the rest of the chrome is hidden.

On macOS the AppKit bridge reads contact coordinates and lift and momentum phases before SDL translates the wheel
event. A detached finger contact starts from its place on the seek line, and a trackpad scroll starts from the
playhead. Lift commits the seek and the ensuing momentum leaves the line in place. A detached right click on
Settings opens the statistics code. When fullscreen slides are enabled, a vertical finger slide on the picture can
enter or leave the window's fullscreen presentation.
Finger contact clears mouse hover. When content is playing, release starts the controls'
normal auto-hide delay, which defaults to three seconds. The
renderer selects `tablet` density when the finger lifts. Mouse activity restores desktop density.
Density changes wait until the gesture ends so the layout stays in place.

Resting on the mute button opens the volume slider, and keyboard focus or the wheel opens it at once, as
[Volume](ui.md#volume) describes. The first tap opens it for 2.6 seconds and another tap in that time toggles mute.
Leaving the window or releasing a mouse drag outside the slider closes it after 300 ms. Lifting a finger after dragging
keeps it open for 2.2 seconds. The wheel adjusts volume over the button or the slider. For the sideways slider,
scrolling along its main axis also adjusts volume. When the up or down arrow changes the volume with no control focused,
the slider shows for 1.2 seconds.
Desktop wheel clicks use one configured volume step so the popup honours
[`ui.controls.volume_step`](../reference/settings/ui.md#ui.controls.volume_step) like the other desktop wheel targets.
Touching the volume controls keeps the existing control row density. Desktop draws the capsule, the line, the dot and
their shadows with the overlay's shape primitives.

`DesktopUi` sends each input to `UiDriver::Dispatch` and reads snapshots with `UiDriver::TakeSnapshot`. The desktop
renderer tracks scroll and volume popup deadlines against the same clock as the driver.

[`ui.scroll_on_line`](../reference/settings/ui.md#ui.scroll_on_line) selects `both`, `seek`, `volume` or `none`,
defaulting to `both`. A mouse wheel or trackpad scroll on the seek line seeks when the mode includes `seek`;
the 14 px target follows the line centre. A mouse-wheel tick sends one configured seek step. Continuous input
starts at the playhead, follows `playback.seek.drag_mode` and ends after 420 ms without scrolling, a press or a key.
SDL's trackpad deltas are scaled by ten points per unit, and the wheel tick count is trusted only when the movement
itself is at least one unit; accumulated integer deltas alone do not turn a trackpad movement into a click. The
dominant wheel axis supplies motion at 1 px per 1 px, so vertical trackpad movement can seek along a horizontal line;
moving up or right advances. Scrolling on the speaker or volume slider changes the volume when the mode includes
`volume`; wheel ticks use one configured volume step (5% by default). Continuous motion uses the slider's length on
its main axis and 96 px on the other axis; moving up or right raises volume. The glide tail is ignored so inertial
movement does not continue changing either value. Direct touch input continues to control the line regardless of
this setting.
An explicit legacy `ui.seek_on_horizontal_scroll` value maps `true` to `both` and `false` to `volume`, unless
`ui.scroll_on_line` is explicitly overridden.

On a touchscreen Mac, AppKit can deliver a tap as a mouse press and a finger drag as precise scrolling.
SDL's Cocoa backend omits direct touches and places the last mouse position on its wheel events. It also omits the
native phase and momentum. Lux reads the contact and phases from AppKit before SDL translates the event.
When the contact lands away from the settled pointer, the seek head starts at the contact and follows it.
The seek grab area extends 30 points above and 18 points below the line, with 12 points at each end.
The volume slider also accepts finger scrolling. These gestures work with every value of `ui.scroll_on_line`.
Release or momentum ends the drag. A 420 ms pause ends a sequence with no release phase.

With [`ui.fullscreen.swipe_gesture`](../reference/settings/ui.md#ui.fullscreen.swipe_gesture) enabled, slide up on
the picture to enter real fullscreen on macOS or down to leave it. The picture follows the slide after 14 points
and stays clipped to the player. The gesture arms at 72 points with a soft pull, disarms below 52 points and
springs back on an early release. With reduced motion the same gesture works while the picture stays still.

The AppKit bridge compares the scroll location with a settled cursor location, using the same 12-sample history,
8 ms settling time and 4-point displacement as the web player. It leaves other wheel events to SDL, excludes
controls and overlays, and finishes at momentum or after 420 ms. For phase-less events, a bounded decay
estimator also ends the slide at an inferred lift. Both heuristics can misclassify input. Testing on a physical
touchscreen would verify how scroll events map to AppKit locations. SDL's Cocoa backend skips direct touches
and can emit finger events for a trackpad.

## Window and driver

`DesktopWindow` owns a `PlayerUiAdapter` and a `UiDriver` as [UI projection](ui-projection.md) describes, created with
the window and kept when the presenter is released and attached again, so the UI state survives a sink being
recreated. `UiConfigFromSettings` fills the configuration with the desktop layout, and the window adds the theme's
layout to it. The driver's clock is the default
tick clock and its `post_delayed_task` is the player's control runner, so a timer fires on the control sequence like
every other player task. Because the driver is attached to whatever state the player is in, the window shows the
right phase for a player that was already loading or playing when the window was created, and it reacts to `seeking`,
`seeked`, `error`, `ratechange` and a rejected `play()`.

- **Fullscreen events.** The window handles `SDL_EVENT_WINDOW_ENTER_FULLSCREEN` and `SDL_EVENT_WINDOW_LEAVE_FULLSCREEN`
  itself and calls `UiDriver::NotifyPresentation`, so the machine follows the window even while no presenter is
  attached.
- **Host effects.** After each input and each frame the window drains `PeekHostEffect` and `PopHostEffect`.
  `RequestPresentation` calls `SDL_SetWindowFullscreen`. Every other host effect, and a request for picture in picture,
  is logged once per kind at debug level until something handles it.
- **Video effects.** `DesktopWindow::RegisterVideoEffect` checks an effect, keeps a copy of its shader code and gives
  the window's effects to the presenter, and again to each presenter that attaches later
  ([registered effects](desktop-video.md#registered-effects)). The interface is `experimental`.
- **Live settings.** The window installs `WatchUiConfig` when it is created and passes each new `UiConfig` to
  `UiDriver::SetConfig`, so a change to a `ui.*` or `ads.ui.*` key or to `playback.seek.default_mode` reaches the
  running window ([live configuration](ui-projection.md#live-configuration)). On every frame the window also reads
  `ui.theme.id`, `ui.theme.options` and `ui.layout.desktop` and reopens the theme when one of them changed.
- **Playback pressure.** On every frame the window tells the driver what asks decoration to give way to video, so
  that transitions jump to their end and loops show their static icon
  ([how the state machine holds it](ui.md#timers)). A late video frame holds for two seconds, and the other
  conditions hold until they clear. The window reads the machine's conditions at most once a second.

  | Signal | macOS | Windows | Linux |
  | --- | --- | --- | --- |
  | Late video frame | The player's dropped-frame count, content and ads | The same | The same |
  | Low memory | [The low-memory profile](memory-profiles.md), and a warning or critical system pressure level | The profile, and the system's low-memory notification | The profile |
  | Power saving | Low Power Mode | Battery saver | An ACPI platform profile of `low-power` |
  | Thermal pressure | A serious or critical thermal state | Not reported | Not reported |

  Windows and Linux have no thermal signal that the port reads. Linux has no live memory signal, and firmware without
  an ACPI platform profile reports no power saving there. The desktop port raises no memory pressure events, so the
  player's own pressure level only changes on a port that does.
  The desktop pressure reader test calls the system reader on Linux and Windows and checks that unavailable signals
  remain clear. Changes to the reader or its test run this check on both CI platforms. The Windows engine-only build
  compiles the reader into the test executable so it can exercise the system calls without a Windows playback port.
- **Tests.** The golden rig drives a `UiDriver` over a fake `UiPlayer` and a fake clock. The window tests use the
  player fixture's mock clock and control runner, so timers are delivered by the runner and a test advances time with
  the task environment.

### Window size

The window applies the preferred aspect ratio of [ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md).
It reads the same ratio as the ViewModel's `size` section from the driver's state and configuration, so it applies
before any presenter is attached. `WindowAspectKeeper` (`window_sizing.cc`) does the work:

- **Lock.** While the player is inline, `SDL_SetWindowAspectRatio` holds the content area to the ratio, so the window
  system keeps it while a person drags an edge.
- **Initial size.** A new window takes the largest size with that ratio inside `DesktopWindowOptions::width` and
  `height`.
- **New ratio.** A new latch, or a new `ui.size.aspect_ratio`, resizes the content area once and keeps its area, so
  going from 16:9 to 4:3 and back returns to the first size. The top left corner stays where it is. The window does not
  grow past the usable area of the display to the right of and below that corner, and is not made smaller than its
  minimum size; where the two conflict, the minimum wins. A size the person chooses afterwards is left alone until the
  ratio changes again. The resize is immediate: the window does not animate it over `motion.duration.medium` as
  ADR-0070 describes for a player box, whatever the motion preference.
- **Placeholder.** In `dynamic` mode the ratio falls back to `ui.size.aspect_ratio` when a new load starts. A window
  that already has a ratio keeps it until the next picture latches, so it does not resize twice between two items.
- **Full screen.** The lock is released, and leaving full screen restores it, resizing first if the ratio changed in
  the meantime. A maximised or minimised window keeps its box and takes the new ratio when it is restored.

On macOS, SDL releases the lock by setting a content aspect ratio of zero by zero, from which AppKit computes a window
height that is not a number when the window leaves full screen. `ForgetNativeAspectRatio` (`window_sizing_mac.mm`)
replaces it with one-point resize increments, which AppKit treats as no constraint.

## Accessibility

- A visible focus ring is drawn around the focused control with `player.focus.ring`, offset from it by a gap.
- Every control is operable from the keyboard through the shared map.
- High contrast and reduced motion are theme contexts. SDL3 exposes only the system theme, so the port reads no
  contrast preference yet and the app sets that context. `DesktopWindow` sets the motion context on every frame from
  `ui.motion.reduce`: `always` and `never` decide it, and `platform` follows the system. On macOS that is
  `NSWorkspace`'s `accessibilityDisplayShouldReduceMotion`, which `SystemMotionPreference` reads at most once a
  second; Linux has no reader yet, so `platform` means full motion there. `DesktopUi::SetReducedMotion` resolves the
  theme again only when the context changes.
- `BuildAccessibilityTree` turns the ViewModel and the layout into a platform-neutral accessibility tree, and
  `DiffAccessibilityTrees` turns two trees into the update a platform bridge posts (#375). On macOS `DesktopWindow`
  gives the UI an NSAccessibility bridge; see [the macOS bridge](#macos-accessibility-bridge). Linux and Windows have
  no bridge yet, and the macOS bridge has not had a manual VoiceOver pass, so the desktop compatibility matrix must
  keep saying that desktop has no screen-reader support.

### Accessibility tree

`accessibility_tree.h` describes what a platform bridge (NSAccessibility, AT-SPI or UI Automation) reads. The builder
is a pure function of the ViewModel, the layout and the string catalogue, like `Compose`, so a bridge can rebuild the
tree on every snapshot and compare it with the last one.

- The root is a group the size of the viewport. It is marked busy while the spinner shows.
- Every visible control becomes a child of the root. Its role comes from the control kind: button, toggle button
  (with its pressed state), slider (with its minimum, maximum and current value) or menu button (with its expanded
  state). A custom control with a pressed state is a toggle button. The name is the control's label resolved through
  the catalogue, and the value text is its resolved value text, so the slider reads the same time or percentage as
  the web component. The bounds are the control's hit rectangle. While the chrome is hidden the controls stay in the
  tree and are marked offscreen, because keyboard focus brings the chrome back.
- The error panel is an alert whose name is the panel's title and whose description is its message. During an ad
  break the pod position and countdown form a status node.
- An open settings menu is a menu node holding the rows the layout placed. A submenu row is a menu item with a
  collapsed state, a choice is a radio item and a toggle is a checkbox item, each with its checked state, its position
  and the size of the level. The header row is a menu item in the expanded state that goes back a level. The
  highlighted row has focus while the menu is open; otherwise focus follows the machine's focus target.
- A playback notice is a status named by its text, with a Dismiss button when the card has one.
- Node identifiers are stable across builds: 1 is the root, 2 the error, 3 the menu, 4 the ad status, 6 and 7 the
  notice and its button, 8 the line of a finished live stream, 9 the "Up next" card, 256 plus the control identifier
  for a control, 65536 for the menu header and 65537 plus the item index for a menu item.
- Announcements newer than the sequence the bridge last announced are resolved through the catalogue with their
  politeness, so a bridge posts each one once as a polite or assertive announcement.
- `IntentForAction` and `IntentForValue` turn a platform action back into a machine intent: press becomes `Activate`,
  `MenuPick` or `MenuBack`; focus becomes `FocusControl`; increment and decrement become one seek or volume step; a
  value becomes `SeekToFraction` or `SetVolume`, clamped to the slider's range. A disabled control and an unknown
  identifier give no intent.

### Accessibility updates

`accessibility_update.h` compares the tree a bridge last published with the next one, so every bridge posts the same
events for the same change. `DiffAccessibilityTrees` takes no previous tree for the first build.

- A node in the next tree only is added, and a node in the previous tree only is removed. A node whose role changed is
  both removed and added, because platform accessibility objects keep their role for their whole life. Added and
  changed nodes are listed in tree order, removed nodes in the previous tree's order.
- A node in both trees is changed when its name, description, value (text, range or current value), state, bounds,
  children or supported actions differ. Each change carries one flag per kind, so a bridge can post a value change
  for the seek bar without a name change. The `focused` flag on a node is left out, because focus is reported once
  for the tree.
- Focus has changed when the focused node differs, when focus is lost, or when the focused node was added.
- Announcements are posted once, in sequence order: only those newer than the newest in the previous tree are in the
  update, and `announced_through` is the sequence to pass to the next `BuildAccessibilityTree`.

### macOS accessibility bridge

`AccessibilityPublisher` builds the tree after every frame that `DesktopUi::Frame` composes, compares it with the
last one and hands the update to an `AccessibilityBridge` only when something changed. It keeps the announced
sequence, so each announcement reaches the bridge once however long the machine keeps it queued. A request from the
bridge is resolved against the tree the bridge last saw, so a press on a control that has since gone gives no intent,
and `DesktopUi` dispatches the intent to the driver like any other input.

`CreatePlatformAccessibilityBridge` returns the macOS bridge for the SDL window's content view, and no bridge on
other platforms. The bridge keeps one `NSAccessibilityElement` per node for as long as the node keeps its identifier
and role, and appends the root to the view's own accessibility children.

- Roles map to AppKit roles: button, checkbox with the toggle subrole for a toggle button, slider, menu button, menu,
  menu item, radio button for a choice row, checkbox for a toggle row and static text for the ad status. The root and
  the error panel are groups.
- The label is the node's name, the help is its description, and a slider's value text is its value description. The
  value is the slider's current value, a toggle's pressed state or a row's checked state.
- Frames are the node's bounds in the view's points, turned the right way up when the view is not flipped and
  converted to screen coordinates through the window.
- Press, increment, decrement, setting a value and taking focus are allowed only when the node supports the action,
  and each one becomes an `AccessibilityRequest` rather than a change to the element. Focus and values change when the
  next tree arrives.
- The bridge posts a layout change when nodes come or go, a title change for a new name, a value change for a new
  value or state, a focus change for the newly focused node and an announcement request for each announcement, at
  high priority when assertive and medium otherwise.
- Destroying the bridge detaches every element, so a screen reader holding one gets no response, and restores the
  view's children.

## Strings and pseudo-locales

`StringCatalogue` uses the generated table from the shared [UI string catalogue](../reference/ui-strings.md) (#335).
English, Spanish, Catalan and Russian messages use the ICU MessageFormat subset enforced by the generator;
`value.time_of_total` uses the plural selection of each language, and the error message uses a select argument. The two screenshot pseudo-locales
remain accented and expanded (`en-XA`) and right-to-left (`ar-XB`). The clock is built from digits and always runs left
to right. A menu label or value too long for its row is drawn up to an ellipsis, while accessibility keeps the
whole string. Non-desktop outputs are catalogue data only; their runtime formatting remains pending as described in the
[catalogue reference](../reference/ui-strings.md).

## Tests

| Target | Covers |
|--------|--------|
| `desktop_ui_unit_test` | The accessibility tree (roles, names, values, stable identifiers, hidden chrome, the menu, the error panel, announcements and the action mapping), the updates between two trees (added, removed and changed nodes, focus and announcements posted once), the publisher (one update per change, each announcement once, requests resolved against the published tree), on macOS the NSAccessibility elements (roles, values, frames, actions as requests, removal and teardown), shaping (kerning, tabular digits, right-to-left order), the glyph atlas, icons, strings, easing and fades, layout invariants (minimum targets, no overlap, narrowing and wrapping in small windows, mirrored controls and slider coordinates, token density), the accessibility audit of every official theme, the rows of each example theme layout, the time modes, theme and layout fallbacks, the settings menu (track and quality lists, panel placement, scrolling, mirroring, pointer picks, dismissal, hover and wheel), the draw list's determinism the extrapolated playhead at 144 Hz and theme animation timing, state, posing and the reference vectors. No GPU |
| `desktop_ui_golden_test` (label `golden`) | Golden screenshots through the real SDL_GPU path (Metal on macOS, lavapipe on Linux CI) for playing with controls, paused, buffering, error, controls hidden, the focus ring, high contrast, both pseudo-locales and the settings menu at its top level, scrolled in a submenu and mirrored; the two-row television, inline, edge and hybrid layouts; a token override; reduced motion; Laser theme animations at fixed times, each also checked to end where a skipped one does and loaded from the committed compiled theme whatever `LUX_THEMES` embeds; every animation slot playing, skipped, giving way and with reduced motion; HiDPI; resource leak counters; and injected SDL keyboard and mouse events that drive play, pause, seek and volume |
| `desktop_ui_literal_lint`, `desktop_ui_literal_lint.unit` | The literal-value lint and its tests |
| `conformance.desktop_vast_playback` | The built-in VAST provider in a real window, with creatives and beacons from a loopback server. See [Ad scenarios](#ad-scenarios) |

The goldens are binary PPM files in `test/antumbra/desktop_ui/golden/`, 480 by 300 pixels over a gradient video
frame. Comparison is calibrated for each path as ADR-0021 requires: a pixel counts as different when any channel
differs by more than 24, the image fails when more than 0.4 % of its pixels differ or the mean channel difference is
above 0.5. These numbers are #98's calibration for Metal and lavapipe, not a project-wide threshold. The references
are rendered on macOS with Metal. To update them after an intended change, run the test with
`LUX_UI_GOLDEN_UPDATE=1` and review the files; a failing run writes the actual image next to the build tree under
`test/antumbra/desktop_ui/actual/`. Like the video tests, the GPU tests skip when no device exists unless
`LUX_REQUIRE_GPU=1`. The tests that open a native window skip on macOS unless
`LUX_TEST_NATIVE_WINDOWS=1`, as the [testing guide](../testing.md#tests-that-open-a-window) explains.

### Official theme matrix

`theme_golden_test.cc`, part of `desktop_ui_golden_test`, renders every theme in `themes/index.json` in the
`desktop`, `mobile` and `tv` layout classes under the `dark` and `light` schemes, on every presenter backend. Each
frame uses the embedded compiled theme, its default options and its own settings, applied as the desktop window applies
them. The goldens are `theme_<theme>_<class>_<scheme>.png`; a missing or left-over file fails
`ThemeMatrixCoverageTest`.

The state is shared by all frames and kept in `test/fixtures/themes/golden_state.json`, so that other renderers can
draw the same moment: paused halfway through ten minutes, part of it buffered, with one caption showing. The file also
gives each layout class its viewport and density. The fake clock drives the UI.

A frame fails when more than 48 pixels differ by more than 24 on any channel, or when the mean channel difference is
above 0.5. The pixel limit is a count rather than the share used above, because a changed accent colour covers well
under 0.4 % of a large frame. A change too small to move a channel by more than 24 is not detected. The goldens record
the official themes as they are and say nothing about legibility. In the `light` frames, the caption text and some
control text are dark on a dark background;
[#2094](https://github.com/LuisAhumadaMartens/Lux/issues/2094) and
[#2465](https://github.com/LuisAhumadaMartens/Lux/issues/2465) track that.

One command rewrites the goldens after an intended change to a theme or to the renderer:

```sh
cmake --build --preset debug --target update_theme_goldens
```

Review every changed image before committing it. A failing run writes the rendered frame and a `diff-` image next to
the build tree, and the CI build job uploads both with its reports.

### Ad scenarios

`conformance.desktop_vast_playback` runs the scenarios of the [web ad matrix](../guides/ima-ads-web.md#regression-matrix)
against the built-in provider, one process per case.

The row that holds Play also shows the ad's progress: the time left and a bar that cannot be sought. With
`ui.progress.segments` set to `chapters`, which every official theme sets, the seek bar is cut at each boundary of the
[chapters track](../adr/0109-take-chapters-from-a-text-track-and-ad-progress-from-provider-events.md) with a real gap.
`chapter_gaps.cc` works out the gaps, and `compose.cc` draws every part of the line (empty, buffered, soft and filled)
clipped to the pieces between them, so nothing is painted in a gap and the cut ends are straight while the ends of the
whole line stay round. The soft shadow under the filled part is clipped the same way, so the picture shows through the
gap unshaded. The gap is 3 px wide where the line at rest is up to 5 px high, and 4 px in the others. A cut
closer than 16 px to the clear space around an ad mark, dot or dash is left out until that ad has played. There are no
chapters on a live stream, during an ad, in a window under 240 px or on the volume.

While the mouse points at the seek bar, while a pointer drags it and on a television while it seeks, the time of the
place pointed at is drawn above the line with the same numbers as the web element: 12 px tabular figures, white with a
1 px shadow blurred over 3 px and no box, the chapter's name in bold 1 px above it and cut with an ellipsis at 148 px,
its lower edge 14 px above the line and its centre at least 60 px from either end. While a finger drags these are 34 px
and 80 px, and over a line along the lower edge of the window 50 px, or 57 px under a finger. Over an ad mark not yet played a bold
"Ad" in the ad mark colour stands beside the time, and on a live stream it shows the time behind live. It fades in and
out in 0.12 s, at once with reduced motion. Captions keep 5 px away from it, and in a window under 480 px they hide while
a finger drags. `seek_preview.cc` holds its placement, and `compose.cc` draws it. The desktop font has one bold weight,
which stands in for the design's 650.

A theme with `spacing` draws one row for the ad, `Layout::ad_bar`: Play, the pod position, the time left, the progress,
Learn more, Skip, the volume and fullscreen. `ad_bar.h` holds its numbers and `Packer::PlaceAdRow` places it, with the
[rules of the web player](web-player-element.md#ad-geometry): the opaque strip is measured from its controls, so
nothing reaches over the ad, and `ShowsAdVolume` decides where the volume button appears. Elsewhere a muted ad offers
Unmute first in the group on the right. `AdBarMotion` in `ad_motion.h` keeps the speaker and the fitted contents in place
while the button fades, and gives `FrameInput::ad_pose` to the composer. Below 240 px the bar keeps Play, Unmute, Skip
and fullscreen over a 3 px progress line.

In every other theme the ad band uses the player width in logical pixels. Below 620 px it shortens the pod position to
“Ad 1/2” and uses the Learn more icon with its full accessible name. Below 480 px it tightens the insets and reserves
a line of text for status. Below 340 px it drops the pod position and volume slider while keeping mute. Below 240 px
it drops Learn more and shortens the waiting message to “Skip in 3”. Play, mute, fullscreen and available Skip remain
in the band and keep their minimum hit areas. The built-in provider's input area ends at the band's upper edge.

| Scenario | What the desktop cases prove |
|----------|------------------------------|
| Skip | Skip is offered only after the skip offset, a click or `Enter` on it ends the creative, and the content plays on from where it was |
| Learn more | A click or `Enter` hands the click-through address to the app, and the break stays usable |
| Fullscreen | Entering fullscreen during a break resizes the ad band, and the content plays after leaving fullscreen |
| Keyboard | Focus moves to Skip, `Escape` neither skips nor leaves the break, `Enter` skips and focus returns to the control it came from |
| Shortcut | `k` pauses and resumes the creative while the content stays held. Seek and volume keys do nothing |
| Controls | Pause, play, mute and fullscreen work from the band during a break, and `k` and `m` pause and mute |
| Breaks | A creative started during the content holds it there, and one started after the end leaves it ended |
| Pod | Each creative of a pod plays before the content, and the UI is told the pod size and position |
| Resize | The ad band keeps its place in a small window, in fullscreen and back |
| Canary | A draw command placed over the ad is found |

The web `remote` and `omid` scenarios do not apply: `ui.spatial_navigation` is a web setting, and the built-in provider
has no OMID session. The `breaks` scenario runs a VMAP playlist on a 12-second clip: a pre-roll, a mid-roll and a
post-roll with their break beacons, forward seeks under each skipped-break policy, a pre-roll on paused content, a break
that names an ad tag and a source that replaces the scheduled one.

#### Nothing over the ad

After every frame the tests render during a break, they read the draw list and fail if any visible command reaches into
the rectangle above the band. Every case that renders a frame of an ad therefore fails if the chrome, a caption, a spinner or a panel
is drawn over it. The check reads the draw list, not the presented pixels.

To prove that the cases can fail, run the suite with `LUX_AD_MATRIX_CANARY=1`. It adds an opaque rectangle over the ad
before each check, so every case that renders a frame of an ad fails:

```sh
LUX_AD_MATRIX_CANARY=1 ctest --preset debug -R '^conformance\.desktop_vast_playback$'
```

#### Results

When `LUX_AD_RESULTS_DIR` is set, the suite writes `desktop-window-<platform>.json` there, with one result per scenario.
CI sets it for the debug tests, so the `reports-linux-gcc` and `reports-macos-xcode` artefacts carry an `ad-results`
folder. The [compatibility data](../../tools/compatibility/README.md#desktop-ad-evidence) explains how to import them.

## Captions and the controls

Umbra lays out each caption in the safe area. The desktop compositor measures the visible UI as it paints the
frame, then supplies those rectangles to Umbra to resolve the caption's final displacement. Two settings apply live.

- `text.layout.safe_area_percent` (80 to 100, default 100) centres a safe rectangle. Text placement, authored
  regions and grid positions use its dimensions.
- `text.layout.avoid_controls` (default on) moves an overlapping caption the shortest distance that clears the
  control regions, menu, ad band, icons, theme decorations and other visible UI. The snapshot includes each
  element's clipping and animation transform. A visible control occupies its whole target. Each of the `top`,
  `centre`, `bottom` and `edge` regions is one rectangle: the bounds of its surface, controls and clock text. A
  caption therefore never settles between two controls of a region or inside the seek bar's target. The caption
  keeps its authored position when that position is clear. Captions in a region move with their clip and
  background. Adjacent automatic lines move as a stack.

  While the settings panel of a theme is open in a wide window, captions wrap in the room beside it and slide to the
  middle of that room in 200 ms, as on the web. `MenuPanelLook::captions_aside` is the width that the menu takes.
  Captions in a region, vertical, ASS and image captions only move when the panel overlaps them.

The compositor checks for overlap after applying the viewer's position offset. The caption moves over 135 ms on the
presentation clock. A collision moves it at once. A move that no collision forces, such as the return when the UI
hides, waits 100 ms first. Reduced motion applies the target position directly. Pausing playback still allows the
transition to finish. See [ADR-0087](../adr/0087-move-captions-around-visible-ui.md).

Bitmap cues (the IMSC image profile and any later bitmap subtitle source) take a separate path from text cues.
`RefreshCaptionFrame` asks each showing caption or subtitle track for `ActiveBitmapCues`, which shares the immutable
pixels instead of copying them, keeps at most eight and passes them to `DesktopUi::SetCaptionBitmaps`. The compositor
draws them before the text cues:

- a cue with a region is stretched to fill that region, given as percentages of the root container, as imscJS 1.1.5
  draws it. When the document gives a root aspect ratio (`ttp:displayAspectRatio`, or `ittp:aspectRatio` without
  it), the root container is the largest rectangle of that ratio centred in the video area (the viewport when the
  video area is empty); otherwise it is the whole video area;
- a cue without a region is drawn at its natural size in device pixels, scaled down uniformly to fit the safe area, and
  centred at the bottom of it;
- the image moves, without scaling, to stay inside the safe rectangle that `text.layout.safe_area_percent` defines, and
  clear of visible UI while `text.layout.avoid_controls` is enabled;
- the whole group is clipped to the viewport, and a cue outside its start and end time draws nothing.

`UiOverlayBuilder` turns each image command into one quad of kind 3, uploads the premultiplied pixels the first time it
sees the cue and releases the texture when a draw list no longer holds it
([the overlay](desktop-presenters.md#the-overlay)). The track's memory budget already bounds the cue pixels, and the
presenter holds textures only for cues that are active, so bitmap memory stays inside that budget. An unchanged cue
set uploads nothing.

## Caption styles

`RefreshCaptionFrame` resolves the caption look with `umbra::text::ResolveCaptionAppearance` on every frame, beside the
caption preferences, and passes it to `DesktopUi::SetCaptionAppearance`. The window owns a `CaptionStyleStore`.
`DesktopWindow::RegisterCaptionStyle` takes the JSON of a [caption style](../reference/caption-styles.md) and returns
the report as a value: whether it was registered, its `id` and each diagnostic. Changing `text.caption_style.id`, or
registering the style it names, changes the next frame.

The compositor takes these defaults from the appearance, and no longer from the theme's text, scrim, spacing and radius
tokens:

- the colour of text that carries none of its own, the colour of the box behind it and the colour of the window;
- the padding of the box and the radius of its corners, in em of the caption font size;
- the outline and up to three shadows, in em, under the text with the first shadow on top. If the style has no outline
  or shadows, the device's edge style applies. `GlyphAtlas` uses a Gaussian of half the blur radius and caches the
  blurred glyph beside the sharp one. If the atlas fills, the renderer retries with sharp glyphs so captions stay legible.
- the font family and size scale of the device, when the viewer set none.

The rule of [ADR-0093](../adr/0093-attach-caption-styles-apart-from-themes-and-resolve-them-beneath-author-styling.md)
holds one field at a time: a caption preference wins, then the author's colour, background and font, then the
appearance. A `preferences.edge_style` replaces the outline, the shadow and the appearance's edge style together.

With no style attached and no device default, the appearance is the bundled style: near-white text and a black box at
72 per cent, padded by 0.667 em with corners of 0.333 em, each rounded to a whole pixel. In the default theme at the
default density that is the padding and radius the spacing and radius tokens gave, so its caption frames are
unchanged. At other densities, and in themes whose caption font, text colour or scrim differ from the default theme,
the box now follows the caption font size and the bundled colours instead of the theme's tokens, as
[ADR-0093](../adr/0093-attach-caption-styles-apart-from-themes-and-resolve-them-beneath-author-styling.md#consequences)
expects. The caption font size is the theme's `player.captions.font_size`, as on the web, limited by the caption
placement's size in small players. The golden frames `official_captions_*` draw the soft style of the official themes
in Dawn at 960, 600, 400 and 300 pixels wide and upright, with the controls shown and hidden, over a white picture, and
with each required preference. The golden frames `caption_style_attached_*` draw a style with an outline, a shadow and
a transparent box over plain WebVTT, styled WebVTT and IMSC, and with a text, box and edge preference on top.

## Cue placement

Every text cue is shaped, wrapped and placed the same way, whatever its format. The compositor reads the WebVTT
cue-box fields of the cue model, and each format's adapter fills them:

- **Box size.** The box is as wide as its longest line plus padding. The compositor limits the requested `size`
  to the space available at the horizontal anchor for snapped cues and for WebVTT percentage lines.
  The cue retains the requested percentage.
  A line that exceeds its width breaks at the last Unicode line-break opportunity (UAX #14) that fits, which includes
  spaces, the position after a hyphen and the boundaries between CJK characters, and a line break in the cue text
  starts a new line. The compositor also breaks at the boundary between a run of spaces and the next word without
  consulting UAX #14, so a line can break between an opening bracket, a space and the next character, which
  the standard forbids. The compositor gives an oversized unbreakable word its
  own line and clips it to the box.
- **Vertical position.** A cue with `snap_to_lines` places its box on a line of one-line height. Line 0 is the top,
  and a negative line counts from the bottom to the first line of the cue. When a requested line would put the
  box outside the safe rectangle, the layout keeps the grid and uses the nearest row where the box fits, if
  there is one. If no row fits the whole box, the compositor omits the cue until there is room. A cue with
  `line_auto` starts at line −1.
  Otherwise `line` is a per cent of the frame height, and `line_alignment` says whether the box starts at,
  is centred on or ends at that point. See the [WebVTT cue settings algorithm](https://w3c.github.io/webvtt/#apply-webvtt-cue-settings).
- **Horizontal position.** `position` is a per cent of the frame width and `position_alignment` says whether the box
  starts at, is centred on or ends at it. WebVTT uses the first strong directional character in the parsed cue text
  to resolve an automatic `start` or `end` anchor. Ruby annotations and text inside bidirectional isolates do
  not contribute to that direction. With no explicit position, WebVTT uses 0 per cent for `left`, 100 per cent for
  `right`, and 50 per cent for `start`, `end` and `center`.
- **Glyph direction.** SheenBidi resolves each paragraph across style changes. The compositor measures the text,
  wraps it in reading order and asks SheenBidi for the visual runs on each line. HarfBuzz shapes each run in
  its resolved direction with the corresponding font and style. The cue direction determines the logical anchor.
- **Overlap.** Boxes that overlap in the same region move by one line at a time, towards the top for cues on a
  bottom line and towards the bottom otherwise. A snapped box reverses direction if the next full step would
  take it outside the available space. After checking every available row in both directions, the compositor
  omits the snapped box if it finds no room. It tries again when it next lays out the cues. A WebVTT cue placed
  by a percentage line has no line grid, so it moves to the closest position, in any direction, where no earlier
  box overlaps it and it stays inside the available space. Equally distant positions resolve to the highest and then
  the leftmost, and the distance is measured from the position the cue asked for, before it was clamped into the
  available space.
- **WebVTT regions.** A cue whose `TextCue::region_mode` is `kStacked` or `kScrollUp` skips the placement rules above.
  The compositor finds the region rectangle in percent of the safe area, shapes each cue at the region width and
  stacks the cues of one region from its bottom edge in start-time order. It clips the cue boxes and everything
  painted with them to the region rectangle, so older lines leave through the top. For `kScrollUp` the compositor
  moves every older cue down by the height of each newer cue that started less than 0.433 seconds ago, scaled by
  the time left in that transition, so the lines rise linearly as a new cue arrives. The offset follows the media
  time, so a seek into the transition shows the matching frame. A cue that ends does not animate: the cues above it
  settle at once, because the compositor holds no history of ended cues. The caption position offset moves the
  region with the other captions.
- **CEA-608.** The decoder reports the first row that holds text and the smallest indent among its rows. The cue
  starts at that row of 15 and that column of 32, and each row keeps its indent relative to the smallest. Empty rows
  between text rows are not kept.
- **CEA-708.** A window anchor is converted to per cent of the frame (absolute anchors use a 210 by 75 grid, which
  assumes a 16:9 picture; relative anchors are already per cent). The anchor point decides which corner or edge of the
  box that coordinate refers to.

ASS and SSA cues keep their own placement and are laid out inside the fitted video rectangle and draw horizontally.

### Vertical writing

A WebVTT or IMSC cue with `TextCue::vertical` draws as columns. `TextCue::vertical_growing_right` selects
`vertical-lr`; without it the cue is `vertical-rl`. The compositor passes the matching writing mode to the layout
engine, so the placement rules in the previous section apply, and it reads the cue's `size` as a per cent of the safe
height instead of the safe width.

- **Columns.** Each line is a column whose thickness is its font size. `vertical-rl` places the first column at the
  right edge of the box and the next ones to its left. `vertical-lr` places the first column at the left edge. The
  box is as tall as its longest column plus padding and as wide as the columns plus padding. `align` places the text of each
  column at the top, the middle or the bottom of the box.
- **Orientation.** The compositor behaves like CSS `text-orientation: mixed`. `umbra::text::SegmentVerticalOrientation`
  splits a run by the Unicode `Vertical_Orientation` property ([UAX #50](https://www.unicode.org/reports/tr50/)).
  Characters with the value `U` or `Tu` stand upright and the rest, which includes Latin letters, digits and the `Tr`
  quotation marks, are set sideways. A combining mark, joiner or variation selector keeps the orientation of the
  character before it. Text that is not valid UTF-8 is sideways, one byte at a time.
- **Shaping.** HarfBuzz shapes an upright run with `HB_DIRECTION_TTB`, which applies the `vert` feature and
  the vertical metrics of the font and centres each glyph on the column. A sideways run is shaped horizontally in its
  bidirectional direction and then turned a quarter turn clockwise, so its tops face right, and it is centred on the
  column by its ascent and descent. SheenBidi still orders mixed-direction runs along the column.
- **Sideways glyphs.** `GlyphStyle::sideways` turns the outline before it is rasterised, like the synthetic styles, and
  is part of the glyph atlas key. No presenter changes.
- **Decorations.** An underline is a thin bar along the right edge of the column. Run backgrounds cover the run along
  the column. Edge styles shift in screen directions as for horizontal text.
- **Generated data.** `umbra/text/vertical_orientation_table.cc` comes from
  `tools/text/generate_vertical_orientation.py`, which reads the Unicode Character Database file
  `VerticalOrientation.txt` (Unicode 18.0.0, [terms of use](https://www.unicode.org/terms_of_use.html)) and keeps
  every range that is not rotated. Run it with `--input <VerticalOrientation.txt> --output
  umbra/text/vertical_orientation_table.cc`, and with `--check` to confirm that the file is current.

The bundled Inter face has no CJK glyphs, so upright runs take a [system fallback face](#system-fallback-fonts)
with vertical metrics. The `caption_vertical_japanese` golden frame covers this with the Japanese test subset.

## Stubs and follow-ups

- Caption composition accepts supplied text cues. Caption font families stay open in #140. The settings panel for caption styles (#160) and ad chrome (#164) are not drawn. The settings menu lists audio tracks and video quality only; text tracks and playback rate are not in it.
- The Dear ImGui developer overlay is out of scope here; it needs a vcpkg review of its own and a place in the
  composition order after the UI.
- Reading the operating system's contrast preference and the Linux motion preference, a variable font for the weight tokens, and a
  tooltip layer for the control labels.
- The frame loop that owns the window thread (#90).
