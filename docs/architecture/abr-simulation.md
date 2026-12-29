# ABR simulation

The test-only `abr_simulator` executable replays a finite network trace through
the production `BandwidthEstimator` and `AbrPolicy`. It uses a fake tick clock,
with no sockets or wall-clock waits. Each completed segment feeds its byte count
and transfer duration back into the estimator. The policy sees the current
buffer, rendition ladder, estimated bandwidth and logical time before the next
request.

Run it from the repository root:

```sh
build/debug/test/umbra/abr/abr_simulator \
  --trace test/umbra/abr/traces/step_drop.csv --format json --compare
```

Trace and baseline paths must stay within the working directory after symlinks
are resolved. Choose a working directory containing any custom inputs and
outputs; parent traversal and symlink output files are rejected.

The runner accepts CSV traces with the header `time_ms,throughput_bps`, where
each row changes the available throughput at that time. It also accepts
Mahimahi packet delivery traces with a `.mahimahi` or `.mm` suffix. Each line is
a millisecond timestamp for delivery of one 1500-byte packet; the simulator
groups those events into one-second throughput intervals. Inputs are finite,
non-negative and bounded to one hour.

The committed trace suite is generated for this project and covers a step drop,
oscillation, a rising ramp and an outage. These traces have no third-party
provenance or external licence. The initial rendition ladder and four-second
segment duration are synthetic because no redistribution-cleared real manifest
fixtures are present in the repository. The runner derives each segment's byte
size from the selected rendition bitrate and duration. Real manifest segment
sizes and public datasets can be added after the asset fetcher and rights
records are available.

Reports are deterministic JSON or Markdown. They contain rebuffer count,
duration and ratio, startup delay, switch count and rate, time-weighted and
sustainable bitrates, bitrate efficiency, and the score `sum(log2(bitrate /
300000) * segment_seconds) - 4.3 * rebuffer_seconds - switch_count`. The score
is a linear utility and penalty model for comparing replays, not a user-facing
QoE metric. The `SyntheticTraceReportsAreByteDeterministic` unit test compares
repeated reports byte for byte for every committed synthetic trace.
`--compare` reports the default policy configuration alongside a conservative
throughput configuration using lower startup and steady-state safety factors;
the production defaults are unchanged.

`test/umbra/abr/baseline.csv` records the current default-policy result for each
synthetic trace and provisional limits derived from it. The rebuffer ratio is
rebuffer milliseconds divided by simulated playback milliseconds plus rebuffer
milliseconds. Bitrate efficiency is the time-weighted selected bitrate divided
by the trace's duration-weighted throughput. The trace's first and final listed
timestamps define the observation points; each point's throughput is held until
the next point, and the final value is held for the preceding interval. Switch
rate is rendition switches per simulated playback minute.

The upper limits for rebuffer ratio and switch rate are 110% of baseline, and
the lower limit for bitrate efficiency is 90% of baseline. These 10% margins
are provisional starting points from D-11, not real-device calibration. A
baseline value of zero produces a zero upper limit. `abr_simulator_synthetic_suite`
runs all committed CSV traces in the existing debug CTest job and fails with a
per-trace Markdown report when any limit is crossed. The separate unit test
checks that repeated runs produce byte-identical reports.

After an intentional ABR change, build the simulator and regenerate the
baseline with:

```sh
cmake --build --preset debug --target abr_simulator
build/debug/test/umbra/abr/abr_simulator --suite test/umbra/abr/traces \
  --baseline test/umbra/abr/baseline.csv --regenerate-baseline
```

Review the raw metrics and derived limits in the changed baseline before
committing it. Update the provisional margins only after D-11's real-device
tuning provides reviewed thresholds.

Real-manifest segment-size modelling remains a follow-up. The existing
conformance asset fetcher does not provide rights-cleared stream fixtures for
this purpose.

## Steady-link scenarios

`test/umbra/abr/steady_link_test.cc` guards the behaviour that the web demo
exposed: on a steady fast link, playback reaches the best rendition that the
caps allow and never drops. It feeds the production estimator and policy
through `LinkMeter`, with one media request at a time, 4 s segments, the default
30 s forward goal and the default `abr.*` settings. The ladders are those of the
Big Buck Bunny and Tears of Steel demo presets. The scenarios are a 50 Mbit/s
link, a link of twice the top rung and a 720 pixel high element.

Each scenario checks that the first rendition is the startup choice, that no
segment is fetched at a lower rendition than the one before, that the top
allowed rung starts within `abr.switch_buffer_ms` plus two segments of media
time, and that playback does not stall. One scenario measures every sample as a
quarter of the link, as the earlier four-request fetcher did, and shows that
the climb bound is then missed.

The browser counterpart is in `tools/site/scripts/demo.browser.test.mjs`. With
`LUX_TEST_WASM_BINDINGS=1` it plays both DASH presets for 60 s in a 1280 by 720
element, samples `videoHeight` every second, and requires that the height never
falls after 15 s and reaches at least 720 pixels within 30 s. Tears of Steel
must reach its 750-pixel rung to meet that threshold.

### Replaying the former buffer policy

The steady-link checks landed after the policy correction in PR #1090. To
isolate the earlier buffer policy, start from `0c2ac018` and replace
`BolaChoice` with the version from `5a9a209^:umbra/abr/policy.cc`. Inside the
`if (buffer_based)` block in `SteadyDecision`, replace the block's contents
with this assignment:

```cpp
proposed = BolaChoice(eligible, snapshot.buffer_ms, config.target_buffer_ms);
```

Keep the subsequent switch interval and buffer checks, and the current logic
for startup, unknown buffers, link measurement, and forward depth. The design
record traces the demo's down-switch to this policy.
[Link measurement and policy design](../adr/0056-measure-the-link-calibrate-the-policy-and-let-one-window-own-forward-depth.md#context)

Run the simulator with `ctest --preset debug -R 'SteadyLinkTest\.'` after
building `umbra_abr_unittests`. The simulator needs `LinkMeter`, which arrived
after the historical revision. With the former policy on `0c2ac018`, all five
positive scenarios reached the highest allowed rung at 36 s, beyond the 16 s
bound. In the 720-pixel Big Buck Bunny scenario the policy also dropped from
rung 1 to rung 0 at 12 s, with an estimate of about 49.5 Mbit/s.

With the same policy replay in Chromium, Tears of Steel reached only 200
pixels by 30 s and first showed 750 pixels at 40.72 s. Big Buck Bunny passed
its browser check. Both presets passed on `0c2ac018`.

To check the engine from when issue #1046 opened, check out `f132acd5` in a
separate worktree and copy the two steady-link tests into that revision's
`tools/site/scripts/demo.browser.test.mjs`. Use the demo and browser harness
from that revision. Build `lux_web_bindings` with the `wasm-release` preset.
The tests need Chromium through Playwright and network access to the DASH
sources. Set `LUX_PLAYWRIGHT_PATH` to Playwright's module entry point if it
is installed outside the worktree. Run the copied tests from the root of
that worktree:

```sh
LUX_TEST_WASM_BINDINGS=1 node --test \
  --test-name-pattern='climbs and never presents' \
  tools/site/scripts/demo.browser.test.mjs
```

On `f132acd5`, Tears of Steel peaked at 200 pixels over the full 60 s and
failed the climb check. Big Buck Bunny passed.

## Low-latency delivery

`low_latency_simulator.cc` runs a second model for encoder-paced delivery. A live encoder emits media at the bitrate
of the selected rendition and the link delivers each emission unit in 4 KiB reads at the throughput of the trace.
The LL-DASH model fetches one two-second segment per request in 200 ms CMAF chunks. The LL-HLS model fetches 500 ms
parts, each emitted in two 250 ms units. The estimator is fed either the whole request (`request`) or the bursts found
by `MeasureActiveTransfer` with the default `abr.ll` values (`burst`). The policy runs with its default configuration,
a three-second buffer and a three-second target latency, so it applies the [live thresholds](abr-decisions.md#live-streams)
that playback applies.

`low_latency_simulation_test.cc` runs both protocols on a trace that steps from 1.2 to 8 Mbps at 30 s. With burst
estimation the policy reaches the top rendition within 30 s of the step and each segment completes within half a second
of its production. With request estimation the estimate follows the encoder bitrate and the policy never goes above the
rendition it used before the step.

The low-latency model also plays the stream out. The playhead starts three seconds behind the live edge, the target
latency. An emission unit is due at its media start plus that latency. When its last byte arrives later, playback
stalls for the difference, and the latency grows by the same amount. While the player is not stalled, it recovers
3% of each unit's duration, the top of the catch-up band in [live latency](live-latency.md), until the latency is
back at the target. `LowLatencyRun` reports the stall count, the total stall time, the highest latency and the latency
after each segment.

`low_latency_simulation_test.cc` fixes these limits for both protocols with burst estimation:

- A step up from 1.2 to 8 Mbps and steps down from 8 Mbps to 4, 2.5 and 1.6 Mbps cause no stall. The latency stays at
  the target, and the policy settles on a rendition the link sustains.
- A collapse from 8 to 1.2 Mbps costs at most two seconds of stalls in total, never raises the latency by more than two
  seconds, and ends within 300 ms of the target. The policy needs one segment to notice the drop, so a collapse of more
  than about a factor of five cannot be stall-free. The measured figures are about 1.4 s (LL-DASH) and 1.6 s (LL-HLS) of
  stalls.
- The committed step drop, oscillation and ramp traces stall for at most 100 ms and never raise the latency by more
  than 100 ms.
- The committed outage trace, which carries nothing for 20 s, stalls for 15 to 20 s, never raises the latency by more
  than 20 s, and recovers part of that delay before the trace ends.

These runs model bandwidth, the estimator and the policy only. They keep the three-second buffer fixed in the policy
snapshot and do not model the live latency controller, so they do not replace measurement against a live origin.

### LL-HLS quality and stall baseline

`LowLatencyHlsBaselineTest` runs the burst estimator and default ABR policy
through the full 120 seconds of each committed trace. The last timestamp marks
the end of the replay, so the ramp includes its 5 Mbps phase. To read the
per-trace JSON reports, run this after building `umbra_abr_unittests`.

```sh
ctest --preset debug -V -R LowLatencyHlsBaselineTest
```

The report uses the D-11 metrics. Rebuffer ratio divides stall time by media
duration plus stall time. Bitrate efficiency divides the time-weighted selected
rendition bitrate by the same trace-weighted throughput the ordinary simulator
uses. Switch rate counts changes between adjacent segments per minute of media
and excludes the initial rendition selection. The model starts at its target
live latency, so startup delay is zero and the initial live offset does not
count as a stall.

`test/umbra/abr/ll_hls_baseline.csv` records the measured values and provisional
limits for this synthetic model. Step drop, oscillation, and ramp retain a
100 ms stall allowance. The outage has no throughput for 20 seconds and must
cause between 15 and 20 seconds of stalls. The quality floor allows a 10%
decrease from the measured bitrate efficiency on three traces. The ramp has
a tighter floor of 0.092 to catch a replay that never leaves the lowest
rendition. The switch-rate ceilings allow up to a 10% increase from the
measured rates. The checks use the existing D-11 evaluator.
