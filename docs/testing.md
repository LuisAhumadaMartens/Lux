# Testing guide

This is the daily guide to testing Lux: which kind of test to write, where it lives, how CTest labels it and how
flaky tests are handled. [ADR-0021](adr/0021-testing-strategy.md) is the source of truth for the strategy; this page
turns it into practice. The inventory of what exists is in [test/README.md](../test/README.md).

## Choosing a kind of test

| Kind | Write it when | Where it lives | Reference example |
|------|---------------|----------------|-------------------|
| Unit | You test one class or function with fakes for time, network and ports | `test/<module path>/<name>_test.cc`, mirroring the source path | [`test/umbra/base/status_test.cc`](../test/umbra/base/status_test.cc) |
| Integration | Several real components run together, or a build, install or tooling check runs a whole flow | Beside the components it joins, or `test/build/` for build-system checks | [`test/penumbra_reference_player/`](../test/penumbra_reference_player), `lux_installed_consumer` |
| Conformance | A behaviour must hold for every port, or for every stream in the manifest | `test/penumbra_conformance/`, `test/conformance/` | [`test/penumbra_interface/fake_port_conformance_test.cc`](../test/penumbra_interface/fake_port_conformance_test.cc), `conformance.asset.*` |
| Golden | Output frames or text are compared with a reference | `test/penumbra_desktop/` for video; references live in the test or in `test/golden/` | [`test/penumbra_desktop/video_golden_test.cc`](../test/penumbra_desktop/video_golden_test.cc) |
| Fuzz | A parser reads untrusted input | `test/fuzz/<target>/` | [`test/fuzz/byte_reader_fuzzer/`](../test/fuzz) |
| Benchmark | You assert a measured cost, such as the disabled-tracing overhead | Beside the unit tests, as `*_benchmark.cc` | [`test/umbra/base/task_runner_benchmark.cc`](../test/umbra/base/task_runner_benchmark.cc) |
| Sanitizer canary | A sanitizer must be shown to fail on a known defect | `test/sanitizers/` | `sanitizer_canary_*`, built with `LUX_SANITIZER_CANARIES=ON` |

Start with a unit test. Add the other kinds when the change touches what they cover: conformance and golden tests
for media behaviour, a fuzz target for every parser of untrusted input.

## Unit tests

Unit tests use GoogleTest. Name the file `<name>_test.cc` and put it next to its siblings under `test/`, in the same
relative directory as the source it covers. They must be fast, hermetic and deterministic: no network, no real
clock, no files outside the build tree.

```cmake
add_executable(umbra_example_unittests widget_test.cc)
target_link_libraries(umbra_example_unittests PRIVATE umbra::example GTest::gtest_main)
lux_target_options(umbra_example_unittests)
lux_add_test(TARGET umbra_example_unittests LABELS unit)
```

## Integration tests

Integration tests join real components, usually over the fake port in `test/penumbra_interface/`, or check the build
itself, such as the installed consumer and the layering checks. They may be slower than unit tests but remain
offline and deterministic.

## Conformance tests

Three systems provide conformance tests.

- **Manifest-driven streams.** [`test/conformance/manifest.yaml`](../test/conformance/manifest.yaml)
  lists every test stream with provenance, licence evidence, checksums and expected behaviour. Each entry becomes a
  `conformance.asset.<id>` test labelled `conformance` and with its manifest tags. Remote streams carry the
  `network` label and never gate a merge. See the [asset documentation](../test/conformance/README.md).
- **Port conformance kit.** The kit of parameterised suites in `test/penumbra_conformance/` is what every Penumbra
  port instantiates with its own factory, as described in the [porting guide](architecture/porting-guide.md). The
  fake port runs it in `penumbra_fake_port_conformance_test`, the desktop port in
  `penumbra_desktop_conformance_test`, and deliberately broken fakes prove that the suites fail when they should.

- **Evidence tests.** `lux_add_evidence_test` plays a stamped clip with `lux-cli --evidence` and checks the log
  against the [playback evidence rules](architecture/playback-evidence.md#rules-of-the-checker). Scheduled and
  manually dispatched CI runs exercise these tests on Linux and macOS. The
  [conformance README](../test/conformance/README.md#evidence-tests) explains how to add a test and read its report.
- **DASH addressing playback.** One test per DASH addressing scheme plays a generated presentation with `lux-cli`
  and checks that audio and video reach the sinks over the whole presentation. Tests for the published DASH-IF vectors
  carry the `network` label. Scheduled and manually dispatched CI runs on Linux play them. The
  [conformance README](../test/conformance/README.md#dash-addressing-playback) lists them.

### Conformance results and the dashboard

Every conformance run can be turned into the common result format defined by
[ADR-0021](adr/0021-testing-strategy.md) and implemented in [`tools/compatibility`](../tools/compatibility/README.md).
A result file covers one suite (`api`, `port` or `stream`) on one platform and environment at one commit. It records the
run and its workflow attempt URL, the Penumbra interface version, the SHA-256 digest of the conformance manifest, the
operating system, toolchain, browser, decoder and output mode where they apply, and one status per case: `passed`,
`failed`, `skipped` or `unavailable`. Each case links to its evidence.

The `build` job in CI converts the CTest JUnit report into result files with `dashboard.py collect`, and uploads them
with the other reports. After a push to `main`, the `conformance-dashboard` job in CI downloads those files and the
`conformance-history` artefact of the previous `main` run, adds this commit with `dashboard.py archive`, which keeps the
newest 50 commits, and uploads the result as the next `conformance-history`. It then runs `dashboard.py build` on the
history and uploads a static page: platforms by suite, every case at the latest commit, and a history row for each
kept commit. Each Pages deployment from `main` publishes the newest of these dashboards under `conformance/` on the
documentation site. The site is built before this run's dashboard exists, so the published page shows the previous
`main` commit. A cell is green only when every case in it passed. `dashboard.py gate` exits non-zero
when a case fails on a platform that the compatibility matrix puts in tier 1 or 2, and `--require` demands results
from named platforms. The release workflow is meant to call it.

The A/V synchronisation analyser consumes captures of presented flashes and audible beeps. Its input timestamps,
calibration, output fields and synthetic-CI boundary are documented in [`test/av_sync/README.md`](../test/av_sync/README.md).
The short Linux smoke job runs on pull requests and pushes only when the classifier detects A/V analyser, fixture or
workflow changes. The full Linux/macOS container and rate matrix runs weekly and on manual dispatch through
[`av-sync-full.yml`](../.github/workflows/av-sync-full.yml). Its eight-second playback captures must contain
steady-state markers. A separate step per container plays a ten-minute clip at 25 frames per second and 48 kHz through
the desktop port's offscreen GPU and paced audio sinks. The step allows 15 minutes for playback, requires all 600
flash and beep pairs, and enforces the same tolerance and steady-state requirement on the whole capture.
The generated 640 × 360 clips use full-frame white flashes as markers. The offscreen GPU renders to a 160 × 90
target for the luminance check, reducing the number of pixels transferred and scanned per observation by a factor of 16.
Clip verification compares the reported frame rates with the exact intended rational rate, allowing a relative
error of at most one part per million. WebM timestamp and frame-duration rounding can make FFprobe report a nearby
rational instead of the source rate. This tolerance still distinguishes 60000/1001 fps from 60 fps.
WebM generation defaults to `libvorbis`. When FFmpeg lacks that encoder, pass `--vorbis-encoder vorbis` to use its
experimental native Vorbis encoder. The weekly macOS job uses this option because Homebrew FFmpeg omits `libvorbis`.

To check playback at 0.5× and 2×, dispatch the MP4 playback-rate matrix on Linux and macOS.

```sh
gh workflow run av-sync-full.yml --ref main -f playback_rates=true
```

Each rate uses the ten-minute capture with an offscreen GPU, the paced audio sink, and all 600 marker
pairs. The rate-specific artefacts retain the raw capture and the analyser's JSON and SVG when available,
including when the timing gate fails. The release check for built-in or wired output uses a calibrated
physical capture.

### Live acceptance against real origins

[`live-acceptance.yml`](../.github/workflows/live-acceptance.yml) plays streams whose window moves with the wall clock.
It runs weekly, on manual dispatch and on pull requests that change the workflow, the driver, `lux-cli` or the
live timeline. It builds `lux-cli` on Linux, starts each server on the runner and plays scenarios in headless mode.
The servers never run on a development Mac.

| Server | Version | Pinned by | Used for |
|--------|---------|-----------|----------|
| [livesim2](https://github.com/Dash-Industry-Forum/livesim2) | v1.15.3 | Commit `4314efdd989c0759788dc919be96d55776c1e78b`, checked after the clone, and the module sums of its `go.sum` | DASH live with `tsbd_20` on `testpic_2s` |
| [mediamtx](https://github.com/bluenviron/mediamtx) | v1.22.1 | SHA-256 of the release archive, checked before it is unpacked | HLS live from a generated FFmpeg source |

Both are test-only tools. ADR-0014 allows them because they never reach a product binary, and ADR-0059 asks for a
reason to prefer them to an internal implementation: livesim2 is the DASH-IF reference origin and mediamtx a widely
deployed HLS origin, and a fake origin written for the test would only check the player against itself.
[`docs/dependency-audit.md`](dependency-audit.md#ci-tools-and-actions) lists them.

[`tools/conformance/live_acceptance.py`](../tools/conformance/live_acceptance.py) writes one scenario per case, runs
`lux-cli --headless --evidence --scenario`, reads the `live` records of the [evidence log](architecture/playback-evidence.md)
and applies the assertions below. The `live` record carries the seekable window, the live latency, the target latency
and whether the playhead is at the live edge; a run also prints each `warning` as `warning: <name> (<code>)`. The
report and the raw evidence of every case are uploaded as the `live-acceptance` artefact.

| Case | Assertion | Tolerance |
|------|-----------|-----------|
| `dash-join-clock-<source>` for `auto`, `manifest`, `http_date` and `device` | `seekable` has the length of the configured window | One segment (2 s) |
| | The first sample after `playing` is at the live edge | At most one segment plus `live.seek_to_live_threshold_ms` (7 s) behind the edge |
| `dash-seek-to-window-start` | The seek lands at the start of the window | 0 to 4 s after it, for a segment boundary and the moving window |
| `dash-seek-to-live` | The seek lands at the live edge | At the edge, at most 7 s behind it |
| `dash-pause-past-window-seek_to_live` | A pause of 30 s against a 20 s window warns with `LiveBehindWindow` and resumes at the live edge | At least one warning; at most 7 s behind the edge |
| `dash-pause-past-window-seek_to_window_start` | The same pause warns and resumes one segment into the window | 0 to 6 s after the window start |
| `dash-pause-past-window-error` | The same pause fails playback with `LUX-8004` and `lux-cli` exits non-zero | No seek after the pause |
| `hls-hold-back` | The first sample after `playing` is at the hold-back position of the playlist | One segment (2 s) of the target latency |
| | The playhead stays at the live edge for 60 s | At least 59 s played, every sample at the edge and within 7 s of the target |

The tolerances come from the segment length of the sources and from ADR-0060, which allows a playhead up to one edge
step behind the live position. A failing case prints the measured value next to its tolerance. Do not widen a
tolerance to make a case pass: find out why the player left the window.

Fake ports are test tools, not evidence that a real port conforms. A claimed platform needs the kit run against that
port.

## Golden frames

A golden test renders output and compares it with a reference. ADR-0021 allows exact hashes only for a decoder, build
and configuration shown to be deterministic. For GPU or scaled output, compare against an independent reference with
a calibrated per-case tolerance and record why that tolerance is enough. No project-wide image threshold exists:
every tolerance is reviewed with the case that uses it, and a golden test needs a demonstration that an intended
regression fails it. [Desktop video output](architecture/desktop-video.md#tests) records the calibrated values for
Metal and lavapipe. Document how to update a reference next to the test that owns it. Label these tests `golden`
and keep large reference media out of the repository; reference it by URL or generate it with a committed script.

## Fuzzing

Every parser of untrusted input has a libFuzzer target registered with `lux_add_fuzz_target`. The helper builds
the target as a corpus-replay test on every preset and as a libFuzzer executable under the `fuzz` preset. Seed corpora,
dictionaries and minimised regression inputs live with the target. See the [fuzz target guide](../test/fuzz/README.md).
A CI check fails when a parser module has no target, and a daily workflow grows and prunes the corpus; the guide
describes both.

## Sanitizers

CI runs ASan with UBSan and, separately, TSan over the full suite. Build
locally with `cmake --workflow --preset asan` or `--preset tsan`. Every suppression needs a linked issue. The
`sanitizer_canary` tests prove that each sanitizer still reports a known defect; they exist only when
`LUX_SANITIZER_CANARIES=ON`.

## Benchmarks

Benchmarks use Google Benchmark and register as tests labelled `benchmark`, so a regression in a measured overhead
fails the suite. Do not invent thresholds: a budget needs a measured baseline ([ADR-0021](adr/0021-testing-strategy.md)).

## Deterministic time

Components read time through an injected `TickClock`, never the system clock. Tests use `FakeTickClock` and
`TestTaskEnvironment` from `umbra/base/test_support/` and advance time with `FastForwardBy` or `RunUntilIdle`. A test
that uses the fake clock must not sleep in real time: the `fake_clock_sleep_lint` test fails the build when it finds a
`sleep` call there. Waiting on a real thread uses `WaitableEvent`, not a delay. See [threading](architecture/threading.md).

## Labels

CTest labels select tests; `ctest --print-labels` lists all of them. Every test carries **exactly one kind label**,
and any number of modifiers.

| Kind label | Meaning |
|------------|---------|
| `unit` | Fast, hermetic, deterministic test of one unit. The default for GoogleTest binaries |
| `integration` | Real components together, or build, install and tooling checks. The default for other tests |
| `conformance` | Port conformance kit, manifest-driven streams and the broken-fake checks |
| `golden` | Reference-output comparisons |
| `benchmark` | Google Benchmark overhead checks |
| `fuzz` | Corpus replays, smoke runs and canaries of fuzz targets |
| `sanitizer_canary` | Proofs that a sanitizer reports a known defect |

| Modifier | Meaning |
|----------|---------|
| `network` | Needs an external network. Never gates a merge. Remote conformance streams get it automatically |
| `slow` | Takes long enough that developers may skip it locally. Use it with `integration`, `golden` or `conformance` |
| `quarantine` | Known flaky; see below |

| Category label | Meaning |
|----------------|---------|
| `api_conformance` | Selects the public player API conformance suite and its index checks |
| `fake_port` | Marks tests that exercise the fake Penumbra port |
| `network_fault` | Runs `lux-cli` against a loopback server that injects network faults ([`lux-cli`](apps/lux-cli.md)) |

Existing category labels stay as they were and are added to a kind: `layering`, `cxx_probe`, `conformance_tools`,
`design_tokens`, `fuzz_replay`, `fuzz_smoke`, `fuzz_canary`, `api_conformance`, `fake_port` and `network_fault`. Conformance tests also
carry their manifest tags.

Select with anchored expressions, because CTest matches label regular expressions anywhere in the label:

```sh
ctest --preset debug -L '^unit$'
ctest --preset debug -L '^golden$'
ctest --preset debug -L '^integration$' -LE '^slow$'
ctest --preset debug -L '^conformance$'
```

CI verifies on every C++ change that each test has exactly one kind label, that `-L '^unit$'` selects only unit
tests and that every quarantined test names an issue (`tools/testing/check_test_labels.py`).

### How tests get their labels

Existing registrations need no label arguments. `cmake/LuxTesting.cmake` applies defaults centrally:

- A `gtest_discover_tests` call gets `unit`, unless the target is listed in the target table in that file (for example
  `penumbra_fake_port_conformance_test` is `conformance`). An explicit `LABELS` property, such as `golden`, is kept and
  completed with a kind if it lacks one.
- An `add_test` call gets the kind implied by an existing label (`layering` is `integration`, `design_tokens` is
  `golden`, `fuzz_replay` is `fuzz`), then by the name rules in that file (`*_generator`, `*.unit` and `*_unittests`
  are `unit`; the port-conformance checks are `conformance`), and otherwise `integration`.

**New tests use `lux_add_test` instead and name their kind.** It is the one place that checks labels:

```cmake
lux_add_test(TARGET umbra_example_unittests LABELS unit)
lux_add_test(NAME example_tool_check
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/example/check.py"
  LABELS integration slow)
```

`TARGET` discovers every GoogleTest case of an executable with `TEST_PREFIX` defaulting to `<target>.`; `NAME` with
`COMMAND` registers one test. `PROPERTIES` passes extra test properties and `WORKING_DIRECTORY` is accepted for
`TARGET`. Configuration fails when `LABELS` holds no kind, two kinds, or a label that is not registered in
`cmake/LuxTesting.cmake`. Register a new label there and in the tables above in the same change.

## Flaky tests

A flaky test is a defect, not noise. ADR-0021 allows no tolerated flake rate for blocking checks: preserve the first
failure and its diagnostics, and do not retry a gate until it passes.

If a test cannot be fixed at once, quarantine it:

1. Open an issue that names the owner, the reason, an expiry and what coverage is lost.
2. Register the test with `QUARANTINE <issue-number>`; this adds the `quarantine` label:

   ```cmake
   lux_add_test(TARGET umbra_flaky_unittests LABELS unit QUARANTINE 123)
   ```

   Quarantine covers a whole registration, so move the flaky cases into their own executable first.
3. Quarantined tests are excluded from the test presets and so no longer gate merges. CI runs them in a separate,
   non-blocking step and lists them with their issues in the job summary, so quarantine stays visible.
4. Remove `QUARANTINE` when the fix lands. Quarantine is not verified coverage: a quarantined case never counts toward
   a release claim, and quarantining a required case leaves its evidence gap open.

A quarantined test without an issue fails configuration.

## Where to go next

- [ADR-0021: testing strategy](adr/0021-testing-strategy.md)
- [Test assets and suites](../test/README.md)
- [Porting guide and conformance kit](architecture/porting-guide.md)
- [GoogleTest primer](https://google.github.io/googletest/primer.html)
- [Test sizes](https://testing.googleblog.com/2010/12/test-sizes.html)
