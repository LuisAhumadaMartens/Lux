# Settings: hls

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

10 settings in the `hls` namespace. See the [settings reference index](README.md).

<a id="hls.keys.allow_insecure_key_uri"></a>

## `hls.keys.allow_insecure_key_uri`

Allows an HTTPS HLS playlist to reference an HTTP key URI when enabled. The default is false.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.live.stale_playlist_failover"></a>

## `hls.live.stale_playlist_failover`

Allows failover when a live media playlist remains unchanged for at least 1.5 target durations. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.live.start_offset_ms"></a>

## `hls.live.start_offset_ms`

Distance in milliseconds from the live end when starting playback. The default -1 follows EXT-X-START, HOLD-BACK and three target durations, in that order.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `-1` |
| Range | `-1` to `3600000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.ll.blocking_reload"></a>

## `hls.ll.blocking_reload`

Reloads a live media playlist with the _HLS_msn and _HLS_part blocking directives when the server advertises CAN-BLOCK-RELOAD, instead of polling. When false, every reload is a plain poll. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.ll.blocking_reload_timeout_factor"></a>

## `hls.ll.blocking_reload_timeout_factor`

Client timeout of a blocking playlist reload, as a multiple of the target duration. Servers answer 503 after about three target durations, so the default of 4.0 lets the server answer first. A request that times out falls back to a plain reload.

| Field | Value |
|-------|-------|
| Type | `double` |
| Default | `4.0` |
| Range | `1.0` to `6.0` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.ll.delta_updates"></a>

## `hls.ll.delta_updates`

Asks for playlist delta updates with _HLS_skip when the server advertises CAN-SKIP-UNTIL and the held playlist is no older than half the skip boundary. A delta that cannot be merged triggers one full reload. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.ll.enabled"></a>

## `hls.ll.enabled`

Plays a low-latency HLS playlist at the latency its server asks for: a target of PART-HOLD-BACK, and blocking reloads when hls.ll.blocking_reload is on. When false, the player treats the playlist as a regular live playlist and targets HOLD-BACK. A playlist that fails the server profile check is also played at regular latency. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.ll.preload_hints"></a>

## `hls.ll.preload_hints`

Requests the partial segment named by EXT-X-PRELOAD-HINT before the playlist lists it, so its bytes arrive as the server produces them. When false, the player requests a partial segment only after a playlist lists it. Applies only while a low-latency HLS playlist plays at low latency. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.ll.use_rendition_reports"></a>

## `hls.ll.use_rendition_reports`

Starts a newly selected live media playlist with a blocking reload built from the EXT-X-RENDITION-REPORT of a playlist already polled, so a low-latency rendition switch needs no tune-in request. Needs hls.ll.blocking_reload and a server that advertises CAN-BLOCK-RELOAD. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="hls.parser.strict"></a>

## `hls.parser.strict`

Rejects HLS playlists that violate a SHOULD-level rule when enabled. The default is false.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
