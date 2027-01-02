# Android port

`penumbra/android/port` builds the Penumbra `Port` for Android. It is what `LUX_PORT=android` selects, so the Kotlin
SDK plays media through the engine. It adds no playback logic: it hands the reference player the Android components
and hands Umbra the Android answers, as [ADR-0076](../adr/0076-draw-android-video-into-the-application-window.md)
decides.

## What it is made of

| Penumbra interface | Android implementation |
| --- | --- |
| `PlayerFactory` | The [reference player](port-contract.md), one at a time |
| `ComponentFactory` | [`AndroidVideoDecoder` and `AndroidVideoSink`](android-video.md), [`AndroidAudioDecoder` and `AndroidAudioSink`](android-audio.md) |
| `CapabilityProvider` | [`AndroidCapabilityProvider`](android-capabilities.md), with punch-out as the only video output mode |
| `CaptionPreferenceProvider` | [`AndroidCaptionPreferenceProvider`](cea-caption-decoding.md#default-caption-selection), backed by `CaptioningManager` |
| `HttpTransportProvider` | [`AndroidHttpTransport`](android-networking.md), or the transport the embedder passes in |
| `StreamProviderCatalogue` | `HttpByteStreamProvider` from `penumbra/http_stream`, which the Apple port also uses |
| `SetVideoOutput` | `AndroidVideoOutput`, which keeps the window for every player the port makes |

The decoder candidates are the device's `MediaCodecList` decoders for H.264, HEVC, VP8, VP9, AV1, AAC, Opus, FLAC,
MP3, AC-3, E-AC-3 and ALAC, hardware first, and the port's own `lux.pcm` decoder for PCM
([Android audio](android-audio.md#decoding)). Secure and tunnelled-only decoders are left out until DRM and tunnelling
exist.
The reference player's decoder chain orders, falls back and recreates them. Audio is converted by the
`PortableAudioConverterProvider` of the reference player.

`CreateAndroidPort` takes every platform object, so the host tests in `test/penumbra_android_port` build the port
over fakes. Only `default_port.cc` uses JNI. It builds the real platform objects and is what Umbra's default player
calls.

## The Java virtual machine and the application context

`JNI_OnLoad` in the SDK's native library hands the port the `JavaVM`. The port also needs an application `Context`
for `MediaCodecList`, the display, the audio routes and the network. The core AAR declares a content provider,
`LuxContextProvider`, that keeps the application context when the process starts, so an application initialises
nothing. Android runs it in the main process only. In another process, creating a player fails.

A player must be created from a thread that Java started, which the SDK does, because the port finds its Java classes
through the caller's class loader.

The AAR asks for `ACCESS_NETWORK_STATE`, which lets the transport notice a change of network. Its
[OkHttp dependency](android-networking.md#the-okhttp-client) merges two more entries into an application's manifest:
the `INTERNET` permission and an `androidx.startup` content provider that reads nothing from the network.

An embedder can share its HTTP transport with the port and manage its lifetime. The default Android transport shuts
down when its last owner releases it.

## Drawing

`LuxPlayer.setVideoSurface` takes the `Surface` of a `SurfaceView` or `TextureView`. Pass `null` before the surface
is destroyed. Without a surface the decoder keeps running into a placeholder.

The port answers that it cannot give the application video as a texture. Umbra reads that answer for every kind of
source, progressive files included, and asks the port to punch the video out into the surface.

## What is not here yet

- `file:` and `content:` sources. The port registers `http` and `https` only.
- Encrypted streams, including HLS AES-128: the port has no `CryptoProvider`.
- A software fallback beyond the platform's own decoders.
- A silent audio output for headless players: they play through `AudioTrack` like any other.
- Device measurements of A/V sync, frame release and power.

## Tests

`penumbra_android_port_test` covers the port over fakes on the host. The instrumented tests in
`antumbra/android/core/src/androidTest` play an MP4 and an M4A file over HTTP on each emulator of the
[Android packages workflow](android-packaging.md), count the frames that reach an application surface and check that a
missing file is reported. They also check initial subtitle selection with the Android caption preference and
`text.follow_system_preference` switched on and off.

The emulator suite also uses the [conformance catalogue](../../test/conformance/README.md)
to generate the frame-numbered H.264 clip. The Kotlin player seeks during playback, delivers
more frames to the surface and reports end of stream. The test checks the order of its seeking,
seeked, and ended events.

Each emulator publishes the core instrumentation results as
`android-emulator-<leg>-core-results`. Its JSON file records the overall outcome and the
individual test results.

The [compatibility matrix](../compatibility.md#sources-and-protocols) links the passing H.264 MP4
seek and HLS fMP4 playback cases to their jobs on each emulator image. To refresh that evidence, take
`instrument.json` from a successful main-branch job and use its workflow metadata.

```sh
python3 tools/compatibility/dashboard.py convert-android \
  --report /path/to/instrument.json --commit "$head_sha" --created "$created_at" \
  --run-id "$run_id" --run-attempt "$run_attempt" --job-id "$job_id" \
  --emulator "$leg" --output "tools/compatibility/android-results/$leg.json"
python3 tools/compatibility/generate.py
```

Reference-device verification requires a separate run that records the device model and OS version.

To stage the clip locally before building the core instrumentation APK, run from the repository
root with FFmpeg on the path.

```sh
python3 tools/conformance/assets.py fetch --ids frame-numbered-h264-mp4
clip="$(python3 tools/conformance/assets.py path --ids frame-numbered-h264-mp4)"
mkdir -p build/android-conformance-assets/conformance
cp "$clip" build/android-conformance-assets/conformance/frame_numbered.mp4
```
