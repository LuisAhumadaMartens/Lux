# Buffer goals and sample accounting

[ADR-0034](../adr/0034-buffer-model-and-memory-budgets.md) sets time goals and byte limits for the loader and
sample queue, and [ADR-0049](../adr/0049-report-port-readiness-and-starvation-and-keep-the-forward-buffer-in-umbra.md)
gives the sample queue one owner, `umbra::pipeline::SampleStore` (see
[presentation flow](presentation-flow.md#sample-store-and-ready-state)). `BufferManager` is the policy boundary in
`umbra::pipeline`: it decides, from the store's levels, whether Umbra may ask a source for more samples and where
the back buffer ends. It holds no samples. Port grants only drain the store and never start or stop a request.

## Configuration

The `buffer.*` schema is in [`settings/schema/buffer.toml`](../../settings/schema/buffer.toml). Its live values map
to the same-named `BufferManager::Config` fields. `SetBufferConfig` applies a validated replacement immediately;
the next fill pass observes it. The constructor of `PlaybackStateMachine` keeps the configured values. Only the
low-memory profile lowers them, to the profile's limits, as [memory profiles](memory-profiles.md) describe.

The initial defaults are 30 seconds forward, 10 seconds behind, a one-second start threshold and a four-second
rebuffer threshold. The provisional desktop caps are 128 MiB video and 16 MiB audio. They are configuration
starting points; constrained ports can supply lower values through `BufferBudgets`, which can only lower a cap.

## When Umbra fetches

`CanFetch` answers for one track and one decision:

- The buffered end of the track's samples in the store is less than the forward goal ahead of the playhead. A track
  whose buffered end is unknown has nothing ahead.
- The store's bytes for the track's media type, audio or video, are below the active byte cap. An adaptive source
  also holds its own segment requests to the cap ([one budget](#one-budget-for-adaptive-playback)).
- Optionally, a lower limit than the goal. The state machine passes the amount that gives `HAVE_ENOUGH_DATA` while
  the element is paused, has not been played and has `preload` other than `auto`, so that `preload="metadata"`
  does not download the whole forward goal.

For adaptive playback, the source uses the same playhead and forward goal to limit segment requests. Delivering a
batch to the store does not advance that window. The [adaptive source](adaptive-source.md) describes how an
outstanding request resumes as playback advances or a DASH stream crosses a period gap.

When the byte cap is exhausted, the machine first removes the read samples behind the playhead and asks again, so a
back buffer can never starve the forward buffer. Unread samples are never evicted. If they alone exceed the cap,
fetching waits until the port drains them.

The request size is `PlaybackStateMachine::Config::fetch_batch_samples` (32 by default). The check runs after the
source opens or seeks, after each batch, after each port grant and port event and on every `timeupdate` tick.

## Back buffer and pressure

`BackCutoff(position)` is the playhead minus `buffer.back_goal_ms`. The machine passes it to
`SampleStore::EvictBefore`, which removes read samples before the last read keyframe at or before the cutoff, so a
restart point always remains.

A port pressure notification is posted to the control sequence and reduces the active byte caps and the forward
goal while the signal is active. Moderate pressure uses three quarters of each value and critical pressure uses one
half, with a one-second minimum forward goal. Under pressure the back cutoff is the playhead itself, so the whole
back buffer is evicted, and fetching stops once the lowered goal or cap is reached. Media ahead of the playhead is
not removed, because its source would have to rewind. These pressure reductions are provisional until they are
measured on constrained devices.

An actual quota response from a port needs the quota integration work described by ADR-0034.

## One budget for adaptive playback

A sample of an HLS or DASH stream can be held by the adaptive source's queue, by the store and by the port, often by
more than one of them at once. `umbra::pipeline::SampleLedger` counts its payload once, per media type, from the time
the source queues it until the last holder releases it. The queue charges each sample by wrapping its bytes in an
owner that gives them back when its last copy goes, so a port needs no new call: releasing a sample is enough. A copy
that the state machine decrypts for the port is a second allocation and is charged as well. Container headers around
the samples are not counted.

The source asks for another segment only while the ledger is below the cap for that media type, so one segment per
stream can go over it. When the ledger reaches a cap the machine also removes the read samples behind the playhead,
as it does when the store alone reaches it.

What a port keeps is its own choice, so the cap alone could stop playback for good: a port that keeps more than the
cap would never receive the media it waits for. The source therefore still requests one segment at a time when its
queue is empty and it has less media ahead of the playhead than the larger of the start and rebuffer thresholds,
capped at the forward goal. This also lets a restarted track fetch its first segment while the port still holds the
media it replaces.

Each adaptive source has its own ledger, so an interstitial's source has its own budget, as ADR-0034 gives ad
prefetch. Progressive and elementary stream sources have no ledger; the store's bytes are their only count.

## State and events

The start threshold controls the transition to `HAVE_FUTURE_DATA` after a load and after a seek; the rebuffer
threshold controls the same transition after the port reported `kStarved`, until it presents again. Neither lowers
`readyState`: while the port presents, a buffer that shrinks below a threshold keeps `HAVE_FUTURE_DATA`, and only
`kStarved`, a seek or a new source ends it. The amount ahead is the store's buffered end minus the position, so both
thresholds are reachable on every port, whatever the port grants. Both are capped at the forward goal. Existing
`readyState` transitions continue to derive `waiting`, `canplay` and `canplaythrough` in one place in
`PlaybackStateMachine`.

## Tests

`SampleLedgerTest` covers shared and released bytes. `AdaptiveBufferTest` measures the allocations behind HLS and
DASH samples with a short and a long forward goal, and drives a port that keeps everything it was given.
`BufferManagerTest` covers the forward goal, the playhead origin, goal limits, byte caps per media type, pressure
reductions, port budgets, the back cutoff and live config changes. `MachineTest` covers the fill loop and the drain
loop with the fake port and the fake source: requests stop at the goal with no port grant, at most one request is
outstanding per track, requests resume when the playhead advances, grants wait for the next batch and carry end of
stream, a write never exceeds its grant, the rebuffer threshold is reachable with a three-sample grant, writes alone
do not resume a starved port, clips as long as and longer than the goal end, `buffered` follows the store, the byte
cap, memory pressure and `preload` limits. Pipeline tests use no wall-clock delays.
