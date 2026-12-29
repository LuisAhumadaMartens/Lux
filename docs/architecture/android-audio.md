# Android audio decoding and output

`penumbra/android/audio` holds the audio components of the Android port: a `penumbra::Decoder` over Java `MediaCodec`
in asynchronous mode and a `penumbra::AudioSink` over `AudioTrack`.
[ADR-0044](../adr/0044-use-surfaceview-java-mediacodec-and-audiotrack-on-android.md) makes `AudioTrack` the only sink,
and [ADR-0024](../adr/0024-media-clock-and-av-sync.md) makes audio the master clock.

The [Android port](android-port.md) builds its players from them and the [video components](android-video.md), and
owns the audio converter for volume, mixing and playback rate.

## Parts

| Part | Role |
|------|------|
| `DescribeAudioInput` | The MIME type and codec-specific data for a stream |
| `AndroidAudioDecoder` | Takes samples under the grant, ticket and flush rules of the decoder contract and emits interleaved float buffers |
| `PcmAudioCodecPlatform` | Stands in for `MediaCodec` on PCM, converting each sample to float |
| `AndroidAudioSink` | Moves samples from the player's audio source into an `AudioTrack` and reports the output latency |
| `AudioCodecPlatform`, `AudioTrackPlatform`, `AudioPacer` | What the components need from Android and from a thread, so that they can be tested on any host |
| `JniAudioPlatform` | The first two over `cat.lux.port.LuxAudioCodec` and `LuxAudioTrack` |
| `ThreadAudioPacer` | The writing thread, at audio priority on Android |

## Decoding

| Codec | MIME type | Codec-specific data |
|-------|-----------|---------------------|
| AAC | `audio/mp4a-latm` | The `AudioSpecificConfig`; ADTS input is marked with `KEY_IS_ADTS` |
| Opus | `audio/opus` | `OpusHead` (rebuilt from `dOps` if needed), the pre-skip and an 80 ms pre-roll in nanoseconds |
| FLAC | `audio/flac` | `fLaC`, a `STREAMINFO` block header and the block |
| MP3, AC-3, E-AC-3 | `audio/mpeg`, `audio/ac3`, `audio/eac3` | None |
| Apple Lossless (ALAC) | `audio/alac` | The 24-byte `ALACSpecificConfig`, without the box header |
| PCM | None | None |

PCM needs no `MediaCodec`. The port lists its own `lux.pcm` decoder, which converts interleaved unsigned 8-bit,
signed 16-bit, signed 32-bit and 32-bit float samples to float under the same grant, ticket and flush rules. PCM of up
to eight channels is reported as supported on every device.

ALAC plays only where the device lists a decoder for `audio/alac`. Elsewhere the capability query reports it as
unsupported, so the demuxer skips the track with a warning and the picture plays.

Other codecs are refused with `kUnimplemented`, so the [decoder chain](decoder-chain.md) moves to its next candidate.
A change of sample rate, sample format, channel count or configuration inside a stream also returns `kUnimplemented`, and the chain
makes a new decoder.

The decoder asks the codec for float output. A codec may still answer with 16-bit samples, which are converted.
Each output buffer is copied out in Java and released at once, so no codec buffer outlives its callback. The speaker
positions come from the codec's channel mask when it names exactly as many speakers as there are channels.

## Output

The sink opens a float `AudioTrack` with room for at least 100 ms. Every 10 ms the writing thread reads 10 ms chunks
from the player's `AudioSource` while the track has room, and writes them without blocking. When the source has
nothing, because playback is paused or starved, the sink keeps only 40 ms of silence queued. The track therefore does
not underrun, and audio that arrives later is not delayed by a full buffer.

`AudioTrack` may not start a stream until its buffer has filled. If audio has been written, the playback head has not
moved and nothing new has arrived for 200 ms, the sink fills the rest of the buffer with silence, so that a clip
shorter than the buffer is still heard.

`AudioSink` has no flush, so the port calls `AndroidAudioSink::Flush` on a seek. It releases the track, which discards
what was queued, and the writing thread opens a new one.

## Latency and the clock

The latency reported for a chunk is the number of frames queued ahead of it when it was read, divided by the sample
rate. Frames already presented are estimated from `AudioTrack.getTimestamp`, extrapolated to the present and never
beyond the playback head. Until the first timestamp arrives the playback head stands in, which leaves out the delay
of the audio hardware. The figure includes the queue, so `OutputLatencyIncludesQueue` returns true and the media clock
slews only when its prediction moves.

## Route changes and failures

The sink keeps every frame it has written that has not yet been presented. When the routed device changes, or a write
fails (`ERROR_DEAD_OBJECT` among other errors), it releases the track, opens a new one and writes those frames again,
so the position is kept. While no track can be opened it retries every 100 ms and holds on to the frames. The sink
contract has no error callback, so such a failure is not reported to the player.

`Underruns` adds up `getUnderrunCount` over all tracks. Source starvation is separate: the player's audio ring records
it. `PlaybackSnapshot` has no field for either count of device underruns yet.

## Not covered

- Passthrough. `AudioSink` accepts only PCM, so offering compressed formats needs a change to the port contract, and
  no `audio.passthrough.enabled` setting is added until it does something.
- Software decoder fallback, which needs a component factory.
- Sync accuracy, speaker, wired and Bluetooth switching, and latency on real devices. The emulator test shows that
  AAC decodes and plays through `AudioTrack` before and after a flush; it cannot switch routes.
