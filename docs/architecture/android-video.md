# Android video decoding and rendering

`penumbra/android/video` holds the video components of the Android port: a `penumbra::Decoder` over Java
`MediaCodec` in asynchronous mode and a `penumbra::VideoSink` that releases each output buffer for a vsync.
[ADR-0076](../adr/0076-draw-android-video-into-the-application-window.md) sets the design and
[ADR-0044](../adr/0044-use-surfaceview-java-mediacodec-and-audiotrack-on-android.md) the platform choices.

The [Android port](android-port.md) builds its players from them and the [audio components](android-audio.md).

## Parts

| Part | Role |
|------|------|
| `AndroidVideoDecoder` | Takes samples under the grant, ticket and flush rules of the decoder contract and emits opaque frames |
| `OutputLease` | The `storage` of a frame: one output buffer of one codec generation |
| `AndroidVideoOutput` | The window, the placeholder surface and the codecs that draw into them |
| `AndroidVideoSink` | Takes the frame due for the next vsync and gives its lease a release time |
| `CodecPlatform`, `VsyncSource` | What the components need from Android, so that they can be tested on any host |
| `JniVideoPlatform` | Those two interfaces over `cat.lux.port.LuxVideoCodec`, `LuxPlaceholderSurface`, `LuxVsync` and `LuxFrameRate` |

## Threads

Every codec call and every change of surface runs on one codec sequence. Java callbacks arrive on a handler thread
per codec and only post to that sequence. `Flush`, `Stop` and `SetWindow` wait for the sequence, and the sequence
never waits for the control sequence. A lease that is destroyed posts its release and does nothing else, because the
frame queue destroys leases while it holds its lock.

`MediaCodec.flush()` takes back every buffer index. A flush therefore starts a new generation: the Java helper tags
each callback with the generation that was current when the codec ran it, and a lease of an older generation does
nothing.

## Input

H.264 and HEVC samples go to the codec in Annex B form. The decoder converts length-prefixed samples and reads the
parameter sets from `avcC` or `hvcC` with Umbra's codec parsers. The AV1 configuration record is passed as it is.
After a flush or a configuration change, the next H.264 or HEVC key frame carries the parameter sets in band.

A running codec can accept a new configuration when it supports adaptive playback and the codec, framing, colour
description, and rotation all match. The new size must also fit within the codec's configured bounds.
Otherwise `WriteSamples` returns `kUnimplemented` and the [decoder chain](decoder-chain.md) makes a new decoder. The
bounds are 1920 by 1080 (1080 by 1920 for portrait) where the codec supports them.

## Surfaces

With no window the codec draws into a `Surface` on a detached `SurfaceTexture`, and no buffer is rendered. A change
of window is `setOutputSurface`. If that fails, the codec is released before the call returns and the decoder reports
a `PortError` with `kRecreate`. A window that cannot be wrapped leaves none attached.

### Rotation

The port passes the clockwise turn from `VideoInfo::rotation` to
[`MediaFormat.KEY_ROTATION`](https://developer.android.com/reference/android/media/MediaFormat#KEY_ROTATION).
`MediaCodec` applies it when rendering into the surface. Codec configuration and adaptive size limits use the
stored dimensions. When the angle changes, the port recreates the codec so it can configure the new angle.

The port asks the embedder for no size. `MediaCodec` scales the turned picture to the whole surface and ignores the
sample aspect ratio, so the view has to have the shape of the upright picture, which is the display width and height
exchanged for 90 and 270 degrees. Umbra works that shape out ([video rotation](port-contract.md#video-rotation)) and
the application owns the view ([ADR-0076](../adr/0076-draw-android-video-into-the-application-window.md)).
`LuxPlayerView` places its surface by the shape that `LuxUi.modes` publishes
([picture shape](android-compose.md#picture-shape)). A view that the application lays out itself has to take that shape,
or the picture is stretched, as it is for a clip that is not rotated.

An emulator test plays a clip that asks for 270 degrees through `LuxPlayerView`, and reads the surface back to check
that it is 9:16 and drawn upright.

## Release timing

On each `Choreographer` frame the sink aims at the next vsync that is still ahead, asks the frame source for the
frame due then and releases it with a timestamp 0.8 of a period before that vsync. The period is the shortest of the
last eight intervals between frames, so a skipped callback does not lengthen it. ADR-0044 leaves the offset to be
tuned on devices.

## Frame-rate requests

The sink asks the window for the content frame rate while it runs, as
[ADR-0044](../adr/0044-use-surfaceview-java-mediacodec-and-audiotrack-on-android.md) decides. The rate is the one the
stream declares. `AndroidVideoOutput` holds the request next to the window, so a window that arrives later gets it and
a window that is replaced has it withdrawn first. The placeholder surface is never asked.

| `playback.display.rate_match` | Android 9 and 10 | Android 11 | Android 12 and later |
|-------------------------------|------------------|------------|----------------------|
| `off` | No request | No request | No request |
| `seamless` | No request | Seamless switches only | Seamless switches only |
| `always` | No request | Seamless switches only | Blanking switches allowed |

The request declares a fixed source rate, so the system can choose a refresh rate that is a multiple of it. A stream
that declares no rate withdraws an earlier request, as `off` and `Stop` do. The system may ignore a request, and the
sink keeps snapping releases to whatever vsync it gets.

## Not covered

- Protected streams: the decoder refuses them until `MediaDrm` support arrives.
- `onFrameRendered`: a frame that the platform drops after release is not counted.
- A frame rate estimated from timestamps when the stream declares none.
- Device checks of the surface swap, the release lead, and seek or rendition switching. Emulators cannot show them.

## Tests

`test/penumbra_android_video` runs the components on any host against a scripted codec, including under the real
decoder chain. `LuxVideoDecoderTest` in the `:core` instrumented tests encodes an H.264 clip on the emulator, decodes
it through the Java codec into `ImageReader` surfaces, flushes, swaps the surface, and detaches it.
