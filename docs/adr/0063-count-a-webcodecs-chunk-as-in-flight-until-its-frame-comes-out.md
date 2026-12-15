# 0063 — Count a WebCodecs chunk as in flight until its frame comes out

- **Status:** Accepted
- **Date:** 2026-12-14
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1414

## Context

[ADR-0057](0057-play-the-webcodecs-path-through-the-reference-player.md) bounds the open `VideoFrame` objects of a
track: the decoder's chunks in flight, plus the track's `max_units`, plus two. It set the web port's decoder to 4
chunks in flight, and the port measured that as `4 − decodeQueueSize`.

A browser run that sampled the open frames at every animation frame found 13 on a stamped AV1 clip, above the bound
of 12 (#1414). A probe around `VideoDecoder` in Chromium 159 showed why `decodeQueueSize` is not the number of chunks
in flight:

1. **The queue ends where the codec begins.** The browser takes a chunk off the queue when it hands the chunk to the
   codec, not when the frame comes out. Every `dequeue` therefore made room for one more sample while the frames of
   the earlier chunks were still on their way, and the decoder was fed 6 chunks at a time where the design assumed 4.
2. **The codec keeps frames back.** The AV1 decoder held three chunks whose frames had not come out, with an empty
   queue, for as long as the stream played: its frame threads work on several frames at once. A decoder that
   reorders frames does the same.
3. **The end of the stream releases them together.** With the processor slowed four times, the last write carried
   5 chunks and `flush()` produced 8 frames at once, the 3 kept back and those 5, on top of 5 already open. At full
   speed the last write happened to carry one chunk, and the same run peaked at 11.

A VP8 and Vorbis run sampled the same way never exceeded 12.

## Decision drivers

- The bound must not depend on how fast the machine is or on which codec the browser chose.
- A codec that keeps frames back must still be fed: it gives no frame until it holds enough chunks, and WebCodecs
  has no event for a chunk that was decoded without an output.
- No timers in the decoder, so the host tests stay deterministic.
- The change stays inside the web port. The port contract and the reference player do not change.

## Considered options

1. **Keep `decodeQueueSize` and raise the documented bound** — no number is safe, because the excess grows with the
   delay between a `dequeue` and the outputs.
2. **Count a chunk until its frame comes out, with a fixed window of 4** — exact for a codec that keeps at most
   two frames back, and a deadlock for one that keeps four: it waits for a fifth chunk and the decoder waits for a
   frame.
3. **Count a chunk until its frame comes out, and admit one sample when the codec has emptied the queue and the
   window is still full** — the window grows only as far as the codec's own depth requires.
4. **Configure the codec with `optimizeForLatency`** — asks the codec to keep nothing back at the cost of its
   throughput. It is a hint that a codec need not follow, it cannot remove the frames that a stream's reordering
   requires, and it does nothing for point 1.
5. **Budget against the registry: submit only while open frames plus chunks in flight stay at or below 12** — exact
   at the end of the stream as well, but the decoder would need a notification for every closed frame, and a codec
   that keeps many frames back still needs the exception of option 3.

## Decision

Chosen option: **3**.

`WebCodecsDecoder` records the presentation time of every video chunk it submits. A chunk is in flight until an
output with the same or a later presentation time arrives: WebCodecs emits frames in presentation order, so a later
frame proves that an earlier chunk produced none. The decoder asks for samples only while fewer than
`kMaxChunksInFlight` (4) chunks are in flight, and for no more than the window has room for. It looks again after
every video output as well as after every `dequeue`, and the frame is delivered before the request it makes room
for.

One exception keeps a deep codec fed. A `dequeue` that leaves the browser's queue empty while the window is full
asks for one sample. At that moment the codec holds every chunk in flight and is working on the last one, so with
`withheld` frames kept back the chunks in flight never exceed `max(4, withheld + 2)`. A seek empties the window.

This supersedes one sentence of ADR-0057: the web port's decoder is bounded at 4 chunks in flight only for a codec
that keeps at most two frames back. The invariant itself stands. Stated exactly for the web port, where a write is
granted only below `max_units`, the open frames of a video track never exceed
`(max_units − 1) + max(4, withheld + 2) + 2`: 11 when the codec keeps back at most two frames, 12 for three and
`withheld + 9` beyond. Audio keeps `4 − decodeQueueSize`, because audio outputs are copied and closed at once.

## Consequences

**Positive**
- The bound follows from the code and no longer from timing. The stamped AV1 run peaks at 9 open frames with the
  processor at full speed and slowed two, four, eight and twelve times, where it reached 11 and 13 before.
- A chunk that produces no frame, such as a hidden reference frame, leaves the window with the next frame and
  cannot shrink it for good.
- The browser tests can sample every animation frame of every run with video.

**Negative / costs**
- The bound has a term the port does not choose. A codec that keeps many frames back raises it by as many, because
  a flush hands them over together.
- A codec that keeps three or more frames back has one chunk waiting behind the one it decodes, where it had up to
  four. If a request for samples takes longer to answer than a frame takes to decode, the codec idles in between.
- A codec that decodes several chunks at once has them counted as kept back, so its window grows to its depth.

**Follow-ups**
- None. Option 5 remains available if a hardware decoder shows a depth that matters.

## References

- [The bound on open frames](../architecture/web-webcodecs-path.md#the-bound-on-open-frames)
- [WebCodecs](https://www.w3.org/TR/webcodecs/), the `decode()` algorithm: the queue size falls when the chunk is
  passed to the codec, and outputs are emitted in presentation order.
