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
`memory`, `peak-memory`, `package-size`, `startup` and `microbenchmark`. The validator fails when a metric has no budget
at all, so a metric cannot silently drop out of the file.

## What is measured today

| Area | Budgets | Gate |
|---|---|---|
| WASM module and loader size, raw and Brotli, single-threaded and threaded builds | six | `ci`, through `tools/wasm/size-report.mjs` |
| WASM linear memory and JavaScript heap while playing the HLS fixture | four | `ci`, through `tools/site/scripts/wasm-startup-report.mjs` |
| WASM compile time and time to first frame on the desktop, mobile and TV browser profiles | four | `report`; the pull request report compares each change with its base |
| Microbenchmarks for HLS and DASH parsing, demuxing, WebVTT and TTML, ABR and settings | ten | `device` |
| Size of the `lux-cli` executable on macOS | one | `device` |
| Time from `load()` to the first presented frame of a VOD clip on the reference Mac, cold and warm | two | `device` |

The limits of the WASM budgets are the checked-in values in `tools/wasm/size-budgets.json` and
`tools/site/scripts/wasm-startup-report-budgets.json`. The validator fails when the two disagree, so there is one
number to change and the budget file cannot drift from what CI enforces. The microbenchmark limits are twice the
baseline, because the baselines come from a shared machine whose load was above ten; the dedicated device runs of D-31
will tighten them once a quiet baseline exists.

Everything else is `pending`: time to first frame of a live stream, seek latency, rebuffer ratio, dropped frames, CPU,
GPU and memory on the desktop, the same three device metrics on Android, Google TV, iOS, tvOS and Windows, and the package sizes of the
Linux install tree, the npm tarball, the AAR and the XCFramework. Each pending budget states what is missing. None of
them has a baseline yet, and none is gated.

## Running the checks

Validate the file, which also runs as the `perf_budgets_unit` test:

```sh
python3 tools/perf/budgets.py validate
```

Collect the measurements for the `device` gate from a release build, then compare them with the limits:

```sh
cmake --preset release
cmake --build --preset release --target hls_parser_benchmark dash_mpd_parser_benchmark demux_benchmark \
  text_parser_benchmark abr_policy_benchmark settings_lookup_benchmark lux-cli
python3 tools/perf/budgets.py collect all --build-dir build/release --output build/release/perf-values.json
python3 tools/perf/budgets.py check --gate device --results build/release/perf-values.json
```

`collect benchmarks` runs each benchmark executable with five repetitions and records the median CPU time in
nanoseconds, so a noisy repetition does not decide the result. `collect sizes` records the size of each named file in
the build directory. `collect first-frame` runs the release `lux-cli` (see below). `check` prints every budget whose
measurement exceeds its limit and exits with 1; it exits with 2 when a file cannot be read.
A measurement that is missing fails the check unless `--allow-missing` is given.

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

The `average_initial_startup_time_s` value of `lux-cli --stats` is not used for these budgets. The player measures it
from the `play()` request to the first time playback is running, and `lux-cli` calls `play()` once the metadata has
loaded, so the value leaves out opening and probing the source and a local clip reports under one millisecond.

The unit tests seed a regression of one unit above the limit into every gated budget of the checked-in file in turn and
require that exactly that budget fails. This covers each source kind: benchmark time, file size, WASM size, WASM linear
memory and JavaScript heap.

## Changing a budget

A new budget starts as `pending` with a reason, or as `measured` with a baseline taken on the stated device class and
the date. Raise a limit only in a pull request that says why the cost is worth it, and have the owner approve it.
Lowering a limit after an improvement is always welcome. A device that is not provisioned yet keeps its budgets
`pending`; do not copy a number from another device class.

Instruction counts under Callgrind, which the shared Linux runners can gate without wall-clock noise, are not wired in
yet. When they are, they become `ci` budgets with a `callgrind` source kind beside the existing ones.
