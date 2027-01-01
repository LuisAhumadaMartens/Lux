# Logging and trace instrumentation

[ADR-0020](../adr/0020-observability-logging-tracing-qoe-metrics.md) gives Umbra its own small observability
facade and lets Penumbra install the output. This page documents the `umbra::observability` library that
implements the logging and tracing part (#50). Code comments are not used in Lux, so the rules live here.

The headers are in `umbra/observability/internal_include/umbra/observability/`. They are internal engine
headers and are **not installed**: the public statistics and overlay API arrives with #126, and no integrator
needs the macros before then. The core library `umbra::observability` depends only on `umbra::base` and the
Penumbra interface; `umbra::observability_settings` adds the settings binding.

## Logging

```cpp
LUX_LOG(kNet, kWarning)
        .Field("throughput_bps", throughput)
        .Field("buffer_ms", buffer)
    << "segment fetch is slow";
```

`LUX_LOG(category, level)` takes a `Category` and a `Level` enumerator name. It expands to an `if` statement
whose condition is the only code that always runs, so use it as a statement. The message and every `Field` value
are built only when the compile-time floor and the runtime filters admit the message, so their arguments are not
evaluated otherwise.

| Piece | Rule |
|-------|------|
| Categories | `net`, `manifest`, `abr`, `buffer`, `demux`, `decode`, `render`, `audio`, `text`, `ads`, `drm`, `settings`, `player` and `port`. Logs and traces share them. |
| Levels | `kVerbose`, `kDebug`, `kInfo`, `kWarning`, `kError`. |
| Fields | `Field(name, value)` takes a string, an integer, a floating-point number or a `bool`. Names are lower snake case with a unit suffix such as `_bps` or `_ms`; the facade replaces any other name with `invalid_field_name`. |
| Message | `operator<<` appends strings, integers, floating-point numbers and booleans. |
| `LUX_LOG_EVERY_N(category, level, n)` | Emits the first call and every `n`th call of that call site that passes the gates. |
| `LUX_LOG_EVERY_MS(category, level, interval_ms)` | Emits at most once per interval for that call site. |

### Build-time floor

The CMake cache variable `LUX_LOG_FLOOR` (`verbose`, `debug`, `info`, `warning`, `error` or `off`) sets the
macro `LUX_LOG_FLOOR_LEVEL` for every target that links `umbra::observability`. When it is empty, Debug
builds use `verbose` and other builds use `info`. A message below the floor is never evaluated, whatever the
runtime settings say, and changing the floor requires a rebuild. The runtime level can only raise the effective
severity above the floor.

### Runtime filters

The three settings of [ADR-0017](../adr/0017-settings-schema-and-configuration.md) drive the runtime gates:

| Setting | Effect |
|---------|--------|
| `observability.log.level` | Minimum severity that is emitted. |
| `observability.log.categories` | Categories that may log; an empty list admits every category. |
| `observability.trace.categories` | Categories that record trace events; an empty list disables tracing. |

`SettingsBinding::Create(store, runner)` applies the current values at once and then follows changes, which the
settings store delivers on the given sequenced task runner. The gates are relaxed atomics, so a change reaches
other threads without locking. Unknown category names are ignored.

### Sinks, order and redaction

`SetSink` installs a `Sink` that receives a `LogRecord`: category, level, message, typed fields, a global
sequence number and a small thread number. A sink must be thread safe. The facade calls it on the thread that
logged, so each thread sees its own records in program order; records of different threads interleave in any
order.

Before a record reaches the sink, the installed `UrlRedactor` (`SetRedactor`) redacts the message with
`RedactText` and each string field with `RedactField`. URLs shrink to an origin and a per-playback digest, and
values of credential, header and DRM or license fields never appear. See
[Status, detail and diagnostic privacy](errors.md). `RedactText` also hides the value of a `Name: value` header
line or `name=value` pair whose name is a credential or a configured token name.

Each `Player` that has a port attaches a `ScopedLogOutput` for it, so records reach the port through
`Port::Log`, already redacted, until the player is destroyed. The output carries that player's
`observability.log.level` and `observability.log.categories`, and follows them when they change. A record is
written once, to the newest output whose level and categories admit it: engine records do not say which player
raised them, so with several players one player's warning may reach another player's port. While outputs are
attached the macros admit whatever any output admits; `SetLogLevel` and `SetLogCategoryMask` apply when none is
attached or a sink is installed with `SetSink`, which takes precedence over every output. A record logged by an
output while it is writing one is dropped.

The segment fetcher records each HLS segment key request and its arrival as `net` debug records, `segment key
requested` and `segment key received`, and as the `key_requested` and `key_received` trace events. The records
carry the redacted key URL and the number of bytes received, never the key.

`PortSink` formats a record as one line, `[net] message key=value`, and passes
it to a `penumbra::LogSink` with the matching severity; a rejection is counted, never retried. A port must not
be called from inside one of its own callbacks, so a record logged there is posted to the control sequence.
It is discarded and counted as rejected if the player is destroyed first. The desktop port
provides `penumbra::desktop::StderrLogSink`, which writes `I [net] message` lines to `std::cerr`. The `os_log`,
logcat and `console` sinks belong to the Apple, Android and web ports; they implement the same
`penumbra::LogSink` and need no change to this library. Lux uses neither spdlog nor Abseil logging.

## Tracing

| Macro | Meaning |
|-------|---------|
| `LUX_TRACE(category, name)` | Scope: records a begin event now and an end event when the enclosing block exits. |
| `LUX_TRACE_INSTANT(category, name)` | A point event. |
| `LUX_TRACE_COUNTER(category, name, value)` | A counter sample; `value` is evaluated only when the category records. |
| `LUX_TRACE_FLOW_BEGIN(category, name, id)` | Starts a flow with an integer identifier inside the enclosing slice. |
| `LUX_TRACE_FLOW_STEP(category, name, id)` | Continues the flow with the same identifier inside another slice, possibly on another thread. |
| `LUX_TRACE_FLOW_END(category, name, id)` | Ends the flow inside the enclosing slice. |

The macros require a string literal for the event name. A direct `RecordTrace` call must supply a name with
static storage duration. When tracing is off for a category, each call site costs one relaxed atomic load
and a branch.

Events go to a bounded in-process ring buffer of 8192 slots. The newest events replace the oldest, writers take
no lock, and `DumpTrace()` returns a consistent snapshot in order at any time. `FormatTrace` renders a snapshot as
text lines `timestamp_ns thread phase category name [value]`, and `ClearTrace` empties the ring. Apple
`os_signpost` and web User Timing belong to the ports (#264).

With the `player` trace category enabled, each playback state change records an instant event named
`playback.state previous>next`. For example, clearing the source while paused records
`playback.state paused>idle`. Repeated calls that leave the state unchanged produce no transition event.

`FormatTraceJson` renders a snapshot in the Chrome trace event format: `B` and `E` slices, `i` instants, `C`
counters and `s`, `t` and `f` flow events. The Perfetto UI opens that format, so a snapshot can be inspected
without the Perfetto SDK.

`FormatTracePerfetto` renders a snapshot as a native Perfetto trace, the protobuf `Trace` message that the Perfetto
SDK and `traced` write. Lux writes it itself and does not link the SDK, as the #264 amendment to
[ADR-0020](../adr/0020-observability-logging-tracing-qoe-metrics.md) explains.
The trace holds one process track, one thread track for each Lux thread, named `lux thread N`, and one counter track
for each counter name and category. Scopes become `TrackEvent` slices and instants carry their category and name.
A flow event attaches its identifier to the innermost open slice on its thread: `flow_ids` for a begin or a step,
`terminating_flow_ids` for an end. A flow event outside any slice becomes an instant that carries it. Save the bytes
to a `.pftrace` file and open it in the [Perfetto UI](https://ui.perfetto.dev) or query it with Perfetto's trace
processor.

Both formatters are internal to Umbra. A capture entry point for applications, such as a
`lux-cli` option, needs a public API and waits for a maintainer decision (pending decision 96).

The trace mask is process-global, like the ring. A player that has a non-empty `observability.trace.categories`
setting at creation, or whose setting changes later, replaces the mask; another player in the same process shares
it.

### Instrumented call sites

| Category | Name | Kind | Where |
|----------|------|------|-------|
| `net` | `dispatch_requests`, `deliver_stream`, `request_complete` | Scope | Segment fetcher |
| `net` | `request_started` | Instant | Segment fetcher |
| `net` | `in_flight_requests` | Counter | Segment fetcher |
| `abr` | `bandwidth_estimate_bps` | Counter | Bandwidth estimator, after each accepted sample |
| `demux` | `demux_step` | Scope | Progressive and adaptive sources, around `Demuxer::Step` |
| `demux` | `append_samples` | Scope | Playback state machine, when demuxed samples join the sample store |
| `decode` | `write_samples` | Scope | Playback state machine, when samples go to the port |
| `demux`, `decode` | `sample` | Flow | Begins in `append_samples` and continues in `write_samples`; the identifier combines the track and the presentation time |
| `buffer` | `buffer_ahead_ms` | Counter | Playback state machine, when the buffered time ahead of the playhead changes |
| `decode` | `frames_decoded` | Counter | Playback state machine, from the port snapshot |
| `render` | `frames_dropped` | Counter | Playback state machine, from the port snapshot |
| `audio` | `audio_underruns` | Counter | Playback state machine, from the port snapshot |
| `text` | `glyph_rasterise` | Instant | Desktop UI glyph atlas, when a caption or interface glyph is missing from the atlas and is rasterised |

Counters are recorded when their value changes, so a quiet counter does not fill the ring. Decode, decrypt,
present and ad slices, decoder queue depth and the end of the sample flow live inside Penumbra, which may not
link Umbra's observability library today. Adding that link is a layering allowlist change for the maintainers.

### Compiling tracing out

Setting `LUX_TRACE=OFF` in CMake defines `LUX_TRACE_ENABLED=0`. The trace macros then expand to nothing
that evaluates or names their arguments, so neither the argument expressions nor the category and scope strings
reach the binary. Two tests prove it: one counts evaluations of macro arguments in a translation unit built
without tracing, and `tools/testing/check_binary_strings.py` checks that a probe executable built without
tracing contains none of the category names or probe scope names, while the same probe built with tracing does.

## Metrics events

`metrics.h` defines the typed event interface that #126 feeds into a player's statistics snapshot:
`PlaybackStart`, `PlaybackStall`, `RenditionUpdate`, `FramesDropped`, `PlaybackFailed`, `BitrateSample`,
`LiveLatencySample` and `PlaybackSessionEnded`, combined in the `MetricsEvent` variant. `SetMetricsSink`
installs an integrator opt-in `MetricsSink`. `ReportMetric` stamps an event and sends it to the owning player's
statistics model read through `Player::Statistics`. Each player owns a separate model; the overlay and API for
that player consume the same model without recomputing values. The player's `qoe.enabled` setting controls only
that player's model.

The playback state machine also produces `OutputConditionsUpdate` and `RenditionCapUpdate`, which fill the unstable
debug statistics that answer "why is this 720p?" (see [adaptation limits](adaptation-limits.md#statistics)). The
machine reports the output conditions of its tracker whenever they change and when a new load clears them, and it
reports the cap that the source passes with `SampleSink::OnRenditionCap` when the cap differs from the one it reported
last. A report for a stale ticket is dropped.

The player itself reports `PlaybackPathDecided` for every load, with the playback path and its reason, as described in
the [URL player](url-player.md#reporting-the-decision) design.

The playback state machine also produces `RenditionUpdate` and `BitrateSample`. An adaptive source reports each
media segment to the machine when its first sample reaches the sink, and the machine turns the reports into metrics
with one `DeliveryAccounting` per load (see [ABR decisions](abr-decisions.md)). The "bits played" of a bitrate sample
are the bits of the segment as fetched, so the average playback bitrate describes media delivered to the port, including
media that a later seek discards.

The playback state machine is the producer of `FramesDropped`. Each time it reads the port snapshot, which happens at
every `timeupdate` tick, before a seek, before a port is stopped and before a source load, it reports the growth of
`PlaybackSnapshot::frames.dropped` since the previous reading. The port counter restarts with each seek generation, so
the machine reads it first and starts counting from zero again; the statistics model keeps the running total and a seek
never lowers it. The reference player counts frames passed over by the frame selector and frames expired by its output
poll. Frames a platform presenter refuses after the player handed them over are not yet part of the count.

CTA-2066 Average Playback Bitrate is total `bitsPlayed` divided by total session media time and is expressed
in kbit/s. Average Playback Stalled Count is the mean count over all playback sessions. Average Stalled Time
Percentage is total stall duration divided by total watched time. Average Initial Startup Time is expressed in
seconds and excludes sessions without a successful startup. Playback Failure Percentage counts a session once
when any playback failure occurs. The Lux-specific
unweighted bitrate average uses one sample per successfully completed media segment, excluding failed, retried
and initialisation segments. Startup failures count only failures before the first playback start; seeking is not
a startup or buffering stall. Rendition switches count only updates that change bitrate. Dropped frames are
renderer-reported frame drops, and live latency is the latest live-edge-to-playhead distance. These Lux-
specific metrics do not claim CTA-2066 status.

Audio underruns are an unstable debug statistic. A port whose audio sink can count them answers
`AudioSink::GetUnderrunCount`, and the statistic accumulates the increases that the state machine reads with each
snapshot; a seek neither resets nor repeats them. The Android `AudioTrack` sink counts them from
`AudioTrack.getUnderrunCount`, across the tracks it opens after a route change or an error. The other ports report
nothing, so the statistic is absent there.

The playback state machine produces `PlaybackStart`, `PlaybackStall`, `PlaybackFailed` and `PlaybackSessionEnded`
from its state transitions, read against the tick clock of its configuration (a machine without a clock reports
none of them). A session opens at the first play request after a load, whether from `play()` or from autoplay,
and closes when playback ends, when playback fails, when another source loads or when the machine shuts down.
`PlaybackStart` is sent the first time the state becomes Playing in a session, and its time runs from the play
request, not from `load()`, so a page that loads a source and waits before pressing play does not count the wait.
Playing is the `playing` event: enough data is buffered and the port was told to run, which is not yet a proof
that the first frame reached the display. `PlaybackStall` covers a Playing state that falls back to Buffering
and returns to Playing; its duration runs to that return, or to a pause during the stall. A seek ends the stall
without a report, because seeking is not a buffering stall. `PlaybackFailed` is sent from the fatal-error path,
with `during_startup` set while the session has not yet started, and a failure with no play request opens a
session of its own so that it counts. `PlaybackSessionEnded` carries the time spent in Playing, which is the
watched time of the stalled-time percentage.

## Local playback history

`PlayerAccess::EnablePlaybackHistory` starts or stops collection for an
individual player on its control sequence. Collection starts off. Renderers can
turn it on independently of `qoe.enabled`, trace categories and metrics sinks.
Turning collection off or loading a source clears the window. The timer runs
only while collection is active.

The player samples once per second and keeps a rolling 60-second window. It reads
contiguous buffer ahead from the sample store or the URL player's buffered
ranges, including ranges that touch without a gap. The sample pipeline reports
bandwidth once its adaptive bitrate estimator has measured a transfer. The
estimator can retain its estimate across source changes.

Sample coverage follows presentation timestamps on each track. Adjacent
samples join across up to one microsecond of timestamp rounding. An ended
track limits coverage at gaps before its final sample. The other tracks can
continue once playback reaches that track's end.

A read returns points in time order with their ages against the same monotonic
clock. The player leaves unavailable values empty. This lets a renderer
show unavailable values and gaps on a common time axis. Client-side linear ad
playback on a separate pipeline leaves a gap in the content history. A fatal
playback error stops new samples while the existing points age out.

Each point also holds the bit rate of the chosen video rendition, the frames
dropped since the point before, the delay behind a live broadcast and whether
playback stalled in that second. While it collects, the player keeps a second
statistics model that `qoe.enabled` does not reach, so the session totals are
there when quality reporting is off. `PlayerAccess::ReadPlaybackReport` returns
the points with those totals, a random session identifier for each load and the
stream facts of the chosen video and audio. `lux_player_get_playback_report`
serves the same report as JSON, after
`lux_player_set_playback_report_enabled` has started it. Nothing leaves the
device.

## Playback evidence

The presentation log of [ADR-0052](../adr/0052-record-what-a-player-presents-in-one-log-and-check-it-with-one-tool.md)
lives in this library but is not part of the logging and tracing facade. `EvidenceLog` (`evidence_log.h`) is the
bounded recorder that a port writes to, and `evidence_format.h` writes its records as JSON Lines. It differs from
the trace ring on purpose: records have a fixed layout, a full log refuses new records instead of overwriting old
ones, and every refusal is reported in the log itself. It is not compiled out, has no categories and no settings,
and exists only for a player that was created with a recorder. [Playback evidence](playback-evidence.md) holds the
model.

## Benchmarks

Two Google Benchmark executables live in `test/umbra/observability/`. Both run a parse-like unit of work
(a byte-mixing loop over 16 KiB, and over 256 bytes as a stress case) with one trace scope, one counter and one
rate-limited verbose log per unit.

- `trace_disabled_benchmark` compares an uninstrumented baseline with the same unit instrumented but disabled at
  runtime. Run it with `--benchmark_repetitions=10` and compare the means against the reported standard
  deviation.
- `trace_enabled_benchmark` compares the instrumented unit with trace capture disabled, the reference, against
  the same unit with the `demux` category enabled. The overhead must stay at or below 3% of CPU time.

CI runs both briefly as smoke tests under the `benchmark` label. They assert nothing about speed.

### Overhead report

`tools/perf/observability_overhead.py` turns the two executables into the D-30 comparison report. Build a release
configuration and run the `observability_overhead_report` target, or call the script on saved Google Benchmark JSON:

```sh
cmake --preset release
cmake --build --preset release --target observability_overhead_report
```

The script runs each executable with 20 repetitions of at least 0.2 s and random interleaving, so slow drift of the
machine hits baseline and candidate alike. It writes the raw JSON, `observability_overhead.json` and
`observability_overhead.md` to `perf/observability/` in the build directory, and prints the Markdown. Every report
records the repetitions, the benchmark library version and build type, the host, its load average and whether CPU
frequency scaling was on. It warns when the benchmark library was built without optimisation.

Two criteria apply, each on CPU time per unit:

- Runtime-disabled observability against the no-observability baseline is met when the mean difference is within one
  standard deviation of the noisier run, which is how D-30 states "within benchmark noise".
- Enabled tracing against the trace-capture-disabled reference is met when the overhead is at or below 3%. The largest
  unit (16 KiB) is the reference. The 256-byte unit is a stress case, reported without a gate, because one trace
  scope costs more against 256 bytes of work than any budget a real parse unit allows.

The enabled verdict reads "inconclusive" when the noise on the reference unit is itself above 3%, since a 3% budget
cannot be checked against a measurement that varies more than that. The script exits with 0 after writing the report
whatever the verdict, because no CI job enforces a tracing budget yet. `--enforce` makes it exit with 1 when either
criterion is not met or inconclusive, for a future dedicated-runner gate under D-31.

A run on the maintainer's Mac (Apple silicon, 18 cores, release build, Google Benchmark 1.9.5, 2026-12-14) with a load
average of about 17, so the noise is high:

| Comparison | Unit bytes | Baseline (ns) | Candidate (ns) | Overhead | Noise (one standard deviation) |
|------------|-----------:|--------------:|---------------:|---------:|-------------------------------:|
| Runtime-disabled against no observability | 256 | 374.3 | 377.9 | +0.95% | 5.11% |
| Runtime-disabled against no observability | 16384 | 27050.5 | 26738.7 | -1.15% | 6.08% |
| Enabled tracing against disabled reference | 256 | 363.5 | 411.3 | +13.15% | 3.08% |
| Enabled tracing against disabled reference | 16384 | 25458.6 | 25717.5 | +1.02% | 2.16% |

Both criteria were met. Rerun the report on a quiet machine before quoting a number from this table elsewhere.
