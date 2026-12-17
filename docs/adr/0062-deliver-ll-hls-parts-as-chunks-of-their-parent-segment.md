# 0062 — Deliver LL-HLS parts as chunks of their parent segment

- **Status:** Accepted
- **Date:** 2026-12-14
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #222

## Context

LL-HLS publishes a segment a piece at a time. `EXT-X-PART` lists each partial segment as the packager finishes it, and
`EXT-X-PRELOAD-HINT` names the next one before it exists. The parser already keeps all of this: the parts of a complete
segment in `Segment::hls_parts`, the parts of the segment still being written in
`HlsPresentationExtension::trailing_parts`, and the first hint of each type. Nothing downstream reads them. The
segment fetcher schedules whole segments from a `SegmentIndex`, so a low-latency playlist plays a whole segment
behind its own parts, and `PART-HOLD-BACK` (which [ADR-0060](0060-publish-one-live-timeline-from-the-source-and-decide-live-state-in-the-state-machine.md)
made the target latency) is measured from an edge the fetcher cannot reach.

Three things were undecided:

- where the segment that is still being written lives in the manifest model, given that `trailing_parts` hangs off
  the presentation while every rendition has its own media playlist;
- what the unit of delivery to the demuxer is, a part or a segment;
- how a hinted request, which is sent before the playlist says what the part is, stays consistent with the playlist
  that follows.

The escalation on #222 also asked for a response protocol version in the port contract for the Appendix B.1 profile
check. `penumbra::HttpResponseHead::protocol` already carries it, so the contract does not change.

## Decision drivers

- A part is not a self-contained segment. A transport-stream part that is not `INDEPENDENT` may start without PAT and
  PMT, and any part may start between key frames. Only the concatenation of a segment's parts is the segment.
- The demuxers already parse a segment that arrives in pieces: the LL-DASH chunked path appends at a running offset
  and ends the segment once.
- Everything that walks a `SegmentIndex` (the live window, seeking, delta merges, period splitting, ABR) assumes
  each entry is a complete, addressable segment. A change there touches every protocol.
- The fetcher positions each stream by media time. A hinted part has no duration until the playlist lists it.
- No new process-wide state, no port contract change, and whole-segment HLS must behave exactly as before.

## Considered options

1. **Parts as index entries.** Near the live edge the index lists parts in place of their segment.
2. **Parts as small segments.** The index is unchanged; the fetcher hands each part to the sink as a segment of its
   own.
3. **Parts as chunks of their parent segment.** The index carries the open segment beside its segment list, and the
   fetcher streams each part into the sink as the next bytes of the parent.

## Decision

Option 3.

### The open segment

`SegmentIndex::OpenSegment()` returns the segment the packager is still writing, or nothing. It is a
`manifest::HlsOpenSegment`: a `Segment` with no URI, whose `hls_parts` are the parts listed so far and whose duration
is their sum, plus the `TYPE=PART` preload hint. It is not an entry of the index: `size()`, `End()`, `FindByTime` and
`FindBySequence` describe complete segments only, as before. `OpenSegmentEnd(index)` is the end counting listed parts.

`ExplicitSegmentIndex` validates it (it follows the last segment in sequence, time and discontinuity; its parts have
durations and URIs; it spans exactly its parts) and compares it in `Equals`, so a reload that only adds a part counts
as a change. Every place that rebuilds an index carries it: the merge of a refresh, the alignment shift, the period
split and join, and pathway cloning. A playlist with `EXT-X-ENDLIST` has no open segment.

A merge keeps the earlier copy of a segment both playlists list, so the parts of a segment stay addressable for as
long as the segment stays in the window, well past the three target durations the draft asks for.

### The live edge

`LiveInfo::partial_window_end` is the earliest `OpenSegmentEnd` among the selected media playlists, when it lies
beyond `window_end`. `window_end` keeps meaning the end of complete segments. The HLS live timeline uses the partial
end as its edge only when the playlist plays at low latency; a playlist that fails the profile check or has
`hls.ll.enabled` off keeps the edge it had. Seeks and the join position are clamped to the same end.

### Delivery

`SegmentSink::SupportsPartialSegments(kind, track)` asks the sink whether a stream may be fed in parts. The adaptive
source answers yes while an HLS presentation plays at low latency, and no otherwise, so the fetcher falls back to whole
segments without a second switch.

A parent segment fetched in parts reaches the sink through the streamed path:

- every part's bytes arrive in `OnMediaChunk`, with an offset that runs across the parts of the parent and starts at
  zero for the first part delivered;
- the segment descriptor carries the parent's sequence number, keys, initialisation section and discontinuity
  sequence. Its start is the start of the first part delivered, so a stream that begins inside a segment maps
  timestamps from where its media begins. Its duration never overstates what is known;
- `OnMediaSegmentEnd` follows once the playlist has completed the parent and its last part has been delivered, or
  the stream has moved to another track and the parts in flight have been delivered;
- all chunks of one parent carry the generation its first chunk had. A switch that keeps requests in flight does not
  cut the parent short.

Each part is still one request with its own retry, byte range and AES-128 decryption (the parent's key and IV).

### Scheduling

The fetcher keeps a part cursor per stream: the parent's sequence number and the index of the next part.

- A complete segment the stream reaches at its start is fetched whole. It exists in full, and one request is cheaper
  than its parts.
- The open segment is fetched in parts.
- A stream that starts, switches, seeks or recovers inside a segment that lists parts begins at the latest
  `INDEPENDENT=YES` part at or before its position. Without one it begins at the segment: whole if the segment is
  complete, at its first part if it is open. Media before the position is trimmed as for any overlapping segment.
- When the open segment completes, the cursor continues with its remaining parts and then leaves it.
- A `GAP=YES` part is never requested; the cursor steps over its duration.
- A parent that leaves the window, or whose start no longer matches, drops the cursor, and the stream starts again
  by the rule above.

### Preload hints

When every listed part of the open segment has been planned, the stream requests the hinted part
(`hls.ll.preload_hints`, default true). The request blocks at the server and its bytes are delivered as they arrive.

- The hint is provisional. It occupies no media time until a playlist lists a part with the same URI and range
  start; then the cursor steps over that part without requesting it again.
- A hint without `BYTERANGE-LENGTH` is an open-ended request. It covers every later part of the same resource whose
  range lies inside what the request can still return, or did return once it has finished. Those parts are stepped
  over as they are listed; the first part outside it is requested normally.
- A hinted request that fails is not a stream error. A server may answer 404 for a hint that did not come true. The
  stream waits for the playlist to list the part and requests it normally, and does not request the same hint again.
- A hint the playlist contradicts or withdraws is cancelled. If bytes from it already reached the sink, the stream
  abandons the parent and starts again at the end of what it had delivered, by the independent-part rule.

`TYPE=MAP` hints are parsed and not yet requested.

### Server profile

The Appendix B.1 check gains its transport clause. The playlist refresher records the protocol of each media playlist
response in `HlsPresentationExtension::playlist_protocol`, and `DecideHlsLowLatency` plays at regular latency, with
the reason logged, when that protocol is HTTP/1.0 or HTTP/1.1 and the server asks for less than two target durations.
A transport that does not report the protocol (`kUnknown`, which is what the web port reports) passes: the client
cannot tell, and refusing would switch low latency off on every such port.

The refresher also copies `PART-TARGET` and `CAN-BLOCK-RELOAD` from each refreshed media playlist into the
presentation. Before this, a presentation loaded from a multivariant playlist never saw them and never played at low
latency.

### Settings

| Key | Type | Default | Meaning |
|---|---|---|---|
| `hls.ll.preload_hints` | boolean | `true` | Request the hinted part before a playlist lists it |

`hls.ll.enabled` keeps its meaning and now also governs part fetching.

## Consequences

- LL-HLS plays from parts with no change to the port contract or to any consumer of `SegmentIndex`.
- The last samples of a transport-stream segment are flushed when the playlist completes the segment, one reload
  after its last part arrived. Fragmented MP4 is unaffected.
- A hinted request spends most of its life waiting at the server. Its transfer time says little about the link, which
  the low-latency estimator of #220 has to account for.
- The adaptive source streams HLS media through the path LL-DASH uses, which until now only carried fragmented MP4.
  A source-level test and the scripted origin played through `lux-cli` cover transport-stream parts. Fragmented MP4
  and packed-audio parts are covered in the fetcher only.
- A stream with a `SAMPLE-AES` or `SAMPLE-AES-CTR` key plays at low latency too (#1492). Each part keeps the key that
  was active when the playlist listed it, every chunk carries its part's key, and the adaptive source swaps the
  decryptor when the key changes inside a parent.
- The scripted origin speaks HTTP/1.1, so its runs play two target durations back, where the profile is not
  required. A run closer to the edge needs an origin that speaks HTTP/2 or HTTP/3.
- Still open on #222: requesting `TYPE=MAP` hints, the mediamtx run, and the latency acceptance criterion it proves.

## Pros and cons of the options

### Option 1 — Parts as index entries

- Good: the fetcher needs no new concept.
- Bad: every index consumer has to learn that some entries are fragments of others, share a sequence number and may
  vanish; the live window, delta merge and period split all change for a protocol feature.

### Option 2 — Parts as small segments

- Good: small change in the fetcher.
- Bad: the sink resets the demuxer per segment, which breaks parts that are not independent; a hinted part has no
  duration when it is delivered; an open-ended hint spans several parts and fits no single one.

### Option 3 — Parts as chunks of their parent segment

- Good: matches what a part is; reuses the streamed path; the index keeps one meaning.
- Bad: the fetcher has to reconcile hinted requests with later playlists, and the segment end is signalled late.

## References

- [HLS draft §4.4.4.9 EXT-X-PART](https://datatracker.ietf.org/doc/html/draft-pantos-hls-rfc8216bis-22#section-4.4.4.9)
- [HLS draft §4.4.5.3 EXT-X-PRELOAD-HINT](https://datatracker.ietf.org/doc/html/draft-pantos-hls-rfc8216bis-22#section-4.4.5.3)
- [HLS draft Appendix B.1](https://datatracker.ietf.org/doc/html/draft-pantos-hls-rfc8216bis-22#appendix-B.1)
- [ADR-0046](0046-hold-live-latency-with-one-controller-and-a-narrow-catch-up-rate-band.md),
  [ADR-0060](0060-publish-one-live-timeline-from-the-source-and-decide-live-state-in-the-state-machine.md)
- [Segment fetching](../architecture/segment-fetching.md)
