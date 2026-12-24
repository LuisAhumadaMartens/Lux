# FLV demuxer

The FLV demuxer (#371) is the own incremental parser that [ADR-0025](../adr/0025-demuxing-strategy.md) reserves for
FLV and that [ADR-0027](../adr/0027-protocol-scope-and-url-resolution.md) needs for the RTMP provider (#231). It
implements the [demuxer interface](demuxers.md#the-interface), so it runs through `ProgressiveSource` exactly like
the MP4, MPEG-TS, Matroska and packed-audio demuxers. The headers are `flv_demuxer.h`, `flv_script.h` and
`flv_streams.h` in `umbra/demux/internal_include/umbra/demux/`, and the target is `umbra::demux`.

The registry in `progressive_demuxer_registry.cc` returns `FlvDemuxer` for `SourceType::kFlv`. The sniffer already
recognises the `FLV\x01` signature ([data sources](data-sources.md#source-type-detection)). On the desktop port the
libavformat slot therefore no longer decides FLV playback: the [fallback policy](fallback-demuxer.md) sees an own
parser for the container and uses the slot only to retry a file that the own parser rejects before its first sample.

## Reading the file

An FLV file is a nine-byte header, then tags, each followed by a four-byte `PreviousTagSize`. The demuxer reads one
tag at a time and needs the whole tag in its [byte queue](demuxers.md) before it parses it. A tag is at most
16 MiB, so the queue stays bounded.

| Tag type | Handling |
|----------|----------|
| 8, audio | AAC (classic and Enhanced RTMP `mp4a`) and MPEG audio layer 3 (sound formats 2 and 14, and `.mp3`). Other sound formats leave the audio track unsupported. |
| 9, video | AVC, HEVC, AV1 and VP9 (see below). Video command frames, sequence-end packets and Enhanced RTMP metadata, multitrack and MPEG-2 TS packets are skipped. |
| 18, script data | The `onMetaData` AMF0 object is read for the duration, the frame size, and the key frame index. Any other script data is ignored. |
| other | Skipped by its declared size. A tag with the filter bit set (Adobe encryption) is rejected as unsupported. |

A tag that ends the input without its `PreviousTagSize` is still parsed. A tag that is cut short ends the stream
without an error, which is what a live source that disconnects looks like.

### Video

| Codec | Classic tag | Enhanced RTMP | Configuration record | Sample framing |
|-------|-------------|---------------|----------------------|----------------|
| H.264 | codec id 7 | `avc1` | `avcC` | Length-prefixed NAL units, `nal_length_size` from the record |
| HEVC | codec id 12 | `hvc1` | `hvcC` | Length-prefixed NAL units |
| AV1 | none | `av01` | `av1C` | Temporal-unit OBUs as in MP4 |
| VP9 | none | `vp09` | `vpcC` | Frame data as in MP4 |

Codec id 12 is the widespread but unofficial HEVC extension that predates Enhanced RTMP. The Enhanced RTMP packet
types `CodedFrames` (with a signed 24-bit composition time for H.264 and HEVC only) and `CodedFramesX` (no
composition time) are both read. Composition time is milliseconds, so `pts = dts + composition_time`.

The frame size comes from the SPS for H.264 and HEVC and from the sequence header for AV1. VP9 has no size in
`vpcC`, so the demuxer takes it from `onMetaData` and otherwise from the first key frame's uncompressed header; it
holds the announcement until it has one. The demuxer drops video frames until the first key frame (and again after a
seek), because a live source may join in the middle of a group of pictures.

### Audio

AAC raw frames carry `AudioSpecificConfig` from the sequence header, and the stream announces
`AacFraming::kRaw`. An MPEG audio stream takes its rate and channel count from the first frame header. Opus, FLAC,
AC-3 and E-AC-3 in Enhanced RTMP are not read yet: the track is marked unsupported and the audio is dropped.

## Timestamps

Every stream uses the container time base of 1/1000. FLV timestamps are a 24-bit value plus an 8-bit extension, so
they are 32 bits of milliseconds and wrap after about 49.7 days. The demuxer unwraps them with the signed 32-bit
difference to the previous audio or video tag, which also absorbs the small out-of-order steps that interleaving
produces. A step back of more than ten seconds is a timeline reset, as a publisher restart produces: the timeline
continues from where it was, and the next sample of each stream carries `discontinuity`.

A recording or a live stream may start at any timestamp, while the player counts from zero. The origin is the
timestamp of the first audio or video frame that the demuxer emits, and it is subtracted from every sample time.
Sequence headers do not set it, because muxers often stamp them 0 in front of frames that start much later, and nor
do video frames dropped before the first key frame.

FLV tags carry no durations:

- Audio frames take their nominal duration with the sample rate as the time base (1024 or 960 ticks for AAC,
  1152 or 576 for MPEG audio), so a 44.1 kHz stream has exact frame durations in a millisecond container.
- Video samples wait one frame in the demuxer and take the difference to the next decode time. The last sample
  repeats the previous duration. A decode time that does not advance, or a discontinuity, also reuses the previous
  duration.

## Announcing the streams

The demuxer calls `OnStreams` once, after it has read the codec configuration of every stream that the file header
declares and the first frame, which gives the seek map its origin, and then `OnSeekMap`. Samples read before that
are queued and delivered after the announcement. The header flags are unreliable (some encoders always declare both
audio and video), so the wait for a configuration ends 64 tags after the first frame or at the end of the input, and
a stream that has no configuration by then is dropped. A configuration that changes
after the announcement (a new sequence header) produces a new `StreamInfo` on the next sample as `config_change`;
an identical repeat is ignored. A stream whose configuration only arrives after the announcement is ignored.

A file in which no stream has a supported codec fails with `Unimplemented` before the first sample, which lets the
fallback policy retry it with libavformat. Damaged data fails with `DataLoss`.

## Seeking and duration

| Source | Seek map |
|--------|----------|
| Not seekable (live, RTMP) | Not seekable. The duration is the `onMetaData` duration when it is above zero, and unknown otherwise, as for a live RTMP stream that sends 0. |
| Seekable, `onMetaData` has `keyframes` | The index (`times` and `filepositions`) gives the seek points. An index with unequal arrays, decreasing times or positions, or positions inside the header is discarded. |
| Seekable, no index | Key frames (or audio frames at least a second apart in an audio-only file) become seek points as the demuxer reads them, and the seek map is refreshed every eight points and at the end of the input. A seek to a time past the scanned part lands on the last known point and plays forward. |

The `keyframes` times come in two conventions: the tag timestamps (FFmpeg writes these) or times that count from the
start of the recording. The demuxer takes the first time greater than zero and, if it is nearer to the origin than to
zero, subtracts the origin from the whole index.

The duration is the `onMetaData` duration, which counts from the start. Without it, a seekable source of known size gets
its duration from the last tag: the demuxer asks `Step` for a seek to the last four bytes, reads `PreviousTagSize`,
reads the last tag header, subtracts the origin, and then seeks back to where it was. That costs three small reads
rather than a scan, and the test `ProbingTheTailDoesNotReadTheWholeFile` bounds the bytes read. A file that fails this
probe has an unknown duration but still seeks.

`Seek` accepts only a point from the seek map. The stream configuration survives a seek, so the demuxer resumes at
a tag boundary, drops video until a key frame, marks the next samples as discontinuous and unwraps timestamps
against the time of the seek point plus the origin.

## Settings

None. The demuxer has no tunable limits: tag size, script nesting depth and index length are fixed bounds.

## Tests

| Target | Covers |
|--------|--------|
| `flv_demuxer_test` | The conformance sample `h264_aac.flv` (counts, timestamps, key frames, durations, one-byte to whole-file chunks), composition time, key frame gating, 32-bit wrap, timeline reset, late starts with keyframe indexes in either convention, live and seekable sources, the key frame index, tail probing, lazy seek points, audio-only seeking, configuration changes, Enhanced RTMP HEVC, AV1, VP9 and AAC, MPEG audio, unsupported codecs, encryption, truncation and damaged input, `Reset`. |
| `flv_parsers_test` | The `onMetaData` parser (values, bounds, malformed and hostile input), the MPEG audio header parser and the VP9 key frame size reader. |
| `progressive_demuxer_registry_test` | The registry returns the FLV demuxer. |
| `umbra_pipeline_unittests` | `ProgressiveSource` plays the conformance sample to the end, from a seekable file and from a source that cannot seek, as the RTMP provider delivers it, and every sample reaches the port, and a file that starts at an hour counts from position zero. |
| `flv_demuxer_fuzzer` | The demuxer read loop with seeks, the script parser, the MPEG audio header and the VP9 size reader, seeded from the conformance sample plus synthetic files. |
