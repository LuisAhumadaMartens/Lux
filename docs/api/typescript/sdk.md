# TypeScript SDK API documentation

These entries document the SDK's package root. Use the exported symbol name or its qualified member name, in code formatting, for each
heading. The reference build adds these descriptions to a temporary copy of the public declarations. Event
descriptions, C ABI function summaries and settings descriptions come from their existing documentation.

## `LuxStatus`

Status from a binding call. The values are success (0), invalid argument (1), invalid handle (2), unsupported
operation (3), output buffer too small (4) and wrong thread (5).

## `LuxTextTrackKind`

Track purpose. The values are subtitles (0), captions (1), descriptions (2), chapters (3) and metadata (4).

## `LuxTextTrackMode`

Presentation mode. The values are disabled (0), hidden (1) and showing (2).

## `LuxPreload`

Preload hint. The values are none (0), metadata only (1) and automatic (2).

## `LuxTextCue`

Snapshot of an active plain-text cue.

## `LuxTextCue.id`

Cue identifier within the track.

## `LuxTextCue.startTime`

Cue start on the media timeline, in seconds.

## `LuxTextCue.endTime`

Cue end on the media timeline, in seconds.

## `LuxTextCue.text`

Plain-text cue payload.

## `LuxTimeRange`

A buffered or seekable interval on the media timeline.

## `LuxTimeRange.start`

Start of the interval, in seconds.

## `LuxTimeRange.end`

End of the interval, in seconds.

## `LuxStatistics`

Playback statistics snapshot. An unavailable metric has the value `null`.

## `LuxStatistics.averageInitialStartupTimeSeconds`

Mean time from a play request to initial playback, in seconds.

## `LuxStatistics.startupFailures`

Count of failed playback starts.

## `LuxStatistics.playbackFailurePercentage`

Percentage of playback attempts that failed.

## `LuxStatistics.averagePlaybackStalledCount`

Mean number of playback stalls per measured session.

## `LuxStatistics.averageStalledTimePercentage`

Mean percentage of playback time spent stalled.

## `LuxStatistics.averagePlaybackBitrateKbps`

Mean delivered playback bitrate, in kilobits per second.

## `LuxStatistics.averageSegmentBitrateBps`

Mean media segment bitrate, in bits per second.

## `LuxStatistics.renditionSwitchCount`

Count of changes between delivered renditions.

## `LuxStatistics.droppedFrames`

Number of dropped video frames.

## `LuxStatistics.liveLatencyMs`

Distance from playback to the live edge, in milliseconds.

## `LuxStatistics.displayWidth`

Reported video presentation width, in pixels.

## `LuxStatistics.displayHeight`

Reported video presentation height, in pixels.

## `LuxStatistics.overloadHeight`

Video height associated with the reported decoder overload, in pixels.

## `LuxStatistics.renditionCapHeight`

Maximum video rendition height imposed by the active cap, in pixels.

## `LuxStatistics.renditionCapReason`

Source of the active height cap.

## `LuxEventData`

State captured with a player event. The type parameter identifies the event.

## `LuxEventData.type`

Event name.

## `LuxEventData.sequence`

Engine event sequence number.

## `LuxEventData.currentTime`

Playback position at the event, in seconds.

## `LuxEventData.duration`

Media duration at the event, in seconds.

## `LuxEventData.error`

Media error associated with the event, when available.

## `LuxErrorDetail`

Structured diagnostic details from the Lux error catalogue.

## `LuxErrorDetail.code`

Lux error catalogue code.

## `LuxErrorDetail.category`

Numeric error category.

## `LuxErrorDetail.severity`

Numeric error severity.

## `LuxErrorDetail.retryable`

Whether the operation may succeed if retried.

## `LuxErrorDetail.context`

Diagnostic context as key and value pairs.

## `LuxErrorDetail.cause`

Nested error, a marker for a truncated cause chain, or `null`.

## `LuxErrorDetail.cause.truncated`

Marker that the cause chain was cut short.

## `LuxPlayError`

Rejection from a play request, with optional engine diagnostic details.

## `LuxPlayError.cause`

Media error that caused the rejection, when available.

## `LuxPlayError.detail`

Snapshot of the engine error details, when available.

## `LuxPlayerCreateOptions`

Options for attaching browser output while creating a player.

## `LuxPlayerCreateOptions.video`

Media element used for Media Source Extensions output and playback.

## `LuxModule`

Initialised Emscripten module returned by a Lux Wasm engine factory. Low-level exports support the binding and use
Wasm addresses and handles. Use `LuxPlayer.create` to construct an application-facing player.

## `LuxModule.LuxRequestHook`

Optional request interceptor set through `setRequestHook`.

## `LuxModule.LuxMediaOutputs`

Module-owned registry of HTML media outputs.

## `LuxModule.LuxFrameOutputs`

Module-owned registry of decoded frame outputs.

## `LuxModule._lux_web_mse_operation`

Reports the outcome of a browser source-buffer operation.

## `LuxModule._lux_web_mse_element`

Reports the media element clock, playback state, frame counts and presentation dimensions.

## `LuxModule._lux_web_mse_buffered`

Reports the buffered ranges for a source-buffer track.

## `LuxModule._lux_web_mse_streaming`

Reports whether the managed media source permits streaming.

## `LuxModule._lux_web_mse_error`

Reports an error from the Media Source Extensions output.

## `LuxModule._lux_web_codec_event`

Reports a WebCodecs event for a specific decoder configuration.

## `LuxModule.HEAPU8`

Unsigned byte view of Wasm memory.

## `LuxModule.HEAPU32`

Unsigned 32-bit integer view of Wasm memory.

## `LuxModule.HEAPF64`

64-bit floating-point view of Wasm memory.

## `LuxModule.HEAPU64`

Unsigned 64-bit integer view of Wasm memory.

## `LuxModule._malloc`

Allocates a byte range in Wasm memory.

## `LuxModule._free`

Releases a Wasm memory allocation.

## `LuxModule.addFunction`

Registers a JavaScript callback in the Wasm function table.

## `LuxModule.removeFunction`

Releases a callback slot in the Wasm function table.

## `LuxModule.UTF8ToString`

Reads a UTF-8 string from Wasm memory.

## `LuxModule.stringToUTF8`

Writes a UTF-8 string to Wasm memory.

## `LuxModule.lengthBytesUTF8`

Counts the UTF-8 bytes needed for a string, excluding the terminator.

## `LuxRequestHook`

Synchronous callback that can replace a fetch URL or its initialisation options. Return no value to keep the
original request.

## `LuxRequestHook.request.url`

URL of the request about to be sent.

## `LuxRequestHook.request.init`

Fetch options of the request about to be sent.

## `LuxRequestHook.url`

Replacement URL for the request.

## `LuxRequestHook.init`

Replacement fetch options for the request.

## `setRequestHook`

Installs a request hook for the module. Pass `null` to clear it.

## `LuxBindingError`

Failure reported by a binding call.

## `LuxBindingError.status`

Status returned by the underlying binding.

## `LuxMediaError`

Media failure with an HTML media error code and optional Lux diagnostics.

## `LuxMediaError.code`

HTML media error code.

## `LuxMediaError.name`

Standard error name reported by Lux media errors.

## `LuxMediaError.detail`

Structured catalogue details, when available.

## `LuxMediaError.luxCode`

Lux error catalogue code, when available.

## `LuxTextTrack`

Handle to a text track owned by the player.

## `LuxTextTrack.dispose`

Releases this JavaScript track handle.

## `LuxTextTrack.kind`

Purpose of the track.

## `LuxTextTrack.mode`

Current presentation mode of the track.

## `LuxTextTrack.id`

Identifier assigned to the track.

## `LuxTextTrack.label`

Display label for the track.

## `LuxTextTrack.language`

Language tag supplied by the source or application.

## `LuxTextTrack.activeCues`

Snapshot of the currently active cues.

## `LuxTextTrack.getActiveCues`

Reads the currently active cues as independent snapshots.

## `LuxPlayerEventMap`

Event names accepted by the player and the payload type associated with each name.

## `LuxPlayer`

Playback controller shaped like an HTML media element. Dispose the controller when the application finishes with it.

## `LuxPlayer.create`

Creates a player from an initialised Wasm module, optionally attaching an HTML media element for output.

## `LuxPlayer.addEventListener`

Registers a listener whose event payload matches the selected event name.

## `LuxPlayer.removeEventListener`

Removes a previously registered listener for the selected event name.

## `LuxPlayer.src`

URL of the current media resource. Assign a URL to select a new resource.

## `LuxPlayer.currentTime`

Playback position in seconds. Assign a position to seek.

## `LuxPlayer.seeking`

Whether the player is resolving a seek.

## `LuxPlayer.paused`

Whether playback is paused.

## `LuxPlayer.ended`

Whether playback reached the end of the media.

## `LuxPlayer.autoplay`

Whether the player requests playback automatically after loading.

## `LuxPlayer.loop`

Whether playback restarts after reaching the end.

## `LuxPlayer.duration`

Duration of the media timeline, in seconds.

## `LuxPlayer.isAtLiveEdge`

Whether the playhead is at the live edge. False when the presentation is not live. A change raises `liveedgechange`.

## `LuxPlayer.liveLatency`

Distance in seconds from the playhead to the live edge. `NaN` when the presentation is not live.

## `LuxPlayer.targetLatency`

Distance in seconds from the live position to the live edge. `NaN` when the presentation is not live. Read-only; the
`live.target_latency_ms` setting changes it for the next load.

## `LuxPlayer.buffered`

Snapshot of buffered time ranges.

## `LuxPlayer.seekable`

Snapshot of seekable time ranges.

## `LuxPlayer.preload`

Hint that controls how much media may load before playback.

## `LuxPlayer.playbackRate`

Current playback speed as a multiple of normal speed.

## `LuxPlayer.defaultPlaybackRate`

Default playback speed as a multiple of normal speed.

## `LuxPlayer.preservesPitch`

Whether audio pitch is preserved when the playback speed changes.

## `LuxPlayer.volume`

Volume as a value between zero and one.

## `LuxPlayer.muted`

Whether audio is muted.

## `LuxPlayer.readyState`

Numeric readiness state, following the HTML media element states.

## `LuxPlayer.networkState`

Numeric networking state, following the HTML media element states.

## `LuxPlayer.error`

Current media error, or `null` when there is no error.

## `LuxPlayer.faulted`

Whether the binding has encountered a terminal engine fault.

## `LuxPlayer.dispose`

Releases the player and its output resources.

## `LuxPlayer.load`

Starts the media load algorithm for the selected source.

## `LuxPlayer.play`

Requests playback. The promise fulfils when playback starts and rejects when the request fails or is interrupted.

## `LuxPlayer.pause`

Pauses playback.

## `LuxPlayer.fastSeek`

Seeks to an approximate position in seconds, allowing the engine to choose a nearby access point.

## `LuxPlayer.canPlayType`

Estimates support for a MIME type and optional codecs. The values are unsupported (0), maybe (1) and probably (2).

## `LuxPlayer.setSource`

Sets the media URL through the method form of `src`.

## `LuxPlayer.getSource`

Reads the selected media URL through the method form of `src`.

## `LuxPlayer.getCurrentTime`

Reads the playback position in seconds.

## `LuxPlayer.setCurrentTime`

Seeks to the specified playback position in seconds.

## `LuxPlayer.isSeeking`

Reads the current seek state.

## `LuxPlayer.isPaused`

Reads whether playback is paused.

## `LuxPlayer.hasEnded`

Reads whether playback reached the end.

## `LuxPlayer.getAutoplay`

Reads the automatic playback preference.

## `LuxPlayer.setAutoplay`

Sets the automatic playback preference.

## `LuxPlayer.getLoop`

Reads the loop preference.

## `LuxPlayer.setLoop`

Sets the loop preference.

## `LuxPlayer.getDuration`

Reads the duration of the media timeline in seconds.

## `LuxPlayer.getStartDate`

Reads the wall-clock date for timeline position zero. Returns an invalid date when no mapping is available.

## `LuxPlayer.dateAt`

Maps a timeline position in seconds to a wall-clock date. Returns an invalid date when the position has no mapping.

## `LuxPlayer.seekToLive`

Seeks to the live position. Returns false, and does nothing, when the presentation is not live.

## `LuxPlayer.getBuffered`

Reads the buffered time range snapshot.

## `LuxPlayer.getSeekable`

Reads the seekable time range snapshot.

## `LuxPlayer.getPreload`

Reads the preload hint.

## `LuxPlayer.setPreload`

Sets the preload hint.

## `LuxPlayer.getVolume`

Reads the volume level between zero and one.

## `LuxPlayer.setVolume`

Sets the volume level between zero and one.

## `LuxPlayer.isMuted`

Reads whether audio is muted.

## `LuxPlayer.setMuted`

Sets whether audio is muted.

## `LuxPlayer.getPlaybackRate`

Reads the current playback speed.

## `LuxPlayer.setPlaybackRate`

Sets the current playback speed.

## `LuxPlayer.getDefaultPlaybackRate`

Reads the default playback speed.

## `LuxPlayer.setDefaultPlaybackRate`

Sets the default playback speed.

## `LuxPlayer.getPreservesPitch`

Reads the pitch-preservation preference.

## `LuxPlayer.setPreservesPitch`

Sets the pitch-preservation preference.

## `LuxPlayer.getReadyState`

Reads the current media readiness state.

## `LuxPlayer.getNetworkState`

Reads the current networking state.

## `LuxPlayer.getError`

Reads the current media error, if one is present.

## `LuxPlayer.getStatistics`

Reads a snapshot of playback statistics.

## `LuxPlayer.getTextTracks`

Returns handles for the player's current text tracks.

## `LuxPlayer.addTextTrack`

Adds an application-created text track with the specified purpose, label and language.

## `LuxPlayer.addTextTrackFromUrl`

Adds a text track and loads its cues from the supplied URL.

## `LuxPlayer.getSetting`

Reads a setting. The key determines the type of the returned value.

## `LuxPlayer.setSetting`

Sets a value in this player's settings. The key determines the required type of the value.

## `LuxSettingValues`

Schema-derived map from web setting keys to their value types.

## `LuxSettingKey`

Name of a setting exposed by the web SDK.

## `LuxSettingKind`

Schema value kind used when encoding or decoding setting values.

## `MediaPayloadCopyStats`

Counters for transfer of media samples to browser APIs.

## `MediaPayloadCopyStats.samples`

Number of payloads passed to browser transfer methods.

## `MediaPayloadCopyStats.copies`

Number of copies made by this transfer helper.

## `MediaPayloadCopyStats.bytesCopied`

Total bytes copied by this transfer helper.

## `LuxEncodedVideoChunkOptions`

Metadata for constructing a WebCodecs encoded video chunk.

## `LuxEncodedVideoChunkOptions.type`

Whether the chunk starts with a key frame or depends on previous frames.

## `LuxEncodedVideoChunkOptions.timestamp`

Chunk timestamp, in microseconds.

## `LuxEncodedVideoChunkOptions.duration`

Chunk duration, in microseconds, when known.

## `MediaPayloadTransfer`

Passes media samples to browser APIs and tracks the work done by the helper.

## `MediaPayloadTransfer.appendBuffer`

Passes the bytes to a Media Source Extensions source buffer.

## `MediaPayloadTransfer.copyForBrowser`

Validates and counts a typed array before passing it to a browser API.

## `MediaPayloadTransfer.createEncodedVideoChunk`

Constructs an encoded video chunk using the supplied WebCodecs constructor.

## `MediaPayloadTransfer.stats`

Snapshot of the sample and copy counters.

## `MediaPayloadTransfer.reset`

Zeros the sample and copy counters.

## `mapMediaErrorCode`

Validates a numeric HTML media error code and returns it.

## `mapErrorCategory`

Maps a Lux error category name to an HTML media error code.
