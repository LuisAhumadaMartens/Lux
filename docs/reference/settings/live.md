# Settings: live

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

10 settings in the `live` namespace. See the [settings reference index](README.md).

<a id="live.behind_window.recovery"></a>

## `live.behind_window.recovery`

Action when the playhead of a live presentation is behind the seekable window while the element is not paused. Both seeks fire a warning event with the LiveBehindWindow error.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"seek_to_window_start"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `seek_to_window_start` | Seeks to the window start plus one segment, never past the live position. |
| `seek_to_live` | Seeks to the live position. |
| `error` | Fails playback with a fatal network media error. |

<a id="live.catchup.max_rate_percent"></a>

## `live.catchup.max_rate_percent`

Upper catch-up rate as a percentage of normal speed. ADR-0046 sets the default to 103; a manifest may narrow the configured band.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `103` |
| Range | `100` to `200` |
| Unit | `percent` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.catchup.min_rate_percent"></a>

## `live.catchup.min_rate_percent`

Lower catch-up rate as a percentage of normal speed. ADR-0046 sets the default to 97; a manifest may narrow the configured band.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `97` |
| Range | `50` to `100` |
| Unit | `percent` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.clock_sync.source"></a>

## `live.clock_sync.source`

Clock that maps the wall clock to the timeline of a live DASH presentation. Every choice falls back to the device clock when its source fails. HLS playback does not use it.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `auto` | The UTCTiming entries of the MPD, then dash.live.default_utc_timing_url, then the device clock. |
| `manifest` | The UTCTiming entries of the MPD, then the device clock. |
| `http_date` | The Date header of a HEAD request for the MPD, then the device clock. |
| `device` | The device clock, with no request. |

<a id="live.dvr.enabled"></a>

## `live.dvr.enabled`

Whether the seekable range of a live presentation spans the whole DVR window. When false, the range is limited to the region that counts as live under ADR-0060, so a seek cannot leave the live edge. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.low_latency.enabled"></a>

## `live.low_latency.enabled`

Whether low-latency mode may be used when the manifest qualifies. When false, HLS and DASH presentations play at standard latency whatever hls.ll.enabled and dash.ll.enabled say. When true, each protocol also needs its own key. Incomplete server profiles fall back to standard latency. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.max_latency_ms"></a>

## `live.max_latency_ms`

Maximum live latency in milliseconds. The ADR-0046 controller seeks to live beyond this threshold. The 10000 ms default is provisional. The controller in #219 validates the order of the minimum, target and maximum latencies.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `10000` |
| Range | `500` to `120000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.min_latency_ms"></a>

## `live.min_latency_ms`

Minimum live latency in milliseconds for the ADR-0046 controller band. The 2000 ms default is provisional. The controller in #219 validates the order of the minimum, target and maximum latencies.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `2000` |
| Range | `500` to `120000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.seek_to_live_threshold_ms"></a>

## `live.seek_to_live_threshold_ms`

Distance in milliseconds behind the live position that still counts as playing at the live edge, beyond the one edge step that ADR-0060 always allows. The 5000 ms default is provisional.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `5000` |
| Range | `0` to `60000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="live.target_latency_ms"></a>

## `live.target_latency_ms`

Target live latency in milliseconds. Explicit settings, including per-source overrides, take precedence over manifest signalling. The 3500 ms schema default is provisional until #219 settles latency defaults.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `3500` |
| Range | `500` to `120000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
