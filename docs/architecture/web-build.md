# Web build size checks

The WASM job builds both `wasm-release` and `wasm-threaded` and publishes `wasm-size-report`. The bundle size
budget covers the production `lux_web_bindings.wasm` and its generated JavaScript glue. The report includes
raw, gzip and Brotli bytes, and the 30 largest functions by binary bytes as reported by Binaryen
`wasm-opt --func-metrics`. The release link emits an Emscripten `lux_web_bindings.mjs.symbols` sidecar for each
variant. The report uses Binaryen's function map to match each code size to the compiled symbol at the same
WebAssembly function index, including when the module imports functions. The published artefact includes
tab-separated size and symbol lists and records the function indices in `sizes.json`. The sidecars stay in
the build directory, and the shipped modules remain stripped.

The release checker emits its own symbol map. For each module, `themeRuntime` in `sizes.json` adds the code
bytes of every function whose symbol starts with `umbra::theme::`. Embedded theme data and work inlined into
other functions contribute to the whole-bundle totals. The `themeChecker` entry measures the complete
`lux_theme_check.wasm` and its loader, including their dependencies. The playground loads this separate module
to validate and resolve source theme folders. Only the player bundles are subject to `size-budgets.json`.

Both release builds use the pinned Emscripten SDK's Terser to shorten local names in the linked JavaScript.
Function and class names remain available in stack traces. Object property names stay intact across the
boundary between the generated module and its callers. The release builds compile the C++ fetch bridge with
`-Oz` to limit its contribution to the WASM binary.

To reproduce the size check, source the Emscripten environment, configure and build both presets, then run:

```sh
cmake --build --preset wasm-release --target lux_theme_check
node --test tools/wasm/size-report.test.mjs
node tools/wasm/size-report.mjs build build/wasm-size-report
node tools/wasm/size-report.mjs build build/wasm-size-report ../base/build
```

`EMSDK` must name the SDK root. `tools/wasm/size-budgets.json` sets a maximum for each combination of build,
artefact and encoding. The check fails with the measured size and limit for every exceeded budget; it writes the
report before returning failure. Gzip uses level 9 and Brotli uses quality 11. The optional third argument is a
baseline build root with the same artefact layout; missing baseline artefacts fail the check. The Markdown report
shows signed current-minus-baseline byte deltas, and each variant in `sizes.json` adds `baseline` and `delta` objects
alongside the existing `sizes` and `functions`. Both builds use the same compression settings. Only the current
build supplies function symbols and is checked against the budgets.

To measure a build option, use the same source revision and toolchain for both builds. For example, this
compares the runtime theme loader with the default compiled theme store in both player variants. Run it
in a separate checkout because both preset build directories finish with the runtime loader enabled.

```sh
(
  set -e
  for preset in wasm-release wasm-threaded; do
    cmake --preset "$preset" -DLUX_THEME_RUNTIME_LOADER=OFF -DLUX_THEME_FONTS=OFF
    cmake --build --preset "$preset" --target lux_web_bindings
    mkdir -p "build/theme-size-baseline/$preset/web"
    cp "build/$preset/web/lux_web_bindings.wasm" "build/$preset/web/lux_web_bindings.mjs" \
      "build/theme-size-baseline/$preset/web/"
    cmake --preset "$preset" -DLUX_THEME_RUNTIME_LOADER=ON -DLUX_THEME_FONTS=OFF
    cmake --build --preset "$preset" --target lux_web_bindings
  done
  cmake --build --preset wasm-release --target lux_theme_check
  "$EMSDK_NODE" tools/wasm/size-report.mjs build build/theme-size-report build/theme-size-baseline
)
```

The player deltas capture data and inlined code as part of the full cost of changing the store.
If the candidate exceeds a budget, the command exits with status 1 after writing the measurements and failures
to `build/theme-size-report/sizes.md`.

On every pull request, the WASM job checks out the target base SHA separately and builds both release variants
using the same installed SDK and vcpkg toolchain as the current checkout. Other events produce the original
standalone report. Comparison requires the base revision to support those presets and produce the same artefacts;
an incompatible or missing base build fails rather than silently omitting the comparison. Differences in source,
build configuration or dependency manifests can contribute to the deltas.

The initial limits use approximately 35% headroom, rounded up, over the Emscripten 6.0.13 macOS arm64 release
baseline below. They are provisional until the Linux CI artefacts establish a runner baseline; changes to limits
need a measured explanation in review. These are bundle-wide limits, not device memory budgets.

| Build | Artefact | Raw bytes | Gzip bytes | Brotli bytes |
|---|---|---:|---:|---:|
| Single-threaded | WASM | 566656 | 197318 | 158131 |
| Single-threaded | JavaScript | 33215 | 9457 | 8576 |
| Threaded | WASM | 580566 | 204584 | 164184 |
| Threaded | JavaScript | 47982 | 13266 | 12036 |

The table above is the baseline the limits were first derived from. The web port and the MSE output path, which
landed afterwards, grew the production module to about 2.2 MB without a change to the limits, so the first limits
no longer described `main`. The UI module ([#926](https://github.com/LuisAhumadaMartens/Lux/issues/926)) is built
into both bundles, and the limits were reset from measurements of the same macOS arm64 Emscripten 6.0.13 release
build, with and without `LUX_BUILD_UI`, about 4% above the build that includes the UI:

| Build | Artefact | Without the UI module | With the UI module | Cost | Limit |
|---|---|---:|---:|---:|---:|
| Single-threaded | WASM raw | 2196475 | 2471270 | 274795 | 2570000 |
| Single-threaded | WASM gzip | 823518 | 930529 | 107011 | 970000 |
| Single-threaded | WASM Brotli | 615980 | 695353 | 79373 | 725000 |
| Threaded | WASM raw | 2195901 | 2477652 | 281751 | 2580000 |
| Threaded | WASM gzip | 827226 | 928068 | 100842 | 970000 |
| Threaded | WASM Brotli | 620959 | 695097 | 74138 | 725000 |

The JavaScript glue is the same size in both builds, because a build without the UI module still exports the nine
`lux_ui_*` functions, as stubs that return `LUX_STATUS_UNSUPPORTED`. The `LuxUi` class lives in `web/lux_ui.mjs`
and is not part of the glue.

The limits above were measured on macOS, and the first Linux CI artefacts then showed that the Linux Emscripten
build is larger. On 10 December 2026 the job reported 2575166 raw and 975493 gzip bytes for the single-threaded
module, which already exceeded the limits, and 2584594 raw and 978375 gzip bytes for the later `main` build
recorded below. The raw and gzip limits for the WASM modules were therefore reset about 2% above the later Linux
measurements, which makes the Linux runner the baseline the original text promised. The Brotli limits and the
JavaScript glue limits were left unchanged at that point, because both still passed.

The WebCodecs decoder bridge then added about 1.9 kB of Brotli to each module, and the Linux job measured 725264
Brotli bytes for the single-threaded module and 725203 for the threaded one, just over the macOS-derived limit of
725000. The Brotli limits were therefore rebased in the same way, about 2% above the Linux measurements.

The AudioWorklet bridge (#1071) adds 3116 raw WASM bytes and 296 raw glue bytes to the single-threaded build
in a same-toolchain comparison on macOS. Its raw limits increase by 3200 and 300 bytes respectively to cover
the measured growth.

Custom controls through the C ABI (#931) then took the threaded module to 740433 Brotli bytes on the Linux job, just
over its limit of 740000. Both Brotli limits were rebased to 755000, about 2% above that measurement.

CENC sample encryption parsing in the MP4 demuxer (#236) then took the single-threaded module to 1001797 gzip and
756682 Brotli bytes, and the threaded module to 1000311 gzip and 757931 Brotli bytes, on the Linux job. These were over
the gzip limit of 1000000 and the Brotli limit of 755000. The gzip limits were raised to 1010000 and the Brotli limits
to 765000, about 1% above the larger measurements.

The features merged after that (the PNG decoder stub, WebVTT style blocks and cue boxes, the ads timeline and
interstitial parsing, trace instrumentation, SRT URL options and the Apple audio settings) took the single-threaded module
to 2675101 raw, 1024308 gzip and 768755 Brotli bytes and the threaded module to 2680578 raw, 1023083 gzip and 769663
Brotli bytes on the Linux job, so every pull request failed the size check while `main` itself was over the limits. Later
merges (SCTE-35 parsing, RTP packets) grew the modules further. The raw, gzip and Brotli limits were raised about 3% above
those measurements to leave room for the merges that were already queued; later reductions should lower them again.

The features merged on 13 and 14 December 2026 took the single-threaded module to 2813562 raw, 1080874 gzip and 808437
Brotli bytes and the threaded module to 2819327 raw, 1080109 gzip and 809224 Brotli bytes on the Linux job, so `main`
was again over its limits and every pull request that builds the modules failed the size check. The limits were raised
about 2% above those measurements.

| Build | Artefact | Linux CI measurement | Limit |
|---|---|---:|---:|
| Single-threaded | WASM raw | 2813562 | 2870000 |
| Single-threaded | WASM gzip | 1080874 | 1103000 |
| Threaded | WASM raw | 2819327 | 2876000 |
| Threaded | WASM gzip | 1080109 | 1103000 |
| Single-threaded | WASM Brotli | 808437 | 1000000 |
| Threaded | WASM Brotli | 809224 | 1000000 |

Compiled themes raised both Brotli limits from 826000 to 840000 bytes for a time, and the npm tarball limit from
5400000 to 5600000 bytes. A compiled theme holds its layouts and a variant for every context that a renderer reports,
so a player needs no runtime theme loader. About 10 KB of the Brotli growth of each module is the data of the three
official themes, and the rest is the code that reads it.

The Brotli limits are back at 826000 bytes, because the web bindings and every library that they link are now built
without [exception support](#exception-support). On macOS arm64 with Emscripten 6.0.13 this took the single-threaded
module to 816189 Brotli bytes and the threaded module from 839321 to 818121.

Decision 274 raised both Brotli limits to 840000 bytes again for PCM and Apple Lossless audio in MP4 and QuickTime files
(#2238). The PCM layout conversion, the ALAC configuration parser and the PCM sample entries in the shared demuxer add
about 5.4 KB to each module, which took the threaded module over 826000 bytes.

Both Brotli limits are 1000000 bytes for the rest of development, a temporary allowance under decision 267. They
come back to a measured budget before 1.0 (#2336).

The two source maps in the npm tarball retain source paths and line mappings. Removing their embedded source text
reduced the package size. The Linux x64 Wasm CI job enforces the 4,250,000-byte
[tarball limit](performance-budgets.md#web-sdk-tarball-size).

## Exception support

Umbra does not use C++ exceptions, and nothing in the web bindings catches one. One object built with JavaScript
exception handling makes Emscripten route calls through `invoke_*` wrappers, add landing pads to the callers and link
the exception-catching C++ runtime. Every library that `lux_web_bindings` links therefore calls
`lux_disable_exceptions`, and the bindings link with `-fignore-exceptions`, which overrides the `-fexceptions` of the
presets that the GoogleTest executables need. `-fno-exceptions` cannot be used at the link, because the vcpkg libraries
still hold `throw` expressions. `tools/wasm/size-report.mjs` fails a build whose symbol map names one of the wrappers.

The WASM job also publishes `wasm-startup-report`, which measures both bundles in headless Chromium.
Every pull request compares both release variants with its base. The debug build and conformance suites run
when the changed paths select WASM and the pull request targets `main` or carries `full-ci`. Each startup sample
uses a fresh browser context, a local HTTP server
with caching disabled and an `application/wasm` response. The builds are sampled in alternating order. The
report records five samples, their median and range for streaming instantiation and for the complete module
factory call. The latter excludes importing the JavaScript glue and includes the streaming operation.
Cross-origin isolation is enabled for both builds. To
reproduce the report after building both variants and installing the locked site dependencies and Chromium:

```sh
node tools/site/scripts/wasm-startup-report.mjs build build/wasm-startup-report
LUX_WASM_STARTUP_REPORT_DIR=build/wasm-startup-report node --test tools/site/scripts/wasm-startup-report.test.mjs
```

The pull request report also measures the checked-out base revision. It uses the same Chromium instance and
playback fixture for both revisions. Each revision serves its own SDK and bindings. If the exact tested and
base trees differ only in Markdown under `docs/`, `README.md` or `CONTRIBUTING.md`, an ordinary documentation
pull request measures the same bundles on both sides. Its timing deltas show variation between samples of the
same build. Both report artefacts include `revisions.json` with the pull request head, tested merge, base and
whether they shared bundles.
For each build and workload, the report measures the two revisions back to back and alternates which one
runs first. The artefact records both commit hashes, all samples, and the median and range for each metric.
Each change is the tested revision minus the base. To reproduce the comparison, pass a base checkout with
both release variants built under its `build/` directory.

```sh
node tools/site/scripts/wasm-startup-report.mjs build build/wasm-startup-report ../base
```

To measure timing variability on a host, run the paired workload with the same release bundles
and SDK files on both sides. The control alternates the two sides in the same order as the pull
request comparison. Its JSON and Markdown reports retain paired timing deltas for each build
and profile. Repeat the control and candidate measurements on the same host and compare the
observed ranges to see how much of a timing change the host can resolve.

```sh
node tools/site/scripts/wasm-startup-report.mjs build build/wasm-startup-control --control
LUX_WASM_STARTUP_EXPECT_CONTROL=1 LUX_WASM_STARTUP_REPORT_DIR=build/wasm-startup-control node --test tools/site/scripts/wasm-startup-report.test.mjs
```

The report also plays the checked-in VP9/Opus HLS fixture to completion through Lux and MSE. Each build has
five samples per profile, with a fresh context for each sample. Every profile plays the same 160 × 90
rendition and default English audio. The desktop, mobile and TV profiles vary the viewport and use
[Chromium CPU slowdown factors](https://chromedevtools.github.io/devtools-protocol/tot/Emulation/)
of 1, 4 and 6 respectively.

First-frame time runs from before importing the bindings through the first video frame callback. It includes
module creation, fixture requests and decoding. Heap sampling runs every 100 ms through playback and includes
endpoint samples. The report captures WASM linear memory capacity and
[used JavaScript heap for the page's V8 isolate](https://chromedevtools.github.io/devtools-protocol/tot/Runtime/).
WASM capacity can stay at its starting allocation for this fixture. The heap measurements exclude decoder,
MSE and worker memory.

The HLS fixture checks both builds against a 64 MiB WASM linear memory limit in each synthetic profile.
The four hosted Linux baseline runs used Chromium 159.0.8154.6. All 120 samples started at 64 MiB and
stayed there through playback. The ceiling catches growth during playback and increases in the starting
capacity. The check uses the largest sampled capacity across all five repetitions.
See the baseline runs [48995944524](https://github.com/LuisAhumadaMartens/Lux/actions/runs/48995944524),
[48964154432](https://github.com/LuisAhumadaMartens/Lux/actions/runs/48964154432),
[48930393584](https://github.com/LuisAhumadaMartens/Lux/actions/runs/48930393584), and
[48924307579](https://github.com/LuisAhumadaMartens/Lux/actions/runs/48924307579).

The same fixture checks both builds against a 4 MiB JavaScript heap limit in each synthetic profile,
using the largest sampled value across the five repetitions. Across 420 head and base samples in nine
hosted Linux x64 runs with Chromium 159.0.8154.6, the largest peak was 2,986,600 bytes in the threaded
mobile profile. The ceiling leaves 40% headroom for variation in page allocation and garbage collection.
The two largest peaks are in runs
[49011125010](https://github.com/LuisAhumadaMartens/Lux/actions/runs/49011125010) and
[49010237170](https://github.com/LuisAhumadaMartens/Lux/actions/runs/49010237170).

The Wasm CI job publishes the JSON and Markdown reports even when a build exceeds a limit. Both record
the measured peaks and limits for each profile and build of the tested revision. Include fresh hosted measurements
in any change to the workload or [budget file](../../tools/site/scripts/wasm-startup-report-budgets.json).

Timing measurements remain informational. In the nine hosted Linux runs used for heap calibration,
first-frame medians for the threaded TV profile ranged from 418 to 716 ms. In the five runs with a
paired base, the median paired deltas for that profile ranged from −31.1 to +15.8 ms.
Desktop, mobile, and TV device budgets
require reviewed workloads, measured baselines and uncertainty under [ADR-0021](../adr/0021-testing-strategy.md)
and [#263](https://github.com/LuisAhumadaMartens/Lux/issues/263). The byte limits in
[ADR-0034](../adr/0034-buffer-model-and-memory-budgets.md) apply to media buffering.

## Release optimisation experiments

The release presets use `-Oz` with SIMD and link-time optimisation (`-flto`) to keep the WebCodecs reference
player within the module size budgets. The flag applies to the Lux objects and the final link; the vcpkg
dependencies keep their release defaults.

Link-time optimisation was added when the threaded module outgrew its gzip limit
([#2779](https://github.com/LuisAhumadaMartens/Lux/issues/2779)). Measured on macOS arm64 with Emscripten
6.0.13 at commit `cf7ad0f0`:

| Module | Flag | Raw bytes | Gzip bytes | Brotli bytes |
|---|---|---:|---:|---:|
| Single-threaded | without | 2764010 | 1097923 | 847671 |
| Single-threaded | with | 2627054 | 1047869 | 816567 |
| Threaded | without | 2796628 | 1103535 | 849928 |
| Threaded | with | 2659413 | 1051269 | 819492 |

The JavaScript glue grows by about 450 gzip bytes and stays within its limits. All play-throughs of the
Chromium playback comparison below completed for the single-threaded module, with a lower median first-frame
time than the build without the flag in the desktop, mobile and TV profiles. An earlier `-O3 -flto` candidate
failed during playback, so repeat the browser tests after changing the optimisation level.

Using `-Oz` for the adaptive source reduced the threaded module from 837,608 to 824,616 Brotli
bytes on macOS arm64 with Emscripten 6.0.13. The threaded JavaScript glue measured 12,555 Brotli bytes
before and after the change.

An earlier build with `-Os` on the adaptive source measured 2,139,541 raw, 891,555 gzip and 699,840 Brotli
bytes for the single-threaded module on macOS arm64 with Emscripten 6.0.13. The threaded module measured
2,159,503, 895,092 and 703,386 bytes. The JavaScript glue measured 35,439 and 47,917 raw bytes respectively.

Release links also pass `-sBINARYEN_EXTRA_PASSES=--converge`, which repeats Binaryen's passes until the
module stops shrinking. It changes link time only. Measured on macOS arm64 with Emscripten 6.0.13 at commit
`41666899`, it took the single-threaded module from 838,460 to 834,753 Brotli bytes and the threaded module
from 842,043 to 838,645, which brought the threaded module back under its 840,000-byte limit.

The experiment below predates link-time optimisation in the preset. It rebuilt the single-threaded
`lux_web_bindings` target from an `-O3` baseline at `91e3932949b5` on macOS arm64 (Apple M5 Max) with Emscripten
6.0.13. Each candidate started from the same release configuration. The vcpkg dependencies kept their release
defaults.

- **Size optimisation.** Set both `CMAKE_C_FLAGS_RELEASE` and `CMAKE_CXX_FLAGS_RELEASE` to `-Oz -DNDEBUG`.
  The C++ release flags also apply at the final link.
- **Link-time optimisation.** Set the same flags to `-O3 -DNDEBUG -flto` for the Lux objects and final link.
- **Extra Binaryen pass.** Run the SDK's `wasm-opt -Oz` with `--enable-bulk-memory`,
  `--enable-multivalue`, `--enable-mutable-globals`, `--enable-nontrapping-float-to-int`,
  `--enable-reference-types`, `--enable-sign-ext` and `--enable-simd`. Pair the output with the original
  JavaScript glue. For this experiment, skip symbol attribution because the baseline symbol map refers to
  the original function indices. The broader `--all-features` option produced an import section that
  Node.js 26.13.0 rejected.
- **Filesystem off.** Set `CMAKE_EXE_LINKER_FLAGS_RELEASE` to `-sFILESYSTEM=0`, keeping the preset's
  common linker flags.

Use a separate CMake build directory for each candidate. Pass the contents of the `.wasm` and `.mjs` files
as buffers to `measure()` in `tools/wasm/size-report.mjs` to use the same gzip and Brotli settings as CI.
See the compiler and link flag definitions in the
[Emscripten optimisation guide](https://emscripten.org/docs/optimizing/Optimizing-Code.html).

```sh
cmake --preset wasm-release -B build/wasm-oz \
  '-DCMAKE_C_FLAGS_RELEASE=-Oz -DNDEBUG' \
  '-DCMAKE_CXX_FLAGS_RELEASE=-Oz -DNDEBUG'
cmake --build build/wasm-oz --target lux_web_bindings
```

| Build | WASM raw bytes | WASM gzip bytes | WASM Brotli bytes | Glue raw bytes | Glue gzip bytes | Glue Brotli bytes |
|---|---:|---:|---:|---:|---:|---:|
| Baseline | 2628483 | 985047 | 738147 | 44861 | 12638 | 11460 |
| `-Oz` | 1728685 | 716841 | 571053 | 43976 | 12413 | 11231 |
| LTO | 2809226 | 1002126 | 741246 | 46141 | 12873 | 11645 |
| Extra Binaryen pass | 2584487 | 982213 | 737913 | 44861 | 12638 | 11460 |
| Filesystem off | 2628458 | 985075 | 738415 | 44861 | 12638 | 11460 |

`-Oz` saves 167,094 Brotli bytes (22.6%) for the module. LTO exceeds the single-threaded limits for the
module and the glue. The extra Binaryen pass saves 43,996 raw bytes and 234 Brotli bytes. Turning off the
filesystem leaves the glue size unchanged and adds 268 Brotli bytes to the module.

The binding already uses a C ABI. Splitting TTML out of the core module remains unmeasured. The FFmpeg
add-on has its own scope and budget in #358.

### Run-time type information and number formatting

Release WebAssembly builds compile with `-fno-rtti`, and no code that they link formats a `double` with
`std::to_chars`. Both rules hold the module about 80 KB smaller after gzip.

| Module | Raw bytes before | Raw bytes after | Gzip bytes before | Gzip bytes after | Brotli bytes before | Brotli bytes after |
|---|---:|---:|---:|---:|---:|---:|
| `wasm-release` | 2736963 | 2476826 | 1096176 | 1012384 | 863765 | 794531 |
| `wasm-threaded` | 2771915 | 2506220 | 1100569 | 1019568 | 865053 | 800200 |

- Without run-time type information a release build rejects `dynamic_cast` and `typeid`. An interface that a
  caller has to discover offers a virtual query, as described in the [port contract](port-contract.md).
- libc++ links its fixed and precise conversion tables, about 115 KB before compression, when any code
  formats a `double` with `std::to_chars`, in any format and with or without a precision. Use
  `umbra/base/number_format.h`, whose functions write the same text from exact integer arithmetic. A new
  caller of `std::to_chars` for a floating-point value brings the tables back.

### Chromium playback comparison

Each comparison used five fresh Chromium 159.0.8154.6 contexts per build for streaming instantiation and
five per build and profile for HLS playback. The baseline and candidate alternated across rounds. To pair the
two single-threaded builds, give the existing report tool a directory with the baseline in its
`wasm-release` slot and the candidate in its `wasm-threaded` slot. The report labels come from those slots.

For example, after building the baseline and the `-Oz` candidate:

```sh
mkdir -p build/compare-oz
ln -s ../wasm-release build/compare-oz/wasm-release
ln -s ../wasm-oz build/compare-oz/wasm-threaded
node tools/site/scripts/wasm-startup-report.mjs build/compare-oz build/compare-oz/report
```

Each timing cell shows the median in milliseconds for the paired baseline and candidate, in that order.

| Candidate | Module factory | Desktop first frame | Mobile first frame | TV first frame |
|---|---:|---:|---:|---:|
| `-Oz` | 5.6 / 5.4 | 80.5 / 63.6 | 189.4 / 158.3 | 281.2 / 248.5 |
| Extra Binaryen pass | 11.1 / 10.4 | 96.1 / 82.1 | 266.8 / 251.8 | 299.4 / 331.1 |
| Filesystem off | 6.4 / 6.5 | 79.9 / 80.1 | 205.2 / 204.6 | 265.9 / 281.9 |

All 30 play-throughs completed for each comparison in the table. The sampled WASM heap held at its
64 MiB starting allocation. The LTO build instantiated, then failed on the first desktop playback sample
with `LUX-8003` and a type error at the JavaScript boundary on both attempts.

`-Oz` had a lower median first-frame time in all three profiles in its paired run. This fixture plays two
seconds of low-resolution HLS through browser MSE from a loopback server. Sustained playback on
higher-resolution streams and measurements on physical devices remain open before changing the release
preset.

## Cross-browser playback results

The web conformance workflow uploads `mse-desktop-results` and `mse-android-results`. Each contains one
JSON file per browser tested, with the browser version and the tested commit, workflow run, and attempt.
Results cover playback through the real Media Source Extensions path after a trusted user gesture.
The four fixtures exercise H.264 and AAC in progressive MP4, HLS with MPEG-TS, HLS with fragmented MP4,
and DASH. The Android workflow runs on an emulator. The Playwright WebKit result applies to its bundled
browser. The Safari result comes from the Safari installed on the macOS runner, driven through `safaridriver`.

A fixture records `passed` after its playback assertions and browser page cleanup complete. It records
`failed` if an assertion or cleanup fails and `not-run` if the test never starts, for example after a
browser launch failure. The workflow uploads available results even when a test fails. Playback
failures retain Playwright traces with screenshots and DOM snapshots in `mse-desktop-traces` or
`mse-android-traces`.

When a playback wait times out, the failure message also prints the state of the media element, the Lux
player, each `MediaSource` and `SourceBuffer`, and a log of their events. A one-second heartbeat in the
log counts the animation frames, so a gap between heartbeats shows that the page's main thread stalled.

Set `LUX_MSE_RESULT_DIR` with an explicit `LUX_BROWSER` when running
`tools/site/scripts/player-element-engine.browser.test.mjs` locally to write the same report.
Reviewed hosted reports supply the fixture links in the [compatibility matrix](../compatibility.md).

### Build parity

The same four fixtures run under each loader configuration on every browser in the workflow.

| Page | `engine.threading` | Expected build |
| --- | --- | --- |
| Unisolated | `auto` | Single-threaded |
| Cross-origin isolated | `single` | Single-threaded |
| Cross-origin isolated | `auto` | Threaded |
| Unisolated | `threaded` | Single-threaded |

The fixture server sends the isolation headers on the isolated page and threaded engine assets.
Each test checks the page's isolation status, which variant the loader selects, and whether the
instantiated Wasm heap uses shared memory. Both builds must pass the same playback assertions. The
`mse-desktop-wasm-parity` and `mse-android-wasm-parity` artefacts record each fixture's outcome by browser
and configuration, including failures. The unisolated `auto` configuration supplies the existing
compatibility reports.
Each job's summary page shows the pass rate of each build and lists any fixture whose outcome differs between the
single-threaded and threaded builds, from `tools/compatibility/parity.py`.

To reproduce locally, build `lux_web_bindings` in the `wasm-release` and `wasm-threaded` presets and run
`player-element-engine.browser.test.mjs` with `LUX_TEST_WASM_BINDINGS=1`, `LUX_MSE_WASM_PARITY=1` and
an explicit `LUX_BROWSER`. Set `LUX_MSE_PARITY_RESULT_DIR` to write the parity report.

Dispatch `web-conformance.yml` with `threaded_failure_drill=true` to return HTTP 404 for the
progressive MP4 in the isolated `auto` case. The threaded progressive test should fail while its
single-threaded counterparts and the three other threaded fixtures pass. The workflow uploads parity
reports and traces. Its deliberate failure keeps the drill out of the compatibility reports.

### Cross-browser failure traces

Dispatch `web-conformance.yml` with `failure_drill=true` to check trace collection. The fixture server
returns HTTP 404 for the progressive MP4, and each browser's normal playback test fails. Each job
checks the progressive fixture's diagnostics for every browser it runs. The expected outcome is a
failed workflow with six Playwright trace archives and a Safari screenshot and JSON evidence captured
through WebDriver. The drill skips compatibility result uploads.

## Binding memory check

`web/bindings.wasm.test.mjs` runs against the production module, which exports `_mallinfo` for it. After a warm-up
of 50 player lifecycles, it records the bytes in use and the size of the WASM heap. It then creates and disposes 500
players, each with a text track, a track enumeration, statistics reads and an active-cue read. The test fails when
the bytes in use rise by more than 1 KiB of allocator slack, when the heap grows, or when a player instance stays
registered. A control step first holds one player open and requires the measurement to rise, then requires it to
fall back after `dispose()`, so a measurement that cannot see a leak fails the test too.
