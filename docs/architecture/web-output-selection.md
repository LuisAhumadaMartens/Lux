# Web output selection

The web selection policy follows [ADR-0036](../adr/0036-web-output-selection-and-ffmpeg-wasm-addon.md). The
portable policy is in `web/output_selection.mjs` and the browser probes are in `web/capability_probes.mjs`, which the
shipped player also uses. Browser APIs are injected through `CapabilitySession`, so the decision table can run in Node
without a browser.

## Probe inputs

Each presentation supplies renditions containing audio and video stream descriptions. A stream has a stable `id`,
`type`, RFC 6381 `codec`, coded dimensions where applicable, a `frameRate`, bitrate, and a browser `mimeType`. When
Lux can remux a container gap to fMP4, `mseMimeType` is the resulting fMP4 type. The caller supplies that value
only when the own-demuxer remux path is available.

`CapabilitySession` probes `MediaSource.isTypeSupported`, or
`ManagedMediaSource.isTypeSupported` when MediaSource is missing. iPhone callers select Managed Media Source
explicitly. It calls `MediaCapabilities.decodingInfo` for media-source and file configurations with the stream's
actual frame rate, then checks the matching `VideoDecoder.isConfigSupported` or
`AudioDecoder.isConfigSupported`. A session caches each distinct stream and probe mode, including pending probe
promises. Missing APIs and rejected probes count as unsupported. The result also holds the two `decodingInfo` answers
as the browser gave them, each null when the browser has no `decodingInfo` or the call failed.

## Selection and filtering

`PresentationOutputSelection` makes the choice once for its presentation. A new instance is created for each
presentation; a recovery that needs a different path restarts the presentation. `SelectOutputPath` applies the hard
rules before preferences: encrypted media and HDR require MSE, and iPhone
playback uses Managed Media Source. With `auto`, the policy selects MSE when it can play at least one complete
rendition and considers WebCodecs otherwise. The chosen path must support every audio and video stream in a
rendition. The result marks eligible renditions so the caller can filter them before ABR.

For an IMA request, the policy keeps playable MSE unless the integrator explicitly prefers playable WebCodecs.
If the final choice is WebCodecs, whether by preference or fallback, the policy reports
`ima_unavailable_on_webcodecs`. The IMA adapter needs the committed output to skip loading the SDK and emit one
ad error while content plays. See the [IMA decision in #173](https://github.com/LuisAhumadaMartens/Lux/issues/173).

The policy keeps audio and video on one output path. A missing browser decoder may use the FFmpeg add-on only when
`decode.addon_enabled` is true, an add-on URL is configured, and the video height is within
`decode.software_max_height` (zero means no configured cap). That layer still uses the WebCodecs-style output and
does not mix WASM audio with MSE video. A later add-on loader must confirm its codec support and integrity before
playback; this policy reports that software decoding is required.

An unavailable explicit path preference falls back to the other browser path with a warning code. The result
contains the selected path, reason code, device class, per-stream probe results, eligible renditions, warning codes
and add-on requirements. The optional log callback receives the selected path, reason, probes, eligible renditions,
and warnings. This result is the input for the device compatibility record.

After the web port creates a playback backend, it writes an informational message to the browser console. For
example, `web_output_selected path=mse reason=committed` means the engine had already chosen MSE when it asked
the port to create the backend. When the port chooses the path itself, the reason records the rule it applied.
For example, `only_path_that_plays` means that only one path could play all the supplied streams.

The page can observe the same decision without parsing the console. The MSE driver and the first WebCodecs codec report
the path they serve for the media element, `LuxPlayer.committedOutput` returns it (`"mse"`, `"webcodecs"` or `null`) and
`outputcommitted` fires with `{ path }`. The record clears on `emptied`. The IMA provider uses it to apply
decision 86, as [ADR-0075](../adr/0075-create-the-web-ima-provider-from-one-attach-call-after-the-output-commits.md) records.

The port also reports the path and a reason code to the page, which `LuxPlayer.committedOutputReason` returns and the
statistics overlay of `<lux-player>` shows. For a path the port chose itself, the code is the one in the console message.
The engine commits adaptive streams before it creates the backend, so the console says `committed` for them. The page
gets the rule that leads to the committed path instead: the port applies the selection rules to the streams of the load,
and reports `committed` only when they would choose the other path. The record clears with the committed output.

## Capability probes in the shipped player

The shipped player asks `MediaCapabilities.decodingInfo` about the renditions of every presentation it loads and
shows the answers for the selected ones in the statistics overlay of `<lux-player>`. The port uses synchronous
answers from the frame output for the WebCodecs path
([ADR-0057](../adr/0057-play-the-webcodecs-path-through-the-reference-player.md)).

Umbra announces the renditions that the public track lists report, with
`CapabilityProvider::ObserveRendition` ([port contract](port-contract.md), version 47). Each announcement carries the
identifier that `LuxPlayer.videoTracks` and `LuxPlayer.audioTracks` report and a description of the rendition with the
frame rate and bitrate that the source declares. An adaptive presentation announces every listed video and audio
rendition when it publishes the list, so both languages of a presentation are described before the reader selects
either. A DASH presentation lists one period at a time and announces again when the listed period changes. A progressive
file announces each of its streams when it opens. Ad media is never announced, although its track identifiers can
repeat those of the content. Questions that only filter or compare renditions, such as `canPlayType`, announce nothing.

For each announcement, the web port hands a description of the stream to its media
output: the track, the fMP4 MIME type it would append, the WebCodecs codec string, the coded size, the bitrate, the
frame rate, and the channel count and sample rate of audio. The port does not wait for anything. Protected and text
streams, which the port does not play, start no probe.

The frame rate of a rendition comes from its source:

- HLS and DASH presentations use `FRAME-RATE` and `@frameRate`.
- An MP4 file without movie fragments uses its sample table. Every sample but the last must have the same duration.
  A file with variable sample durations declares no frame rate, whatever its parameter sets say.
- Matroska and WebM use the default duration of the track.
- An MPEG-TS, FLV, or fragmented MP4 file uses the timing information of the H.264 or HEVC parameter sets, when those
  carry it. So does an MP4 file whose video track holds a single sample.

A rendition with no frame rate is described at a nominal 30 frames per second, because `decodingInfo` requires one.
That covers HLS variants and DASH representations that leave the attribute out, MP4 files with variable sample
durations, Matroska and WebM tracks without a default duration, and MPEG-TS, FLV, and fragmented MP4 files without
timing information.

In the page, `createMediaOutputs` keeps one `CapabilitySession` for the Wasm module, which is the session of
ADR-0036. It probes each distinct stream once, however many tracks, loads or players describe it. The frame output
consults its decoder registry and this session's WebCodecs answers. A query names the stream type, the codec string,
either the coded size or the sample rate and channel count, and the decoder description. A refusal denies only the
configuration it describes, so a browser that refuses one size, channel layout or description is still asked about the
others. A configuration without an answer of its own counts as supported when another configuration of the same codec
was supported, and as unknown otherwise. A probe that fails, rather than answers, records nothing.

The background probe asks without a decoder description, so its refusal is tentative for a stream that has one or may
have one. It denies only a stream that is known to take none, such as VP9, H.264 in Annex B form or AAC in ADTS
frames. A query for a rendition that a manifest announces, or for `canPlayType`, comes before the description is
known, and no refusal denies it. WebKit, for example, refuses FLAC without its STREAMINFO block and supports the same
stream with it.

The first synchronous query can run before the background probe completes. Subsequent queries, including those for
later loads, can use the cached answer to select the output path and eligible renditions. The decoder still checks the
actual configuration before using it, and a refusal it receives under a preference for hardware or software decoding
is not recorded, because the other preference may still succeed.

Each media element keeps the current load's track descriptions. A period that reuses a track identifier replaces
the earlier description. `LuxPlayer` clears the record in `load()` and in the `src` setter before calling the engine,
so the statistics overlay shows answers for the current load.

`LuxPlayer.decodingProbes` joins the record to the selected video track and the enabled audio track of the public
track lists, and returns the answers for the committed output path:

- On the MSE path, the `media-source` answer.
- On the WebCodecs path, the `file` answer for the same MIME type, and only when the browser supports that type.
  `decodingInfo` has no question that names WebCodecs. A stream that only WebCodecs can decode, such as VP8 from WebM,
  therefore has no answer.
- When the presentation has no audio track of its own, the audio that is muxed into the selected video track.
- Nothing before the player commits, while a probe is pending, after a probe fails and in a browser without
  `decodingInfo`.

`decodingprobeschange` fires on the player when the browser answers a probe of the current load, and the overlay
redraws on it. The overlay shows one row for each answer, labelled video decoding or audio decoding, such as
`supported, smooth, not power efficient`, or `not supported`. When a track has several answers of one type, each row
starts with its MIME type.

## Tests and integration

Run the deterministic policy and probe tests with:

```sh
node --test web/output_selection.test.mjs web/capability_probes.test.mjs
```

The tests cover the selection branches, explicit preference fallback, real frame-rate probing, per-session cache,
mixed-codec rendition filtering and the add-on height limit. For the shipped player they cover the frame rate passed
to `decodingInfo`, one probe for each distinct stream of a session, the selected-track join, the load boundary, and a
missing, failing or slow `decodingInfo`. `web_port_test.cc` covers the description the port hands over, and
`player-element-engine.browser.test.mjs` reads the overlay rows from the real engine in headless Chromium.

The [Web MSE conformance suite](web-port.md#tests) exercises supported playback fixtures in Chromium, Firefox,
and WebKit. It checks the port's log for the expected path and reason and verifies that the stream plays through
MSE. It also runs the JavaScript policy against the MIME types observed on the player's source buffers, including
the fMP4 output of the TS remuxer, and checks that the policy reports `mse_supports_rendition`.
