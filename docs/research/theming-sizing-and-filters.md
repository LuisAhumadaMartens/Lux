# Theming, video sizing and filters

**Status:** research for #1660. The decisions are in
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) and
[ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md).
Nothing here is implemented. The measurements come from one Mac, and the sections below say which platforms were
not measured.

## 1. Prior art

### 1.1 Web player interfaces

| Project | How a look is changed | What that means for Lux |
|---------|-----------------------|-------------------------|
| Video.js | A skin is a style sheet over a fixed component tree. Moving a control means changing the component tree in JavaScript. | Styling alone cannot express the prototype's layouts. |
| Shaka Player UI | A configuration object lists the control panel elements and the overflow menu entries in order, and style sheets carry the look. | An ordered list of controls per area is enough for most layouts and is easy to validate. |
| Plyr | One layout, a `controls` array that chooses which controls exist, and CSS custom properties for colour and size. | Custom properties are a workable override surface for integrators. |
| media-chrome | Controls are custom elements. A theme is an HTML template that arranges them, styled through custom properties and parts. | The most flexible model, but a theme is markup, so a theme from an unknown author is code in the page. |
| Vidstack | A small number of complete layouts, each with slots, custom properties and its own options. | Named layouts with slots keep focus order and accessibility under the player's control. |
| Bitmovin Player UI | A user-interface manager holds several interface variants and switches between them on conditions such as an ad break or a small screen. | Lux already switches by layout class and ad mode in `umbra::ui`, so a theme only needs to say which of its layouts serves each class. |

Two patterns recur. Projects that let a theme carry markup or script get unlimited layouts and lose the ability to
load a theme from an unknown author. Projects that keep a fixed tree get safety and cannot move the scrubber. The
theme format in ADR-0069 takes the middle: a theme arranges a fixed vocabulary of items into rows, and nothing in
a theme is executable.

### 1.2 Native player views

- **Media3.** `PlayerView` and `PlayerControlView` are restyled through attributes and drawable overrides, and an
  app replaces the controller layout file to move controls. The Compose module supplies state holders and leaves
  the drawing to the app. A layout change is therefore an app change, made at build time.
- **AVKit.** `AVPlayerViewController` draws the system controls. An app adds overlay views and, on tvOS, custom
  transport bar items, or it sets `showsPlaybackControls` to `false` and draws everything itself. The system
  controls cannot be themed, which is why Lux keeps its own controls in full screen
  ([ADR-0040](../adr/0040-fullscreen-and-picture-in-picture.md)).

### 1.3 Filters and effects

| Platform | Declarative operations | Programmable effects |
|----------|------------------------|----------------------|
| Web | CSS `filter` and `backdrop-filter`: blur, brightness, contrast, saturate, opacity and others | WebGL and WebGPU shaders, written by the page |
| Apple | Core Image filters such as Gaussian blur, colour controls and vignette; Metal Performance Shaders | Core Image kernels and SwiftUI shader effects, written in the Metal Shading Language and compiled into the app |
| Android | `RenderEffect` from API 31: blur, colour filter and chains | `RuntimeShader` in AGSL from API 33 |
| Desktop | None from SDL_GPU; Lux writes the passes | HLSL compiled at build time ([ADR-0030](../adr/0030-desktop-graphics-audio-and-ui-renderer.md)) |

Blur, brightness, contrast, saturation, tint and opacity exist on every platform or are one colour matrix away.
Vignette and noise are a gradient and a tiled texture. No shading language runs on all four platforms without a
translator, and ADR-0030 already rules that nothing compiles shaders at run time on desktop. Android's minimum
API level is 28, below both `RenderEffect` and AGSL, so every filter needs a fallback there regardless.

### 1.4 Vector animation

Lottie and Rive both animate vector artwork, and both need their own runtime on every platform: a JavaScript,
Swift and Kotlin player for Lottie, and a C++ runtime with bindings for Rive. Either would be a dependency in
every renderer and a parser of untrusted input in every app, and Lottie files can carry expressions, which are
code. The maintainer decided that themes do animate, through declarative keyframes over vector properties with
no runtime that executes anything. ADR-0069 therefore defines its own small set of primitives and plays them
with each platform's animation engine. Section 6 compares those engines and measures the cost. A converter from
a safe subset of Lottie can run on an author's machine, so the design tools that export Lottie remain usable.

### 1.5 Ambient fill

Streaming applications commonly fill the bars beside a picture with an enlarged, blurred and dimmed copy of the
picture. The pattern needs a second, much smaller copy of each frame, which is the cost measured in section 2.

## 2. Ambient fill and glass measurements

The spike sources are in [ambient-fill-spike](ambient-fill-spike/README.md). All runs used an Apple M5 Max with
macOS 27.2. The comparisons apply to the tested configurations on that Mac.

### 2.1 Web

`run.mjs` serves `page.html` to the Playwright browser builds and plays a 1440 by 1080, 60 frames per second
test clip (VP9 in Chromium, H.264 in WebKit) inside a 1280 by 720 player at a device pixel ratio of 2. Each
variant ran for ten seconds after a one-second warm-up. The frame interval is the time between animation frame
callbacks; a 60 Hz display gives 16.67 ms.

| Variant | Chromium 159, mean and 95th percentile | WebKit 27.2, mean and 95th percentile |
|---------|----------------------------------------|---------------------------------------|
| Solid fill | 16.67 ms, 16.7 ms | 16.67 ms, 18 ms |
| Glass dock: `backdrop-filter` blur of 24 px over the picture | 16.67 ms, 16.7 ms | 16.67 ms, 18 ms |
| Ambient: 64 by 36 two-dimensional canvas redrawn every frame, CSS blur of 24 px | 16.67 ms, 16.8 ms | 28.28 ms, 29 ms |
| Ambient: the same canvas redrawn every sixth frame | 16.67 ms, 16.8 ms | 17.37 ms, 21 ms, with 24 long frames in 578 |
| Ambient: 64 by 36 WebGL canvas redrawn every frame, CSS blur of 24 px | 16.67 ms, 16.7 ms | 16.66 ms, 18 ms |
| Ambient: 256 by 144 two-dimensional canvas, CSS blur of 32 px | 16.67 ms, 16.7 ms | 33.55 ms, 35 ms |
| Ambient: 1280 by 720 two-dimensional canvas, CSS blur of 48 px | 16.67 ms, 16.7 ms | 44.48 ms, 46 ms |
| Small ambient canvas and glass dock together | 16.67 ms, 16.7 ms | 28.24 ms, 29 ms |

Findings:

- Chromium holds 60 frames per second in every variant. The call that copies the frame takes 0.15 ms to 0.27 ms
  of main-thread time.
- WebKit falls to about 35 frames per second as soon as a two-dimensional canvas is redrawn and blurred every
  frame, and lower as the canvas grows. Redrawing less often removes most of the loss and leaves visible long
  frames. The same picture through a WebGL canvas holds 60 frames per second, at 0.66 ms of main-thread time for
  each upload.
- A glass dock through `backdrop-filter` costs nothing measurable in either engine at this size.
- With a generated media stream as the source instead of decoded video, the copy cost 1 ms to 2 ms in Chromium
  and up to 5.5 ms in WebKit, so the source of the frames matters as much as the filter.

These numbers come from Playwright's headless builds. WebKit's timer resolution is 1 ms. The runs cover desktop
browsers only.

#### Firefox on macOS

Playwright Firefox 162 ran on the same Apple M5 Max and macOS 27.2 with a fresh profile directory. It used the
same VP9 clip recipe, viewport, pixel ratio, one-second warm-up and ten-second measurement window as Chromium.
With solid fill, Firefox delivered about 120 animation callbacks per second. Compare each effect with that
baseline. The probe counts animation callbacks while the decoded 60 frames per second clip loops.

The table gives the range of each statistic across three headless runs.

| Variant | Mean interval (ms) | 95th-percentile interval (ms) |
|---------|--------------------|-------------------------------|
| Solid fill | 8.33–8.34 | 9.70–10.16 |
| Glass dock with 24 px backdrop blur | 8.33–8.34 | 9.92–10.02 |
| 64 by 36 two-dimensional canvas with 24 px blur | 14.41–16.06 | 17.88–24.98 |
| Same canvas redrawn every sixth callback | 8.33 | 9.68–9.96 |
| 64 by 36 WebGL canvas with 24 px blur | 13.49–18.53 | 17.98–31.68 |
| 256 by 144 two-dimensional canvas with 32 px blur | 14.48–18.26 | 17.86–25.24 |
| 1280 by 720 two-dimensional canvas with 48 px blur | 15.89–18.03 | 24.96–25.10 |
| Small two-dimensional canvas with glass dock | 14.48–15.48 | 24.36–25.00 |

Redrawing the small two-dimensional canvas every sixth callback gave about 20 updates per second and kept
callback intervals near the solid-fill baseline. The WebGL variant averaged 0.04–0.05 ms per drawing call on
the main thread, with longer callback intervals than solid fill in all three runs. The production GPU time
and power cost in Firefox remain open.

### 2.2 Metal, for Apple platforms and the macOS desktop presenter

`metal_spike.swift` blurs a 1920 by 1080 texture into an output of the given size and reads the GPU time of each
command buffer. The values are medians of 300 frames; the 95th percentile was within 13% of each median.

| Approach | 1920 by 1080 output | 3840 by 2160 output |
|----------|---------------------|---------------------|
| Gaussian blur at output resolution (Metal Performance Shaders) | 0.311 ms | 0.201 ms |
| Gaussian blur at output resolution (Core Image) | 0.192 ms | 0.873 ms |
| Scale to 256 by 144, blur, scale up | 0.041 ms | 0.071 ms |
| Dual-filter blur over four levels, with saturation, dimming and vignette in the last pass | 0.095 ms | 0.217 ms |

Blurring a small copy costs between a third and a twelfth of blurring at output resolution, and its cost barely
grows with the output. The dual-filter chain is what the desktop presenter would run in HLSL; its cost is
dominated by the one pass that writes the output. The Metal Performance Shaders result is lower at the larger
size because the framework picks a different approximation for the larger radius, so that row does not show how
a full-resolution blur scales.

### 2.3 Not measured

| Target | Why | Where it is measured |
|--------|-----|----------------------|
| Power on any platform | `powermetrics` needs root, and no instrumented device was available | The implementation issues: Xcode's energy gauge on an iPhone and an Apple TV, Battery Historian on an Android phone and a Google TV device, `powermetrics` on a Mac by the maintainer |
| iPhone, iPad and Apple TV | No device; a simulator renders with the Mac's GPU | The Apple implementation issue, with `metal_spike.swift` built for the device |
| Android and Google TV | No SDK, emulator or device on this Mac | The Android implementation issue, on API 28 and on API 31 or later |
| Linux desktop (Vulkan) | No Linux machine | The desktop implementation issue |
| Firefox production GPU time | The headless browser spike measures callback cadence and CPU submission time | The web implementation issue |
| Protected content | No protected stream in the spike | Each renderer must switch from a clear ad to protected content with a sample pending. The first protected frame shows solid fill and a solid glass backdrop. A late ad sample changes neither. On return to clear content, decoration resumes only with a fresh sample |

The budget in ADR-0070 is therefore provisional, and no ambient fill ships on a platform before its row here has
a number.

### 2.4 Production measurements

These numbers come from the shipped renderers. Each is the added GPU time for one 60 Hz frame, calculated by
subtracting the median with solid fill from the 95th percentile with the effects enabled. Ambient fill samples
the picture about every sixth frame, so the tail measurement includes the cost of updating the fill.

| Platform and renderer | Device and date | 1080p box | 2160p box |
|---|---|---|---|
| macOS desktop, Metal ambient fill | Apple M5 Max (32-core GPU), macOS 27.2, 2026-12-24 | 0.14 ms | 0.52 ms |
| macOS desktop, Metal filtered ambient fill and glass together | Apple M5 Max (32-core GPU), macOS 27.2, 2026-12-28 | 0.233 ms | 0.769 ms |
| Web, WebGL 2 ambient fill in Chromium 160 on ANGLE Metal | Apple M5 Max (32-core GPU), macOS 27.2, 2026-12-25 | 0.11 ms | 0.15 ms |

`ambient_gpu_benchmark` plays a 12:5 NV12 picture in a 16:9 box at 60 frames per second for ten seconds with each fill
and reads the GPU start and end times of every presented command buffer. The median frame took 0.10 ms with solid fill
and 0.23 ms with ambient fill at 1080p, and 0.31 ms and 0.83 ms at 2160p. The medians repeated across five runs. The
Mac was running other work, and its load moved the added time as high as 0.34 ms at 1080p and 0.98 ms at 2160p, still
within the 1.7 ms budget. The two sizes are budgets in `perf/budgets.yaml`; see
[performance budgets](../architecture/performance-budgets.md#ambient-fill-gpu-time).

The combined case runs the same Metal presenter with a dock that overlaps the picture and the lower letterbox.
The fill and the dock each request a 25% blur and eight colour operations. After discarding 30 settling frames from
each of five runs with each fill, the solid median and combined tail were 0.099 ms and 0.331 ms at 1080p, and
0.309 ms and 1.079 ms at 2160p. The system compositor and power remain open measurements. Both sizes meet the
1.7 ms joint budget in
[ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md).

The web row comes from `node scripts/ambient-fill-cadence.mjs`, run in `tools/site`. It plays a 12:5 picture at
60 frames per second through `web/ambient_fill.mjs` for ten seconds and puts a WebGL timer query around the
upload, the blur and the composite. The figure is the middle of three runs of the 95th percentile of that time in
each animation frame, with no filter. With a 25% blur it was 0.16 ms to 0.28 ms at 1080p and 0.16 ms to 0.18 ms at
2160p, and the highest run of either case stayed within 0.3 ms. No run dropped a frame. The main thread spent a
median of 0.2 ms to 0.4 ms and a 95th percentile of 1.2 ms to 1.7 ms in those calls in each frame, the upload
included, on a Mac that was busy with other work.

The web figure is narrower than the desktop one. It leaves out the browser compositor, which scales the canvas to
the box, and it says nothing about WebKit, which has no timer query, or about Linux, Windows, phones or
televisions.

`ambient-fill.browser.test.mjs` separately plays 1080p60 and compares solid fill with ambient fill alone and
ambient fill plus a glass dock. The dock crosses the picture and the lower letterbox. It uses the same 25%
blur recipe as the ambient fill. The test checks that both effects are active in the combined run and applies
the same page, video and dropped-frame tolerances to both effect runs. These playback measurements include
compositing. The GPU time attributable to the browser's backdrop filter remains open.

On the Apple M5 Max with macOS 27.2, the combined case presented 60.0 video frames per second with zero drops
in both engines. Chromium with SwiftShader delivered 59.2 page callbacks per second with both effects and
60.0 with solid fill. WebKit on the Apple GPU delivered 59.8 with both effects and 59.5 with solid fill.

CI runs the test in Chromium and WebKit. In the earlier ambient-only comparison on a hosted `ubuntu-26.04`
runner with four processors and no GPU, on 2026-12-25, three runs in each engine played the video at 60 frames per
second with no drops, and the page at 60 in Chromium and 58.5 to 59 in WebKit. With software WebGL on a heavily
loaded Mac the video also stayed at 60, but the page fell as low as 41, so the check needs an otherwise idle
machine.

## 3. Theme delivery measurements

| Question | Result | Source |
|----------|--------|--------|
| Size of one complete look today | 53.6 kB of JSON for the token sources, contexts and 18 icons; 6.4 kB compressed with gzip | `tools/design/tokens` and `design/icons` at 602afdd6 |
| Parsing a 64 kB theme document | 0.10 ms in Chromium, 0.04 ms in WebKit | `page.mjs`, mean of 200 parses |
| Switching a theme on the web | 0.6 ms in Chromium, 0.8 ms to 1.0 ms in WebKit | `page.mjs`: one constructed style sheet replaced with 400 custom properties, then style recomputed for 200 elements; mean of 50 switches |
| Switching 400 theme properties in the built web player | 0.964 ms to 0.998 ms per switch across six runs | Headless Chromium 161, WebAssembly release on an Apple M5 Max. Each run measures 50 switches and recomputes styles for 200 elements. |
| Switching between two recent palettes in the built web player | 0.554 ms to 0.624 ms per switch with parsed style sheet reuse, compared with 0.980 ms to 1.118 ms before | Three alternating before-and-after runs in headless Chromium on an Apple M5 Max with the same WebAssembly release. Each run switches 400 properties 50 times and recomputes styles for 200 elements after every switch. |
| Activating an embedded theme on desktop, with its icon atlas at four pixels per unit | 1.1 ms to 1.4 ms of processor time for the three since-retired themes, within the 4 ms budget; Daylight, Comet and Laser were not remeasured | `theme_activation_benchmark`, release build on an Apple M5 Max, 2026-12-25 |
| Applying a theme under a strict content security policy | Works in both engines | `run.mjs` serves the page with `style-src 'self'` and `img-src 'self'` |

The policy run shows which mechanisms a web renderer may use. A constructed style sheet adopted by the shadow
root applies, and so does `style.setProperty`. A `style` attribute set from script, a `<style>` element and an
image from a `data:` address are all blocked. Icons built as SVG elements through the document API render. A
runtime theme on the web therefore needs no change to the page's policy if the renderer uses only the first and
last mechanisms.

Activation on a constrained device under the low-memory profile and the time to validate and resolve a source theme
folder in C++ still need measurements. [Performance budgets](../architecture/performance-budgets.md#embedded-theme-activation)
describes what the desktop activation figure covers.

### WebAssembly theme footprint

The [WebAssembly size report](../architecture/web-build.md) sums named theme function bodies and measures
the complete modules. The player loads compiled themes. The playground loads the source-folder resolver
in a separate checker. Release builds of `dfd6aaff` with Emscripten 6.0.13 on macOS measured these sizes.

| WebAssembly module | Named theme code (bytes) | Whole module (raw bytes) | Whole module (Brotli bytes) |
|---|---:|---:|---:|
| Single-threaded player | 21095 | 2695592 | 822446 |
| Threaded player | 21098 | 2728089 | 825224 |
| Playground theme checker | 103027 | 672316 | 233720 |

The single-threaded and threaded player limits were 2870000 and 2876000 raw bytes respectively. Both had
a 1000000-byte Brotli limit. The checker loads with 16970 Brotli bytes of JavaScript glue and sits outside
the player budgets. The [standalone font probe](#7-fonts) measures the cost of linking the sanitiser in
isolation. Theme signature verifier size awaits [#1771](https://github.com/LuisAhumadaMartens/Lux/issues/1771).

The [paired build procedure](../architecture/web-build.md) compares the shipped compiled
theme store with the optional runtime loader on the same revision. These measurements use `5b3d93f6` on arm64
macOS with Emscripten 6.0.13 and `LUX_THEME_FONTS=OFF` in both builds. The measurement covers the player's
bundle registration, validation, and resolution. The first table gives the separate playground checker measurement.

| Preset | Encoding | Default Wasm bytes | Runtime loader Wasm bytes | Increase in bytes | Limit in bytes |
|---|---|---:|---:|---:|---:|
| `wasm-release` | Raw | 2697498 | 2972820 | 275322 | 2870000 |
| `wasm-release` | Gzip | 1066947 | 1176002 | 109055 | 1103000 |
| `wasm-release` | Brotli | 822797 | 908291 | 85494 | 1000000 |
| `wasm-threaded` | Raw | 2729992 | 3005522 | 275530 | 2876000 |
| `wasm-threaded` | Gzip | 1072208 | 1181033 | 108825 | 1103000 |
| `wasm-threaded` | Brotli | 825757 | 911086 | 85329 | 1000000 |

Both default builds pass the size checks. The runtime loader builds exceed the raw and gzip limits and pass
the Brotli limit. Each variant generates identical JavaScript with the loader on or off.

## 4. Draft theme manifest

[The theme contract](../../design/contract/README.md) holds the JSON Schema for `theme.json` and three example
manifests under neutral names. Between them they express every variant the prototype explores:

| Prototype dimension | Variant | Example |
|---------------------|---------|---------|
| Layout | Two rows, full-width scrubber above the buttons | `slate`, layout `two_row` |
| Layout | Inline single row, scrubber between the time and the icons | `thread`, layout `inline` |
| Layout | Edge-flush scrubber at the bottom | `harbour`, layout `edge` |
| Layout | Hybrid | `harbour`, layout `hybrid` |
| Track | Visible line with a buffer bar | `slate`, `ui.progress.rest` is `buffered` |
| Track | Invisible resting line with proximity wake | `thread`, `ui.progress.rest` is `hidden` and `ui.progress.wake` is `proximity` |
| Track | Segmented with chapter marks | `harbour`, `ui.progress.segments` is `chapters` |
| Surface | Glass dock | `harbour`, surface `dock` |
| Time | Elapsed and total on the left | `slate`, `elapsed_total` |
| Time | Elapsed and remaining on the left | `slate`, second entry of `ui.time.toggle` |
| Time | Split, elapsed left and total or remaining right | `thread`, `split_remaining` toggling to `split_total` |
| Time | Remaining only on the right | `harbour`, `remaining` |
| Fill | Ambient with a filter stack | `harbour`, filter `ambient` |
| Options | A value the app chooses and the theme reads | `harbour`, options `accent` and `dock` |

The examples contain only the manifest. Their token files, icons and previews are named but not written, because
the looks themselves are the maintainer's design work. The names Slate, Thread and Harbour are placeholders.

All three manifests pass Ajv's draft 2020-12 validator. Sixteen stack cases cover ordering, fallback substitution
and the eight-operation limit, including an effect with an eight-operation fallback. Sixty-two more cases cover fit
and sizing, versions, animations and fonts. The
[format notes](../../design/contract/README.md) list the boundary cases and the default-layout round trip.
Slate and Harbour show animations, Harbour bundles a font, and Thread has neither.

The maintainer's blue for the original two-row look, `oklch(66.2% 0.187 249.8)`, converts to red −2.4, green 149.9
and blue 255.0 on a scale of 255. The rounded OKLCH triple is therefore a hair outside sRGB, and the gamut
mapping specified in ADR-0069 brings it to `#0096FF`.

### Platform route buttons

Slate shows the tint and size tokens for route buttons. The renderer keeps each available control at the top
level of the player bar. On Apple platforms, `AVRoutePickerView` draws the system glyph and exposes normal and
active tints. For Safari's web picker, Lux interprets Apple's guidance as requiring the official AirPlay video
artwork with one tint. The button appears when `webkitplaybacktargetavailabilitychanged` reports a target and
opens the picker with `webkitShowPlaybackTargetPicker()`.
[Apple AirPlay guidance](https://developer.apple.com/design/human-interface-guidelines/airplay) ·
[Safari media controls](https://developer.apple.com/documentation/webkitjs/adding_an_airplay_button_to_your_safari_media_controls)

For Cast, the renderer hosts `google-cast-launcher` on the web, `MediaRouteButton` on Android and Google TV,
or `GCKUICastButton` on iOS. The SDK supplies the glyph, connection states, and dialog. The renderer follows
the SDK's placement and availability rules. [Cast button checklist](https://developers.google.com/cast/docs/design_checklist/cast-button)

## 5. Store rules for downloaded themes

Apple's App Review Guideline 2.5.2 forbids an app from downloading or running code that introduces or changes
its features. Google Play's policy forbids downloading executable code from outside the store. A theme under
ADR-0069 is data: tokens, a manifest with bounded parameters, vector paths, keyframes and, optionally, fonts. It
carries no script, no shader, no markup, no expression and no address to fetch, and its fonts carry no hinting
programs. Changing colours, type, motion, the arrangement of existing controls and decoration does not add a
feature. This reading matches how applications already download configuration and artwork, but it
is a reading: the maintainer should confirm it at the first submission that downloads a theme, and bundled
themes are unaffected either way.

## 6. Animation

### 6.1 What each platform's animation engine does

| Primitive | Web | Apple | Android | Desktop |
|-----------|-----|-------|---------|---------|
| Transform and opacity | Web Animations, on the compositor | Core Animation | Compose animation | Lux's renderer |
| Path morph | The `d` property animates in Chromium and not in WebKit | A shape layer's `path` interpolates between paths with the same structure | Vector paths morph between path data with the same commands | Lux's renderer |
| Stroke draw | `stroke-dashoffset` | `strokeStart` and `strokeEnd` | `trimPathStart` and `trimPathEnd` | Lux's renderer |
| Colour | Interpolates encoded RGB unless told otherwise | Interpolates device colour components | Compose interpolates in Oklab, older interfaces in encoded RGB | Lux's renderer |
| Spring | None; `linear()` easing takes a sampled curve | A spring animation with its own parameters | A spring specification with its own parameters | Lux's renderer |

No two engines agree on springs or on the space colours are interpolated in, and none interpolates in OKLCH by
default. ADR-0069 therefore has the resolver sample springs and colour tracks into plain keyframes, which every
engine plays the same way. The rows for Apple and Android come from the platforms' documentation and were not
run.

### 6.2 Web measurements

`theme-animation-spike/run.mjs` drew 48-pixel icons, each one path of 24 cubic curves, over 1920 by 1080 video
at 60 frames per second, in a 1280 by 720 viewport at a device pixel ratio of 2. Each variant ran for ten seconds
in the Playwright builds of Chromium 159 and WebKit 27.2 on an Apple M5 Max. The table is for twelve icons
animating at once; two icons gave the same intervals.

| Variant | Chromium: interval mean and 95th percentile | WebKit: interval mean and 95th percentile |
|---------|---------------------------------------------|-------------------------------------------|
| No animation | 16.67 ms, 16.8 ms | 16.70 ms, 19 ms |
| Transform and opacity | 16.69 ms, 16.8 ms | 16.67 ms, 19 ms |
| Path morph through the `d` property | 16.67 ms, 16.8 ms | Not supported |
| Path morph set from script each frame | 16.67 ms, 16.7 ms; script 0.09 ms | 16.67 ms, 19 ms; script 0.09 ms |
| Stroke draw | 16.67 ms, 16.7 ms | 16.68 ms, 19 ms |
| Fill colour | 16.67 ms, 16.8 ms | 16.68 ms, 19 ms |
| Gradient stop colour | 16.69 ms, 16.7 ms | 16.67 ms, 19 ms |
| Clip path morph set from script | 16.67 ms, 16.8 ms; script 0.12 ms | 16.67 ms, 19 ms; script 0.11 ms |
| Transform, opacity, scripted path and clip morphs, stroke draw and animated gradient together | 16.67 ms, 16.8 ms; script 0.13 ms | 16.67 ms, 19 ms; script 0.11 ms |

- Neither engine left the 60 Hz interval for any primitive. Three of Chromium's eighteen runs contained one frame
  of about 33 ms, and WebKit's run without animation contained two long frames, so single long frames are at the
  noise level of this set-up. WebKit reports frame times in whole milliseconds, which is why its 95th percentile
  reads 19 ms with or without animation.
- Both engines animate opacity, transform, `stroke-dashoffset`, `fill` and `stop-color` through the Web
  Animations API, accept `linear()` easing and support `color-mix(in oklch, …)`. All of this also worked under
  the policy `default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; media-src 'self'`.
- Chromium animates the `d` property. WebKit does not support it, so a morph there is set from script, which cost
  about 0.1 ms a frame for twelve icons.
- A font built as a `FontFace` from bytes in memory loaded and changed the text's width in both engines under
  the same policy, which has no `font-src`.

The production web animator runs a separate twelve-icon cadence check over 1080p60 video in the scheduled
Chromium and WebKit suites. It records the median UI draw interval, the sustained UI draw rate, and the video
presentation rate before and during animation. The sustained UI rate counts frame callbacks over the whole
sample, so repeated missed draws affect the result even when the median interval holds at 60 Hz. The UI and
video rates must each sustain at least 57 frames per second and lose at most three frames per second from their
respective baselines.

On an Apple M5 Max with macOS 27.2, both browsers sustained 60.0 UI frames per second with and without
animation. During animation, Chromium presented 60.0 video frames per second and WebKit presented 59.6.

### 6.3 Desktop measurement

`theme-animation-spike/morph_spike.swift` does what a renderer without an animation engine must do each frame:
interpolate between two paths of 24 cubic curves, flatten the result to 192 edges, accumulate coverage into an
8-bit mask and upload the mask to an atlas texture. It ran on one core of an Apple M5 Max, and each figure is the
mean of 4000 frames.

| Icon size | Morph and fill | Morph and stroke draw | Atlas upload |
|-----------|----------------|-----------------------|--------------|
| 96 by 96 pixels | 8 µs | 12 µs | 0.7 µs |
| 192 by 192 pixels | 28 µs | 37 µs | 2.6 µs |
| 288 by 288 pixels | 58 µs | 71 µs | 5.4 µs |

The slowest single frame took 122 µs. Twelve icons of 96 pixels therefore cost about 0.1 ms a frame, under 1% of
a 60 Hz interval. The stroke is one quadrilateral for each edge with no joins or caps, so a full stroker costs
more than the table shows.

### 6.4 Not measured

Phones, tablets, televisions, Android and Linux; Firefox, whose cached build did not start; power; playback
through Core Animation and Compose; and the resolver's cost of sampling springs and colour tracks. The animation
issues for each renderer measure their own platform before animation is enabled there.

## 7. Fonts

| Question | Finding |
|----------|---------|
| What sanitises a font | The OpenType Sanitizer parses a font and writes a new one. Chromium and Firefox pass every web font through it. Version 9.3.0 was released on 2026-08-04 under the BSD-3-Clause licence, and it needs zlib and the WOFF2 decoder |
| What it accepts | TrueType and OpenType fonts, collections, WOFF and WOFF2 |
| What it keeps | Variation tables and the vector colour tables after checking them; the hinting tables `cvt`, `fpgm` and `prep`; and glyph instructions, which it does not validate |
| What it drops by default | Bitmap glyph tables, the `SVG` table and every table it does not know |
| Its own limits | 300 MB unpacked, far above anything a theme may carry, so ADR-0069 sets its own |
| WebKit | Does not use the sanitiser; it has its own checks on web fonts. A font handed to the browser unchecked would therefore be sanitised in two engines and not in the third, so ADR-0069 does not count the browser as the check |
| Subsetting | HarfBuzz ships a subsetter as a separate library. It can drop hinting and keep chosen layout features |
| Loading from memory | `FontFace` on the web, `CTFontManagerCreateFontDescriptorsFromData` on Apple platforms, `Font.Builder` on Android from API 29 and `FT_New_Memory_Face` in FreeType. None installs the font |
| Tabular figures | The OpenType feature `tnum`, requested through `font-variant-numeric`, a Core Text feature setting, Android's font feature settings or a HarfBuzz feature. A font without the feature keeps its own digit widths |
| Licences | The SIL Open Font License asks for its text to travel with the font, and treats subsetting and conversion as modification, so a font with a reserved name must be renamed |

Two rules in ADR-0069 follow from the third and fourth rows. Because the sanitiser keeps hinting, and hinting is
a program that FreeType would interpret, a theme font must carry none. Because bitmap and `SVG` glyphs are
dropped, glyphs are outlines only, which matches the rule that a theme has no raster asset.

Measured on 2026-12-23 with the `wasm-release` flags (`-Oz`, `-msimd128`, exceptions on) and `LUX_THEME_FONTS` on: a
module that links `umbra::theme` and calls `LoadThemeFonts` is 77,799 bytes raw and 31,283 bytes with Brotli. The same
module with `CreateOpenTypeSanitiser()` linked in, which adds OTS, the WOFF2 decoder and the Brotli decoder, is 559,457
bytes raw and 173,790 bytes with Brotli. The sanitiser therefore added 481,658 raw bytes and 142,507 Brotli bytes
to the standalone probe. The player measured 741,708 Brotli bytes at the time, against a limit of 826,000 bytes.
The web build keeps `LUX_THEME_FONTS` off, skips the bundled fonts of runtime themes with `font_sanitiser_unavailable`,
and still loads the fonts an embedded theme packs.

Not measured: the size the sanitiser adds to a native build, and the size of a subset font for the default Unicode
ranges.

## 8. Signing and publishers

The facts below were checked against Sigstore's own repositories and announcements on 2026-12-20.

| Question | Finding |
|----------|---------|
| Format | The Sigstore bundle, media type `application/vnd.dev.sigstore.bundle.v0.3+json`: one certificate, the signature and digest, the log entry with an inclusion proof and checkpoint, and optional RFC 3161 timestamps |
| Certificates | Fulcio's root and intermediate use ECDSA P-384. A signing certificate uses ECDSA P-256, lives for ten minutes and embeds a certificate timestamp that a verifier must check |
| Log | Rekor v1 remains the default and signs checkpoints with ECDSA P-256. Rekor v2 has been available since October 2025, signs checkpoints with Ed25519 and gives no signed entry time, so it needs an RFC 3161 timestamp |
| Identity from a workflow | The certificate names the workflow, and separate fields name the source repository, its owner and their numeric identifiers |
| Identity from a called workflow | The certificate's subject names the called workflow, and the source repository fields name the caller |
| Identity from a person | Signing in through GitHub puts the account's email address in the certificate, not the account name, and the address stays in the public log |
| Trust roots | Distributed through TUF. The timestamp role expires after seven days and the root after about 197 days |
| Revocation | None. Certificates are short-lived instead, so revoking an artefact is the consumer's job |
| Clients | Official clients exist for Go, Java, JavaScript, Python, Ruby and Rust. There is none for C or C++ |
| Post-quantum | The public instance offers no ML-DSA signature. A separate post-quantum instance is planned for the middle of 2027, in which a log proof replaces the certificate; today's instance is to run until about 2029 |
| Tool | `cosign` 3.1.7 writes the bundle by default: `cosign sign-blob --bundle <file>.sigstore.json <file>` |

Three of these shaped ADR-0069. A person who signs on their own machine publishes an email address, so the
documented route for a community theme is a workflow in the author's repository. A called workflow's
certificate names the called workflow, so the official identity is pinned on the numeric repository and owner
identifiers. And since the certificate form has a planned successor, the verifier is built close to Lux 1.0,
when signing starts, and the signature file's media type lets a second form be accepted beside the first.

Against keys of Lux's own, in a hardware module or offline: verification would be much smaller and a hybrid with
ML-DSA would be post-quantum at once, but Lux would hold a secret for years, every author would need a key and a
registry to publish it in, and nothing would record what was signed. ADR-0069 lists both options in full. It
keeps one part of the second as its post-quantum path: after Lux 1.0, an ML-DSA signature from the release
workflow on official themes and trust snapshots, required together with the Sigstore one, so that neither the
stored key nor the workflow identity is enough alone. Sigstore's post-quantum instance is compared with it when
that signature is built, and is not relied on before then.

## References

- [Video.js: components](https://videojs.com/guides/components/)
- [Shaka Player: UI customisation](https://shaka-player-demo.appspot.com/docs/api/tutorial-ui-customization.html)
- [Plyr](https://github.com/sampotts/plyr)
- [media-chrome: themes](https://www.media-chrome.org/docs/en/themes)
- [Vidstack: player layouts](https://vidstack.io/docs/player/components/layouts/default-layout)
- [Bitmovin Player UI](https://github.com/bitmovin/bitmovin-player-ui)
- [Media3: UI customisation](https://developer.android.com/media/media3/ui/customization)
- [AVKit: `AVPlayerViewController`](https://developer.apple.com/documentation/avkit/avplayerviewcontroller)
- [CSS Filter Effects Module Level 1](https://www.w3.org/TR/filter-effects-1/)
- [Android: `RenderEffect`](https://developer.android.com/reference/android/graphics/RenderEffect)
- [Android: AGSL](https://developer.android.com/develop/ui/views/graphics/agsl)
- [Core Image filter reference](https://developer.apple.com/documentation/coreimage/processing-an-image-using-built-in-filters)
- [Lottie](https://airbnb.io/lottie/)
- [Rive runtimes](https://rive.app/docs/runtimes/getting-started)
- [App Review Guidelines, 2.5.2](https://developer.apple.com/app-store/review/guidelines/#software-requirements)
- [Google Play: device and network abuse](https://support.google.com/googleplay/android-developer/answer/9888379)
- [Content Security Policy Level 3](https://www.w3.org/TR/CSP3/)
- [Web Animations](https://www.w3.org/TR/web-animations-1/)
- [Apple: `CAShapeLayer`](https://developer.apple.com/documentation/quartzcore/cashapelayer)
- [Android: animate drawable graphics](https://developer.android.com/develop/ui/views/animations/drawable-animation)
- [OpenType Sanitizer](https://github.com/khaledhosny/ots)
- [HarfBuzz: `hb-subset`](https://harfbuzz.github.io/harfbuzz-hb-subset.html)
- [CSS Font Loading Module Level 3](https://drafts.csswg.org/css-font-loading/)
- [SIL Open Font License: questions and answers](https://openfontlicense.org/ofl-faq/)
- [Sigstore: bundle format](https://github.com/sigstore/protobuf-specs/blob/main/protos/sigstore_bundle.proto)
- [Sigstore: public deployment](https://github.com/sigstore/architecture-docs/blob/main/sigstore-public-deployment-spec.md)
- [Fulcio: certificate extensions](https://github.com/sigstore/fulcio/blob/main/docs/oid-info.md)
- [Fulcio: identity tokens](https://github.com/sigstore/fulcio/blob/main/docs/oidc.md)
- [Sigstore: Rekor v2](https://blog.sigstore.dev/rekor-v2-ga/)
- [Sigstore: post-quantum plan](https://blog.sigstore.dev/pqc-sigstore/)
- [Sigstore: trust root](https://github.com/sigstore/root-signing)
- [Sigstore: language clients](https://docs.sigstore.dev/language_clients/language_client_overview/)
- [Cosign: `verify-blob`](https://github.com/sigstore/cosign/blob/v3.1.7/doc/cosign_verify-blob.md)
