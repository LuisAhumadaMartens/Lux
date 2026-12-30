# Video past a DASH period end

Last verified: 2026-12-29

#2407 asks why the published DASH-IF `periods_60` live vector fails
`conformance.dash_playback.dashif-livesim2-testpic-2s-multi-period-live`. This note records what a local
reproduction showed and what changed.

## Result

- **Cause of the local failures: a race at each period end.** The `testpic_2s` video has a composition offset of
  two frames and no edit list, so each period's first frame is presented 66.667 ms after the period start. The
  frames that fill that gap are the last two of the outgoing period's last segment, presented at and just after the
  period end. The source dropped outgoing samples at or after the period end only when the presentation already
  listed the next period as the outgoing segment began. Whether the refresh that adds the next period lands before or
  after that segment is a matter of timing, so some boundaries lost two frames and others did not.
- **Fix.** Outgoing video at or after the period end is held until the next period's first video sample arrives.
  Held samples presented before it are delivered, and only those at or after it are dropped, so a real overlap is
  still trimmed. Both orders now give the same frames.
- **Not explained.** The hosted Linux GCC failure of 17 December reported `waiting` after `playing`. It kept no log.
  Neither local run before the fix reported `waiting`, `stalled` or starvation, so this note does not explain that
  stall.

## Setup

The cloud machine cannot reach `livesim.dashif.org`, so the runs used
[livesim2 v1.16.0](https://github.com/Dash-Industry-Forum/livesim2/tree/v1.16.0) locally with its bundled
`testpic_2s` test asset, which has the published vector's codecs (`avc1.64001e`, `mp4a.40.2`), 2 s segments and
`/livesim2/periods_60/testpic_2s/Manifest.mpd`. The player was a Debug clang build of `lux-cli`, driven by
`test/conformance/dash_playback.py --live-periods` with its existing continuity and stall checks.

## Before the fix

| Run | CPU | Boundaries with two missing frames | Waits after `playing` |
| --- | --- | --- | --- |
| 1 | 4 cores | 4 of 6 | none |
| 2 | 1 core (`taskset -c 0`) | 1 of 6 | none |

In run 1 each boundary's outcome followed how far the playlist request came before the request for the outgoing
period's last video segment, from the livesim2 request log.

| Boundary | Playlist ahead of the last segment | Video at the boundary |
| --- | --- | --- |
| 19:55 | 66 ms | continuous |
| 19:56 | 184 ms | continuous |
| 19:57 | 279 ms | 66 667 µs missing |
| 19:58 | 292 ms | 66 667 µs missing |
| 19:59 | 280 ms | 66 667 µs missing |
| 20:00 | 297 ms | 66 667 µs missing |

Audio was continuous at every boundary in both runs, because the next period's audio starts at the period start.

## After the fix

| Run | CPU | Boundaries crossed by both sinks | Result |
| --- | --- | --- | --- |
| 3 | 4 cores | 7 | passed, including boundaries where the playlist came 280 to 662 ms ahead |
| 4 | 1 core (`taskset -c 0`) | 6 | passed |

`AdaptiveSourceTest.FramesPastThePeriodEndFillTheGapBeforeTheNextPeriodInEitherOrder` plays the same handover with
the next period listed before and after the outgoing segment, and expects the same contiguous frames.
`AdaptiveSourceTest.FramesPastThePeriodEndThatOverlapTheNextPeriodAreTrimmed` keeps the outgoing frame before the next
period's first frame and drops the two that overlap it. Both fail before the fix.

## Limits

Only video is held. Audio past the period end is still trimmed, partly where a frame straddles the end. When the
next period is listed only after the outgoing samples have reached the sink, an overlap with the next period cannot
be trimmed; that was already so before the fix.
