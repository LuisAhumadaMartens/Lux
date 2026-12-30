# The WebCodecs path

[ADR-0057](../adr/0057-play-the-webcodecs-path-through-the-reference-player.md) decides how the web port plays a stream
that Media Source Extensions cannot carry: the reference player runs in WebAssembly, the browser decodes through
WebCodecs, a canvas shows the frames and an `AudioWorklet` plays the audio. This page is the model: the pieces, who
owns what, the state of each piece, the protocols across the WebAssembly boundary and the invariants that tests hold
them to. Lux code has no comments, so the rules live here.

## Pieces

```text
                    ┌──────────── penumbra::web::WebPort ────────────┐
Umbra ──CreatePlayer▶│ SelectOutputPath ─┬─ MSE: CreateMsePlayer       │
                    │                   └─ WebCodecs: CreateReferencePlayer
                    └──────────────────────────┬─────────────────────┘
                                               │ ComponentFactory, ReferenceAudioConverterProvider
          ┌────────────────────────────────────┼─────────────────────────────────────┐
          ▼                                    ▼                                     ▼
   DecoderChain ─▶ WebCodecsDecoder      FrameQueue ─▶ CanvasVideoSink         AudioRing ─▶ WebAudioSink
                      │ CodecDriver                       │ CanvasDriver                     │ AudioOutputDriver
──────────────────────┼───────────────── WebAssembly boundary ──┼──────────────────────────────────┼──────────────
                      ▼                                         ▼                                  ▼
            VideoDecoder / AudioDecoder              <canvas>, WebGL2, rAF            AudioContext, AudioWorklet
                      └──────── frames by name in the FrameOutput registry ┘
```

| Piece | Where | Responsibility |
|-------|-------|----------------|
| `SelectOutputPath` | `penumbra/web/webcodecs/output_path.cc` | Chooses MSE or WebCodecs for one player configuration. Pure, so it is tested on the host. |
| `FrameOutput` | `penumbra/web/webcodecs/internal_include/penumbra/web/webcodecs/frame_output.h` | The per-element factory for the drivers below, the synchronous codec answers and the registry of open frames. |
| `CodecDriver` | same header | One `VideoDecoder` or `AudioDecoder`. |
| `CanvasDriver` | same header | The canvas, its WebGL2 (or 2D) context, and the frame loop. |
| `AudioOutputDriver` | same header | One `AudioContext` with the Lux worklet processor. |
| `WebCodecsDecoder` | `penumbra/web/webcodecs/webcodecs_decoder.cc` | The `penumbra::Decoder` over a `CodecDriver`, made by `CreateWebCodecsDecoder`, with the candidates from `GetWebCodecsCandidates`. |
| `WebCodecsCodecString`, `MakeCodecConfiguration` | `penumbra/web/webcodecs/codec_configuration.cc` | Derive the WebCodecs codec string and any required `description` from the stream and its codec record. |
| `CanvasVideoSink` | `penumbra/web/webcodecs/` | The `penumbra::VideoSink` over a `CanvasDriver`. |
| `WebAudioSink` | `penumbra/web/webcodecs/` | The `penumbra::AudioSink` over an `AudioOutputDriver`. |
| `VideoFrameHandle` | `frame_output.h` | The storage of a `kOpaque` frame. Closes the frame when the last reference goes. |
| Portable audio converter | `penumbra/reference_player/` | Interleave, mix down, time stretch, resample for rate and apply gain, without FFmpeg. |
| JavaScript controllers | `web/webcodecs_decoder.mjs`, `web/canvas_presenter.mjs`, `web/audio_output.mjs`, `web/audio_output.worklet.mjs` | The browser side of each driver, tested in Node with fakes. |

## Choosing the path

`CreatePlayer` describes each audio and video stream of the configuration as a `StreamPathSupport`: its type, whether
it is encrypted, whether it is HDR (transfer 16 or 18, or a Dolby Vision configuration), and whether MSE and WebCodecs
can play it. `SelectOutputPath` returns the path, the reason and whether the preference was unavailable:

| Reason | When |
|--------|------|
| `kEncrypted` | A stream is encrypted. Only MSE (with EME) can play it. |
| `kHighDynamicRange` | A video stream is HDR. A canvas cannot match the element's tone mapping. |
| `kDeviceRequiresMse` | The page has `ManagedMediaSource` and no `MediaSource` (iPhone). |
| `kPreferred` | The preferred path plays every stream. |
| `kOnlyPathThatPlays` | The preferred path does not play every stream, and the other one does. The preference is reported unavailable when it was explicit. |

A hard rule (the first three) admits only MSE: if MSE cannot play every stream, there is no path. With no path, the
result is `kUnimplemented` naming the first stream that no path plays, and the load fails with
`MEDIA_ERR_SRC_NOT_SUPPORTED`. Text streams take no part. `auto` prefers MSE.

`QueryDecoding` answers for one stream with every path that plays it
([ADR-0061](../adr/0061-commit-one-output-mode-per-load-and-filter-every-rendition-against-it.md)):

| Field | Value |
|-------|-------|
| `output_modes.punch_out` | MSE supports the stream. |
| `output_modes.texture` | The `FrameOutput` decodes the stream, and no hard rule applies to it: the stream is not HDR and the device does not require `ManagedMediaSource`. |
| `preferred_output_mode` | `kTexture` when texture is possible and either `engine.output_path` is `webcodecs` or punch-out is not possible. Otherwise `kPunchOut`. |
| `supported` | At least one mode is possible. |
| `smooth` | For the preferred mode: true for MSE, and for WebCodecs only when the probe cache says the codec is supported. |

Umbra commits one mode for a load from these answers and passes it in `PlayerConfig::output_mode`. `CreatePlayer`
then builds the MSE player for `kPunchOut` and the reference player for `kTexture`, after it has checked every audio
and video stream against that path. A stream the committed path cannot play, or a committed canvas the port does not
have, fails with `kUnimplemented`. A preference the commitment did not follow is reported as a warning.
`SelectOutputPath` chooses only for a configuration without a commitment, such as a progressive file.

`CanChangeType` answers for the path of the current player: the MSE rules for MSE, and WebCodecs support of the new
codec for WebCodecs. Without a player, an explicit WebCodecs preference gives the WebCodecs answer for a supported
texture stream.

## Frames

### Lifetime

```text
VideoDecoder output ──▶ registry.add(frame) = id ──▶ DecodedVideoFrame{kOpaque, storage = VideoFrameHandle(id)}
   ──▶ staged ──▶ FrameQueue ──▶ taken by the sink ──▶ drawn ──▶ last reference gone ──▶ registry.close(id)
```

- A frame is named by an identifier that is unique within its `FrameOutput`. The registry holds the `VideoFrame`.
- `VideoFrameHandle` holds a shared reference to the `FrameOutput`, so the registry outlives every frame it named,
  including frames that outlive the decoder after a fallback or a seek.
- Destroying the last `VideoFrameHandle` closes the frame. Nothing else closes a frame that C++ has seen.
- The JavaScript controller closes, itself, every output it does not hand to C++: outputs of an old configuration,
  outputs after `reset()` and outputs that arrive after the driver was closed.
- The sink keeps the frame on screen until the next one is drawn, so a lost WebGL context can be restored with it.

### The bound on open frames

A chunk is **in flight** from `Decode` until its frame comes out. `decodeQueueSize` cannot stand in for that count:
the browser takes a chunk off its queue when it hands the chunk to the codec, and the codec keeps frames back. Some
wait for reordering and some belong to its frame threads. In Chromium 159 the AV1 decoder kept three frames back on
an 18-core machine. The frames a codec has kept back all come out together when the end of the stream flushes it
([ADR-0063](../adr/0063-count-a-webcodecs-chunk-as-in-flight-until-its-frame-comes-out.md)).

`WebCodecsDecoder` therefore keeps the presentation time of every video chunk it has submitted:

- An output retires its own chunk and every chunk with an earlier presentation time. WebCodecs emits frames in
  presentation order, so those earlier chunks produced no frame and cannot produce one later.
- The decoder asks for samples only while fewer than 4 chunks are in flight (`kMaxChunksInFlight`), and for no more
  than the window has room for.
- A `dequeue` that leaves the browser's queue empty while the window is full asks for one sample. The codec has
  taken everything and still holds a full window, so it needs input before it gives a frame. Without this rule a
  codec that keeps four frames back would never produce one.
- A seek empties the window, because `Reset` discards every chunk.

Let `withheld` be the frames the codec keeps back while it decodes the next chunk. At most `max(4, withheld + 2)`
chunks are then in flight: the frames kept back, the chunk being decoded and the one sample the last rule admitted.
The reference player grants a write only while the track's staged and queued frames are below `max_units`. It
receives a decoder's frames and requests in the order they were sent, so every frame delivered before a request is
counted when that request is granted. For one video track, the open frames never exceed:

```text
staged and queued when the write was granted (max_units − 1, 5 on the web)
  + in flight after the write (max(4, withheld + 2))
  + current frame (1) + frame on screen (1)
  = 11 when the codec keeps back at most two frames, 12 for three, withheld + 9 beyond
```

The count is exact for a codec that decodes one chunk at a time. A codec that works on several chunks at once, as a
hardware decoder may, has them counted as kept back, so `withheld` is then its depth less the chunk it took last.
The bound relies on the reference player releasing a frame the moment it leaves the queue
([presentation flow](presentation-flow.md)). `FrameOutput::OpenFrames` reports the count, and the browser tests
sample it at every animation frame of each run with video against a bound of 12.

Audio keeps the simpler rule of 4 less `decodeQueueSize`: `AudioData` is copied into module memory and closed at
once, so audio holds no browser object open.

### Timestamps

A chunk carries the sample's presentation time and duration in whole microseconds. For video, the decoder
keeps a map from that timestamp to the sample timing so it can associate frames returned in presentation order
with the samples submitted in decode order. A frame with no matching entry keeps its browser timestamp.

Chromium derives audio timestamps from the first chunk's time and the number of frames it has decoded, so they drift
from the demuxer's millisecond-rounded packet times and do not reproduce a gap in the packet timeline. In Chromium 159,
the last packet of a 48 kHz Opus WebM came back at 113000 µs after submission at 114000 µs, and when the demuxer left a
50 ms gap before the fourth packet the outputs after it continued from the previous output without the gap.

The decoder queues the audio packet timings in decode order and gives each output to one packet:

1. It looks for the queued packet closest to the output's time shifted by the offset of the previous match (the
   difference between the browser's time and the packet's time), within half the longer duration of the two. The first
   output after a start, seek or replacement uses no offset.
2. Failing that, an output that starts where the previous output ended (within the same half duration) is the next
   output of the browser's own timeline. It belongs to the first queued packet, which is how a gap in the packet
   timeline is preserved.
3. An output that fits neither keeps the browser's time and all of its samples, and the queue is left alone.

An output that matches a packet drops every earlier queue entry, because those packets produced no output. The packet's
presentation time, duration and trim are applied to the output, and the offset follows the latest match so a drift of
one millisecond does not accumulate. A seek or codec replacement clears the queue, the offset and the expected next
output time. This association assumes at most one output per input chunk, and it cannot tell a skipped packet from
a gap when both occur between two outputs.

## The decoder

### States of a `CodecDriver`

| State | Entered by | Leaves on |
|-------|-----------|-----------|
| unconfigured | creation, `Reset` | `Configure` |
| probing | `Configure` | the `isConfigSupported` answer: configured, or a `kNotSupported` fault |
| configured | a supported probe | `Flush` (flushing), `Reset`, a fault, `Close` |
| flushing | `Flush` | `OnFlushed` (configured), `Reset`, a fault |
| failed | a fault | `Reset`, `Close` |
| closed | `Close` | none |

`Configure` returns a configuration number. Every callback carries the number it belongs to, and the controller
drops (and closes) outputs whose number is not current. `Decode` is accepted in probing and configured states; the
controller holds chunks while it probes. A key frame must follow `Configure` and `Reset`, as WebCodecs requires.

### `WebCodecsDecoder` over the driver

| `penumbra::Decoder` call | Driver call | Event back to the reference player |
|--------------------------|-------------|-----------------------------------|
| creation | `Configure` with the codec string, `description` from the stream's codec configuration and `hardwareAcceleration` from the candidate | `NeedsData` once the probe succeeds |
| `WriteSamples` | `Decode` for each sample | none |
| driver `OnDequeue` | none | `NeedsData` for the room in the window of 4 chunks in flight, or for one sample when the window is full and the queue is empty (see [the bound on open frames](#the-bound-on-open-frames)); only when no grant is outstanding |
| driver output | none | `DecodedVideoFrame` or `DecodedAudioBuffer`; after a video frame, `NeedsData` for the room it made |
| `EndOfStream` | `Flush` once the current configuration is ready | `StateChanged{kEndOfStream, track}` after `OnFlushed` |
| `Flush` (a seek) | `Reset`, then `Configure` with the same configuration | `NeedsData` once configured |
| `Stop` | `Close` | none |
| driver fault `kDecode` on a sample | `Reset`, then `Configure` | `PortError{kDataLoss, kDecode, kTransient}` and decoding resumes from the next key frame |
| driver fault before the first output | none | `PortError{kDecode, kRecreate}`; the decoder chain moves to its next candidate |
| driver fault `kNotSupported` | none | `PortError{kCapability, kFatal}` once no candidate is left |
| driver fault `kReclaimed` (the browser reclaimed an idle codec, as Chromium does in background tabs) or `kInternal` | none | `PortError{kDecode, kRecreate}`; the chain recreates the candidate and replays its retained samples from the last key frame |

Audio outputs are copied out of `AudioData` as 32-bit float planes into module memory by the controller and closed at
once. The decoder applies the demuxer's packet trim to every plane, advances the presentation time by the leading
frames removed and hands the remaining frames on as `DecodedAudioBuffer` with `SampleFormat::kF32Planar`.
The decoder clears Opus header pre-skip in the browser configuration because the demuxer supplies trim on the media
timeline. This keeps a browser reset or reconfiguration from applying the startup trim again midstream.

A write that changes the stream configuration returns `kUnimplemented`. The reference player's decoder chain recreates
the decoder and replays the sample when the change leads the write and the decoder has already produced output.
Before the first output, the chain handles it as a write error. WebCodecs port wiring is in [#1073][web-port-wiring].

[web-port-wiring]: https://github.com/LuisAhumadaMartens/Lux/issues/1073

The candidate list follows `decode.prefer_hardware` as ADR-0057 sets out. Candidates are named `webcodecs`,
`webcodecs-hardware` and `webcodecs-software`, of kind `kPlatformSoftware`, `kHardware` and `kPlatformSoftware`,
with GPU-surface output for video.

## The browser side of the decoder

`web/webcodecs_decoder.mjs` holds every piece of the `FrameOutput` and `CodecDriver` interfaces that runs in the
browser. `penumbra/web/emscripten_frame_output.cc` (`ClaimEmscriptenFrameOutput`) is the C++ half. The module offers
the registry as `Module.LuxFrameOutputs` when the page attaches an element, next to `Module.LuxMediaOutputs`,
and the port claims it while it is built. A browser without `VideoDecoder` and `AudioDecoder` offers nothing, the
claim returns no `FrameOutput` and the port can play only through MSE.

| Piece | Responsibility |
|-------|----------------|
| `FrameRegistry` | The open `VideoFrame` objects by identifier. Identifiers are unsigned 32-bit numbers, never zero, never in use by an open frame, and wrap. `close` removes the entry first and then closes the frame, so a frame whose `close` throws is still gone. |
| `CodecSupportRegistry` | The synchronous answer to `SupportsCodec`, for a codec string with its coded size or its sample rate and channel count, and with its decoder description when that is known. It answers from the results of earlier `isConfigSupported` probes (its own, and those of the `CapabilitySession`), `kUnknown` when no probe answers, and `kUnsupported` when the browser has no decoder of that kind. A refusal holds for the configuration it describes only, so a `CapabilitySession` probe, which carries no description, cannot deny a stream that has one or may have one. A configuration that probed as supported once stays supported, and so does any configuration of that codec that was not itself refused. A refusal under a preference for hardware or software decoding is not recorded. |
| `CodecController` | One `VideoDecoder` or `AudioDecoder`, with the state machine of [The decoder](#the-decoder). |
| `createFrameOutputs` | The per-module registry that connects controllers to the exported callback. |

### Controller rules

- `configure` returns the new configuration number, or zero when the configuration is unusable (no codec, an unknown
  hardware preference, no sample rate or channel count for audio). Every configuration number is higher than the last
  one the controller issued.
- The probe is `isConfigSupported` of the decoder class. The decoder is constructed only after a supported answer, and it
  is configured with the configuration the browser returned.
- `decode` while the probe runs holds the chunk. After the answer the held chunks are submitted in order. A flush that
  was requested during the probe starts once the held chunks have been submitted.
- `reset`, `close`, a fault and a new `configure` each discard the decoder, the held chunks and a flush in progress, and
  advance the configuration number. A promise or callback that belongs to an older number does nothing, and an output
  of an older number is closed by the controller.
- Every callback into the module (`configured`, a video frame, audio data, `dequeue`, `flushed`, a fault) is delivered
  from a microtask and only if its configuration number is still current and the controller is open. A video frame
  that cannot be delivered is closed by its identifier. A call from the module never produces a callback before it
  returns. The fault callback identifies the failed configuration, and a subsequent reset or configure discards
  the pending fault notification.
- A fault closes the decoder, and the controller then refuses chunks until `reset`. A fault of a number that is no
  longer current is dropped.
- The fault mapping is `NotSupportedError` to `kNotSupported`, `EncodingError` to `kDecode`, `QuotaExceededError` to
  `kReclaimed` and any other error to `kInternal`. A probe that rejects with `TypeError` is `kNotSupported`.
- `decode` returns a status the C++ side maps to `absl::Status`: `DataError` and `TypeError` (a rejected chunk) are
  invalid arguments, `InvalidStateError` is a failed precondition, and anything else is internal.
- Audio is copied out plane by plane with `copyTo(..., { format: "f32-planar" })` into memory taken from the module's
  `malloc`, and the `AudioData` is closed at once. The memory belongs to the controller until the module callback
  returns, and the controller frees it afterwards or when it discards the delivery. The C++ side must copy what it keeps.

### The boundary

To keep the loader small, the C++ side calls JavaScript through one trampoline with an operation number and four
unsigned arguments (`FrameOutputOperation` covers frame registry, codec, canvas and audio operations), and three
typed calls for the operations that carry more data: configuring a codec (the codec string, the description bytes and
the dimensions are read from module memory), decoding a chunk, and opening the audio output (the sample rate, the
channel count, the demand epoch, the latency category and the queue length). A `Codec` registers a numeric controller identifier and keeps the frame output
alive until it closes. Callbacks come back through
one export, `lux_web_codec_event(core, event, configuration, a … h, payload)`, where the event is configured, video
frame, audio data, dequeue, flushed or fault. The `a … h` arguments carry the event's numbers and `payload` points to
audio samples or a fault message. Closing the driver revokes the
identifier before destroying the controller. The export ignores unknown identifiers.

An offered canvas belongs to the next frame output that the port claims. The canvas driver uses that output's frame
registry and calls back through `lux_web_canvas_event(core, event, timestamp_ms, interval_ms)` for animation ticks and
context restoration. Destroying the driver revokes its identifier and stops the presenter.

`penumbra_web_port` carries the claimed `FrameOutput` in `WebPortOptions::frame_output`. The port holds it for the
WebCodecs path and does not use it yet.

## The frame loop

The `CanvasDriver` calls `OnTick` for every animation frame while it is started, with the callback's timestamp and
the median of the last eight intervals. The port answers each tick on the control sequence:

1. Read the reference player's snapshot: its media time `t` and rate `r`.
2. Ask the sink to run a frame at `t + interval × r`.
3. The sink takes the due frame from the queue. With one, it asks the driver to draw it scaled to fit the canvas,
   using the upright display aspect ratio. With none, it draws nothing.

### `CanvasVideoSink` and `WebCodecsFrameLoop`

`CanvasVideoSink` is the `penumbra::VideoSink` over a `CanvasDriver`. `Start` hands the driver a `WebCodecsFrameLoop`,
so the driver ticks only while the sink is started. After a successful start, `Stop` (or destroying the sink) detaches
the loop, clears the canvas when a frame is held and stops the driver. A sink starts once. Everything runs on the
control sequence.

| Rule | Behaviour |
|------|-----------|
| Target time | The loop reads (media time, rate) from the supplied clock and runs the sink at `t + interval × rate`. A rate at or below zero, or an interval that is zero or not finite, adds nothing. The lead is capped at 250 ms, so a throttled tab cannot pull frames far ahead. A tick without a clock reading or with an unknown media time does nothing. |
| One frame per tick | `RunFrame` calls `TakeDueFrame` once. With no due frame it draws nothing and the frame on screen stays. |
| Draw request | The frame's identifier, unturned display size and clockwise rotation. A draw uses the frame's video information when available, or the stream information from `VideoSink::SetVideoInfo`. If neither supplies a display size, the sink scales the frame width by the sample aspect ratio. |
| Refusal | A frame without opaque storage, or a draw that fails, calls `OnFrameRefused` and counts as a dropped frame. The sink keeps drawing on later ticks. Opaque storage on this output path holds a `VideoFrameHandle` from the WebCodecs decoder. |
| Frame on screen | The sink holds the newest frame it was given to draw, whether or not the draw succeeded, so one frame is open beyond the queue. A frame that cannot be named does not replace it. |
| Context restored | The loop passes `OnContextRestored` to the sink, which draws the frame on screen again. A failed redraw is not a dropped frame, because the viewer was never owed a new frame. |
| Quality | `PlaybackQuality` reports presented frames (successful draws) and dropped frames (refusals). |

| Canvas event | Effect |
|--------------|--------|
| page hidden | no ticks; the reference player expires late frames itself, and audio continues |
| `webglcontextlost` | ticks continue; draws fail softly and count as refused frames |
| `webglcontextrestored` | the driver rebuilds its resources and redraws the frame on screen |
| WebGL2 unavailable | a 2D context draws the same frames |
| size or device pixel ratio change | the backing store follows the element's box in device pixels before the next draw |

`CanvasPresenter` looks up each frame in the session registry and draws it into a centred rectangle based on the
requested display size and the fit. Both rendering paths swap the display axes for 90 and 270 degrees and rotate
the source within the resulting rectangle. Under `contain`, the default, the rectangle is the largest one of the display
aspect ratio inside the box. Under `cover` it is the smallest one that covers the box, so it reaches outside the box
and the viewport or the 2D clip crops it. Under `stretch` it is the box. `CanvasVideoSink::SetDisplaySettings` takes
`DisplaySettings::fit`, `Canvas::Draw` sends it to the presenter with the operation `setCanvasFit` when it changes,
and a change redraws the frame on screen at once, so a paused player follows a user's choice. WebGL2 uploads the frame
to a single reusable texture. If WebGL2 is unavailable, the 2D context draws the same rectangle. Both fill the
surrounding area with the fill colour, which is opaque black until Umbra sends another: `DisplaySettings::fill`
reaches the sink with the fit, `Canvas::Draw` sends the colour to the presenter with the operation `setCanvasFill`
when it changes as four bytes packed into one number, and the presenter clears with it, premultiplied for WebGL2, and
fills it with the 2D context. A change redraws the held frame, as a fit change does. The canvas output reports
`FrameSampling::kEveryFrame`. The presenter borrows frames from the
registry for each draw, and the sink retains the frame needed for redraw after context restoration.

The canvas sits in the same box as the `<video>` element of `<lux-player>`. The element shows the canvas and hides the
video while a WebCodecs player exists, so fullscreen and the caption layer, which work on the element's box, need no
change.

## Audio

The canvas path plays canonical PCM from MP4 and QuickTime files. It takes unsigned 8-bit, signed 16-bit,
signed 32-bit and 32-bit floating-point samples from the demuxer and converts whole interleaved frames to the
same planar float buffers used by the Web Audio sink. PCM needs an AudioContext and AudioWorklet, even on
a browser without an AudioDecoder. The MediaSource muxer cannot carry PCM.

The web port reports ALAC as unsupported. Chromium, Firefox and WebKit refused `alac` in
`AudioDecoder.isConfigSupported` when tested with the 48 kHz stereo ALAC fixture. When another track can play,
the demuxer skips the unsupported track and logs a warning. A device that requires MediaSource also skips PCM
when another track can play.

### The demand protocol

```text
worklet                                   main thread (control sequence)
queue < low watermark ──demand{frames wanted, frames queued, context time}──▶
                                          WebAudioSink reads the AudioRing (records the read time)
              ◀──interleaved f32 in shared memory or a sample message──      AudioOutputDriver.Write
```

- The cross-origin isolated threaded engine uses a `SharedArrayBuffer` for PCM. The producer publishes its write
  position after copying samples and the worklet publishes its read position after rendering them. Each render quantum
  reads directly from the ring. A low-watermark message still wakes the engine to refill the ring and report clock data.
- The driver opens the `AudioContext` at the sample rate of the stream with the latency category of the
  `audio.output.latency_hint` setting, `playback` by default. Both settings arrive in
  `PlayerConfig::audio_output` and hold for the life of the player. The category changes the size of the device
  buffer and with it the delay the browser reports; the clock reads that delay from the output timestamp, so the
  category does not move the sound against the picture.
- The worklet keeps at most one demand outstanding. The `audio.output.queue_ms` setting sizes its queue on both
  paths ([ADR-0091](../adr/0091-pass-audio-output-settings-in-the-player-config-under-platform-neutral-keys.md)),
  200 ms by default. The queue has to outlast a demand that waits for a busy main thread. The sink holds the length
  to the range of the setting, 50 to 2000, and the driver raises a queue that would hold less than two device
  buffers to that size.
- The worklet asks for more while half of its queue and one device buffer are still queued. The device buffer is the
  audio the browser takes at once, which the driver reads from `AudioContext.baseLatency`: 1024 frames at 48 kHz
  with the `playback` category in Chromium 161 on macOS, and 256 with `interactive`. The worklet renders that buffer
  in one burst, so a mark at half of the queue alone would leave the main thread up to one device buffer less time to
  answer. With the default settings both paths ask at 121.3 ms.
- The sink can return fewer frames than requested. An atomic acknowledgement or an empty message completes a demand
  even when the sink writes no frames, so the worklet can ask again on the next render quantum. It plays silence for
  missing frames and reports the total underrun frames for the current epoch with each demand. The reference player
  observes short ring reads.
- A short or empty ring read is not starvation while the driver still reports pending frames. The audio queued in the
  worklet is output that has not run out, so the player keeps presenting and its clock keeps running until a demand
  finds both the ring and the worklet's queue empty.
- `Discard` (a seek or flush) empties the worklet's queue and starts a new demand epoch. For the shared path the
  driver invalidates the old ring and sends a new one, so a render in progress cannot consume slots from the new epoch.
- While paused, the worklet sends no new demands and fills its output with silence. It keeps queued samples and plays
  them in order on resume. The main thread acknowledges an outstanding demand while paused without writing PCM.
- The driver reads queue depth from the shared positions or tracks it from demand reports and writes on the message
  path. At end of stream the reference player waits for the worklet's queue to drain before emitting the end event.
- The worklet timestamps each demand at the end of the render quantum, when its reported queue depth applies.
  The driver copies samples out of module memory into the shared ring or a transferable buffer.

The shared ring first targeted 100 ms, because demands in headless Chromium on macOS arrived within one 2.7 ms
render quantum. A later capture on a loaded machine delivered a demand 82.67 ms after it was posted, past the
50 ms left in the ring, and underran by 2,816 frames. Shared memory removes the PCM reply, but the demand still
crosses the main thread, so both paths keep the same queue.

In headless Chromium 161 on macOS, with the default `playback` category and its 1024-frame device buffer, the AAC
and Opus clips played without underruns on either path, and each path held 120 ms of its 200 ms at every
steady-state refill. The audio context clock advances one device buffer at a time, so it showed each demand as
answered 16 ms after the worklet sent it. With the `interactive` category, a 256-frame device buffer and a queue
length of 400, the clock showed every demand answered within the render quantum that sent it, and each path held
202.7 ms of its 400 ms. The browser tests record these depths alongside underruns and count PCM messages to verify
which transport is active.

### Latency and the clock

The driver estimates when the demand's context time reaches the device relative to now.
The following equation applies when
[`getOutputTimestamp()`](https://www.w3.org/TR/webaudio-1.1/#dom-audiocontext-getoutputtimestamp)
reports a finite timestamp with a positive performance time.

```text
output_delay = demand.context_time − timestamp.context_time
               + (timestamp.performance_time − performance.now()) / 1000
```

If the timestamp is unavailable, the driver subtracts elapsed context time from
`baseLatency + outputLatency`, treating missing latency values as zero. The delay can
be negative when the device has already played past the demand's context time.

Firefox before 164 on Linux and other X11 desktops can deadlock a page inside `getOutputTimestamp()` or
`outputLatency`. The first query holds the lock of the audio graph while it waits for PulseAudio, and PulseAudio waits
for a data callback that needs that lock. The tab then stops answering for good. Mozilla fixed this in
[bug 2087988](https://bugzilla.mozilla.org/show_bug.cgi?id=2087988). On those versions the driver reads neither value.
It assumes an output latency of 25 ms, which is the figure that Firefox itself reports on Linux when it resists
fingerprinting. Sound from a device with a much longer delay, such as a Bluetooth headset, therefore trails the picture
by the difference. The user agent does not show the point release, so ESR 153 takes this path too.

The sink adds the queued duration to the delay and floors it at zero.
When the queue has drained, the calculation uses the current render position as the earliest
start for the next sample.

```text
elapsed      = max(context_time_now − demand.context_time, 0)
queued       = max(demand.frames_queued, 0) / sample_rate
latency      = max(output_delay + max(queued, elapsed), 0)
```

The reference player feeds the latency to its clock with the read time the ring
recorded and slews changes larger than its threshold.

When the sink resumes an audible context with an empty worklet queue, the reference player holds the clock
until the first demand for samples in the current epoch. The canvas can show the frame at the held position and
suspends frame lookahead until that demand. A seek or flush restores the hold for the new epoch. If a paused
worklet still has queued samples, its clock can advance on resume. A muted or draining sink keeps its usual clock
behaviour.

The sink reads whole frames of interleaved 32-bit float audio. Each demand can read at most one second of
audio and transfer at most 1 MiB. It samples the context time just before the read. A successful write records
the latency for that read. An empty ring or a demand for zero frames leaves the previous latency in place,
because the reference player still has the previous read time. Latency is unknown before the first write,
after a flush or stop, or when the timing cannot be represented.

On a flush the sink calls `Discard` and remembers the new epoch. An outstanding demand from an earlier epoch
is dropped before it can read the ring. A failed write reports an output error with the recreate recovery hint.
Stopping the sink detaches the demand handler before closing the driver and releasing the source.

### States of an `AudioOutputDriver`

| State | Meaning | Reached by |
|-------|---------|------------|
| closed | No context | creation, `Close` |
| suspended | The context exists and does not run | `Open` |
| running | The context runs and the worklet can play when resumed | `Resume` that the browser allows |
| not allowed | The browser refused to start the context | `Resume` without user activation |

`Resume` is called when the port's rate first becomes positive, inside the call that carries the user's gesture.
`navigator.userActivation.hasBeenActive` decides synchronously where it exists; elsewhere the state follows the
`resume()` promise. Not allowed reaches Umbra as `PortError{PermissionDenied, kPlatform, kTransient}`, and the next
`Resume` tries again. A `Resume` that the browser accepts after a refusal returns the driver to suspended until the
context runs. The context stays running when the player pauses. The port sends pause and resume messages to
the worklet on playback rate changes.
The browser starts the context during the resume call and reports it as running once the worklet node connects.
If worklet setup fails, the driver reports an output error that requires recreating the output. The demo packages
the worklet at the module-relative URL used by the controller.

### Sinks created without a player

`ComponentFactory::CreateVideoSink(OutputMode::kTexture)` and `CreateAudioSink` can create sinks without a player.

| Sink | Behaviour |
|------|-----------|
| Video | Asks its source for frames against a clock of its own, which reads zero at the first tick after `Start` and runs at a rate of one. |
| Audio | Resumes its context as soon as `Start` succeeds. A refusal or a failure is logged as `web_audio_sink_failed`, because no player is there to report it. |

The port shares one video output between the canvas and the media element. A standalone video sink reserves both
from creation until it stops or is destroyed. A player reserves both for its lifetime and creates its own sinks
during setup. Requests for another video sink or player while the output is reserved return `kResourceExhausted`
before they touch either element. A standalone audio sink can run alongside a player because it has its own
audio context.

### A refused start

The web port declares that it can refuse to start (`PortLimits::may_refuse_start`,
[port contract](port-contract.md#refused-starts)). When Umbra sets a positive rate, the port asks the sink to resume
before it tells the reference player, and reads `StartRefused` from the sink:

| The sink says | The port |
|---------------|----------|
| Refused: `Resume` was called, the sink is audible and the driver is not allowed | Leaves the reference player at a rate of zero and returns OK. The clock stays where it is, no `kPresenting` follows, and the sink has reported the `PortError` |
| Anything else: running, suspended with a `resume()` under way, muted, or no audio stream | Passes the rate to the reference player, which reports `kPresenting` |

Umbra answers a refusal by pausing, which rejects the promise of `play()` with `NotAllowedError`
([refused starts](playback-state-machine.md#refused-starts)), and sets the rate to zero. The next `play()` is a new
start. Where the browser has no `navigator.userActivation`, a refusal arrives with the `resume()` promise, after the
reference player has started: Umbra still pauses, but a promise that `kPresenting` already resolved stays resolved.

### Muted playback without a started context

Browsers let a muted `<video>` play without a user gesture, but they do not start an `AudioContext` without one. The
reference player's clock follows the audio sink, so the sink keeps that clock moving itself while the context cannot
run and nothing would be heard.

The sink is silent while it is muted (`SetMuted(true)`), and after an unmute that the browser did not let start the
context. A player with no audio stream has no audio sink, and its clock runs on its own. A silent sink drains once
`Resume` has been called and the driver is suspended or not allowed:

| Rule | Behaviour |
|------|-----------|
| Not allowed while silent | Not reported. The muted `play()` succeeds. |
| Not allowed while audible | `PortError{PermissionDenied, kPlatform, kTransient}`, as before. The sink reports a refused start (`StartRefused`) until it is paused, muted or allowed. |
| Draining | Once #1073 wires the port, the frame loop calls `Drain` with each tick's timestamp. The sink reads the frames that the elapsed time holds at the output sample rate, which the ring maps to the media rate, and discards them. Fractions of a frame carry over to the next tick. |
| First tick, or a timestamp that runs backwards | Starts the drain again from that timestamp and reads nothing. |
| A long gap | Counts as 250 ms at most, the frame loop's own lead cap. A hidden page has no ticks, so the drain waits for it. |
| Latency | Zero after a read that returned frames. An empty ring leaves the previous latency; a flush makes it unknown until the next read. |
| Unmute while draining | Calls `Resume` on the driver. If the browser refuses, the sink stays silent and draining, reports nothing, and Umbra's `volumechange` is the only sign. |
| Unmute before any `Resume` | Does nothing; the next `play()` follows the audible rules. |
| Context starts running | The drain stops and the worklet's demands take over, reading from where the drain left the ring. |

The port wiring of #1073 forwards the element's muted state (a volume of zero) to `SetMuted`, calls `Drain` from the
frame loop and calls `Resume` again from the next call that carries a user gesture. The switch to the worklet changes
the reported latency from zero to that of the worklet's first demand, and the reference player slews that change over
its usual 300 ms, so the switch itself does not make the clock jump.

The worklet's first demand finds its queue empty, so its latency is the context's own; the second demand adds the
queue that the first one filled. The audible position does not move, because the second read's media time is later by
as much as its latency is higher. The reference player therefore compares the two reads before it slews: when the
audible position that the second read predicts is within five milliseconds of the one that the first predicted, it
takes the new latency without a slew. A latency change that does move the sound still slews over 300 ms. Starting
playback, muted or not, does not move the clock by more than the resynchronisation bounds.

The two reads can disagree at a start. The first write goes to an empty queue, so its sound begins when the write
reaches the worklet, which is later than the read predicted by the time the message took. On a loaded machine that is
tens of milliseconds. The slew guides the clock towards the new audible position. Applying the whole change in queue
depth would pull the clock about 100 ms behind the sound. At the first read that drives it, the clock holds the
position it has reached until the sound catches up with that position. Before the worklet's first demand, the clock
can advance.

Later reads can report different latencies as the queue depth varies. `AudioContext.currentTime` advances a device
buffer at a time. A 10 ms buffer at 48 kHz contains 480 frames, so its boundary moves relative to the worklet's
128-frame quanta. The reported latency can change by several milliseconds while the sound plays continuously.
Each read keeps its own latency during a slew. If the latency changes and the two audible predictions differ by
more than five milliseconds, the next slew starts from the current clock position. This keeps timing errors from
adding up over successive device buffers.
[The media clock](media-clock.md#audio-master-wiring-in-the-reference-player) describes these rules.

## Threads and re-entry

- Every driver call and every sink callback runs on the control sequence. In the single-threaded build that is the
  engine's thread.
- A controller never calls back into the module during a call the module made. It defers to a microtask.
- Each driver holds its C++ sink through a registration that `Close` and the driver's destructor revoke, as the MSE
  controllers do with their core pointer. A callback after revocation is dropped.

## Invariants and their tests

| Invariant | Test |
|-----------|------|
| `SelectOutputPath` applies the hard rules before the preference and never mixes paths | `OutputPathTest` (this design) |
| A frame is closed exactly once, by its last reference | `WebCodecsDecoderTest` with the fake `FrameOutput`; `web/webcodecs_decoder.test.mjs` |
| Open frames of a track stay within the bound | `ReferencePlayerTest` with a counting fake decoder; `WebCodecsDecoderTest` with a codec that keeps 0 to 15 frames back; the browser frame-count tests of `player-element-engine.browser.test.mjs`, which sample the count at every animation frame of the VP8 and Vorbis run, the stamped runs through two seeks and the context-loss run |
| Progressive WebM and Matroska files play, seek and present their frames in order | the stamped runs of `player-element-engine.browser.test.mjs`, which play VP9 and AV1 with Opus in WebM, VP9 with Opus in Matroska and H.264 with AAC in Matroska through two seeks and check the frame stamps of the evidence log; a browser that does not decode a clip's codecs skips it, except where the clip names it |
| Outputs of an old configuration never reach C++ | `web/webcodecs_decoder.test.mjs` |
| A seek discards every queued chunk and output, and the next output follows a key frame | `WebCodecsDecoderTest` |
| The clock follows the audio heard, within the D-02 threshold | the evidence play-through test on the WebCodecs path; the browser A/V sync test, which plays a twelve-second flash and beep clip, records the luminance and upload time of each `VideoFrame` and the level of each worklet render quantum against the context's output timestamp, and passes the capture to `tools/av_sync/av_sync.py` with `--enforce`. On a display of 50 Hz or faster it also requires the engine clock's offset from the position being heard, taken from the output timestamp, to vary by at most 5 ms over the clip. `AudioContext.currentTime` is not the reference, because it advances one device buffer at a time |
| A tick draws at most one frame and never a frame that is not due | `CanvasVideoSinkTest` |
| A 4:3 and a 21:9 picture in a 16:9 box look right under `contain`, `cover` and `stretch`, and a fit change redraws the frame on screen | `web/canvas_presenter.test.mjs`; `CanvasVideoSinkTest`; `video-fit.browser.test.mjs`, which reads the pixels of a real canvas in Chromium |
| The area that the picture does not cover shows the fill colour in WebGL2 and in the 2D context, a colour change redraws the frame on screen, and the canvas reports every-frame sampling | `web/canvas_presenter.test.mjs`; `CanvasVideoSinkTest`; `video-fill.browser.test.mjs`, which reads the pixels of a real canvas in Chromium |
| A context loss and restore resumes drawing without a reload | `web/canvas_presenter.test.mjs`; the browser context-loss test |
| A play without user activation is rejected with `NotAllowedError`, holds the clock, and a later one with activation plays | `WebAudioSinkTest`; `WebCodecsPortTest`; `RefusedStartTest`; `web/audio_output.test.mjs`; the browser refused-play tests of `player-element-engine.browser.test.mjs` on both paths |
| A whole AAC or Opus conformance stream plays with no worklet underrun between its first and last quarter second | the browser underrun tests of `player-element-engine.browser.test.mjs`, which read the cumulative underrun count from each worklet demand |
| A rate of 0.5x or 2x keeps the pitch of the audio heard | `PortableAudioConverterTest`; the browser pitch test, which reads the loudest bin of an analyser on the worklet output for a 440 Hz Opus tone at 1x, 0.5x and 2x, which must stay within 15 percent of 440 Hz (a pitch that followed the rate would sit at 220 Hz or 880 Hz) |
| A muted play without user activation advances the clock at rate 1 and draws frames; an unmute and a later gesture play sound with no jump at the switch | `MutedAutoplayTest`; `WebAudioSinkTest`; the browser muted autoplay test, once #1073 wires the port |
| Audio and video take the same path | `OutputPathTest`; `WebPortTest` |

The flash and beep meter sends one batch per 16 render quanta and flushes the final partial batch.
It uses each quantum's sample position to measure audio onsets independently of message delivery.
On captures at 50 Hz or faster, the test reports the D-02 result even if the engine clock fails its
5 ms spread check. Its diagnostics include the output timestamp spread, the engine clock spread
against the monotonic clock, worklet underruns, and demand delivery delay.

## Not on this path

- Encrypted media, HDR, native Picture-in-Picture, AirPlay and the IMA SDK, as ADR-0036 says.
- Muted autoplay without a user gesture at the port, until #1073 wires the sink's muted state and drain to the element.
- The engine in a worker (#143).

## Work items

| Issue | Piece | Depends on |
|-------|-------|------------|
| #1065 | Reference player releases frames on leaving the queue; `ReferencePlayerOptions` | nothing |
| #1066 | Portable audio converter | nothing |
| #1067 | `WebCodecsDecoder` and the web decoder candidates | this design |
| #1068 | JavaScript codec controllers, frame registry and Emscripten bridge | this design |
| #1069 | `CanvasVideoSink` and the frame loop | this design |
| #1070 | `WebAudioSink` | this design |
| #1071 | `AudioContext` output and the pulling worklet | this design |
| #1072 | Canvas presenter (WebGL2, 2D fallback, context loss) | #1068 |
| #1073 | Web port wiring and the `<lux-player>` canvas | #1065, #1066, #1067, #1069, #1070 |
| #1074 | Browser tests and a demo preset | #1073, #1068, #1072, #1071 |
| #1075 | One output mode per switching set in the rendition filter | #1013 |
| #1076 | Muted autoplay | #1070, #1073 |
