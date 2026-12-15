# Apple sample buffers

[ADR-0045](../adr/0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md) makes the
sample-buffer pipeline the default Apple playback path. Umbra demuxes and Penumbra hands compressed samples to
`AVSampleBufferVideoRenderer` as `CMSampleBuffer` objects. The `penumbra::apple_core_media` library
(`penumbra/apple/core_media_convert.*`) is the first building block of that path: it converts the interface types
into Core Media types and nothing else. It owns no renderer, queue or clock, and it builds only with
`LUX_PORT=apple`.

| Function | Purpose |
|----------|---------|
| `CreateVideoFormatDescription` | Builds a `CMVideoFormatDescription` from a video `StreamInfo`. |
| `CreateVideoSampleBuffer` | Wraps one `EncodedSample` in a ready `CMSampleBuffer`. |
| `CreateAudioFormatDescription` | Builds a `CMAudioFormatDescription` from an audio `StreamInfo` (AAC, AC-3, E-AC-3). |
| `CreateAudioSampleBuffer` | Wraps one compressed audio `EncodedSample` as a one-packet `CMSampleBuffer`. |
| `ToCoreMediaTime`, `FromCoreMediaTime` | Convert `MediaTime` and `Timestamp` to and from `CMTime`. |

## Format descriptions

H.264, HEVC and AV1 are supported. The codec record that the container stores (`avcC`, `hvcC` or `av1C`, as
`StreamInfo::codec_config`) is attached unchanged as a sample description extension atom, so Core Media and
VideoToolbox read the parameter sets and profile from the record itself. A record that is too short, has the wrong
version or marker, or is missing is refused with `InvalidArgument`. Other codecs return `Unimplemented`.

The description also carries:

- The colour primaries, transfer function and matrix, when the stream states a code that Core Media names. Codes
  without a Core Media name, and unspecified codes, add nothing so that the decoder falls back to the bitstream.
- The full-range flag, only when the stream states its range.
- The pixel aspect ratio, only when it differs from one to one.

HDR static metadata and Dolby Vision configuration are not mapped yet. They arrive with the HDR output work in
[#261](https://github.com/LuisAhumadaMartens/lux/issues/261).

## Sample buffers

A sample buffer holds one sample. Its timing entry carries the duration, presentation time and decode time of the
`EncodedSample`; unknown values become invalid `CMTime` values. Samples that are not key frames carry the
`kCMSampleAttachmentKey_NotSync` attachment.

- **Zero copy.** The block buffer points at the memory of the `SharedBytes` and keeps a reference to it until Core
  Media releases the block. Core Media treats the block as writable, so the bytes must stay read-only. This holds
  while samples are clear; an encrypted sample is refused with `Unimplemented`, and FairPlay support in M9 has to
  decide where decryption output lands.
- **Length-prefixed units.** H.264 and HEVC samples must be length-prefixed with the length size that the codec
  record declares. Samples that arrive in Annex B form (`NalUnitFraming::kAnnexB`) are converted to that form in a
  copy. Start codes of three or four bytes and trailing zero bytes are handled. A sample without a start code is
  refused.
- **Timestamps.** A `Timestamp` keeps its time base exactly when the denominator fits a 32-bit timescale, as with
  the 90 kHz and 1001/30000 bases. Otherwise it is rounded to a microsecond. `MediaTime` always uses a microsecond
  timescale and rounds to the nearest microsecond on the way back.

## Video output

The `penumbra::apple_video` library (`penumbra/apple/sample_buffer_video_feed.*` and
`penumbra/apple/sample_buffer_video_output.*`) feeds those sample buffers to the display. It has two parts.

`SampleBufferVideoOutput` wraps an `AVSampleBufferDisplayLayer` and enqueues through its `sampleBufferRenderer`
(`AVSampleBufferVideoRenderer`, iOS and tvOS 17, macOS 14). It reports readiness, status and
`requiresFlushToResumeDecoding`, calls back when the renderer is ready for more data, and can notify when the
clock reaches a media time. The output joins a caller-supplied `AVSampleBufferRenderSynchronizer` (the audio
output exposes its own through `SampleBufferAudioOutput::Synchronizer`) so audio and video share one clock, or it
creates a synchroniser of its own for video-only playback. `DisplayLayer` returns the layer for the UI to host.
A failed renderer maps to `DataLoss` for a decode failure, `Unavailable` when the media services were reset or the
session was interrupted, and `Internal` otherwise.

`SampleBufferVideoFeed` sits between the pipeline and any `SampleBufferVideoRenderer`, so its rules are tested
against a fake renderer without a decoder:

| Rule | Behaviour |
|------|-----------|
| Seek tickets | `Flush` flushes the renderer, drops the recovery journal and returns a new ticket. `Enqueue` with an older ticket returns `Aborted` and enqueues nothing, so a callback that raced a seek cannot show a stale frame. |
| Key frame first | After a flush the first sample must be a key frame (no `NotSync` attachment); a delta frame returns `FailedPrecondition`. |
| Back-pressure | A renderer that is not ready returns `ResourceExhausted`; the caller waits for the ready callback and retries. |
| Late frames | A sample whose presentation end is at or behind the playhead gets `DoNotDisplay`, so it is decoded for reference but never shown. The feed counts them. |
| Session recovery | The feed keeps the samples since the last key frame, up to `max_recovery_bytes` (64 MiB). When the renderer reports `requiresFlushToResumeDecoding` (for example after the app returns from the background) the feed flushes it and re-feeds the journal from the key frame, resuming across back-pressure with `Pump`, without reloading the source. |
| Unrecoverable | If the group of pictures outgrew the journal, recovery returns `DataLoss`, advances the ticket and requires a new key frame, so the caller seeks back to one. |

`SampleBufferVideoFeedStats` counts enqueued, late, stale, recovered, re-fed and unrecoverable samples for the QoE
metrics.

## Audio

[Apple audio](apple-audio.md) describes the audio conversions, the renderer output, and the audio session.

## Tests

`penumbra_apple_core_media_test` runs the conversions against the H.264, HEVC and AV1 clips in
`test/fixtures/decode`, read through the Umbra MP4 demuxer. It checks the record bytes, the dimensions, the colour
extensions, the timing and attachments of every sample, the zero-copy pointer and the lifetime of the bytes. It
also decodes every sample of the H.264 and HEVC clips through a `VTDecompressionSession` and expects one frame
per sample at the clip's size; a machine whose VideoToolbox lacks a decoder skips that case.

Build and run it on macOS with:

```sh
cmake --preset debug -DLUX_PORT=apple -B build/apple
cmake --build build/apple --target penumbra_apple_core_media_test
ctest --test-dir build/apple -R penumbra_apple_core_media_test
```

`penumbra_apple_video_test` checks every feed rule with a fake renderer, including 100 random seeks that must not
let a stale sample through. It also plays the H.264, HEVC Main and HEVC Main10 clips to their last frame through a
real display layer, runs 100 random seeks against it and expects no renderer failure, and checks the shared
clock. Build and run it as above with the target `penumbra_apple_video_test`.

## Not covered yet

The frame-accurate drop and late-frame reports from the renderer itself, the software fallback for AV1, the
enqueue-ahead scheduling, the Penumbra port that owns the output, and the device, background and
foreground runs remain in [#204](https://github.com/LuisAhumadaMartens/lux/issues/204). The audio path
is [#205](https://github.com/LuisAhumadaMartens/lux/issues/205), described in [Apple audio](apple-audio.md).
