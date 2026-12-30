# HLS, DASH and live

Lux plays HLS and DASH through one adaptive source, so most of what follows applies to both. This guide covers
loading a stream, the live accessors on the player, the latency controller and low-latency mode. The
[settings reference](../reference/settings/README.md) is the source of truth for every default quoted here.

## Load a stream

Give the player a playlist or manifest address as the source, exactly as you would give it a media file. The format is
detected from the content, so the file extension and the `Content-Type` do not have to match. See
[C++ with CMake](cpp-cmake.md), [the web](web.md) or [Apple platforms](apple.md) for a program that does it, or run

```sh
lux-cli https://example.test/live/master.m3u8
```

Adaptive bitrate selection, buffering and failover work as for video on demand; the
[quality, tracks and buffering guide](quality-tracks-and-buffering.md) shows how to steer them, and see the
[adaptive source](../architecture/adaptive-source.md) and [error recovery](../architecture/error-recovery.md)
designs. The `streaming.failover.enabled` and `streaming.content_steering.enabled` settings, both on by default,
control redundant-variant failover and HLS and DASH Content Steering.

## A live presentation through the API

A live stream reports an infinite `duration`. The player then exposes the live accessors that sit beside the
`HTMLMediaElement` ones:

| API | Meaning |
|---|---|
| `seekable()` | The window you can seek in: the DVR window, or only the region that counts as live when `live.dvr.enabled` is false |
| `is_at_live_edge()` | Whether the playhead is within `live.seek_to_live_threshold_ms` (5000 by default) of the live position |
| `live_latency()` | The distance between the playhead and the live edge, in seconds, when known |
| `target_latency()` | The latency the controller holds, in seconds, when known |
| `SeekToLive()` | Moves the playhead to the live position; `liveedgechange` reports the outcome |
| `GetStartDate()` and `DateAt(seconds)` | The wall-clock time of the start of the timeline and of a position, from `EXT-X-PROGRAM-DATE-TIME` or the DASH availability start |

The Swift SDK exposes them as `isAtLiveEdge`, `liveLatency`, `targetLatency`, `seekToLive()`, `startDate` and
`date(at:)`, and the web SDK as `isAtLiveEdge`, `liveLatency`, `targetLatency`, `seekToLive()` and `dateAt(seconds)`. A `warning` event carries a recoverable problem, such as playing behind the window.

## Hold a latency

One controller serves HLS, LL-HLS, DASH and LL-DASH ([ADR-0046](../adr/0046-hold-live-latency-with-one-controller-and-a-narrow-catch-up-rate-band.md)).
It varies the playback rate inside a narrow band to hold the target latency and seeks to live when the distance is
too large for rate alone.

| Setting | Default | Meaning |
|---|---|---|
| `live.target_latency_ms` | 3500 | The latency to hold |
| `live.min_latency_ms` | 2000 | Below this the controller slows down |
| `live.max_latency_ms` | 10000 | Beyond this the controller seeks to live |
| `live.catchup.min_rate_percent` | 97 | The lowest catch-up rate |
| `live.catchup.max_rate_percent` | 103 | The highest catch-up rate |

An explicit setting wins over what the stream signals; otherwise the controller reads the target from the manifest
(`HOLD-BACK` and `PART-HOLD-BACK` in HLS, `ServiceDescription` in DASH, which `dash.ll.use_service_description`
controls) and falls back to the setting. The controller stays idle while your application has set a playback rate other
than 1, because the viewer chose that speed. [Live latency controller](../architecture/live-latency.md) gives the
whole policy. The `live.*` defaults are provisional until the latency measurements settle them.

## Low latency

Low latency is on by default for both protocols. `live.low_latency.enabled` switches it off for one load, so an HLS or
DASH presentation plays at regular latency. Each protocol also has its own key, and low latency needs both.

With `hls.ll.enabled` the player plays a low-latency playlist at the latency its server
asks for, reloads with blocking directives (`hls.ll.blocking_reload`), asks for delta updates
(`hls.ll.delta_updates`) and starts a newly selected playlist from the rendition report
(`hls.ll.use_rendition_reports`). `dash.ll.enabled` turns the low-latency signals of a DASH manifest off for one load, so
the presentation plays at regular latency. `dash.ll.chunked_append` lets a DASH segment reach the demuxer chunk by chunk as it
arrives. [HLS delivery directives](../architecture/hls-delivery-directives.md) and
[live DASH](../architecture/dash-live.md) describe the wire behaviour.

## Join position, clocks and recovery

- `hls.live.start_offset_ms` and `dash.live.start_delay_ms` choose how far behind the live edge playback starts. The
  default of -1 follows the stream: `EXT-X-START`, `HOLD-BACK` and three target durations in HLS, and
  `suggestedPresentationDelay` in DASH.
- `live.clock_sync.source` chooses the clock that maps the wall clock to a live DASH timeline: `auto` (the default)
  tries the MPD's `UTCTiming` entries, then `dash.live.default_utc_timing_url`, then the device clock.
  [Live DASH](../architecture/dash-live.md) explains why the clock matters.
- `live.behind_window.recovery` decides what happens when the playhead falls behind the window while playing:
  `seek_to_window_start` (the default), `seek_to_live` or `error`. Both seeks raise a `warning` event with the
  `LiveBehindWindow` error.
- `hls.live.stale_playlist_failover` fails over when a live playlist stops changing.

## Check a live stream

`lux-cli` writes `live` lines to the evidence log for a live presentation, with the seekable range, the latency and
the target at each `playing`, `pause` and `seeked` event and once a second on `timeupdate`:

```sh
lux-cli --headless --evidence live.jsonl https://example.test/live/master.m3u8
```

The [live acceptance](../testing.md#live-acceptance) job plays streams from livesim2 and mediamtx the same way, so a
latency regression fails CI before it reaches a viewer. Other live protocols are described in
[live protocol sources](../architecture/live-protocol-sources.md).
