# Web MSE output path

`penumbra/web/mse` implements the Penumbra `Player` contract on top of Media Source Extensions. It is the engine
side of the MSE path chosen by [web output selection](web-output-selection.md). The code has no browser
dependency: every browser call goes through the `MediaSourceDriver` interface, so the whole state machine runs
on the host under GoogleTest with a fake driver and the fake clock. The [web port](web-port.md) supplies the real
driver, which wraps `MediaSource`, `ManagedMediaSource`, `SourceBuffer` and the `<video>` element, and the
`web/source_buffer_queue.mjs` queue underneath it. See [queueing web media buffers](web-source-buffer.md).

## Pieces

| Piece | Responsibility |
|-------|----------------|
| `CreateMsePlayer` | Validates the `PlayerConfig` (no text streams, no encrypted streams, every codec accepted by the driver) and returns a `Player`. |
| `MediaSourceDriver` | The browser seam for source buffers, the presentation timeline, seeking and playback controls. Results come back through `MediaSourceClient` with the seek epoch. |
| `FragmentMuxer` | Turns the samples of one grant into an initialisation segment and media segments for one track. |
| `CreateMp4FragmentMuxerFactory` | The fragmented MP4 muxer used for every codec that MSE accepts in `video/mp4` or `audio/mp4`. |

## Timeline

All buffers use `timestampOffset = -decode_bias` (default 10 s). The muxer writes `baseMediaDecodeTime` as
`dts + decode_bias`, so a stream whose first decode timestamp is below its first presentation timestamp (B-frames,
or a transport stream that starts at a negative value) never needs a negative decode time, and the media time
reported by the element equals the Umbra media time. `MuxedSegment::start`, `end` and `random_access_points` are
presentation times in that element timeline.

The player forwards the opening timeline before the first append and forwards later changes to the driver.
The driver applies a finite duration or a live seekable range when the source is open and the buffer queues are
idle. A live range uses an infinite duration. A finite duration clears the live range, and a shorter duration
requires removing any buffered media beyond the new end first. The driver reports where that removal cut, so the
player lowers the end it expects to stay buffered and does not read the removal as eviction by the user agent, even
when a longer duration has arrived in the meantime. With neither a duration nor a range, the browser derives the
seekable range from buffered media.

## Start of the timeline

The player moves the element's playhead across a small hole in the buffered data, up to `gap_tolerance` (500 ms).
A stream whose timestamps begin well after zero, such as Apple's HLS examples that start at 10 s, would leave the
element waiting at zero with nothing buffered there. At startup, while no track covers the playhead, the player
moves it to the start of the data once every track covers that point, whatever the distance. After a seek or during
playback, only the small-gap rule applies.

## Starting inside the user's gesture

Safari, iOS and Firefox let a media element start only when `play()` has been called on it during a user gesture, and
remember that permission for the element. The port calls `play()` when Umbra's rate first becomes positive, which needs
`HAVE_FUTURE_DATA`. A click that arrives earlier, on a slow network or before anything is preloaded, would therefore
start the element from a later task and the browser would refuse it.

`LuxPlayer.play()`, `LuxUi.dispatch()` and `LuxUi.dispatchKey()` cover this. When one of them takes the player from
paused to playing and the port has not started the element inside the same call, they call `play()` and then `pause()`
on it straight away. The element keeps the permission and stays paused, so Umbra still decides when playback begins.
An ended element is left alone, because `play()` would move it back to the start.

## Volume

A volume of zero also sets the element's `muted` property, and the next audible volume clears it, because Safari on
iPhone ignores writes to `volume`. An element the host muted itself keeps its `muted` until the player mutes it.

## Starvation and holes

While the clock runs (a positive rate), the port reports `kStarved` when the element stops advancing because its ready
state fell below `HAVE_FUTURE_DATA`, and the element is neither seeking nor ended. That covers the buffer running dry
at the end of the appended media and a hole in the buffered ranges of any one track: the element raises `waiting` and
stops, even while another track still has data at the playhead. Umbra lowers the player's ready state to
`HAVE_CURRENT_DATA` and raises `waiting`, as ADR-0049 requires. When the element advances again the port reports
`kReady` and then `kPresenting`. An element that stops with enough data, because it was paused, is reported as `kReady`
as before.

The gap-jump rule is `gap_tolerance` (500 ms). A hole of up to that size ahead of the playhead is crossed by moving the
playhead past it, and that move is not reported as starvation. A larger hole is never skipped: the player waits until
the hole is filled or the user seeks past it. The port does not time the stall; it relies on the browser's ready state,
which Chromium reports within about three seconds of the playhead reaching the end of a track's data.

## Readiness

On seek, the driver drains its queues, moves the element and clears the source buffers before stamping its
snapshots with the new epoch. It assigns the requested position first when the position is seekable and no track
has buffered media within half a second of it, and after the removals otherwise
([ADR-0058](../adr/0058-seek-the-element-before-clearing-buffers-that-do-not-hold-the-destination.md)). After an early
assignment it starts the removals only when the element dispatches `seeking`
([ADR-0081](../adr/0081-empty-the-buffers-of-a-seek-ahead-only-after-the-element-announces-the-seek.md)). The driver
marks each snapshot while the element has not completed the seek
([seek completion](web-port.md#the-controller)). While a snapshot is marked, the player uses its position only when it
is within `gap_tolerance` of the requested position or is one the player set itself. Otherwise it reports the
requested position and uses the snapshot for frame counters alone. The first unmarked snapshot of the epoch ends the
seek, wherever it stands. A flush keeps the element's position and accepts snapshots from its new epoch
immediately.

WebKit on macOS can keep a later frame on screen after a paused seek. After a reset with a position the driver watches
the presented frames, and when the paused picture stays ahead of the position it steps to a neighbouring buffered
position and back once, without sending snapshots
([ADR-0097](../adr/0097-repaint-a-paused-seek-that-left-a-later-frame-on-screen.md)).

The player reports `kReady` once every track has settled a media append (or has no more input), the element is not
seeking and the element holds at least the current frame. Browsers do not agree on the order in which the element
raises `canplay` and the source buffers settle their appends: WebKit can report `HAVE_FUTURE_DATA` while the first
audio segment is still being appended, and a paused element raises no further events. The player therefore
re-evaluates readiness, the start-of-timeline move and the end of the stream after every settled operation, using
the latest element snapshot, as well as after every snapshot.

## Truncating a track

The `SourceBuffer` holds the forward buffer of a web player, so a manual choice of audio language or quality would
play the old selection for as long as the browser has buffered. The player therefore implements `TruncateTrack` of
[contract version 17](port-contract.md#player-and-capabilities) and the web port declares
`PortLimits::truncation_guard` from `MsePlayerOptions::truncation_guard` (one second by default; it must be finite and
not negative). The model is in [track switching](track-switching.md#port-truncation-contract-version-17).

`TruncateTrack(ticket, track, from)` follows the rows of the contract table:

| Case | Result |
|------|--------|
| Stale ticket | OK, no effect |
| Future ticket, unknown track, non-finite `from` | `kInvalidArgument` |
| `from` before the media time plus the guard | `kOutOfRange` |
| The end of the presentation was reported | `kFailedPrecondition` |
| Otherwise | The steps below, then OK. The call reports no state and leaves the other track, the element time, the rate and the volume alone |

The steps for the track, all on the control sequence:

1. Appends that were handed to the driver and have not settled, and that start at or after `from`, are marked
   discarded. Their results are ignored (a failure is still an error), they stop counting as unsettled segments, and the
   removal below deletes whatever they appended. One that straddles `from` is cut at `from` in the player's bookkeeping
   (settled end and random access points).
2. Segments held back by a quota failure are handled alike: those at or after `from` are dropped together with the
   initialisation segment that introduced them, and one that straddles `from` is kept with a trim mark. When it is
   appended after the quota is relieved, a second removal from `from` follows it.
3. The settled end and the random access points of the track are limited to `from`, so a `bufferedchange` after the
   removal cannot look like eviction by the user agent.
4. When the buffer holds or is about to hold media, `Remove(from, +infinity)` is queued behind the operations already
   queued for that buffer. A buffer that never received media is left alone, because `SourceBuffer.remove` throws
   before the first initialisation segment arrives.
5. The track's grant and its written end of stream are withdrawn and the end of stream signalled to the driver is
   forgotten. The next service task emits `NeedsData` again.
6. The next write starts a new fragment: whether or not it carries `config_change`, an initialisation segment is
   appended first, a new muxer is created for a configuration change, and `ChangeType` is called when the MIME type
   differs.

Removing a range reopens a `MediaSource` that had ended, as appending does. After truncation, the player signals
the end of stream again when the replacement has been written. `web/media_source_driver.mjs` consumes an end
request that arrives while the media source is already ended.

Back-buffer eviction also reopens the media source. If all tracks have ended, the player signals the end again
after all removals settle so the browser can finish playback.

## Fragmented MP4 muxer

`Mp4FragmentMuxer` writes one `ftyp` and `moov` for the track and one `moof` and `mdat` per run of samples.

- **Codecs.** H.264 (`avc1`, or `avc3` when the codec string says in-band), HEVC (`hvc1` or `hev1`), VP9, AV1, AAC,
  MP3, Opus, AC-3, E-AC-3 and FLAC. The sample entry carries the configuration record exactly as the demuxer found
  it (`avcC`, `hvcC`, `vpcC`, `av1C`, `dOps`, `dac3`, `dec3`, `dfLa`). AAC wraps the `AudioSpecificConfig` in an
  `esds`. MP3 has no configuration record: its `esds` names MPEG-1 audio (object type `0x6B`) at 32 kHz and above
  and MPEG-2 audio (`0x69`) below, and each frame keeps its header. Its source buffer type names the same object
  type (`mp4a.6B` or `mp4a.69`), so the browser is asked about the bytes it will receive. A stream without a sample
  rate returns `Unimplemented`, as do VP8, Vorbis, Theora and a text stream.
- **Framing.** Annex B H.264 and HEVC access units become length-prefixed units with the length field size of the
  configuration record. A unit that does not fit the field is rejected. AAC in ADTS loses its header (7 bytes, 9 with
  a CRC), and the frame length must equal the sample size.
- **Timing.** The track timescale is the stream time base when that is `1/N`, and microseconds otherwise.
  Decode durations are the distance to the next decode timestamp, so the decode timeline reproduces the input
  exactly. The last sample uses its own duration or the preceding positive duration. With neither available, the
  muxer estimates one frame from the declared video rate, falling back to 30 frames per second for video or 24 ms
  for audio. The estimate is rounded to the track timescale and spans at least one tick. Composition offsets are
  signed (`trun` version 1). A decode timestamp that goes backwards inside one segment is an error.
- **Discontinuities.** A sample flagged `discontinuity` starts a new `moof` with its own `tfdt` inside the same
  `MuxedSegment`. The reported range is the hull of the fragments, so a gap that the browser does not buffer is not
  visible in the range.
- **Configuration records.** `StreamInfo::codec_config` is the record of the source container, and Matroska and
  MP4 disagree for two codecs. An `OpusHead` record (Matroska) is rewritten as a `dOps` box, with the byte order and
  the version changed, and the sample entry channel count follows it. A `fLaC` header (Matroska) becomes a `dfLa`
  box by dropping the magic and adding the full-box header. A `dOps` or `dfLa` record from MP4 passes through. A
  malformed record is rejected when the muxer is created, so the initialisation segment cannot fail later.
- **Not carried.** Encrypted samples (`Unimplemented`), HDR mastering and light-level boxes, Dolby Vision
  configuration and audio trimming (`trim_start`, `trim_end`). Colour is written as an `nclx` `colr` box and a
  non-square pixel aspect ratio as `pasp`.
- **Rotation.** `VideoInfo::rotation` is written as the matrix of the track header, with the translation that keeps
  the turned picture in view. The muxer rejects tracks whose dimensions exceed 65,535 pixels or whose rotation
  needs a translation above 32,767 pixels, the largest whole number in signed 16.16 format. A 90-degree turn
  uses the height for translation, a 270-degree turn uses the width and a 180-degree turn uses both.
  The track header and the sample entry keep the size of the stored picture. Chromium 160 and Firefox 162 turn it and report
  the upright size through `videoWidth` and `videoHeight`. WebKit 27.2 draws the stored picture under MSE.
  These observations cover 90, 180 and 270 degrees on macOS. Safari 26.4 on the iPhone simulator also
  needs the inline turn for H.264 on `ManagedMediaSource`.

### Remaining turn

The port sends each video fragment's presentation interval, stored display size and clockwise rotation alongside
its bytes. This lets the browser driver select the geometry at the playhead, including after a seek across a
configuration change. A non-square quarter turn reveals whether the browser applied the matrix. A half turn
or a square picture needs a page-level capability check because the dimensions stay the same.

The driver records the geometry of every buffered video fragment, turned or not. When no fragment covers the
playhead, it uses the nearest buffered one. This covers a first frame that starts a little after the playhead.
With no video buffered, as between the flush of a seek and the first fragment at the new position, the driver
keeps the turn it last published, because the element still shows the earlier picture. The turn is cleared
when the driver closes. While the driver publishes a quarter turn, its snapshots report the upright height of
the picture, as they do in a browser that applies the matrix.

On the first ambiguous picture the driver appends a single black 32 × 16 frame to a separate media source
of the same kind. A 16 × 32 metadata size means the browser applied the quarter turn. The driver shares the
result across players in the same document. The probe clips in `web/media_source_driver.mjs` come from
FFmpeg's `color=size=32x16:rate=1` source with one frame, `-flags +bitexact -fflags +bitexact` and
`-movflags +empty_moov+frag_keyframe+default_base_moof+skip_trailer`. The encoders are `libvpx-vp9` and
`libx264 -profile:v baseline -level:v 1.0 -bsf:v filter_units=remove_types=6`. Before base64 encoding,
replace the version-zero track header matrix with the muxer's 90-degree matrix for a height of 16.

The Lux player applies any remaining turn to the video element. For a quarter turn it exchanges the dimensions
of the element's box before applying the fit. The ambient fill samples the same upright picture. Inline, element
fullscreen and pseudo-fullscreen playback use the Lux layout, so the picture is upright there.

Turning the element was chosen over moving turned streams to the WebCodecs canvas. The stream stays on the
output that the engine selected for it, with the browser's own audio and video synchronisation. The native
element also stays available for Picture in Picture and remote playback, which a canvas cannot offer in
Safari, and a canvas has no native video fullscreen either.

Native video fullscreen, remote playback and Picture in Picture are drawn by the platform and show the stored
picture. For that reason `auto` and `native_video` do not select native video fullscreen while the element
carries a remaining turn. A phone without element fullscreen opens the pseudo-fullscreen dialog instead
([fullscreen modes](web-player-element.md#fullscreen-modes)). A native session that is already open when the
turn is published stays open. Hosts that supply and style their own video element can read the remaining
clockwise turn from its `data-lux-mse-rotation` attribute when it receives `lux-mse-rotation`. An absent
attribute means the element needs no extra turn.

## Output conditions

`PlaybackSnapshot::output` ([port contract](port-contract.md#output-conditions)) is filled from the element snapshots.

- **Display box.** `ElementSnapshot::display_width` and `display_height` are the box that the driver measured in device
  pixels. The player reports them when it has a video track and both are positive. Otherwise it reports unknown (0, 0).
  Every snapshot updates the box, including one from an older generation, because a seek
  does not change how large the element is.
- **Overload height.** `ElementSnapshot::video_height` is the element's `videoHeight`, the coded height that the
  browser is decoding. While the element advances, the player feeds the increase of `total_video_frames` as frames due
  and the increase of `dropped_video_frames` as decode-late drops to a `DropAttribution` configured with
  `PlayerConfig::decoder` (`decode.dropped_frames_max_percent` and `decode.dropped_frames_window_ms`). When a window
  ends above the threshold, `overload_height` becomes the `video_height` of that snapshot if it is lower than the held
  value or none is held. It never rises, and Seek and Flush keep it although they restart the frame counters.
- **Window restarts.** The window restarts, and the counters of that snapshot only set the baseline, on Seek, Flush, a
  rate change, a snapshot where the element does not advance (pause, seek, stall, end) and so a resume from it, and a
  change of `video_height`. A height of zero (no video decoded yet) is never attributed. Frames dropped while the
  element is paused therefore never count.
- **Why a height change restarts the window.** The element reports one height at a time, and a window that mixed two
  heights could blame the wrong one. After a rendition switch the new height has to fail on its own evidence.

## Tests

`mp4_fragment_muxer_fuzzer` runs arbitrary sample bytes through the muxer. `MsePlayerTest` (64 cases) and `MsePlayerTruncationTest` (19 cases) drive the player against a fake driver:
initialisation order, grants, ready and presenting transitions, extrapolated media time, seek generations,
flush generations, output conditions (display box, drop trigger and its restarts), gap closing, end of stream, back-buffer eviction at random access points, quota failures with ordered
retry, streaming pause, user-agent eviction and error mapping. `Mp4FragmentMuxerTest` (13 cases) muxes samples and
parses the result back with `umbra::demux::Mp4Demuxer`, checking streams, sample bytes, decode, and presentation
timestamps, key frames, ADTS stripping, discontinuities, and every rejected input.

`TsTransmuxSyncTest` (4 streams) demuxes MPEG transport streams, muxes each track in grants of the player's size,
parses the fragments back and requires every presentation and decode timestamp to be the source timestamp plus the
decode bias. Both buffers use the same `timestampOffset`, so the transmux adds no offset between audio and video.
The [browser tests](web-port.md#tests) also check the relative timing of the buffered ranges.

### HLS transport-stream fixture for A/V capture

Generate the ten-minute flash and beep clip as a local HLS VOD playlist. Each two-second segment in the 25 fps
fixture starts with a video keyframe. The playlist and its MPEG-TS segments must stay together when served.
Build the `wasm-release` bindings first, then run the following commands from the repository root.

```sh
node tools/site/demo/build.mjs --output build/av-sync-site/demo --engine build/wasm-release/web
python3 tools/av_sync/generate_clip.py build/av-sync-site/media/av-sync.m3u8 \
  --container hls --fps 25 --sample-rate 48000
python3 tools/av_sync/verify_clip.py build/av-sync-site/media/av-sync.m3u8 \
  --container hls --fps 25 --sample-rate 48000
python3 -m http.server --bind 127.0.0.1 --directory build/av-sync-site 8000
```

Open `http://127.0.0.1:8000/demo/`, enter `http://127.0.0.1:8000/media/av-sync.m3u8` as the stream URL and
play with sound. Capture the visible flashes and audible beeps on a single calibrated clock. See the
[capture procedure](../adr/0024-media-clock-and-av-sync.md#sync-tolerance-and-measurement) for the required phases,
calibration, and route metadata. For an uninterrupted run, use the analyser to require
all 600 markers and the ADR's timing bounds:

```sh
python3 tools/av_sync/av_sync.py analyse capture.json --enforce --require-steady-state \
  --expected-markers 600 --json report.json --plot report.svg
```

## Open work for #147

- Remuxing codecs beyond those listed earlier. MPEG-TS, Matroska H.264 and AAC, and ADTS, MP3, AC-3 and E-AC-3
  packed audio play through the muxer in the desktop browsers (the Layer 2 task, #345). The packed MP3, AC-3 and
  E-AC-3 cases run only where `MediaSource` accepts the type. The Opus and FLAC records of Matroska are already
  normalised.
- The iPhone device check. The [web port tests](web-port.md#tests) cover progressive MP4, HLS TS, HLS fMP4 and DASH
  in desktop Chromium, Firefox and WebKit, and in Chrome on an Android emulator.
- Picture and sound capture against the [ADR-0024 tolerance](../adr/0024-media-clock-and-av-sync.md#sync-tolerance-and-measurement).
