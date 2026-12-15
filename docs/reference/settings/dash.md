# Settings: dash

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

7 settings in the `dash` namespace. See the [settings reference index](README.md).

<a id="dash.live.default_utc_timing_url"></a>

## `dash.live.default_utc_timing_url`

HTTP xsdate UTC source used when a dynamic DASH MPD has no UTCTiming entry. The default is empty, which uses the local clock.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="dash.live.start_delay_ms"></a>

## `dash.live.start_delay_ms`

Distance in milliseconds behind the DASH live edge at start. The default -1 uses suggestedPresentationDelay, or three target segment durations when it is absent.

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

<a id="dash.ll.chunked_append"></a>

## `dash.ll.chunked_append`

Whether a DASH media segment is demuxed as its response body arrives, one chunk at a time, so that the first samples of a low-latency segment are queued before the request completes. When false, the whole segment is read before it is demuxed.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="dash.ll.enabled"></a>

## `dash.ll.enabled`

Whether a DASH presentation plays with low latency. When false, the parser ignores availabilityTimeOffset, availabilityTimeComplete and every ServiceDescription, so segments are requested once complete, are never demuxed chunk by chunk and the latency target comes from suggestedPresentationDelay and the live.* settings.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="dash.ll.resync.enabled"></a>

## `dash.ll.resync.enabled`

Whether a DASH track that signals Resync points starts decoding at the resync point nearest before the start or seek position, instead of at the beginning of the segment that holds it. When false, the first segment after a join or a seek is decoded from its first sample.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="dash.ll.use_service_description"></a>

## `dash.ll.use_service_description`

Whether the live latency controller reads the latency target, the latency bounds and the playback-rate bounds that a DASH ServiceDescription signals. When false, only suggestedPresentationDelay and the live.* settings apply. Explicit live.* settings override the manifest either way.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="dash.mpd.max_bytes"></a>

## `dash.mpd.max_bytes`

Maximum DASH MPD input size accepted by the parser. The default is 16777216 bytes; values are limited to 65536 through 134217728 bytes.

| Field | Value |
|-------|-------|
| Type | `byte_size` |
| Default | `16777216` |
| Range | `65536` to `134217728` |
| Unit | `bytes` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
