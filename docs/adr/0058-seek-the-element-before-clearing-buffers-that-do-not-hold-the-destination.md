# 0058 — Seek the element before clearing its buffers when no old media holds the destination

- **Status:** Accepted
- **Date:** 2026-12-13
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1019

## Context

[ADR-0055](0055-make-each-seek-generation-self-describing.md) fixed the order of a reset with a position in the
MSE driver: empty every source buffer, assign `currentTime`, then adopt the new epoch for snapshots. The order came
from #1002, when the media source had no duration and the element clamped an early assignment into the old buffered
range. Contract version 18 gave the element a timeline, so a position inside it is seekable whether or not it is
buffered, and the reason for clearing first no longer holds for every seek.

The browser tests of #1032 run the seek matrix on Linux WebKit, which plays MSE through GStreamer. A forward seek to
8.361 s presented the right first frame, but the element and the Lux `seeked` event reported 8.613 s, and the error
stayed while paused. The cause is in WebKit's source element
([`WebKitMediaSourceGStreamer.cpp`](https://github.com/WebKit/WebKit/blob/5b391e6d3b14d549908dad2c6695999291313f30/Source/WebCore/platform/graphics/gstreamer/mse/WebKitMediaSourceGStreamer.cpp#L652-L770)):

1. Removing media between the playhead and the last enqueued sample makes WebKit flush the stream without resetting
   the pipeline's running time. The stream's segment keeps the running time played since the last seek as its base.
2. That flush clears the flag that says the stream has handed a sample to the pipeline.
3. A seek flushes every stream with a reset of the running time, but skips the flush for a stream that has handed
   over nothing since its last flush. It still writes a new segment with a base of zero.

A removal of everything followed at once by a seek therefore leaves the pipeline's running time where it was, while
the new segment starts from zero. The clock runs ahead of the media by the time played since the previous seek:
0.252 s in the trace, and without bound in a long session. Drain-first is exactly that sequence. A seek issued while
the stream is still playing takes the full flush, and a removal after it finds nothing handed over and only clears
the queue.

Chromium, Firefox and Safari accept either order when the destination is not buffered. When old media still covers
the destination they do not: an element that seeks first can complete the seek on the old generation's media, and a
removal under a playhead that has already read from it needs another seek before the decoders are clean. Chromium
can otherwise stall until the next key frame.

## Decision drivers

- One native seek for each reset. A second seek is visible to the page and to the evidence recorder
  ([ADR-0052](0052-record-what-a-player-presents-in-one-log-and-check-it-with-one-tool.md)), which opens a ticket on
  every `seeking` event.
- The element must never complete a seek on media of an earlier generation.
- No user-agent detection. The order has to be chosen from what the driver can observe.
- A snapshot belongs to a generation only when the element is there (ADR-0055). That rule stays.

## Considered options

1. **Drain first, always** (ADR-0055). Keep the order and wait for WebKit to reset the clock.
2. **Seek first, always.** Assign the position, then remove.
3. **Drain first, then seek twice.** The second assignment takes the full flush and corrects the clock.
4. **Seek first when no old media holds the destination, drain first otherwise.**

## Decision

Chosen option: **4**, because it is the only one that keeps a single native seek, never lets old media complete it,
and removes the faulty sequence wherever the driver can tell that it is safe to do so.

A reset with a position runs in this order:

1. **Drain.** Every track's queue is disposed. An append in flight is aborted, a removal in flight is awaited. No
   operation of the old generation can add media after this step.
2. **Judge the destination.** The destination is free when it lies inside the element's `seekable` ranges and no
   track's buffered ranges come within half a second of it. The margin is wider than the tolerance any engine uses
   to treat a position next to a range as buffered.
3. **Seek ahead, if free.** The driver assigns `currentTime` and checks that the element reports `seeking`. With
   nothing buffered at the destination the element waits there.
4. **Empty.** Every track removes its whole buffered range.
5. **Seek behind, if not done.** When the destination was held, was not seekable, or the element did not start
   seeking, the driver assigns `currentTime` now, as ADR-0055 described.
6. **Adopt the epoch.** Snapshots carry the new epoch only from this point, in both orders. Snapshots sent between
   steps 3 and 6 carry the old epoch and update frame counters only.

A reset that replaces another one starts again at step 1. A replaced reset that already sought ahead leaves the
element seeking at its own destination; the newer reset judges its destination against the buffers as they are and
issues its own seek. A replaced reset is never stamped.

The MSE player, the port contract and `penumbra::kApiVersion` do not change. The player already ignores positions
from an older epoch and admits a position only once a snapshot of its generation shows it.

## Consequences

**Positive**

- A seek to media that is not buffered follows the order every web player uses: the element seeks, then the
  application replaces the media. On Linux WebKit the clock is correct after such a seek.
- The element stops presenting the old generation as soon as the seek is issued, not after the removals settle.
- A destination held by old media keeps the order that is deterministic on Chromium.

**Negative / costs**

- The driver has two orders, and the tests have to hold both.
- On WebKit's GStreamer ports, a seek to a destination that old media still holds keeps the wrong clock until WebKit
  resets the running time on a skipped seek flush. The browser tests state that limit instead of hiding it: they
  check the completion position on Linux WebKit only for a destination that was not buffered when the seek was
  issued.
- A burst of resets that arrive in separate tasks can issue more than one native seek, one for each reset that got
  as far as step 3. Each belongs to a seek the application asked for.

**Follow-ups**

- Report the skipped reset to WebKit, and drop the limit from the browser tests when a fixed build is pinned.
- A held destination could keep the old media and append over it. That changes what a reset discards and is not
  decided here.

## Pros and cons of the options

### Option 1 — Drain first, always

- Good, because it is one order and it is in place.
- Bad, because every seek on Linux WebKit ends with a clock that is wrong by the time played since the last seek.

### Option 2 — Seek first, always

- Good, because it is one order and matches what the element expects.
- Bad, because a held destination lets the element complete the seek on old media, and Chromium can stall when the
  media under a playhead that has read from it is removed without another seek.

### Option 3 — Drain first, then seek twice

- Good, because the clock is right on every engine.
- Bad, because every seek becomes two for the page and for the evidence log, on engines that had no fault.

### Option 4 — Seek first when the destination is free

- Good, because the common long seek takes the order that is sound everywhere.
- Good, because the condition uses only `seekable` and `buffered`.
- Bad, because short seeks inside the buffer keep the limit on one engine.

## References

- [Seek generations](../architecture/seek-generations.md), [web MSE output path](../architecture/web-mse-player.md)
- [ADR-0055](0055-make-each-seek-generation-self-describing.md),
  [ADR-0052](0052-record-what-a-player-presents-in-one-log-and-check-it-with-one-tool.md)
- [HTML: seeking](https://html.spec.whatwg.org/multipage/media.html#seeking)
- [MSE: range removal](https://www.w3.org/TR/media-source-2/#sourcebuffer-range-removal)
- [WebKit `MediaPlayerPrivateGStreamerMSE::doSeek`](https://github.com/WebKit/WebKit/blob/5b391e6d3b14d549908dad2c6695999291313f30/Source/WebCore/platform/graphics/gstreamer/mse/MediaPlayerPrivateGStreamerMSE.cpp#L248-L312)
