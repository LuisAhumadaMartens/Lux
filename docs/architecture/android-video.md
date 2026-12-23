# Android video decoding and rendering

`penumbra/android/video` holds the video components of the Android port: a `penumbra::Decoder` over Java
`MediaCodec` in asynchronous mode and a `penumbra::VideoSink` that releases each output buffer for a vsync.
[ADR-0076](../adr/0076-draw-android-video-into-the-application-window.md) sets the design and
[ADR-0044](../adr/0044-use-surfaceview-java-mediacodec-and-audiotrack-on-android.md) the platform choices.

No Android player is built from them yet. A component factory needs the candidate list from `MediaCodecList` and the
audio sink ([#186](https://github.com/LuisAhumadaMartens/lux/issues/186)), and `setVideoSurface` in the Kotlin SDK
needs the JNI bindings.

## Parts

| Part | Role |
|------|------|
| `AndroidVideoDecoder` | Takes samples under the grant, ticket and flush rules of the decoder contract and emits opaque frames |
| `OutputLease` | The `storage` of a frame: one output buffer of one codec generation |
| `AndroidVideoOutput` | The window, the placeholder surface and the codecs that draw into them |
| `AndroidVideoSink` | Takes the frame due for the next vsync and gives its lease a release time |
| `CodecPlatform`, `VsyncSource` | What the components need from Android, so that they can be tested on any host |
| `JniVideoPlatform` | Those two interfaces over `cat.lux.port.LuxVideoCodec`, `LuxPlaceholderSurface` and `LuxVsync` |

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

A new configuration goes into the running codec when the codec supports adaptive playback, the codec and framing
are the same, the colour description is unchanged and the size fits the bounds the codec was configured with.
Otherwise `WriteSamples` returns `kUnimplemented` and the [decoder chain](decoder-chain.md) makes a new decoder. The
bounds are 1920 by 1080 (1080 by 1920 for portrait) where the codec supports them.

## Surfaces

With no window the codec draws into a `Surface` on a detached `SurfaceTexture`, and no buffer is rendered. A change
of window is `setOutputSurface`. If that fails, the codec is released before the call returns and the decoder reports
a `PortError` with `kRecreate`. A window that cannot be wrapped leaves none attached.

## Release timing

On each `Choreographer` frame the sink aims at the next vsync that is still ahead, asks the frame source for the
frame due then and releases it with a timestamp 0.8 of a period before that vsync. The period is the shortest of the
last eight intervals between frames, so a skipped callback does not lengthen it. ADR-0044 leaves the offset to be
tuned on devices.

## Not covered

- Protected streams: the decoder refuses them until `MediaDrm` support arrives.
- `onFrameRendered`: a frame that the platform drops after release is not counted.
- `Surface.setFrameRate` and `playback.display.rate_match`.
- Device checks of the surface swap, the release lead, and seek or rendition switching. Emulators cannot show them.

## Tests

`test/penumbra_android_video` runs the components on any host against a scripted codec, including under the real
decoder chain. `LuxVideoDecoderTest` in the `:core` instrumented tests encodes an H.264 clip on the emulator, decodes
it through the Java codec into `ImageReader` surfaces, flushes, swaps the surface, and detaches it.
