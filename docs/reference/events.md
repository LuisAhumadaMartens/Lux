# Events reference

Generated from `tools/settings/abi/schema.toml` by `tools/settings/generate.py --profile abi`.
Never edit this page by hand ([ADR-0022](../adr/0022-documentation-site-and-api-reference.md)).

The player reports what happens during playback as events, in one ordered queue. The C ABI delivers each one as a `lux_event` entry, the Swift wrapper as a `LuxEvent` value and the web player as a DOM `CustomEvent`, and the generated Kotlin types match the Swift ones. The C++ API dispatches them as `umbra::player` event structures, and sends the track events to the track lists.

## Payload

| C | TypeScript | Kotlin | Swift | Meaning |
|---|------------|--------|-------|---------|
| `struct_size` (`uint32_t`) | `structSize`: `number` | `structSize`: `UInt` | `structSize`: `UInt32` | The size of the structure in bytes. |
| `type` (`uint32_t`) | `type`: `number` | `type`: `UInt` | `type`: `UInt32` | The event type, one of the constants in the table below. |
| `sequence` (`uint64_t`) | `sequence`: `bigint` | `sequence`: `ULong` | `sequence`: `UInt64` | The order of the event in the player's queue. Later events have higher numbers. |
| `current_time` (`double`) | `currentTime`: `number` | `currentTime`: `Double` | `currentTime`: `Double` | The current playback position in seconds when the event was queued. |
| `duration` (`double`) | `duration`: `number` | `duration`: `Double` | `duration`: `Double` | The duration in seconds when the event was queued. |
| `error_code` (`uint32_t`) | `errorCode`: `number` | `errorCode`: `UInt` | `errorCode`: `UInt32` | For error and warning, the media error code: 1 aborted, 2 network, 3 decode, 4 source not supported. Zero for other events. |

On the web the payload is the event's `detail`. It holds `sequence`, `currentTime` and `duration`, and `error` and `warning` carry the code as a `LuxMediaError` in `error` in place of `errorCode`.

Some events also carry a detail. The C ABI returns it from `lux_player_poll_entry_with_detail`.

## Events

| Event | When it fires | C constant | Swift case | Payload | Detail |
|-------|---------------|------------|------------|---------|--------|
| `loadstart` | The player starts loading a new source. | `LUX_EVENT_LOADSTART` (0) | `.loadStart` | `sequence`, `currentTime`, `duration` | None |
| `progress` | Media data arrives. It repeats at most every 350 milliseconds while data keeps arriving. | `LUX_EVENT_PROGRESS` (1) | `.progress` | `sequence`, `currentTime`, `duration` | None |
| `suspend` | The player stops fetching on purpose, for example because `preload` is `none` or the fetch is complete. | `LUX_EVENT_SUSPEND` (2) | `.suspend` | `sequence`, `currentTime`, `duration` | None |
| `abort` | A fetch stops before it completes, without an error, for example because a new source replaced it. | `LUX_EVENT_ABORT` (3) | `.abort` | `sequence`, `currentTime`, `duration` | None |
| `error` | Playback stops because of a fatal error. `error_code` holds the media error code. | `LUX_EVENT_ERROR` (4) | `.error` | `sequence`, `currentTime`, `duration`, `errorCode` | None |
| `emptied` | The player returns to its empty state, for example when a new source replaces the current one. | `LUX_EVENT_EMPTIED` (5) | `.emptied` | `sequence`, `currentTime`, `duration` | None |
| `stalled` | No media data has arrived for three seconds while the player is fetching. | `LUX_EVENT_STALLED` (6) | `.stalled` | `sequence`, `currentTime`, `duration` | None |
| `loadedmetadata` | The duration and the video dimensions are known. | `LUX_EVENT_LOADEDMETADATA` (7) | `.loadedMetadata` | `sequence`, `currentTime`, `duration` | None |
| `loadeddata` | Media for the current position is available for the first time. | `LUX_EVENT_LOADEDDATA` (8) | `.loadedData` | `sequence`, `currentTime`, `duration` | None |
| `canplay` | Enough data is buffered to start playing, though playback may stop to buffer again. | `LUX_EVENT_CANPLAY` (9) | `.canPlay` | `sequence`, `currentTime`, `duration` | None |
| `canplaythrough` | The player expects to play to the end without stopping to buffer. | `LUX_EVENT_CANPLAYTHROUGH` (10) | `.canPlayThrough` | `sequence`, `currentTime`, `duration` | None |
| `playing` | Playback starts, or resumes after a pause or a wait for data. | `LUX_EVENT_PLAYING` (11) | `.playing` | `sequence`, `currentTime`, `duration` | None |
| `waiting` | Playback stops because the next frame is not available yet. | `LUX_EVENT_WAITING` (12) | `.waiting` | `sequence`, `currentTime`, `duration` | None |
| `seeking` | A seek starts. | `LUX_EVENT_SEEKING` (13) | `.seeking` | `sequence`, `currentTime`, `duration` | None |
| `seeked` | A seek completes. | `LUX_EVENT_SEEKED` (14) | `.seeked` | `sequence`, `currentTime`, `duration` | None |
| `ended` | Playback reaches the end of the media. | `LUX_EVENT_ENDED` (15) | `.ended` | `sequence`, `currentTime`, `duration` | None |
| `durationchange` | The duration changes. | `LUX_EVENT_DURATIONCHANGE` (16) | `.durationChange` | `sequence`, `currentTime`, `duration` | None |
| `timeupdate` | The current position changes. During playback it repeats at the interval that `player.events.timeupdate_interval_ms` sets. | `LUX_EVENT_TIMEUPDATE` (17) | `.timeUpdate` | `sequence`, `currentTime`, `duration` | None |
| `play` | The player leaves the paused state, after a call to play or through autoplay. | `LUX_EVENT_PLAY` (18) | `.play` | `sequence`, `currentTime`, `duration` | None |
| `pause` | The player enters the paused state. | `LUX_EVENT_PAUSE` (19) | `.pause` | `sequence`, `currentTime`, `duration` | None |
| `ratechange` | The playback rate or the default playback rate changes. | `LUX_EVENT_RATECHANGE` (20) | `.rateChange` | `sequence`, `currentTime`, `duration` | None |
| `resize` | The width or height of the video changes. | `LUX_EVENT_RESIZE` (21) | `.resize` | `sequence`, `currentTime`, `duration` | None |
| `volumechange` | The volume or the muted state changes. | `LUX_EVENT_VOLUMECHANGE` (22) | `.volumeChange` | `sequence`, `currentTime`, `duration` | None |
| `warning` | The player works around a problem and playback carries on. `error_code` holds the media error code of the problem. | `LUX_EVENT_WARNING` (23) | `.warning` | `sequence`, `currentTime`, `duration`, `errorCode` | None |
| `liveedgechange` | The playhead moves onto or off the live edge, including after a seek to live. | `LUX_EVENT_LIVEEDGECHANGE` (24) | `.liveEdgeChange` | `sequence`, `currentTime`, `duration` | None |
| `audiotrackadd` | An audio track is added. | `LUX_EVENT_AUDIOTRACKADD` (25) | `.audioTrackAdd` | `sequence`, `currentTime`, `duration` | The track identifier, as `trackId` on the web. |
| `audiotrackremove` | An audio track is removed. | `LUX_EVENT_AUDIOTRACKREMOVE` (26) | `.audioTrackRemove` | `sequence`, `currentTime`, `duration` | The track identifier, as `trackId` on the web. |
| `audiotrackschange` | An audio track is enabled or disabled. | `LUX_EVENT_AUDIOTRACKSCHANGE` (27) | `.audioTracksChange` | `sequence`, `currentTime`, `duration` | None |
| `videotrackadd` | A video track is added. | `LUX_EVENT_VIDEOTRACKADD` (28) | `.videoTrackAdd` | `sequence`, `currentTime`, `duration` | The track identifier, as `trackId` on the web. |
| `videotrackremove` | A video track is removed. | `LUX_EVENT_VIDEOTRACKREMOVE` (29) | `.videoTrackRemove` | `sequence`, `currentTime`, `duration` | The track identifier, as `trackId` on the web. |
| `videotrackschange` | The selected video track changes. | `LUX_EVENT_VIDEOTRACKSCHANGE` (30) | `.videoTracksChange` | `sequence`, `currentTime`, `duration` | None |
| `texttrackadd` | A text track is added. | `LUX_EVENT_TEXTTRACKADD` (31) | `.textTrackAdd` | `sequence`, `currentTime`, `duration` | None |
| `texttrackremove` | A text track is removed. | `LUX_EVENT_TEXTTRACKREMOVE` (32) | `.textTrackRemove` | `sequence`, `currentTime`, `duration` | None |
| `texttrackschange` | The mode of a text track changes. | `LUX_EVENT_TEXTTRACKSCHANGE` (33) | `.textTracksChange` | `sequence`, `currentTime`, `duration` | None |
| `keystatuschange` | The key statuses of a DRM session change. | `LUX_EVENT_KEYSTATUSCHANGE` (34) | `.keyStatusChange` | `sequence`, `currentTime`, `duration` | The session as JSON, with `keySystem`, `sessionId` and `keyStatuses` on the event detail on the web. |
| `drmsessionupdate` | A DRM session accepts a licence. | `LUX_EVENT_DRMSESSIONUPDATE` (35) | `.drmSessionUpdate` | `sequence`, `currentTime`, `duration` | The session as JSON, with `keySystem`, `sessionId` and `keyStatuses` on the event detail on the web. |

The Event column is the name JavaScript dispatches. TypeScript and Kotlin name the payload type after the event, as in `LuxTimeUpdateEvent`.
