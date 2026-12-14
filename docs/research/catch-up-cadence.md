# Live catch-up and frame cadence

Last verified: 2026-12-14

[ADR-0046](../adr/0046-hold-live-latency-with-one-controller-and-a-narrow-catch-up-rate-band.md) holds live latency
with a playback rate between 97 and 103 percent. It says that at 24 fps with display resample a rate other than 1
"may cause occasional dropped or repeated frames" and asks for that claim to be tested against the cadence work of
[ADR-0024](../adr/0024-media-clock-and-av-sync.md) (#369). This note records the test and what it shows.

## Result

- **Dropped frames: refuted.** At 97, 100 and 103 percent, for 24, 23.976 and 25 fps content on 60, 120 and
  144 Hz displays, no frame was dropped in either sync mode. Every frame was held for the whole or the next whole
  number of refreshes that its exact share of the display gives, never fewer.
- **Repeated frames: confirmed, as cadence breaks.** With audio master, the band extremes add 15 to 458 cadence
  breaks a minute, where a frame is held one refresh longer or shorter than the cadence pattern. At 100 percent the
  same content shows 0 to 9 a minute (60 for 25 fps on 144 Hz). In four cases the rate leaves no cadence of up to
  five frames at all and motion is uneven throughout.
- **Display resample absorbs most of it.** In 11 of the 18 off-nominal cases the catch-up rate fits a cadence
  within `playback.sync.resample_max_change_percent` (1 percent), and display resample then shows at most one break
  a minute. In the other seven it falls back to audio master, as ADR-0024 says, with audio master's breaks.
- **The band stays at 97 to 103 percent.** A break costs one refresh (17 ms at 60 Hz, 7 ms at 144 Hz), is of the same
  kind as the breaks 23.976 fps already shows on a 60 Hz display at normal speed, and lasts only while the
  controller catches up. A narrower band would not remove breaks, since any rate other than 1 moves the content
  off its cadence; a wider band would add breaks in proportion. No rule that skips catch-up in a sync mode is
  needed.

The ADR's wording therefore holds for repeated frames and not for dropped ones, and it holds with or without
display resample, not only with it.

## Method

`CatchUpCadenceTest` in `test/penumbra_reference_player/catchup_cadence_test.cc` runs the shipping frame path on
virtual time (ADR-0015): a `MediaClock` at the playback rate and the resample ratio, and the `VideoFrameSelector`
that the reference player's frame queue calls at each refresh. A fake display ticks at exactly 60, 120 or 144 Hz,
starting 3/8 of a refresh after the clock so that frame boundaries never coincide with a refresh. Frames have
exact timestamps. Each case runs 60 seconds, about 1,400 to 1,550 frames.

- **Rate.** 97, 100 and 103 percent, the defaults of `live.catchup.min_rate_percent` and
  `live.catchup.max_rate_percent`, held for the whole run. They stand for the catch-up controller (#219), which is
  not built yet and would set these rates at the band's edges.
- **Display resample.** The ratio is the one that fits the content at the catch-up rate to the nearest cadence of up
  to five frames, if that needs no more than a 1 percent change; otherwise the case runs in audio master, as
  ADR-0024's fallback says.
- **Cadence.** The pattern is the one `VideoCadenceEstimator` gives for the content rate the clock actually plays
  (frame rate × playback rate × resample ratio). A break is a frame whose hold differs from the pattern at its
  position, after which the count realigns to the pattern.
- **Drops.** A frame counts as dropped when the selector passes over it or when it is never on screen.

The test asserts every count below, so any change to the clock, the selector or the estimator that moves them shows
up as a failure.

## Results

Breaks are per 60-second run. "No cadence" means the estimator finds no pattern of up to five frames whose drift
stays within its limit. Display resample's ratio is shown where it applies; "falls back" means no cadence fits
within 1 percent.

| Content | Display | Rate | Hold (refreshes) | Audio master: cadence, breaks | Display resample: ratio, cadence, breaks |
|---|---|---|---|---|---|
| 24 fps | 60 Hz | 97% | 2–3 | 3:2:3:2:3, 315 | 0.9913, 3:2:3:2:3, 1 |
| 24 fps | 60 Hz | 100% | 2–3 | 2:3, 0 | 1, 2:3, 0 |
| 24 fps | 60 Hz | 103% | 2–3 | 2:3:2:3:2, 403 | falls back, 403 |
| 24 fps | 120 Hz | 97% | 5–6 | 5:5:6:5:5, 331 | 0.9913, 5:5:6:5:5, 0 |
| 24 fps | 120 Hz | 100% | 5 | 5, 0 | 1, 5, 0 |
| 24 fps | 120 Hz | 103% | 4–5 | no cadence | falls back, no cadence |
| 24 fps | 144 Hz | 97% | 6–7 | 6:6:7:6:6, 201 | 0.9977, 6:6:7:6:6, 0 |
| 24 fps | 144 Hz | 100% | 6 | 6, 0 | 1, 6, 0 |
| 24 fps | 144 Hz | 103% | 5–6 | 6:6:5:6:6, 372 | 1.0044, 6:6:5:6:6, 0 |
| 23.976 fps | 60 Hz | 97% | 2–3 | 3:2:3:2:3, 278 | 0.9923, 3:2:3:2:3, 1 |
| 23.976 fps | 60 Hz | 100% | 2–3 | 2:3, 7 | 1.0010, 2:3, 0 |
| 23.976 fps | 60 Hz | 103% | 2–3 | 2:3:2:3:2, 405 | falls back, 405 |
| 23.976 fps | 120 Hz | 97% | 5–6 | 5:5:6:5:5, 388 | 0.9923, 5:5:6:5:5, 0 |
| 23.976 fps | 120 Hz | 100% | 5–6 | 5, 7 | 1.0010, 5, 0 |
| 23.976 fps | 120 Hz | 103% | 4–5 | no cadence | falls back, no cadence |
| 23.976 fps | 144 Hz | 97% | 6–7 | 6:6:7:6:6, 116 | 0.9987, 6:6:7:6:6, 0 |
| 23.976 fps | 144 Hz | 100% | 6–7 | 6, 9 | 1.0010, 6, 0 |
| 23.976 fps | 144 Hz | 103% | 5–6 | 6:6:5:6:6, 458 | 1.0054, 6:6:5:6:6, 0 |
| 25 fps | 60 Hz | 97% | 2–3 | 2:3, 75 | falls back, 75 |
| 25 fps | 60 Hz | 100% | 2–3 | 2:3:2:3:2, 1 | 1, 2:3:2:3:2, 1 |
| 25 fps | 60 Hz | 103% | 2–3 | 2:3:2, 15 | 0.9986, 2:3:2, 0 |
| 25 fps | 120 Hz | 97% | 4–5 | no cadence | falls back, no cadence |
| 25 fps | 120 Hz | 100% | 4–5 | 5:5:4:5:5, 0 | 1, 5:5:4:5:5, 0 |
| 25 fps | 120 Hz | 103% | 4–5 | 5:4:5, 30 | 0.9986, 5:4:5, 0 |
| 25 fps | 144 Hz | 97% | 5–6 | no cadence | falls back, no cadence |
| 25 fps | 144 Hz | 100% | 5–6 | 6:5:6:6, 60 | 1.0017, 6:5:6:6, 0 |
| 25 fps | 144 Hz | 103% | 5–6 | 6:5:6:5:6, 118 | 0.9986, 6:5:6:5:6, 1 |

No case dropped a frame. Every case showed all frames that became due except the one on screen when the run ended.

## Notes for the catch-up controller

- **Display resample changes the effective speed.** Where it applies, it multiplies the catch-up rate by up to
  1 percent. 24 fps at 97 percent on 60 Hz plays at 96.2 percent, and 23.976 fps at 103 percent on 144 Hz at
  103.6 percent. The controller (#219) should measure latency from the media clock, which already runs at rate times
  ratio, so it converges either way; the band bounds the rate it requests, not the speed it gets.
- **A rate can be chosen for its cadence.** In display resample, some rates inside the band fit a cadence within the
  resample limit and others do not. The controller may prefer a rate that fits over the band's edge, for example
  97 percent rather than 103 percent at 24 fps on 60 Hz when either would do. That is a choice for #219, not a
  requirement this test sets.

## Not covered

- **The controller itself.** These are fixed rates at the band's edges. The test is re-run with the controller's
  own rate changes, including the hysteresis between them, once #219 lands.
- **Cadence-driven selection.** ADR-0024 has frames shown for exactly their cadence count, with single-refresh drift
  corrections spaced as far apart as possible. Frame selection does not use the estimator yet (#90); today it shows
  the newest frame whose time has come. With the estimator wired in, breaks should fall to the minimum the rates
  allow, and this test then guards that.
- **Real displays.** Refresh intervals here are exact. Measured intervals, missed refreshes and present timing come
  from the platform (ADR-0030) and are not modelled.
