# Web output selection

The web selection policy follows [ADR-0036](../adr/0036-web-output-selection-and-ffmpeg-wasm-addon.md). The
portable policy and browser probes are in `web/output_selection.mjs`; browser APIs are injected through
`CapabilitySession`, so the decision table can run in Node without a browser.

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
promises. Missing APIs and rejected probes count as unsupported.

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
and warnings. This result is the input for the future web stats surface and device compatibility record.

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

## Tests and integration

Run the deterministic policy and probe tests with:

```sh
node --test web/output_selection.test.mjs
```

The tests cover the selection branches, explicit preference fallback, real frame-rate probing, per-session cache,
mixed-codec rendition filtering and the add-on height limit.

The [Web MSE conformance suite](web-port.md#tests) exercises supported playback fixtures in Chromium, Firefox,
and WebKit. It checks the port's log for the expected path and reason and verifies that the stream plays through
MSE. It also runs the JavaScript policy against the MIME types observed on the player's source buffers, including
the fMP4 output of the TS remuxer, and checks that the policy reports `mse_supports_rendition`.
