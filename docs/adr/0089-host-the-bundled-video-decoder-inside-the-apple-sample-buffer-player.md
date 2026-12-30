# 0089 — Host the bundled video decoder inside the Apple sample-buffer player

- **Status:** Accepted on merge
- **Date:** 2026-12-28
- **Decider:** @LuisAhumadaMartens
- **Issue:** [#204](https://github.com/LuisAhumadaMartens/Lux/issues/204)

## Context

[ADR-0067](0067-play-apple-sample-buffers-through-a-port-owned-player-that-reuses-the-presentation-controller.md)
chose how a stream with no system decoder still plays on Apple: decode it in a worker and enqueue the decoded pictures
as uncompressed sample buffers on the same display layer, so the path stays punch-out only and the synchroniser stays
the clock. It left the path unbuilt and said that the recovery journal would hold compressed samples and that the
decoder would run again from the last key frame after a flush. Most iPhones before the 15 Pro and every Apple TV have
no AV1 hardware, so the path decides whether AV1 plays on them at all.

Building it raised five questions that ADR-0067 does not answer:

1. Where the decoder sits, given that the player must not link a codec library and ports never depend on each other.
2. What bounds the decoded pictures. A 1080p picture is about 3 MB and a 2160p picture about 12 MB, and the
   `enqueue_ahead` window of 500 ms was sized for compressed samples.
3. What the presentation controller sees, when samples that Umbra has delivered may not be decoded yet.
4. What the recovery journal holds, when every decoded picture can be shown on its own.
5. Who chooses the path, and what the capability answers say about it.

## Decision drivers

- The states must describe what can be shown. A decoder that falls behind is starvation, not a run of late frames
  behind a running clock.
- The port conformance kit runs against this path without special cases.
- A return from the background replays without decoding again and without reloading the source.
- The player stays testable without a codec library, on a fake decoder and a fake session.

## Considered options

Structure:

1. **The player hosts a `penumbra::Decoder`** that a factory in its dependencies creates.
2. **A decoding renderer** behind `SampleBufferVideoRenderer`, which takes compressed sample buffers and decodes
   them itself.
3. **The reference player with a Metal presenter** for these streams. ADR-0067 already rejected it.

Recovery:

1. **Journal compressed samples and decode again** from the last key frame, as ADR-0067 wrote.
2. **Journal the pictures that are still ahead** and replay them.

## Decision

Chosen options: **1 for the structure and 2 for the recovery.** The second amends the recovery sentence of ADR-0067;
the rest of that decision stands.

### The seam

`SampleBufferPlayerDependencies::software_video_decoder` is a factory that returns a `penumbra::Decoder`, the
interface the decoder chain of the desktop port already implements. When the factory is set, the video track of that
player decodes through it for the life of the player. The player gives the decoder its own seek tickets, so an event
of an older ticket is dropped by comparison alone.

The decoder calls back on its worker. A relay turns a decoded picture into a sample buffer there, so the copy stays
off the control sequence, and posts the result to the control sequence, where the player alone changes its state.

### Pictures

`DecodedVideoSampleFactory` copies a picture into a pixel buffer from a pool that is backed by an `IOSurface`, in the
two-plane 4:2:0 layout the display layer takes: 8 bits or 10 bits, video or full range. Planar chroma is interleaved
and 10-bit samples move to the high bits. The buffer carries the colour primaries, transfer function, matrix and pixel
aspect ratio, and the sample buffer carries the presentation time and duration of the picture. It has no `NotSync`
attachment, so each picture is a sync sample.

A decoded picture does not say which input configuration produced it, and presentation order can differ from the
order of the input. The bundled decoder therefore keeps one pixel aspect ratio for the life of the player. A write
that changes it fails with `Unimplemented` and `CanChangeType` answers `false`, so Umbra lets the pictures already
accepted play out and creates a new player. The system decoding path changes the ratio in place, because each sample
buffer there carries its own format description.

The same holds for the [rotation](../architecture/port-contract.md#video-rotation): the player keeps the one its stream
was opened with, submits every decoded picture with it and refuses a write that changes it.

### Flow

| Stage | Rule |
|-------|------|
| Umbra to the player | A grant is issued while less than `enqueue_ahead` of accepted media lies ahead of the clock, counting samples that wait, samples in the decoder and decoded pictures alike. A run of samples that decodes to nothing does not stop the grants: an idle decoder with nothing ahead asks for more. |
| Player to the decoder | Accepted samples wait in a list. The decoder receives them when it has granted and fewer than `software_frames_ahead` pictures (8, the reference player's limit) are staged or enqueued ahead of the clock. |
| Decoder to the renderer | A picture joins the staging list, and everything after that list is the path of ADR-0067. |
| Controller | The level of the track counts decoded pictures only, and its input has ended when the decoder reports its end, not when Umbra does. A video clock master whose decoder falls behind therefore starves and prerolls again. |
| Tick | A quarter of the time the picture limit covers, when that is shorter than a quarter of `enqueue_ahead`. |

### Seeks and recovery

A seek or a flush drops the waiting samples and flushes the decoder with the new ticket. The relay discards a picture
that ends at or before the target before it is copied, since it would never be shown.

The recovery journal holds the pictures from the one under the playhead onwards. Each is a sync sample, so a renderer
that needs a flush after the background is fed those pictures again and the decoder is not involved.

### Failures

A transient decoder error counts one corrupted frame and playback goes on. Any other decoder error is forwarded as it
is, once per generation. A write the decoder refuses is a decode error with the recreate hint, or a capability error
when the decoder answers `Unimplemented`. A picture in a layout the factory cannot wrap is a fatal capability error.

### Choosing the path

The port chooses when it creates a player, and the choice holds for that player.
`AppleCapabilityProvider::SelectVideoPath` answers with the system when the system can decode the stream, and with
the bundled decoder otherwise, when the port has one for the codec. `decode.prefer_hardware` set to `never` picks
the bundled decoder for any codec it covers. A capability answer for a stream that only the bundled decoder can play
is supported, smooth up to the rate the provider already uses for software decoding, and not power efficient.

`ApplePortOptions::software_video` names the codecs and the factory. It is empty by default: this decision adds no
codec library to the Apple build.

## Consequences

**Positive**
- The player and the port link no codec library, and every rule above is tested on a fake decoder. One case plays
  pictures to the end through the real display layer.
- The port conformance kit runs a second case, `AppleSoftwareVideo`, with the same results as the first.
- Recovery costs no decoding and holds no more pictures than the renderer was already given.

**Negative / costs**
- Each picture is copied once. A zero-copy path would need the decoder to write into pool buffers.
- The decoder's `Flush` waits for the frame it is decoding, on the control sequence.
- A picture with no duration that starts before a seek target is discarded even when it would cover the target.

**Follow-ups**
- Bundle dav1d as the decoder for AV1. It needs the dav1d decoder of the desktop port in a library both ports can
  link, dav1d for the Apple triplets, and a decision on the XCFramework size budget, which dav1d in four slices
  exceeds.
- The runs on the reference devices of [#204](https://github.com/LuisAhumadaMartens/Lux/issues/204).

## Pros and cons of the options

### A decoding renderer
- Good, because the player would not change.
- Bad, because the readiness of the renderer would mix two kinds of back-pressure, the controller would count
  compressed samples as presentable, and the journal would have to decode again.

### Journal compressed samples and decode again
- Good, because it is one journal rule for both paths.
- Bad, because nothing needs it: an uncompressed picture has no decoder session to lose, and decoding a group of
  pictures again delays the first frame after the application returns.

## References

- [Apple sample buffers](../architecture/apple-sample-buffers.md)
- [Decoder chain](../architecture/decoder-chain.md)
- [Apple: AVSampleBufferDisplayLayer](https://developer.apple.com/documentation/avfoundation/avsamplebufferdisplaylayer)
- [Apple: CVPixelBufferPool](https://developer.apple.com/documentation/corevideo/cvpixelbufferpool)
