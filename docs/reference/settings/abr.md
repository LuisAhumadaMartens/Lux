# Settings: abr

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

13 settings in the `abr` namespace. See the [settings reference index](README.md).

<a id="abr.bandwidth.min_sample_bytes"></a>

## `abr.bandwidth.min_sample_bytes`

Minimum bytes the link must carry before the fetcher reports a bandwidth sample, and the smallest sample the bandwidth estimator accepts; a smaller window joins the next sample. Manifests and cache hits add no bytes. The default is 16 KiB.

| Field | Value |
|-------|-------|
| Type | `byte_size` |
| Default | `16384` |
| Range | `1024` to `1048576` |
| Unit | `bytes` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.cap_to_viewport"></a>

## `abr.cap_to_viewport`

Limit video rendition height to the output viewport in device pixels.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.default_bandwidth_bps"></a>

## `abr.default_bandwidth_bps`

Bandwidth estimate in bit/s used before any sample exists, unless the app supplies a persisted estimate. The 1000000 bit/s default is in line with common player defaults. Startup picks the highest rendition that fits 0.70 of the estimate, which is this value until the player has measured a sample.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `1000000` |
| Range | `100000` to `1000000000` |
| Unit | `bps` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.enabled"></a>

## `abr.enabled`

Enables adaptive rendition selection. When disabled, the selected rendition is retained.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.estimator.fast_half_life_ms"></a>

## `abr.estimator.fast_half_life_ms`

Half-life of the fast exponentially weighted bandwidth estimate, which reacts quickly to drops. ADR-0033 fixes the key and unit. The 2000 ms default is taken from the Shaka Player estimator. A new load applies the value to the player's estimator and keeps what it has measured.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `2000` |
| Range | `1` to `600000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.estimator.slow_half_life_ms"></a>

## `abr.estimator.slow_half_life_ms`

Half-life of the slow exponentially weighted bandwidth estimate, which smooths steady-state noise. ADR-0033 fixes the key and unit. The 5000 ms default is taken from the Shaka Player estimator.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `5000` |
| Range | `1` to `600000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.ll.burst_gap_ms"></a>

## `abr.ll.burst_gap_ms`

Longest gap between two chunks of one response that still counts as back-to-back delivery. A longer gap ends the burst and is treated as time spent waiting for the encoder. The default of 100 ms is below the shortest common CMAF chunk duration and above the spacing of network reads on a link of a few megabits.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `100` |
| Range | `5` to `5000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.ll.estimator"></a>

## `abr.ll.estimator`

How the fetcher turns a media response into a bandwidth sample. A response that an encoder paces, such as a chunked CMAF segment or a blocking LL-HLS part, spends most of its wall time waiting for the encoder, so its bytes divided by its duration measure the encoder bitrate and ABR never steps up. The burst modes count only the time between chunks that arrive back-to-back and drop the first chunk of each burst; a response with no qualifying burst yields no sample.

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
| `auto` | Measure a response as bursts when its chunks arrive with idle gaps, and as one request otherwise. |
| `chunk_burst` | Measure every media response as bursts of back-to-back chunks. |
| `request` | Measure every media response over its whole busy time, as for a segment that is not paced by an encoder. |

<a id="abr.ll.min_burst_bytes"></a>

## `abr.ll.min_burst_bytes`

Smallest burst of back-to-back chunks that the burst estimator uses as a sample; a smaller burst is ignored. The first chunk of a burst is not counted, so the limit must sit well below the size of one encoder chunk; 4 KiB suits a 200 ms chunk of a 700 kbps rendition read in 4 KiB pieces.

| Field | Value |
|-------|-------|
| Type | `byte_size` |
| Default | `4096` |
| Range | `1024` to `1048576` |
| Unit | `bytes` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.max_bitrate_bps"></a>

## `abr.max_bitrate_bps`

Maximum rendition bitrate in bit/s that selection may choose. The value 0 means no cap. ADR-0033 applies this cap before any selection rule votes. #120 owns the rule engine.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `9223372036854775807` |
| Unit | `bps` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.max_height"></a>

## `abr.max_height`

Maximum rendition height in pixels that selection may choose. The value 0 means no cap. ADR-0033 applies this cap before any selection rule votes. #120 owns the rule engine.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `2147483647` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.rendition_exclusion_ms"></a>

## `abr.rendition_exclusion_ms`

Failed rendition exclusion duration. The 60 second default follows ADR-0018; #127 owns recovery ladder application.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `60000` |
| Range | `0` to `9223372036854775807` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="abr.switch_buffer_ms"></a>

## `abr.switch_buffer_ms`

Buffered media required before the selection logic may switch up to a higher rendition. ADR-0033 renames the issue's seconds key to milliseconds. The 8000 ms default applies from the next load. In a live stream the player uses no more than half the target latency, because the buffer cannot grow past the live edge. Switching down is never gated by this value.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `8000` |
| Range | `0` to `60000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
