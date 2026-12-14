# Live latency controller

[ADR-0046](../adr/0046-hold-live-latency-with-one-controller-and-a-narrow-catch-up-rate-band.md) fixes one controller
for HLS, LL-HLS, DASH and LL-DASH. It holds the distance from the live edge by varying the playback rate inside a
narrow band and seeks to live when the distance is too large for rate alone. The implementation is in
`umbra/pipeline/live_latency_controller.*`. It reads no clock and calls no port, so tests drive it with simulated
time.

The controller is not yet wired into the player. The [live timeline](live-timeline.md) now gives it the live edge,
the target and `seekToLive()`; the wiring, the latency measurement harness and the cadence test belong to #219 and
#369. The [producer reference times](dash-live.md#producer-reference-times) of DASH `prft` boxes give a second,
wall-clock measurement of the same latency for the harness. The published edge is a step function, so the wiring
must smooth the latency as
[ADR-0060](../adr/0060-publish-one-live-timeline-from-the-source-and-decide-live-state-in-the-state-machine.md)
describes.

## Inputs and decisions

The caller reports a `LiveLatencySample` on its own cadence: the current time, the latency (the live edge minus the
playhead) and the forward buffer, all in milliseconds. `Update` returns a `LiveLatencyDecision`:

| Action | Meaning |
|---|---|
| `kHold` | Keep the current rate. |
| `kSetRate` | Apply `rate`. The controller never repeats a rate it has already emitted. |
| `kSeekToLive` | Seek so that the latency becomes `seek_latency_ms`, which is the current target, and play at normal speed. |

Every decision carries a reason that the caller can log or report in the statistics.

Pitch preservation is the port's job under [ADR-0024](../adr/0024-media-clock-and-av-sync.md). The controller only
chooses the rate.

## Policy

The checks run in this order on every sample.

1. **Seek.** A latency over `live.max_latency_ms` seeks to the target. A cooldown (`seek_cooldown_ms`, 5 seconds)
   stops a seek storm when a seek does not bring the latency down, and the controller falls back to the maximum
   catch-up rate while it waits.
2. **No rate control.** When the port cannot change the rate, or catch-up is off, the controller holds normal
   speed and relies on the seek rule alone.
3. **Low buffer.** Below `low_buffer_ms` the controller plays at the minimum rate so that the buffer can refill, and it
   keeps doing so until the buffer reaches `low_buffer_resume_ms`. This is hysteresis, so a buffer that hovers near the
   threshold does not make the rate flap.
4. **Too close to the edge.** A latency below `live.min_latency_ms` plays at the minimum rate.
5. **Proportional catch-up with hysteresis.** The error is the latency minus the target. Correction starts when the
   error exceeds `enter_tolerance_ms` and stops when it falls below `exit_tolerance_ms`. While correcting, the rate is
   `1 + rate_per_second_of_error × error` in seconds, clamped to the band and quantised to the port's rate step. A
   band narrower than the step collapses to normal speed.

The target grows by `rebuffer_growth_ms` after each rebuffer, up to `live.max_latency_ms`, as ADR-0046 requires. It
does not shrink again within the same load. The ADR adds a PI controller only if the ABR simulator (#122) shows a
steady-state error, and the simulation tests here show none.

## Configuration

`ResolveLiveLatencyConfig` builds a `LiveLatencyConfig` from a settings snapshot and the signals of the manifest.
The precedence for each of the target, minimum and maximum latency is:

1. A value that differs from the schema default. This covers the app, the user and a per-source override. A value
   explicitly set to the default is indistinguishable from an unset one, so the manifest still wins in that case.
2. The manifest. `ReadLiveManifestSignals` takes the HLS `PART-HOLD-BACK` (only in low-latency mode), then
   `HOLD-BACK`, then the DASH `suggestedPresentationDelay`.
3. Three target durations, when the manifest gives only the segment duration.
4. The schema default.

A target taken from the manifest or from the schema is clamped into a minimum or maximum that was configured. A
minimum or maximum that was not configured widens around the target, so a manifest `HOLD-BACK` of 30 seconds does not
fail against the provisional 10 second maximum. A configured minimum, target and maximum that are out of order are
rejected with an invalid-argument status, as the settings descriptions promise.

The rate band comes from `live.catchup.min_rate_percent` and `live.catchup.max_rate_percent`. The manifest may narrow
the band but never widen it, and normal speed always stays inside it.

### DASH `ServiceDescription`

`ParseDashMpd` reads the first `ServiceDescription` of a dynamic MPD that applies to every client or carries the scope
`urn:dvb:dash:lowlatency:scope:2019`, and stores it in `LiveInfo::service_description`. `Latency` supplies the target,
minimum and maximum in milliseconds, and `referenceId`. `PlaybackRate` supplies the minimum and maximum rate. These are
hints, so the parser never rejects an MPD for them. It drops a `Latency` element whose values are not in the order
minimum ≤ target ≤ maximum, a `PlaybackRate` element whose minimum exceeds its maximum, and any value that is negative,
not a number, longer than 24 hours (latency) or outside 0.25 to 4 (rate), and logs a warning.

`ReadLiveManifestSignals` ranks the `ServiceDescription` target over `PART-HOLD-BACK`, `HOLD-BACK` and
`suggestedPresentationDelay`, and passes its bounds on as the manifest minimum and maximum latency and the manifest rate band. The setting
`dash.ll.use_service_description` (default on) turns this off. The configuration precedence stays as described earlier, so an
app setting that differs from the schema default still wins, and the manifest may only narrow the catch-up rate band.

### DASH `Resync`

The parser also keeps the `Resync` elements of a Representation, or of its Adaptation Set when the Representation has
none, as `DashTrackExtension::resyncs`: the SAP type (0 to 6), the interval `dT` converted with the `timescale` of the
`SegmentTemplate` or `SegmentBase` and the `marker` flag. Nothing consumes them yet. Starting decode at the closest
resync point after a join belongs to chunked CMAF fetching (#226), and the resync on large drift needs the live
timeline of #218.

## Tests

`test/umbra/pipeline/live_latency_controller_test.cc` covers each rule in this note, the precedence of the configuration and
four closed-loop simulations. The simulations model a stream whose latency changes by `(1 − rate)` per second and check
convergence from behind the target and from too close to the edge, one seek when the start is far beyond the maximum,
few rate changes and convergence to a target that a rebuffer has grown.
