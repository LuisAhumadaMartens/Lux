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
every renderer and a parser of untrusted input in every app. The prototype's motion is state changes of simple
shapes, which motion tokens and two-state icons cover, so ADR-0069 keeps theme assets static.

### 1.5 Ambient fill

Streaming applications commonly fill the bars beside a picture with an enlarged, blurred and dimmed copy of the
picture. The pattern needs a second, much smaller copy of each frame, which is the cost measured in section 2.

## 2. Ambient fill and glass measurements

The spike sources are in [ambient-fill-spike](ambient-fill-spike/README.md). All runs used an Apple M5 Max with
macOS 27.2. This is a fast desktop machine, so the absolute numbers are a floor and only the differences between
approaches carry over to other hardware.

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

Limits of this run: the browsers are Playwright's headless builds, not Chrome and Safari; WebKit's timer
resolution is 1 ms; no phone, tablet or television was measured; and the cached Firefox build did not start on
this Mac, so Firefox has no result.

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
| Firefox | The cached build did not start | The web implementation issue, on CI |
| Protected content | No protected stream in the spike | Each platform issue: confirm that sampling fails closed and the solid fill appears |

The budget in ADR-0070 is therefore provisional, and no ambient fill ships on a platform before its row here has
a number.

## 3. Theme delivery measurements

| Question | Result | Source |
|----------|--------|--------|
| Size of one complete look today | 53.6 kB of JSON for the token sources, contexts and 18 icons; 6.4 kB compressed with gzip | `design/tokens` and `design/icons` at 602afdd6 |
| Parsing a 64 kB theme document | 0.10 ms in Chromium, 0.04 ms in WebKit | `page.mjs`, mean of 200 parses |
| Switching a theme on the web | 0.6 ms in Chromium, 0.8 ms to 1.0 ms in WebKit | `page.mjs`: one constructed style sheet replaced with 400 custom properties, then style recomputed for 200 elements; mean of 50 switches |
| Applying a theme under a strict content security policy | Works in both engines | `run.mjs` serves the page with `style-src 'self'` and `img-src 'self'` |

The policy run shows which mechanisms a web renderer may use. A constructed style sheet adopted by the shadow
root applies, and so does `style.setProperty`. A `style` attribute set from script, a `<style>` element and an
image from a `data:` address are all blocked. Icons built as SVG elements through the document API render. A
runtime theme on the web therefore needs no change to the page's policy if the renderer uses only the first and
last mechanisms.

Not measured: validating and resolving a theme in C++, building a signed-distance-field atlas for a theme's
icons on desktop, and the code size of the resolver in the WebAssembly build. These need the implementation, and
ADR-0069 gives each a budget to check.

## 4. Draft theme manifest

[theme-format-draft](theme-format-draft/README.md) holds a draft JSON Schema for `theme.json` and three example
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

The three manifests were checked against the schema with a throwaway validator that implements only the keywords
the schema uses. Six altered manifests were rejected as intended: a blur radius above the limit, a setting outside
`ui.`, a path that leaves the folder, an operation named `shader`, an item that carries markup, and a glass
surface without a fallback. A standards-conforming validator has not been run.

The maintainer's blue for the classic two-row look, `oklch(66.2% 0.187 249.8)`, converts to red −2.4, green 149.9
and blue 255.0 on a scale of 255. The rounded OKLCH triple is therefore a hair outside sRGB, and the gamut
mapping of ADR-0068 brings it to `#0096FF`.

## 5. Store rules for downloaded themes

Apple's App Review Guideline 2.5.2 forbids an app from downloading or running code that introduces or changes
its features. Google Play's policy forbids downloading executable code from outside the store. A theme under
ADR-0069 is data: tokens, a manifest with bounded parameters and static vector paths. It carries no script, no
shader, no markup and no address to fetch. Changing colours, the arrangement of existing controls and decoration
does not add a feature. This reading matches how applications already download configuration and artwork, but it
is a reading: the maintainer should confirm it at the first submission that downloads a theme, and bundled
themes are unaffected either way.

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
