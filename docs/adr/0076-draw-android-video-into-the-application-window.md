# 0076 — Draw Android video into the application's window

- **Status:** Accepted on merge
- **Date:** 2026-12-22
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #21

## Context

On Android the application owns the view that video is drawn into.
[ADR-0044](0044-use-surfaceview-java-mediacodec-and-audiotrack-on-android.md) chooses a `SurfaceView`, Java
`MediaCodec` and a swap of the output surface when the view is recreated, and
[ADR-0038](0038-sdk-bindings-through-a-public-c-abi.md) says the `Surface` reaches C++ through
`ANativeWindow_fromSurface`. Neither says how the window gets from the Kotlin SDK to the Android port. Nothing on
that path could carry it: the Penumbra contract had no call for an output that the embedder owns, because the ports
so far either create their own layer or window or are bound above the engine.

ADR-0044 also leaves open how Java `MediaCodec` fits the component contract. A decoder hands Umbra decoded frames
and a video sink pulls the one that is due, but a surface decoder never exposes pixels: it holds numbered output
buffers until they are released to the surface.

Both questions cross the C ABI, the public C++ API or the port contract, so they have to be settled before
[#185](https://github.com/LuisAhumadaMartens/Lux/issues/185) builds the decoder.

Facts that shape it:

- A view's surface is created and destroyed independently of playback. It can arrive before or after `load()`, and
  it changes while a source plays.
- After `SurfaceHolder.Callback.surfaceDestroyed` returns, nothing may access the surface.
- Umbra replaces the port's player on a new load and on recovery, and may use a URL player instead.
- Java `MediaCodec` takes a Java `Surface`, not an `ANativeWindow`. `ANativeWindow_toSurface` (API 26) returns one
  for a window, and our minimum is API 28.
- The reference player already turns a component factory into a Penumbra player, with the frame queue, the cadence
  selector, drop accounting and the [decoder chain](0029-decoder-selection-and-fallback.md).
- `MediaCodec.flush()` takes back every output buffer index. A codec also owns only a few output buffers.
- `releaseOutputBuffer(index, renderTimestampNs)` wants the frame before the vsync that shows it. The frame source
  only offered the frame that is due now.

## Decision drivers

- No use of a destroyed surface.
- No JNI or platform types in the C ABI, the public C++ headers or the port contract.
- An output set once stays set until the application changes it.
- Ports that need no window need no code.
- Reuse the reference player, so that Android has no second presentation or fallback logic.

## Considered options

For the window:

1. **A — Pass the Java `Surface` and `JNIEnv`** through the C ABI.
2. **B — Name the window when the player is created,** in the player configuration.
3. **C — Set it on the port's player or video sink,** with Umbra keeping the handle and applying it to each one.
4. **D — Set it on the port,** as an opaque native window.
5. **E — Have the port create the view** and hand it to the application, as the Apple port does with its layer.

For the decoded frames:

1. **F — A port player of its own,** as the Apple sample-buffer player is, that feeds `MediaCodec` and schedules
   frames itself.
2. **G — A `Decoder` and a `VideoSink` under the reference player,** with each output buffer travelling as an opaque
   frame.

## Decision

Chosen options: **D** and **G**.

### The calls

- C ABI: `lux_player_set_video_output(player, native_window)`. A null pointer detaches.
- C++: `umbra::player::Player::SetVideoOutput(void*)`.
- Port: `Port::SetVideoOutput(void*)`, added in `kApiVersion` 31. The default returns `kUnimplemented`, which the
  C ABI reports as `LUX_STATUS_UNSUPPORTED`.
- Frame source: `VideoFrameSource::TakeDueFrameAhead(lead, fallback)`, in the same version. It returns the frame due at
  the player's clock a lead from now. The reference player limits the lead to one second and treats a lead that is not
  ahead as none. It does not move the clock.

The pointer means what the platform says it means. On Android it is an `ANativeWindow*`.

### Ownership and lifetime

- The port takes its own reference before it returns. The caller may release its reference straight away.
- When the call returns, whatever the status, the port no longer draws into the previous window. A status other
  than OK therefore leaves no window attached.
- The window belongs to the port, so it stays across loads, source changes, recovery and a URL player.
- `lux_player_destroy` and the `Player` destructor detach an attached window before they return.

### What the Android port does with it

- It reports punch-out as its only video output mode. The application lays out the view, so `SetBounds` checks its
  arguments and otherwise does nothing.
- It configures `MediaCodec` with a `Surface` from `ANativeWindow_toSurface` and releases that object when the
  codec no longer uses it.
- With no window it keeps decoding into a placeholder, a `Surface` on a detached `SurfaceTexture`, and releases
  every output buffer without rendering. A change of window is then `setOutputSurface`.
- If `setOutputSurface` fails, or the codec is secure and so cannot use the placeholder, it releases the codec
  before the call returns and reports a `PortError` with `kRecreate`.
- Calls on a codec that decide where a frame goes (`setOutputSurface` and a rendering `releaseOutputBuffer`) run on
  one sequence. If that is not the control sequence, `SetVideoOutput` waits for it before it returns.

`SurfaceView` and `TextureView` both end in a window, so `playback.video.surface_type` is a choice of the Android
view code and the port does not read it.

### How `MediaCodec` fits the components

The Android port implements `ComponentFactory` and makes its players with the reference player.

**Candidates.** `MediaCodecList` gives the hardware and platform software decoders, each with
`DecoderOutput::kGpuSurface`. The decoder chain orders them, falls back and recreates them.

**Frames.** For each output buffer the decoder emits a `DecodedVideoFrame` of format `PixelFormat::kOpaque` with no
planes. Its `storage` is an output lease: the codec, its flush generation and the buffer index.

- The sink of the same port renders a lease once, with a release timestamp.
- A lease that is destroyed unrendered releases its buffer without rendering. The frame queue destroys leases while
  it holds its lock, so the destructor only posts to the codec sequence: it does not block, call Java or call back.
- A flush, a stop or a new codec starts a new generation, and a lease of an older one does nothing. Without this, a
  frame queued before a seek would release a buffer that the codec has already given to a later frame.
- The decoder does not wait for a number of outputs before it accepts input. The codec may run out of buffers below
  the queue's limit, and it continues when a lease ends.

**Release.** On each `AChoreographer` frame the sink picks the vsync about one period ahead, calls
`TakeDueFrameAhead` with the time until it, and renders the lease with a timestamp shortly before that vsync. A call
that returns no frame leaves the previous picture up. A lead is a duration, so the player's clock and the vsync clock
need not share an origin. The number of periods and the offset are tuned on devices, as ADR-0044 says.

**Errors.** A transient `CodecException` is retried inside the decoder. Any other codec failure, at configuration or
later, is a `PortError` of category `kDecode` with `kRecreate`. The decoder chain then tries the next candidate if the
decoder had produced nothing, and otherwise recreates it.

**Configuration changes.** A change that `FEATURE_AdaptivePlayback` covers goes in with the next key frame.
Otherwise `WriteSamples` returns `kUnimplemented`, and the chain recreates the decoder. A codec is released before
another is configured on the same window.

**Sequences.** `SetVideoOutput` may wait for the codec sequence, so the codec sequence never waits for the control
sequence.

**Java.** The port's Java helper lives under `penumbra/android` and ships in the core AAR. Native threads cannot find
application classes, so the library's `JNI_OnLoad` gives the port the `JavaVM` and it keeps the class references it
needs. A process has one virtual machine, so this is the one piece of process-wide state.

## Consequences

**Positive**
- One small call, the same on every platform that may need it later.
- The port owns the whole surface state, next to the codecs that use it.
- Android shares the reference player's cadence, drop accounting and decoder fallback with the desktop port.
- Umbra keeps no platform handle and applies nothing per load.

**Negative / costs**
- The pointer is untyped. A wrong pointer is undefined behaviour, as with any native window.
- `SetVideoOutput` can block the control sequence while codecs move to another surface.
- The placeholder relies on `setOutputSurface`, which ADR-0044 already marks as unverified for every vendor.
- The opaque frame is a private agreement between one port's decoder and sink.
- Drop counts are taken when the sink takes a frame. Frames that the platform drops after release need
  `onFrameRendered` to be counted.

**Follow-ups** (all part of #185 unless named)
- The Android decoder and video sink, built and tested on the emulators as components first, as the Apple
  sample-buffer outputs were. A full `penumbra::Port` for Android also needs the audio sink (#186) and the network
  transport (#189).
- `setVideoSurface` in the Kotlin `LuxPlayer`, after the JNI bindings (#182).
- Device tests of the surface swap, the release lead and the refresh-rate requests of ADR-0044.

## Pros and cons of the options

### A — Java `Surface` through the C ABI
- Good, because the port gets the object `MediaCodec` wants.
- Bad, because the C ABI would depend on JNI, and a local reference is only valid on one thread for one call.

### B — In the player configuration
- Good, because nothing changes at run time.
- Bad, because a view's surface does not exist when the player is made and is replaced while it lives.

### C — On the port's player or video sink
- Good, because it sits beside the codec.
- Bad, because Umbra would have to keep the handle and its reference, apply it to every new player and URL player,
  and a new player would start without it for a moment.

### D — On the port
- Good, because it survives everything that Umbra replaces.
- Bad, because the port must pass changes on to the players it has made.

### E — The port creates the view
- Good, because the lifetime stays inside the port.
- Bad, because an Android view needs the activity's context and lives in the application's view tree.

### F — A port player of its own
- Good, because it could schedule frames exactly as `MediaCodec` likes.
- Bad, because it would repeat the clock use, cadence, drop accounting and fallback that the reference player has.

### G — Components under the reference player
- Good, because the Android code is only what is particular to Android.
- Bad, because a codec buffer has to live as a frame, with a lifetime that flush and drops must respect.

## References

- [Android NDK: native window](https://developer.android.com/ndk/reference/group/a-native-window)
- [Android: SurfaceHolder.Callback](https://developer.android.com/reference/android/view/SurfaceHolder.Callback)
- [Android: MediaCodec.setOutputSurface](https://developer.android.com/reference/android/media/MediaCodec#setOutputSurface(android.view.Surface))
- [Android: SurfaceTexture](https://developer.android.com/reference/android/graphics/SurfaceTexture)
- [Android NDK: Choreographer](https://developer.android.com/ndk/reference/group/choreographer)
