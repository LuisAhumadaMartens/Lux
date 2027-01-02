# Settings: ads

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

36 settings in the `ads` namespace. See the [settings reference index](README.md).

<a id="ads.beacon.timeout_ms"></a>

## `ads.beacon.timeout_ms`

Maximum time allowed for one tracking beacon request, in milliseconds. The default is 5000 and the supported range is 500 to 30000.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `5000` |
| Range | `500` to `30000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.click_through.pause_on_click"></a>

## `ads.click_through.pause_on_click`

Pause ad playback while the host handles a click-through.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.consent.child_directed.enabled"></a>

## `ads.consent.child_directed.enabled`

Signals the integrator's child-directed treatment choice. The default is `false`; Lux passes the flag through without interpreting or storing it.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.consent.gpp_string"></a>

## `ads.consent.gpp_string`

The integrator-supplied IAB GPP consent string. Lux passes it unchanged where the provider does not read it itself and never interprets, stores or logs it.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.consent.limited_ads.enabled"></a>

## `ads.consent.limited_ads.enabled`

Signals the integrator's limited-ads choice. The default is `false`; Lux passes the flag through without interpreting or storing it.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.consent.tcf_string"></a>

## `ads.consent.tcf_string`

The integrator-supplied IAB TCF consent string. Lux passes it unchanged where the provider does not read it itself and never interprets, stores or logs it.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.dash.alternative_mpd.enabled"></a>

## `ads.dash.alternative_mpd.enabled`

Schedules DASH Alternative MPD Replace events as server-guided ad breaks. The default is `true`; when `false`, the events stay in the metadata but no break is scheduled and the main content plays.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.enabled"></a>

## `ads.enabled`

Enables client-side ad requests and playback. The default is `true`; disabled ads do not invoke a provider.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.custom_playback.enabled"></a>

## `ads.ima.custom_playback.enabled`

Lets the IMA SDK play ads in the content video element where it offers that, as on iPhone. The default is `false`, so ads play in the SDK's own element and skippable ads work. The SDK shares this value across one page, so the load that starts last decides it.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.debug.enabled"></a>

## `ads.ima.debug.enabled`

Enables IMA SDK debug mode. The default is `false`; on the next load, apply it before creating the provider.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.load_video_timeout_ms"></a>

## `ads.ima.load_video_timeout_ms`

How long the IMA SDK for Android waits for the media of an ad to open before it gives the ad up. The default is 8000, the SDK's own.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `8000` |
| Range | `1000` to `60000` |
| Unit | `ms` |
| Platforms | Android, Google TV |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.locale"></a>

## `ads.ima.locale`

IMA UI language. An empty value uses the browser or app language. On the next load, apply it before creating the provider.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.max_redirects"></a>

## `ads.ima.max_redirects`

Highest number of VAST wrapper redirects the IMA SDK follows before the ad request fails. The default is 4, the IMA default, and the supported range is 1 to 10. On the web, the SDK shares this value across one page, so the load that starts last decides it.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `4` |
| Range | `1` to `10` |
| Platforms | Android, Google TV, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.omid_access_mode"></a>

## `ads.ima.omid_access_mode`

Open Measurement access mode that the IMA ad request carries as `omidAccessModeRules`, with `OmidVerificationVendor.OTHER` as the default for every vendor. The default is `limited`. Changes apply on the next ad request.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"limited"` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `limited` | Run Open Measurement verification scripts sandboxed, without access to the creative or the page. |
| `creative` | Give the viewability partner full access, for a player that runs inside a sandboxed iframe. Outside an iframe the player falls back to limited and reports one warning. |
| `full` | Give verification scripts direct access to the creative and the publisher page. |

<a id="ads.ima.ppid"></a>

## `ads.ima.ppid`

Publisher-provided identifier passed to IMA where the SDK does not read it itself. An empty value leaves the identifier unset. Changes apply on the next load.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.sdk_load_timeout_ms"></a>

## `ads.ima.sdk_load_timeout_ms`

Maximum time to wait for the IMA SDK script to load, in milliseconds. When it does not load in time, the player reports one ad error and content plays. The default is 5000 and the supported range is 1000 to 30000. Changes apply on the next load.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `5000` |
| Range | `1000` to `30000` |
| Unit | `ms` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ima.vpaid_mode"></a>

## `ads.ima.vpaid_mode`

How the IMA HTML5 SDK runs VPAID creatives. The default is `enabled`. The SDK shares this value across one page, so the load that starts last decides it.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"enabled"` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `disabled` | Do not run VPAID creatives. An ad that needs VPAID fails with an ad error. |
| `enabled` | Run VPAID creatives in an iframe on another origin, without access to the page. This is the IMA default. |
| `insecure` | Run VPAID creatives with access to the page. Choose it only for ad tags whose creatives the application trusts. |

<a id="ads.interstitials.asset_list_timeout_ms"></a>

## `ads.interstitials.asset_list_timeout_ms`

How long a request for an HLS Interstitial asset list may take before the break is cancelled with a resume offset of 0, in milliseconds. The default is 5000 and the supported range is 1000 to 30000.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `5000` |
| Range | `1000` to `30000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.interstitials.enabled"></a>

## `ads.interstitials.enabled`

Schedules HLS Interstitials from `EXT-X-DATERANGE` tags. The default is `true`; when `false`, interstitial date ranges stay in the metadata but no break is scheduled.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.interstitials.lookahead_ms"></a>

## `ads.interstitials.lookahead_ms`

How far ahead of an HLS Interstitial its assets are resolved, in milliseconds. The default is 10000 and the supported range is 0 to 60000.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `10000` |
| Range | `0` to `60000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.interstitials.strategy"></a>

## `ads.interstitials.strategy`

Selects how HLS Interstitial assets are played. The default is `in_place`, as ADR-0048 decides; `second_pipeline` falls back to `in_place` on platforms with one decoder.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"in_place"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `in_place` | Play interstitial assets in the content pipeline, switching its source at the break. |
| `second_pipeline` | Play interstitial assets in a second pipeline where the platform has a second decoder, and in place elsewhere. |

<a id="ads.media.max_bitrate_kbps"></a>

## `ads.media.max_bitrate_kbps`

Maximum bitrate for a selected ad media file. Zero applies no cap.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `50000` |
| Unit | `kbps` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.media.preferred_delivery"></a>

## `ads.media.preferred_delivery`

Delivery type accepted when selecting an ad media file.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"any"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `progressive` | Prefer progressive ad media. |
| `streaming` | Prefer streaming ad media. |
| `any` | Accept progressive or streaming ad media. |

<a id="ads.prefetch_lead_ms"></a>

## `ads.prefetch_lead_ms`

Time before an ad break to request its source. A zero value requests the source at the break.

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

<a id="ads.preload.enabled"></a>

## `ads.preload.enabled`

Allows the next scheduled ad to be requested ahead of its break. The default is `true`, subject to the ad memory budget.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.request_timeout_ms"></a>

## `ads.request_timeout_ms`

Maximum time for an ad request, in milliseconds. The default is 5000 and the supported range is 1000 to 30000.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `5000` |
| Range | `1000` to `30000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.seek.play_skipped_breaks"></a>

## `ads.seek.play_skipped_breaks`

Controls snapback after a forward seek crosses ad breaks. The default is `last`, shared by client-side and stitched ad timelines.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"last"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `last` | Play the last ad break crossed by a forward seek. |
| `all` | Play every ad break crossed by a forward seek. |
| `none` | Skip every ad break crossed by a forward seek. |

<a id="ads.tracking.app_bundle"></a>

## `ads.tracking.app_bundle`

Host-app-provided application bundle identifier for VAST tracking. An empty value is reported as withheld.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.tracking.limit_ad_tracking"></a>

## `ads.tracking.limit_ad_tracking`

Reports the host app's limited-ad-tracking choice in VAST tracking macros. The default is `false`.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `false` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ui.keyboard_shortcuts_during_ads"></a>

## `ads.ui.keyboard_shortcuts_during_ads`

Controls keyboard shortcuts during ads. The default allows play, pause and mute shortcuts.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"media_keys_only"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `none` | Disable keyboard shortcuts during ads except Escape leaving fullscreen. |
| `media_keys_only` | Allow play, pause and mute shortcuts during ads, plus Escape leaving fullscreen. |
| `all` | Allow all player keyboard shortcuts during ads, while Escape only leaves fullscreen. |

<a id="ads.ui.show_countdown"></a>

## `ads.ui.show_countdown`

Shows the remaining ad time in the ad band.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.ui.show_pod_position"></a>

## `ads.ui.show_pod_position`

Shows the current ad position in its pod.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.unsupported_model"></a>

## `ads.unsupported_model`

Controls how a load handles an unsupported ad model under ADR-0086. The first ad breaks or mapping of a load commit it to one model. When that model cannot be presented, play_content plays the content without ads and fail ends the load with AdModelUnavailable. Ad offers are not applied yet.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"play_content"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `play_content` | Play the content without ads, with the ad model `none`. |
| `fail` | End the load with the fatal error `AdModelUnavailable`. |

<a id="ads.vast.max_response_bytes"></a>

## `ads.vast.max_response_bytes`

Maximum body size accepted for each VAST response.

| Field | Value |
|-------|-------|
| Type | `byte_size` |
| Default | `1048576` |
| Range | `65536` to `8388608` |
| Unit | `bytes` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.vast.max_wrapper_depth"></a>

## `ads.vast.max_wrapper_depth`

Maximum number of VAST wrappers followed for one ad response. The default accepts the five wrapper levels required by VAST.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `5` |
| Range | `1` to `10` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="ads.vast.request_timeout_ms"></a>

## `ads.vast.request_timeout_ms`

Time allowed for each VAST wrapper request.

| Field | Value |
|-------|-------|
| Type | `duration` |
| Default | `5000` |
| Range | `1000` to `30000` |
| Unit | `ms` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |
