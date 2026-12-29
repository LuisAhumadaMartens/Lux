# 0095 — Play a host provider's ad media through linear ad calls on the player

- **Status:** Accepted on merge
- **Date:** 2026-12-29
- **Deciders:** @LuisAhumadaMartens
- **Issue:** [#196](https://github.com/LuisAhumadaMartens/Lux/issues/196)

## Context

[ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md) decides who plays the ad
media on each platform. On Android it is Lux: IMA hands the media to the application's `VideoAdPlayer`, and the ad
plays on the content's pipeline, in place, so that a television with one decoder keeps working.
[ADR-0077](0077-report-provider-ad-events-to-the-ui-over-the-c-abi.md) decides that a provider written in the host's
language stays there and reports what it observes to the UI over the C ABI. It rejected a provider proxy behind the
`AdManager`.

The work on the Android provider (#196) stopped at the boundary. The provider contract of #163 is a C++ interface in
`umbra/ads`, and the C ABI exposes none of it. Taken one need at a time, most of what a Kotlin provider asks of the
player already crosses the boundary:

| The provider needs | It already has |
|---|---|
| The content playhead and duration | `lux_player_get_current_time`, `lux_player_get_duration` |
| The cue points on the timeline | `lux_player_set_client_side_ad_breaks` |
| Ad mode, the countdown and the pod position in the UI | `lux_ui_report_ad_event` |
| The viewer's Skip, Pause and Play during a break | `LUX_UI_EFFECT_SKIP_AD`, `LUX_UI_EFFECT_AD_PAUSE`, `LUX_UI_EFFECT_AD_RESUME` |
| Volume and mute | `lux_player_get_volume`, `lux_player_get_muted` |

One need had no call: playing the ad media on the content's decoder. The engine can do it. The desktop provider
starts an ad pipeline that takes the output from the content and gives it back, through `StartLinearAd`,
`PollLinearAd`, `SetLinearAdPaused` and `EndLinearAd` in `umbra::player::internal`. Those functions are reachable
from C++ only.

IMA also separates loading from playing. It calls `loadAd` ahead of `playAd`, for the next ad of a pod while the
current one plays and for a mid-roll while the content plays. It waits for `onLoaded`, and its rendering settings
carry a timeout for that load. The engine had no way to load an ad without giving it the decoder.

The Apple provider (#214) is in a different position. IMA for iOS and tvOS plays the ad media itself, so that
provider needs the rows of the table above and nothing else.

## Decision drivers

- One decoder. An ad must never need a second decoder or a second player.
- The provider stays in the host's language, next to its SDK (ADR-0077).
- An ad failure never becomes an error of the content (ADR-0043).
- `onLoaded` means that the media opened, so that the SDK's load timeout measures something real.
- An addition to the C ABI, with no change to the port contract.

## Considered options

1. **Linear ad calls on the player handle** — the C ABI projects the in-place ad pipeline that the engine already
   has, and adds a way to prepare an ad.
2. **A provider proxy across the ABI** — `umbra::ads::ProviderLifecycle` becomes a table of callbacks, and the
   `AdManager` in Umbra drives the host's provider.
3. **A second player for the ad** — the provider creates another `LuxPlayer` on the same surface.
4. **The host swaps the source** — the provider remembers the position, loads the ad as the source and restores the
   content afterwards.

## Decision

Chosen option: **1**.

### The calls

A *linear ad* is ad media that plays in place of the content, the meaning the word has in VAST. The player holds at
most one that plays and one that is prepared.

| C ABI | Effect |
|---|---|
| `lux_player_prepare_linear_ad(player, url, &prepared)` | Opens the media ahead of its start. The content keeps the decoder and the output. One prepared ad is kept; another URL replaces it and an empty URL discards it |
| `lux_player_get_prepared_linear_ad(player, &ad, &available)` | Reads the prepared ad: ready state 0, then 1 with the duration once the media has opened, or a VAST error code |
| `lux_player_start_linear_ad(player, url, break_id, &started)` | Plays the media on the content's decoder and output. It uses the prepared ad when the URL is the same. A call while an ad plays replaces that ad, which starts the next ad of a pod |
| `lux_player_get_linear_ad(player, &ad, &available)` | Reads the ad that plays: position, duration, ready state, paused, complete and a VAST error code |
| `lux_player_set_linear_ad_paused(player, paused)` | Pauses or resumes the ad, not the content |
| `lux_player_set_linear_ad_break_time(player, seconds)` | Sets what `lux_player_get_current_ad_break_time` reports for the ad's break |
| `lux_player_end_linear_ad(player)` | Stops the ad and gives the decoder back to the content |

- **The content is untouched.** Its source, position, tracks and paused state stay as they are, and
  `lux_player_get_current_time` and `lux_player_get_duration` keep describing it. The player dispatches no media events for the ad: no
  `loadstart`, no `ended`. Seeks and track selections are refused while an ad plays.
- **No pause is needed.** A provider does not pause the content for a break. Starting the ad takes the decoder, and
  ending it resumes the content from its position when it was playing.
- **Polling, not events.** The provider reads `lux_linear_ad` when it needs it. An IMA provider reports
  `onAdProgress` on a timer in any case, as Media3 does every 200 ms, and reads the record there.
- **Failures stay with the ad.** A media file that is missing, times out or cannot be decoded sets `vast_error` to
  401, 402, 403 or 405. `lux_player_get_error` reports nothing.
- **The break.** A break identifier given at the start makes `lux_player_get_current_ad_break` report that break
  at the content time where its first ad started. Ads that start with the same identifier belong to one break.
- **A new load** ends the ad that plays and discards the prepared one.

### Preparing an ad

A prepared ad is an ad pipeline that was created without the output. It resolves the URL and opens the source, so
the request, the redirects and the container header are done, and then it waits. It creates no port player and asks
for no samples, so it costs no decoder and stays inside the ad budget of D-12 (#12). When the ad starts, the content
hands the output over and the waiting pipeline continues from the open source. This is the state an ad pipeline was
already in while the content's decoder stopped, so the pipeline needed one accessor and no new state.

### The Android provider

The `lux-ima` module implements `VideoAdPlayer` over the Kotlin members that wrap these calls:

| IMA | Lux |
|---|---|
| `loadAd(info, pod)` | `prepareLinearAd(info.url)`. `onLoaded` when `preparedLinearAd.readyState` reaches 1, `onError` when its `vastError` is not 0 |
| `playAd(info)`, first call | `startLinearAd(info.url, breakId)`, then `onPlay` |
| `pauseAd(info)`, and `playAd(info)` after it | `setLinearAdPaused`, then `onPause` or `onResume` |
| `stopAd(info)` | Nothing in the pipeline. The next `playAd` replaces the ad, or the break ends |
| `getAdProgress()` | `linearAd.position` and `linearAd.duration`, or `VIDEO_TIME_NOT_READY` |
| `getVolume()` | `volume` and `muted` |
| `onBuffering`, `onEnded`, `onError` | `linearAd.readyState` below 3 while playing, `linearAd.complete`, `linearAd.vastError` |
| `ContentProgressProvider` | `currentTime` and `duration` |
| `CONTENT_PAUSE_REQUESTED` | Nothing |
| `CONTENT_RESUME_REQUESTED`, the last ad, an ad error | `endLinearAd()` |
| The cue points of the `AdsManager` | `setClientSideAdBreaks` |
| `AdEvent`s of linear ads | `LuxUi.reportAdEvent` (ADR-0077) |

Friendly obstructions are Android views, so they are registered in Kotlin from the views the renderer draws, with
the purposes of the [obstruction registry](../architecture/ads.md). They do not cross the ABI.

### The Apple provider

It needs no new C ABI call. IMA plays the media in its own container; the Swift provider reads `currentTime` for
`IMAContentPlayhead`, pauses and resumes the content on IMA's requests, declares the cue points with
`setClientSideAdBreaks`, reports the break that plays with `reportClientSideAdBreak` and feeds the UI through
`lux_ui_report_ad_event`. The Swift UI model does not wrap that function yet; the wrapper is part of #214.

### Other bindings

The Wasm module exports the linear ad calls and declares them on `LuxModule`, as it does for every C ABI function.
`LuxPlayer` has no member for them in JavaScript or in Swift until a host there plays ad media through Lux: IMA
plays its own media on both.

### Versions

The calls are additions, so `LUX_C_API_VERSION` stays 1. The port contract does not change and
`penumbra::kApiVersion` stays where it is.

## Consequences

**Positive**
- The Android provider plays ads on the content's decoder, surface and audio output, as ADR-0043 requires, and the
  rest of #196 is Kotlin written against calls that exist.
- `onLoaded` reports media that really opened, before the break begins.
- A provider that is not IMA, such as an application's own VAST client, can use the same calls.
- The desktop provider and a host provider share one ad pipeline and its tests.

**Negative / costs**
- The C ABI grows by seven functions and one structure, and the Kotlin SDK by eight members and one class.
- The provider polls. A provider that polls rarely reports the end of an ad late.
- A prepared ad that is never started holds an open source until it is discarded or the next load.
- Settings that changed between preparing an ad and starting it apply from the next ad. Volume and mute are carried
  over at the start.

**Follow-ups**
- #196: the `VideoAdPlayer`, the display container, the rendering settings and the instrumented tests in `lux-ima`.
- #214: the Swift provider over the existing calls, with a Swift wrapper for `lux_ui_report_ad_event`.
- Show the ad pipeline's decoder in the statistics while an ad plays, which #196 asks for.

## Pros and cons of the options

### Linear ad calls on the player handle
- Good, because the pipeline, the hand-over of the decoder and their tests exist and are shared with desktop.
- Good, because it follows ADR-0077: the SDK's scheduling and beacons stay with the SDK.
- Bad, because the provider has to poll.

### A provider proxy across the ABI
- Good, because scheduling and tracking could be shared with the built-in provider.
- Bad, because IMA schedules its own breaks and fires its own beacons, so the `AdManager` would duplicate or fight
  them, and ADR-0077 already rejected it for that reason.
- Bad, because it needs callbacks into the host from Umbra's sequence for every provider method.

### A second player for the ad
- Good, because nothing is added to the engine.
- Bad, because it needs a second decoder, which ADR-0043 rules out for televisions with one.
- Bad, because two players share one surface, one audio focus and one media session.

### The host swaps the source
- Good, because nothing is added to the ABI.
- Bad, because the content's buffer, tracks, DRM session and live position are lost and loaded again.
- Bad, because the application sees `emptied`, `loadstart` and `ended` for an ad, and `currentTime` stops describing
  the content, against [ADR-0023](0023-public-api-surface-and-media-error.md).

## References

- [ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md),
  [ADR-0075](0075-create-the-web-ima-provider-from-one-attach-call-after-the-output-commits.md),
  [ADR-0077](0077-report-provider-ad-events-to-the-ui-over-the-c-abi.md)
- [Linear ad playback](../architecture/linear-ad-playback.md)
- [IMA Android: VideoAdPlayer](https://developers.google.com/interactive-media-ads/docs/sdks/android/client-side/api/reference/com/google/ads/interactivemedia/v3/api/player/VideoAdPlayer)
- [IMA Android: VideoAdPlayerCallback](https://developers.google.com/interactive-media-ads/docs/sdks/android/client-side/api/reference/com/google/ads/interactivemedia/v3/api/player/VideoAdPlayer.VideoAdPlayerCallback)
- [IMA iOS: IMAContentPlayhead](https://developers.google.com/interactive-media-ads/docs/sdks/ios/client-side/reference/Protocols/IMAContentPlayhead)
- [Media3: AdTagLoader](https://github.com/androidx/media/blob/release/libraries/exoplayer_ima/src/main/java/androidx/media3/exoplayer/ima/AdTagLoader.java)
- [VAST 4](https://iabtechlab.com/standards/vast/) for the error codes 401, 402, 403 and 405
