# 0070 — Size the player from a preferred aspect ratio and fill the frame through bounded filter stacks

- **Status:** Accepted
- **Date:** 2026-12-20
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1660

## Context

A player is a box that the host lays out, and the picture rarely matches it exactly. Today the web element
reserves 16:9, the desktop presenter fits the picture inside the window with `FitInside`, and the space left over
is black everywhere. Issue #1660 asks for four things that depend on each other:

- **sizing**: a fixed box, or a box that follows the picture's aspect ratio, without layout jumps when the ratio
  changes mid-stream;
- **fit**: how the picture sits in the box;
- **fill**: what shows in the space the picture leaves, either a solid colour or an *ambient* copy of the picture,
  enlarged and filtered;
- **filters**: the stack applied to the ambient fill and to surfaces such as a glass dock, including a way for a
  theme to define its own without becoming a security, performance or store-policy problem.

The pieces live in different layers. `umbra::ui` knows the presentation mode and the ad state. The renderer owns
the box. Whoever composites the picture owns the picture's rectangle: the presenter on desktop
([ADR-0030](0030-desktop-graphics-audio-and-ui-renderer.md)), a `<video>` element or a canvas on the web
([ADR-0036](0036-web-output-selection-and-ffmpeg-wasm-addon.md)), a sample-buffer layer on Apple platforms
([ADR-0045](0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md)) and a
`SurfaceView` on Android
([ADR-0044](0044-use-surfaceview-java-mediacodec-and-audiotrack-on-android.md)). On the last three, the decoded
frame is in a system layer that Lux may not be able to read, and never can for protected content.

[ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) defines themes, which name
filter stacks and set the keys below. The research and the measurements are in
[Theming, video sizing and filters](../research/theming-sizing-and-filters.md).

## Decision drivers

- No layout jump that the app did not ask for.
- The same keys and the same result on every platform, with a defined fallback where a platform cannot do
  something.
- A theme can define a filter easily, and only from operations the player allows.
- Decoration never costs a dropped video frame, and never reads protected content.
- Accessibility preferences and low-memory devices are honoured without a theme having to think about them.

## Considered options

For filters:

1. **A — Declarative built-ins.** A fixed set of operations with bounded parameters.
2. **B — Custom shaders in themes**, in one language translated for each platform.
3. **C — Hybrid.** Declarative stacks of built-ins, plus named effects that ship with the app.

For sizing, whether the box follows every change of the picture's ratio, or latches one ratio per content item.

## Decision

Chosen option: **C**, with built-ins first and the extension point second. Sizing latches one ratio per content
item.

### Sizing

The host's layout always wins: where an app gives the player a width and a height, that is the size. Sizing
decides only the **preferred aspect ratio** that a renderer applies when the host leaves one dimension free.
`umbra::ui` computes it and publishes it in the ViewModel, and each renderer applies it with its platform's
mechanism: the CSS `aspect-ratio` of the host element, an aspect-ratio modifier in SwiftUI and Compose, and the
window's aspect ratio in the desktop application. Each renderer reports the box it was actually given, with its
safe-area insets, to `umbra::ui`, which needs them to choose the layout class. The renderer itself places the
regions inside them.

| Key | In `theme.json` | Type and default | Meaning |
|-----|-----------------|------------------|---------|
| `ui.size.mode` | `sizing` | `fixed` (default) or `dynamic` | Whether the preferred ratio is configured or follows the picture |
| `ui.size.aspect_ratio` | `aspectRatio` | string, `16:9` | The ratio in `fixed` mode, and the placeholder in `dynamic` mode before the picture's ratio is known |
| `ui.size.dynamic.min_aspect_ratio` | in `settings` | string, empty | Narrowest ratio `dynamic` mode may prefer; empty means unbounded |
| `ui.size.dynamic.max_aspect_ratio` | in `settings` | string, empty | Widest ratio `dynamic` mode may prefer |
| `ui.size.dynamic.follow_ads` | in `settings` | boolean, `false` | Whether an ad break may change the preferred ratio |

A ratio is two positive integers of at most 10000 separated by a colon; the settings schema needs a format check
for it. The keys are `live`, `experimental` and `themeable`.

A theme states its sizing with two named members of its manifest, `"sizing": "fixed"` and
`"aspectRatio": "16:9"`, and its fit with a third, `fit`, described below. Each member is the theme layer's
value of the key beside it in the table, as
[ADR-0069](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) defines, so the integrator
and user layers override it like any other setting. A theme that leaves a member out gets the default.

In `dynamic` mode the preferred ratio is the picture's display aspect ratio, after the sample aspect ratio and
rotation, limited by the two bounds. To avoid jumps:

- The ratio is **latched for each content item**. It is set when the item's first frame is known and does not
  follow individual frames.
- A rendition switch within a presentation period keeps the latched ratio. Renditions of one item that differ
  by less than 1% are the same ratio.
- An ad break does not change it unless `ui.size.dynamic.follow_ads` is set. The ad is fitted inside the
  content's box and the fill shows around it, so the ad band and overlap rules of
  [ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md) see no resize.
- A new source or a new presentation period with a different ratio can set a new latch. Apply the new ratio
  once, as one transition of `motion.duration.medium`, or immediately under reduced motion.
- Full screen and picture-in-picture ignore sizing: the box is the screen or the system's window.

Before the first frame, `dynamic` mode reserves `ui.size.aspect_ratio`, so a page that must not shift at all uses
`fixed`.

### Fit

`ui.video.fit` is `contain` (default), `cover` or `stretch`, and a theme sets it with the manifest member `fit`.
`contain` shows the whole picture, `cover` fills the box and crops, and `stretch` distorts the picture to the
box. All three exist natively on every platform. Fit is also a preference a person can change while watching, so
the key sits in the user layer as well as the integrator's, and an app can lock it.
Captions and the controls are laid out in the box, not in the cropped picture, so `cover` cannot push a caption
off screen.

### Fill

| Key | Type and default | Meaning |
|-----|------------------|---------|
| `ui.video.fill.mode` | `solid` or `ambient`; `required` from the theme | What shows where the picture does not |
| `ui.video.fill.color` | string; `required` from the theme | A token reference such as `{player.video.backdrop}`, or a colour, used by `solid` and as the fallback of `ambient` |
| `ui.video.fill.filter` | string, empty | Name of a filter stack in the theme, applied to the ambient copy |

There is no built-in black. The contract gains a component token, `player.video.backdrop`; official themes set it
to black, and the colour reaches the fill through the theme like every other colour.

**Ambient fill** draws a copy of the current picture scaled to cover the box, behind the picture, through the
named filter stack. The player, not the theme, controls its cost:

- Sample the oriented picture on the GPU, cropping to cover the player box as it is sampled. Size the working
  image from the box in backing pixels before allocating any ambient texture. For positive box dimensions
  `W` and `H`, choose an integer long-edge limit `L` from 1 to 256 pixels and set `D = max(W, H, L)`.
  Each working dimension for a box side `n` is `max(1, floor(n * L / D))`. Use overflow-safe arithmetic.
  With a limit of 256, a 1920 by 1080 box gives 256 by 144, its portrait equivalent gives 144 by 256, and
  a 1 by 8192 box gives 1 by 256. Skip the pass when either box dimension is zero.
- The sampled copy and every ambient intermediate, including those for a registered effect, must fit within
  that working image (at most 65,536 pixels each). Composite into the existing output in the final pass.
  Use the solid colour if the renderer cannot sample directly within the bound.
- Ambient blur accepts only `radius_percent`, from 0 to 25 inclusive. Its radius in backing pixels is
  `min(W, H) * radius_percent / 100`. To blur in working pixels, scale that radius on each axis by the
  working dimension divided by the corresponding box dimension.
- It may update less often than the picture, with a cross-fade between updates.
- On the web it is drawn through WebGL. In the spike, WebKit sustained the frame rate with a WebGL canvas and
  CSS blur. A two-dimensional canvas with the same CSS blur halved the frame rate.
- The first eligible ambient frame fades in from the solid colour. Frames may cross-fade while ambient fill
  remains available for both.

Whoever composites the picture draws the fill. A new port capability, **frame sampling**, says what is possible
for the current load: `every_frame`, `throttled` or `none`. The desktop presenter and the web canvas output have
every frame. A sample-buffer layer and a `SurfaceView` can at best be read back at a low rate, which needs a
device measurement before it is enabled. Protected content is always `none`. Adding the capability and passing
the fit, the fill and the resolved stack to a presenter changes the port contract and bumps
`penumbra::kApiVersion` when it is implemented.

Ambient fill is decoration, so it gives way. The solid colour is used instead whenever any of these holds:

- frame sampling is `none`, which includes every protected load, or a sampling attempt fails;
- reduced motion or reduced transparency is in effect, or the `contrast` context is `high`;
- the low-memory profile is active, the port reports a power-saving or thermal condition, or the presenter
  reported a late video frame while the ambient pass was running;
- the platform lacks the operations and no fallback applies, as on Android below API 31.

On the first presentation affected by any of these conditions, cancel the ambient transition and draw the
solid colour. Discard cached ambient frames and ignore outstanding sampling results for the previous load
or eligibility state. When sampling becomes eligible again, keep the solid colour until a fresh sample for
the current load is ready.

**HDR.** The ambient copy is taken after tone mapping to SDR and is composited no brighter than
`luminance.reference_white` multiplied by the stack's brightness, which is limited to 1 over HDR video. That
caps the fill at SDR reference white. Where the HDR picture is in a system layer and cannot be sampled, the
solid colour is used.

### Filters

A **filter stack** is an ordered list of at most eight operations, defined by name in a theme. Stacks apply to
two targets only: the ambient fill, and the backdrop of a `glass` surface. They never apply to the picture
itself, to captions or to controls. A stack is static: its parameters are not animation targets, because the
animation primitives of ADR-0069 act on vector content only.

| Operation | Parameter | Web | Apple | Android | Desktop |
|-----------|-----------|-----|-------|---------|---------|
| `blur` | 0 to 25% of the target's shorter side, or 0 to 64 logical pixels for glass only | `blur()` | Gaussian blur on a downsampled texture | `RenderEffect` blur, API 31 | dual-filter passes in HLSL |
| `brightness`, `contrast` | 0 to 2 | CSS functions | colour matrix | colour matrix | colour matrix in the last pass |
| `saturate` | 0 to 3 | `saturate()` | colour matrix | colour matrix | colour matrix |
| `tint` | a colour or token, and an amount from 0 to 1 | overlay layer | blend in the last pass | colour filter | blend in the last pass |
| `opacity` | 0 to 1 | `opacity()` | layer opacity | layer alpha | blend |
| `vignette` | 0 to 1 | radial gradient layer | last pass | gradient layer | last pass |
| `noise` | 0 to 0.2, static and monochrome | tiled texture in the WebGL pass | tiled texture | tiled texture | tiled texture |

The built-in grammar is one to eight operations. Only the first may be a blur. Reject a second or later blur
and any parameter outside its range. A blur specifies exactly one unit. For glass, a percentage refers to the
shorter side of the glass surface. Whenever the effective `ui.video.fill.filter` names a stack, the resolver
checks that stack against `ambientFilterStack` in the [draft schema](../research/theme-format-draft/theme.schema.json)
before publication. Check the built-in fallback even on a renderer that has the registered effect. A stack
shared with glass must satisfy both targets.

The renderer runs the optional downsampled blur chain first. All remaining operations act on the current pixel,
with its position available to vignette and noise. Evaluate them in list
order in a single final pass. For example, a tint after a vignette also tints the darkened edges. Fold adjacent
colour operations only when that preserves the result, including intermediate clamps. A backend that cannot
reproduce the order within this pass budget uses the target's solid fallback.

A **glass surface** names a stack, a tint and a solid fallback colour, and the fallback is mandatory. The web
uses `backdrop-filter`. At dock size the spike showed no measurable change in animation frame cadence.
On desktop the presenter has the frame.
On Apple platforms and Android, glass over the picture needs frame sampling like the ambient fill; the system
materials are not used, because their radius and tint cannot be set and the result would differ by platform.
Use the solid surface when `ui.surface.glass.enabled` is false, reduced transparency or high contrast is
active, or the low-memory profile is active. On every renderer, a glass surface over protected video uses its
solid fallback from the first protected frame. The same rule applies when the surface needs a sample that
is unavailable. Discard any cached backdrop and pending result as for ambient fill.

**Registered effects** are the extension point. An app registers a named effect with its renderer, as native
code for that platform: HLSL compiled at build time on desktop, a shader in the app's bundle on Apple platforms,
AGSL from API 33 on Android, a WebGL program on the web. A theme refers to it as
`{"op": "effect", "name": "...", "parameters": {...}, "fallback": [...]}`. Parameters are numbers. The fallback is
a mandatory built-in stack with the same grammar, checked even where the effect is registered. An effect
occupies the whole named stack. Reject siblings and nested effects. Substitution therefore produces at most
eight built-ins and cannot move a blur behind another operation. A registered implementation receives at most
the renderer's optional leading blur chain and a single final pass. If it needs extra passes or cannot run on
the target, use its validated fallback. The app ships the effect code under ADR-0030. The registration interface is
`experimental` and is built after the built-in operations.

So a theme author adds a custom filter by writing a named stack in `theme.json`, which is a few lines, and an
app author adds a custom effect in code that goes through the app's own review.

### Budget

The ambient pass and any glass backdrop together may take at most 10% of a frame interval of GPU time on each
platform's reference device, which is about 1.7 ms at 60 Hz, and no measurable main-thread time for each frame beyond
one upload. On an Apple M5 Max the Metal prototypes measured 0.04 ms to 0.22 ms of GPU time against 0.19 ms to
0.87 ms for a blur at output resolution. The two-level Metal prototype used intermediates larger than the
production bound. The web prototype held 60 frames per second in Chromium and WebKit with a full-size upload and
CSS blur. It measured animation frame cadence and CPU submission time. Power measurements and coverage on
phones, tablets, televisions, Android, Linux and Firefox are still pending. The budget is provisional.
Ambient fill stays off on each platform until its row in the research note records a production measurement
within the combined GPU budget.

## Consequences

**Positive**
- An app gets a fixed or a following box from two keys, a theme states the same choice in two words, and nobody
  gets a resize they did not ask for.
- Fit, fill and filters mean the same on every platform, and every unsupported case has one defined result: the
  solid colour.
- A theme can define filters freely within the operations, and cannot ship code.
- Protected content is never sampled.
- Accessibility preferences, memory and power conditions override decoration without theme involvement.

**Negative / costs**
- Ambient fill and glass over the picture depend on frame sampling, which Apple platforms and Android may only
  offer at a low rate or not at all. Those platforms may ship with the solid fallback only.
- The port contract grows a capability and a presentation description.
- Each renderer implements eight operations, and their results must be compared in screenshot tests with a
  tolerance, because the platforms' blurs are not identical.
- `dynamic` sizing shifts the page once when the first frame arrives.
- Registered effects need a small interface on four platforms.

**Follow-ups**, filed at priority p1 after this ADR merges, ahead of the remaining M11 work:
- Add the sizing, fit and fill keys and the `player.video.backdrop` token, and publish the preferred ratio, the
  fit and the fill in the ViewModel.
- Apply sizing in each renderer, with tests for the latching rules.
- Add frame sampling and the presentation description to the port contract.
- Implement ambient fill and glass on desktop and on the web, then measure and decide Apple and Android from
  device numbers, including power.
- Add the filter operations to each renderer with parity screenshots.
- Design the registered-effect interface.

## Pros and cons of the options

### A — Declarative built-ins

- Good, because every operation is validated, bounded and portable.
- Good, because a downloaded theme stays data.
- Bad, because an effect outside the set needs a player release.

### B — Custom shaders in themes

- Good, because any effect is possible.
- Bad, because a shader from an unknown author runs on the GPU with no cost bound, and a theme becomes code that
  the stores' rules on downloaded code apply to.
- Bad, because translation to four shading languages needs a compiler in every app, against ADR-0030 and
  ADR-0059, and Android below API 33 has no target at all.

### C — Hybrid

- Good, because themes get A, and an app that needs more can add it under its own review.
- Good, because the fallback makes a theme portable to apps without the effect.
- Bad, because there are two mechanisms to document, and effects are per platform.

### Following every frame's ratio

- Good, because the box always matches the picture.
- Bad, because ads, rendition switches and period changes would resize the page, which is the jump the issue
  asks to avoid.

## References

- [Issue #1660](https://github.com/LuisAhumadaMartens/lux/issues/1660)
- [Theming, video sizing and filters](../research/theming-sizing-and-filters.md)
- [Ambient fill spike sources](../research/ambient-fill-spike/README.md)
- [CSS Box Sizing Module Level 4: `aspect-ratio`](https://www.w3.org/TR/css-sizing-4/#aspect-ratio)
- [CSS Images Module Level 3: `object-fit`](https://www.w3.org/TR/css-images-3/#the-object-fit)
- [CSS Filter Effects Module Level 1](https://www.w3.org/TR/filter-effects-1/)
- [Filter Effects Module Level 2: `backdrop-filter`](https://drafts.fxtf.org/filter-effects-2/#BackdropFilterProperty)
- [Media Queries Level 5: `prefers-reduced-transparency`](https://www.w3.org/TR/mediaqueries-5/#prefers-reduced-transparency)
- [Android: `RenderEffect`](https://developer.android.com/reference/android/graphics/RenderEffect)
- [Android: AGSL](https://developer.android.com/develop/ui/views/graphics/agsl)
- [Apple: `AVSampleBufferVideoRenderer`](https://developer.apple.com/documentation/avfoundation/avsamplebuffervideorenderer)
- [Recommendation ITU-R BT.2408](https://www.itu.int/rec/R-REC-BT.2408)
- [Lux ADR-0030: Desktop graphics, audio and UI renderer](0030-desktop-graphics-audio-and-ui-renderer.md)
- [Lux ADR-0042: Ad band](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md)
- [Lux ADR-0069: Theme folders](0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md)
