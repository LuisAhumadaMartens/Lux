# Performance budgets

`perf/budgets.yaml` is the single list of what fast enough means for Lux. Each budget names a metric, the device class
it is measured on, an owner, a measured baseline and, when something enforces it, a limit. The file is written in the
small YAML subset that `tools/conformance/yaml_subset.py` reads, with integer values only, so that the validator needs
no third-party package. `tools/perf/budgets.py` validates it, collects measurements and compares them with the limits.

## What a budget records

| Field | Meaning |
|---|---|
| `id`, `title` | A stable identifier and a sentence that says what is measured |
| `platform`, `device_class` | Where it is measured; `device_classes` at the top of the file describes each class |
| `metric`, `unit` | One of the metrics in the table below, in `bytes`, `ns`, `ms`, `count`, `permille` or `percent` |
| `owner` | A GitHub login listed in `.github/CODEOWNERS`; the owner reviews every change to the limit |
| `status` | `measured` has a baseline; `pending` has none and says why in `reason` |
| `gate` | `ci` is enforced by a named file in `enforced_by`; `device` is checked against a run on the device class; `report` records a baseline and is compared pairwise elsewhere |
| `source` | Where a measurement comes from, for example `benchmark:hls_parser_benchmark:ParsePlaylist/10000` or `file-size:antumbra/apps/lux-cli/lux-cli` |
| `baseline`, `baselined` | The measured value and the date it was taken |
| `limit` | The value above which the check fails; never below the baseline |

The metrics are time to first frame (`ttff`), `seek-latency`, `rebuffer-ratio`, `dropped-frames`, `cpu`, `gpu`,
`memory`, `peak-memory`, `package-size`, `startup`, `microbenchmark` and `parser-instructions`. The validator fails when a metric has no budget
at all, so a metric cannot silently drop out of the file.

## What is measured today

| Area | Budgets | Gate |
|---|---|---|
| WASM module and loader size, raw, gzip and Brotli, single-threaded and threaded builds | twelve | `ci`, through `tools/wasm/size-report.mjs` |
| Compressed npm tarball of the web SDK, including both WASM variants | one | `ci`, in the existing web SDK pack step |
| Compressed XCFramework release archive with all Apple slices | one | `ci`, in the Apple release dry run |
| Uncompressed C++ install tree on Linux x64 | one | `ci`, in the Linux GCC release job |
| Release AAR of the Android core module, with the native libraries of every ABI | one | `ci`, in the Android packages workflow |
| WASM linear memory and JavaScript heap while playing the HLS fixture | four | `ci`, through `tools/site/scripts/wasm-startup-report.mjs` |
| WASM compile time and time to first frame on the desktop, mobile and TV browser profiles | four | `report`; the pull request report compares each change with its base |
| Microbenchmarks for HLS and DASH parsing, demuxing, WebVTT and TTML, ABR, settings and ClearKey decryption | twelve | `device` |
| Building the default icon atlas and redrawing a 24-curve icon part | two | `device` |
| Activating each embedded theme with its icon atlas on the reference Mac | three | `device` |
| Instructions executed to open each embedded theme and rasterise its icons | three | `ci`, in the parser instruction job |
| Instructions executed by the HLS and DASH manifest parsers, the MP4 and transport stream demuxers and the WebVTT and TTML parsers | eight | `ci`, in the parser instruction job |
| Size of the `lux-cli` executable on macOS | one | `device` |
| Time from `load()` to the first presented frame of a VOD clip on the reference Mac, cold and warm | two | `device` |
| Time from `load()` to the first presented frame of a live HLS stream on the reference Mac, cold and warm | two | `device` |
| Dropped frames per minute, steady-state CPU and resident memory, and peak memory while playing the generated 1080p60 and 2160p30 profiles on the reference Mac | five | `device` |
| Average time from `seeking` to `seeked` over ten seeks of the generated 1080p60 profile on the reference Mac | one | `device` |
| Stalled time as a share of playing time while the generated 1080p60 profile streams over a shaped local link on the reference Mac | one | `device` |
| GPU time that ambient fill adds to a 60 Hz frame in a 1080p and a 2160p box on the reference Mac, unfiltered and filtered | four | `device` |
| Share of the time the GPU is busy while the Metal presenter shows 1080p60 video on the reference Mac | one | `device` |

The limits of the WASM budgets are the checked-in values in `tools/wasm/size-budgets.json` and
`tools/site/scripts/wasm-startup-report-budgets.json`. The validator fails when the two disagree, so there is one
number to change and the budget file cannot drift from what CI enforces. The microbenchmark limits are twice the
baseline, because the baselines come from a shared machine whose load was above ten; the dedicated device runs of D-31
will tighten them once a quiet baseline exists.

The Wasm size command's regression test seeds growth in each module and loader for both build variants.
It checks that files exactly at their limits pass and that growth fails the command with diagnostics for raw size
and both compressed sizes. The budget catalogue tests require one measured entry for every enforced size limit.
The gzip baselines and raw loader baselines come from the `wasm-size-report` artefact in the
[22 December 2026 Linux CI run](https://github.com/LuisAhumadaMartens/Lux/actions/runs/51088749357).

Everything else is `pending`: the device metrics on Android, Google TV, iOS, tvOS and Windows. Each pending budget
states what is missing.

## Running the checks

Validate the file, which also runs as the `perf_budgets_unit` test:

```sh
python3 tools/perf/budgets.py validate
```

Collect the measurements for the `device` gate from a release build, then compare them with the limits:

```sh
cmake --preset release
cmake --build --preset release --target theme_activation_benchmark hls_parser_benchmark dash_mpd_parser_benchmark \
  demux_benchmark text_parser_benchmark abr_policy_benchmark settings_lookup_benchmark clear_key_decryption_benchmark \
  ambient_gpu_benchmark playback_gpu_benchmark icon_atlas_benchmark theme_animation_benchmark lux-cli
python3 tools/perf/budgets.py collect all --build-dir build/release --output build/release/perf-values.json
python3 tools/perf/budgets.py check --gate device --results build/release/perf-values.json
```

`collect benchmarks` runs each benchmark executable with five repetitions and records the median CPU time in
nanoseconds, so a noisy repetition does not decide the result. `collect sizes` records the size of each named file in
the build directory. `collect first-frame`, `collect live-first-frame`, `collect playback-profile`,
`collect seek-latency` and `collect rebuffer` run the release `lux-cli` (see below). `collect gpu-time` runs the two
macOS GPU benchmarks, so both belong in the build command above on that platform. `check` prints every budget whose
measurement exceeds its limit and exits with 1; it exits with 2 when a file cannot be read.
A measurement that is missing fails the check unless `--allow-missing` is given.

### Web SDK tarball size

The Wasm CI job checks the compressed `@lux.cat/player` tarball returned by `npm pack` before it runs the
installed SDK tests. The two source maps retain source paths and line mappings. Omitting their embedded source text
reduces the package size. The 4,250,000-byte limit allows about 6.1% growth over the 4,005,323-byte
[Linux x64 CI measurement](https://github.com/LuisAhumadaMartens/Lux/actions/runs/52057380178).

```sh
tarball="$(node tools/web/pack-sdk.mjs build build/web-sdk)"
python3 tools/perf/budgets.py check-artifact-size size-web-npm-tarball "$tarball"
```

### XCFramework archive size

The Apple packages workflow checks `Lux.xcframework.zip` before uploading the release dry run. The archive contains
the four iOS and tvOS device and simulator slices plus the licence notices. Three hosted main builds produced archives
of 11,773,663, 11,773,718, and 11,773,804 bytes. The largest archive sets the baseline. The 12,400,000-byte limit
allows about 5.3% growth over that baseline. See the hosted runs
[50737325765](https://github.com/LuisAhumadaMartens/Lux/actions/runs/50737325765),
[50695643236](https://github.com/LuisAhumadaMartens/Lux/actions/runs/50695643236), and
[50769092709](https://github.com/LuisAhumadaMartens/Lux/actions/runs/50769092709).

```sh
python3 tools/perf/budgets.py check-artifact-size size-apple-xcframework build/apple/package/Lux.xcframework.zip
```

### Linux install tree size

The Linux x64 GCC release job installs Lux into a fresh staging directory and sums the logical sizes of its regular
files in bytes. It counts libraries, headers and CMake package files. The job publishes `linux-install-size.json` in
the `reports-linux-gcc` artefact and checks it after the release tests.
The regression test uses these same two commands on an install tree at the limit and after adding one byte.

The baseline of 23,556,170 bytes comes from
[hosted run 51327185175](https://github.com/LuisAhumadaMartens/Lux/actions/runs/51327185175). The tree grows with
each feature: [an earlier main run](https://github.com/LuisAhumadaMartens/Lux/actions/runs/51180079087) produced
20,965,826 bytes. The 30,000,000-byte limit therefore allows about 27% over the baseline. The release job runs on
`main` and on full CI runs, not on every pull request, so this gate reports growth after a merge.

```sh
python3 tools/perf/budgets.py measure-install-size "$prefix" --output linux-install-size.json
python3 tools/perf/budgets.py check --gate ci --source install-size --results linux-install-size.json
```

### Android AAR size

The Android packages workflow checks `lux-core-release.aar`, which holds the native libraries of every ABI. The
Compose and IMA modules are not budgeted while they hold no code. The baseline of 1,333,033 bytes comes from a main
build at `01a4ff32`. The original limit of 3,400,000 bytes was set higher than usual because the JNI bindings
([#182](https://github.com/LuisAhumadaMartens/Lux/issues/182)) link the player core into the library: builds of that
work measured between 2,744,653 and 2,794,062 bytes. Once it is on `main`, the baseline should move to the new size.
The bindings for tracks, cues, ad breaks and timed metadata keep more of the core alive. With the release libraries
[built for size](android-packaging.md#build-settings) they measured
[3,197,224 bytes](https://github.com/LuisAhumadaMartens/Lux/actions/runs/51512394442), against 3,543,249 bytes
without.
The limit was then raised to 5,000,000 bytes: `main` measured 3,484,010 bytes once the JNI bindings, the compiled
themes and the Android UI bindings landed, and the Android Penumbra port
([#2055](https://github.com/LuisAhumadaMartens/Lux/pull/2055)) measured 4,881,789 bytes.
Later builds with that port measured
[5,073,959 bytes](https://github.com/LuisAhumadaMartens/Lux/actions/runs/52611777298) in the `android-aar` job, so the limit is now
temporarily 6,000,000 bytes. [#2797](https://github.com/LuisAhumadaMartens/Lux/issues/2797) tracks measuring and
shrinking the library before 1.0.

```sh
python3 tools/perf/budgets.py check-artifact-size size-android-aar \
  antumbra/android/core/build/outputs/aar/lux-core-release.aar
```

### Embedded theme activation

The limit comes from
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md): activating an embedded
theme takes at most 4 ms on the desktop, including the icon atlas. `theme_activation_benchmark` covers the processor
work of a first activation on a display at twice the standard density, for each of `daylight`, `comet` and `laser`: it
reads the embedded themes, opens the compiled one, selects the desktop layout, resolves the style, decodes the
animations for both motion preferences and draws the atlas, with its animation cells, at four pixels per unit. It does
not include the upload of the atlas to the GPU. On 2026-12-25, with a load average above 300 on the reference Mac, the
median processor time for the three since-retired themes was between 1.1 and 1.4 ms. Daylight, Comet and Laser have not
been remeasured.

The benchmark repeats the steps of `DesktopUi::SetTheme`, which needs a window presenter, so work added to theme
activation has to be added to the benchmark too.

ADR-0069 also allows one 60 Hz frame under the low-memory profile. That profile does no less work during activation.
The historical desktop figures are well inside the frame, but activation has not been measured on a constrained device.

Scheduled and manually dispatched macOS CI checks the 4 ms limit against the median CPU time of five Release
benchmark repetitions for each theme. The job summary records the processor and all three results. The macOS
reports artefact includes `theme-activation-{daylight,comet,laser}-budget.json` with the measurements, including
when a theme exceeds the limit.

`embedded_theme_benchmark` also gates the portable part of the same work by instruction count. It opens each
embedded theme, decodes its animations and rasterises every one of its icons at the atlas size without the
desktop port. The [parser instruction job](#parser-instruction-counts) runs it when a theme changes.
On 2027-01-01, the CI baselines were measured at 37,318,786 instructions for Daylight, 37,323,388 for Comet and
37,320,389 for Laser. Each has a 41,000,000-instruction limit to account for the larger official-theme icon atlases;
the separate 4 ms desktop activation limit is unchanged.

### Web theme switching

[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md) budgets 1 ms to
apply 400 theme properties. The themed-player browser test uses the built engine and measures 50 switches
between two colour palettes, including style recomputation for 200 elements after each switch. Scheduled and
manually dispatched CI runs enforce the 1 ms mean in headless Chromium. Other runs use the existing 8 ms
smoke threshold. Set `LUX_THEME_SWITCH_STRICT=1` when running the themed-player suite locally to check the
same budget.

### Icon atlas

The two limits come from the desktop budgets of
[ADR-0069](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md), not from twice the
baseline: activating an embedded theme takes at most 4 ms with its icon atlas, and animation at most 0.5 ms of
processor time a frame. Both benchmarks use four pixels per unit, the atlas of a display at twice the standard
density. `icon_atlas_benchmark` also reports two and eight pixels per unit. On 2026-12-24, with a load average of about
8 on the reference Mac, the atlas took 296, 668 and 1975 microseconds and the redraw 113, 231 and 474 microseconds at
two, four and eight pixels per unit. Before stroked lines formed single rings, the same redraw took 896, 2784 and 6860
microseconds. With a load average near 40 the redraw at eight pixels per unit exceeded 0.5 ms.

The atlas budget covers the rasterising share of activation. `ActivateDefaultTheme` also resolves the `daylight`
theme from its folder files through `ThemeResolver`, as a theme loaded at run time would. For the since-retired
original default, it measured between 4.1 and 5.9 ms from run to run, mostly spent creating the resolver. Daylight has
not been remeasured. That path can exceed 4 ms, and no budget gates it: an embedded theme is meant to arrive already
resolved, and the [embedded theme activation](#embedded-theme-activation) budgets cover that path.

### Theme animation

The limit is the same 0.5 ms of processor time a frame. `theme_animation_benchmark` animates twelve icons with the
`laser` theme at four pixels per unit. `MorphTwelveIcons` is the budgeted case: each icon plays the fullscreen morph and
is posed and rasterised again. `MoveTwelveIcons` scales the icons without rasterising them. For the since-retired theme
previously used by this benchmark, moving took 6 microseconds. On 2026-12-24, with a load average between 30 and 50 on
the reference Mac, the morphing frame took 452 to 455 microseconds. It took about 630 microseconds before the
rasteriser's byte conversion and solid compositing loops could be vectorised. Laser has not been remeasured.

Scheduled and manually dispatched macOS CI applies the same limit to the median CPU time of five Release benchmark
repetitions. The job summary records the processor and result. The macOS reports artefact includes
`theme-animation-budget.json`, including when the measured time exceeds the limit. To run this check on its own:

```sh
cmake --build --preset release --target theme_animation_benchmark
python3 tools/perf/budgets.py check-benchmark bench-theme-animation-morph \
  --build-dir build/release --output build/release/theme-animation-budget.json
```

### Time to first frame

A `first-frame:<cold|warm>:<fixture>` source measures the interval between the `loadstart` record and the first
`video_presented` record in the evidence log of `lux-cli --headless --evidence`, so it covers opening the source,
probing, decoder start-up and the first frame reaching the video output. The fixture is a path in the repository.
`collect first-frame` launches a fresh `lux-cli` process six times for each fixture. The first launch is the cold
sample. The median of the other five is the warm sample. A fresh process always starts with empty player, decoder and
settings state; cold and warm differ only in what the operating system already holds, such as the page cache and
loaded libraries. The page cache of macOS cannot be purged without administrator rights, so a cold sample is not a
boot-time start. The VOD budgets use the checked-in `h264_high_bframes.mp4` clip, a 2 second H.264 stream, and the
headless null video output, so they exclude the presenter and the window. Their limits are twice the baseline, like the
microbenchmark limits, because the Mac is shared.

A `live-first-frame:<cold|warm>` source measures the same interval for a live stream. `tools/perf/live_start.py` starts
the local origin of the [live frame latency check](live-latency.md#tests): `ffmpeg` with `libx264` publishes a 320 by 192,
30 frame-per-second H.264 and AAC stream in real time as two second HLS segments, seven to a playlist, and a loopback
server delivers them. Collection starts once four segments exist. One origin serves all six launches, a scenario ends
each launch one second after `playing`, and cold and warm are taken from the launches as above. The loopback link adds
no network latency, so the budget covers the playlist and segment requests, probing, joining at the live position and
decoder start-up, not the distance to an origin.

The live baselines, 89 ms cold and 88 ms warm, are the medians of five collections made while the Mac's load average
was between 31 and 44. The VOD clip, collected alternately with them, took 84 to 112 ms against its recorded 30 ms, so
a quiet machine is expected to start both faster. Lower the live limits when a quiet baseline exists.

The `average_initial_startup_time_s` value of `lux-cli --stats` is not used for these budgets. The player measures it
from the `play()` request to the first time playback is running, and `lux-cli` calls `play()` once the metadata has
loaded, so the value leaves out opening and probing the source and a local clip reports under one millisecond.

The unit tests seed a regression of one unit above the limit into every gated budget of the checked-in file in turn and
require that exactly that budget fails. This covers each source kind: benchmark time, instruction count, file size, WASM
size, WASM linear memory and JavaScript heap.

### Parser instruction counts

A `callgrind:<executable>:<benchmark>` source counts the instructions that one iteration of a Google Benchmark case
executes under [Valgrind's Callgrind](https://valgrind.org/docs/manual/cl-manual.html). The count does not depend on
how busy the machine is, so a shared runner can gate it. `collect instructions` runs the case twice, with one iteration
and with eleven, and divides the difference by ten. Start-up, the construction of the input and the first, cold
iteration appear in both runs and cancel out. The run fails if the benchmark did not perform exactly the requested
number of iterations. Callgrind follows child processes, because on Linux a Google Benchmark executable restarts itself
to turn off address space layout randomisation, and the work would otherwise happen outside Valgrind.

The CI job **Gate parser instruction counts** builds the four parser benchmarks and `embedded_theme_benchmark` with
GCC 15 in the `release` preset with `LUX_PORT=none`. It runs for a pull request that changes the engine, the port interface or protocol helpers, the
parser benchmarks, a theme or the theme tests, a settings or error schema, the build configuration or the budget tools, without the `full-ci` label,
and on every push to `main`. It fails when a count exceeds its limit or is missing, and publishes the counts in the
`parser-instructions` artefact.

Each limit is about ten per cent above its baseline. The baselines come from
[a run on `ubuntu-26.04`](https://github.com/LuisAhumadaMartens/Lux/actions/runs/51297791228) with GCC 15.2.0 and
Valgrind 3.26.0. A change of compiler, standard library or C library on the runner
image can move a count without a change to Lux. To set new values, take the counts from the job's summary, and say in
the pull request why they moved.

The same commands run on a Linux machine that has Valgrind installed. A count from a different toolchain is not
comparable with the checked-in baselines.

```sh
cmake --preset release -DLUX_PORT=none
cmake --build --preset release --target hls_parser_benchmark dash_mpd_parser_benchmark demux_benchmark \
  text_parser_benchmark embedded_theme_benchmark
python3 tools/perf/budgets.py collect instructions --build-dir build/release --output build/release/instructions.json
python3 tools/perf/budgets.py check --gate ci --source callgrind --results build/release/instructions.json
```

### Playback profiles

A `playback-profile:<profile>:<measure>` source plays a generated clip to the end with
`lux-cli --headless --stats` and reports one measure of that run. The profiles are `1080p60` and `2160p30`. Each is a
20 second H.264 High clip that `ffmpeg` generates from `testsrc2` with seeded temporal noise, at 8 Mbit/s and 25 Mbit/s
respectively. `tools/perf/playback_profile.py` builds the clip once into the fixture directory (`--fixture-dir`, by
default `perf-fixtures` in the build directory) and reuses it, so the device needs `ffmpeg` with `libx264` for the first
run only. The repository does not carry the clips because they are 20 MB and 57 MB.

The measures are:

| Measure | Unit | How it is taken |
|---|---|---|
| `dropped-frames` | `count` | `dropped_frames` from `--stats`, scaled to one minute of media and rounded up |
| `cpu` | `percent` | user plus system CPU seconds of the process from `wait4`, divided by the clip duration; 100 is one core |
| `memory` | `bytes` | median resident set size, polled with `ps` every 250 ms, after the first quarter of the run |
| `peak-memory` | `bytes` | `ru_maxrss` of the process from `wait4` |

`collect playback-profile` runs each profile three times (`--profile-runs`) and records the median of each measure, so
one disturbed run does not decide the result. A dropped-frames baseline may be zero, which every other metric forbids,
because a clean run drops nothing; its limit is a positive rate. These runs have no window, so GPU use has its own
[benchmark](#gpu-use-during-playback). The profiles play from a local
file, so they say nothing about rebuffering; the [rebuffer ratio](#rebuffer-ratio) run covers that.

The clips use the headless null video output, as the first-frame budgets do, so the numbers cover demuxing, decoding and
the player pipeline but not the window, the presenter or the compositor. Decoding is in software until desktop hardware
decoding (#341) lands, so the CPU and memory baselines will fall when it does; lower the limits then.

### Seek latency

A `seek-latency:<profile>:<average|max>` source seeks through a generated profile clip with
`lux-cli --headless --stats --scenario` and reports `average_seek_latency_ms` or `max_seek_latency_ms`, the wall-clock
time from the `seeking` event to the matching `seeked` event. The scenario comes from
`tools/evidence/make_seek_scenario.py` with seed 1: ten accurate seeks to pseudo-random positions in the first 15
seconds of the clip, 500 ms apart, then `quit`. The same seed gives the same positions on every device, and the 500 ms
wait leaves each seek time to finish before the next one starts, so no seek is merged into a pending one. The run fails
if `seek_count` is not ten. The clip is the one the playback profiles use, built by `tools/perf/playback_profile.py`, and
`collect seek-latency` runs each profile three times (`--profile-runs`) and records the median. The clip has 2 second
groups of pictures, so a seek decodes from the previous keyframe. The null video output is used, so the
statistic covers the player pipeline up to the point where the data at the new position can be shown, not the
presenter or the display. The limit is twice the baseline.

### Rebuffer ratio

A `rebuffer:<profile>:<percent>` source streams the generated profile clip to `lux-cli --headless --stats` over HTTP from
a local server whose link is slower than the clip, and reports `average_stalled_time_percentage` in permille. The
percentage in the source is the link rate as a share of the clip's average bitrate, so `rebuffer:1080p60:80` serves the
8 Mbit/s clip at 6.4 Mbit/s. The server is `tools/perf/shaped_network.py`: it answers byte-range requests like an
ordinary origin and sends every response chunk through one shared pacer, so concurrent requests divide the link between
them and an idle link banks no credit. The run fails if the clip did not play to its end, if a statistic is missing, or if
the player never stalled, because a run that never stalled was not limited by the link. `collect rebuffer` runs three
times (`--profile-runs`) and records the median, rounded and never below one permille.

The ratio is stalled time over playing time, not over the whole session, so a link at 80 percent of the bitrate reads
well above 500 permille: the player waits for its restart threshold on every stall. The budget catches a change in how
the player buffers, restarts or reports stalls; it is not a quality score. The loopback link has no latency and no loss,
and the clip is a single progressive file with no ladder to step down, so adaptive behaviour is not covered.
The limit is twice the baseline.

### Ambient fill GPU time

A `gpu-time:<executable>:<benchmark>` source runs a Google Benchmark that reports the counter `added_gpu_ns` and records
that counter, in nanoseconds. `ambient_gpu_benchmark`, built on macOS only, presents a letterboxed picture at
60 frames per second through the Metal presenter, once with solid fill and once with ambient fill, and takes the GPU
time of each command buffer from Metal. The counter is the 95th percentile with ambient fill less the median with solid
fill, and the run also prints both medians. `AmbientFillGpuTime` measures the unfiltered copy and
`AmbientFilterGpuTime` adds a 25% blur and eight colour operations. Ambient filtering runs when the copy is
sampled, ten times a second, which is one frame in six and therefore inside the 95th percentile.
`AmbientAndGlassGpuTime` applies the same filter stack to the fill and to a dock that spans three quarters
of the target width and one sixth of its height. The dock straddles the picture and the lower letterbox,
so the backdrop samples both. This case measures the joint cost over the solid frame before any overlay
draws. It checks the presenter's picture sample count to detect a glass fallback. All three cases fail if
the ambient fill was never drawn. The limit is the whole GPU
budget of [ADR-0070](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md),
10% of a 60 Hz frame or 1.7 ms. The measured time rises with other GPU work on a shared Mac.

```sh
cmake --preset release
cmake --build --preset release --target ambient_gpu_benchmark
python3 tools/perf/budgets.py collect gpu-time --build-dir build/release --output build/release/gpu-time.json
python3 tools/perf/budgets.py check --gate device --source gpu-time --results build/release/gpu-time.json
```

### GPU use during playback

A `gpu-use:<executable>:<benchmark>` source runs a Google Benchmark that reports the counter `gpu_busy_permille`: the
GPU time of the presented frames as a share of the time they cover, in thousandths. `playback_gpu_benchmark`, built on
macOS only, presents 1920x1080 NV12 Core Video frames, the kind the hardware decoder hands over, at 60 frames per second
for ten seconds through the Metal presenter into an offscreen 1080p target. Metal reports the GPU time of each command
buffer; the first half second is left out. The benchmark fails if the picture was never drawn.

The figure covers the presenter's work on the video. It leaves out the controls and captions drawn over it, the system
compositor, and any scaling up to a larger window. Video decoding runs on the media engine, not on the GPU. Five runs on
the reference Mac, at a load average near 28, read 6.7 to 6.9, so the baseline is 7 and the limit twice that.

```sh
cmake --preset release
cmake --build --preset release --target playback_gpu_benchmark
python3 tools/perf/budgets.py collect gpu-time --build-dir build/release --output build/release/gpu-time.json
python3 tools/perf/budgets.py check --gate device --source gpu-use --results build/release/gpu-time.json
```

`collect gpu-time` also runs `ambient_gpu_benchmark`, so build that target too.

A per-process reading of the GPU counter in the macOS I/O Registry was tried on `lux-cli` in a window first and
rejected: during the same playback it read anything from 9% to 99% while the system reported an idle GPU.

## Changing a budget

A new budget starts as `pending` with a reason, or as `measured` with a baseline taken on the stated device class and
the date. Raise a limit only in a pull request that says why the cost is worth it, and have the owner approve it.
Lowering a limit after an improvement is always welcome. A device that is not provisioned yet keeps its budgets
`pending`; do not copy a number from another device class.
