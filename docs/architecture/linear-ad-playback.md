# Linear ad playback

A linear ad is ad media that plays in place of the content. Lux plays it on the content's decoder and output, so a
device with one decoder shows ads without a second player
([ADR-0043](../adr/0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md)). The desktop
provider and a provider written in the host's language use the same ad pipeline
([ADR-0095](../adr/0095-play-a-host-providers-ad-media-through-linear-ad-calls-on-the-player.md)).

## The ad pipeline

The player owns the content's `PlaybackStateMachine` and, during an ad, a second one for the ad's media. Only one of
them holds the output at a time:

1. `StartLinearAd` asks the content to prepare the hand-over. Content that can be sought gives the output up at
   once. Content that cannot be sought must still hold its position in its buffer, and rewinds the buffer to the
   key frame before it. Content that plays through a URL player, has failed or is seeking refuses, and nothing
   changes.
2. The content releases its port player. The ad pipeline loads the ad's URL through the player's source resolver
   and acquires the output once the content's player has stopped.
3. The ad plays. `Player::Play`, `Player::Pause`, volume and mute reach the ad as well as the content.
   `SetLinearAdPaused` reaches the ad alone.
4. `EndLinearAd` destroys the ad pipeline and the content acquires the output again. It seeks its new port player to
   the position it held and plays when it was not paused.

The content's source stays open throughout, so its buffer, its tracks and its DRM session survive the break. The ad
pipeline has no event listeners: the player sends no `loadstart` or `ended` for an ad, and an ad's failure is read
from the ad, never from `Player::error`.

Starting an ad while another plays replaces the ad pipeline and passes the output from one ad to the next. The new
ad stays paused when the replaced one was paused. A new load of the content ends the ad.

## A prepared ad

`PrepareLinearAd` creates an ad pipeline that does not hold the output and loads the ad's URL into it. The pipeline
resolves the URL and opens the source, then keeps the source's description and waits: it creates no port player and
requests no samples. `PollPreparedLinearAd` reports whether the source has opened, its duration and a failure.

`StartLinearAd` with the URL of the prepared ad adopts that pipeline in place of a new one, with the player's
current volume and mute. When the output arrives, the pipeline continues from the open source. A start with another
URL leaves the prepared ad for a later start, which is how the next ad of a pod waits while the current one plays.

The player holds one prepared ad. Preparing another URL replaces it, an empty URL or `DiscardPreparedLinearAd`
drops it, and so does a new load.

## The break

A break identifier given to `StartLinearAd` makes `Player::current_ad_break` report a break with that identifier at
the content time where its first ad started, in place of a break that the host reported with
`ReportClientSideAdBreak`. `SetLinearAdBreakElapsed` sets the time that `Player::current_ad_break_time` reports for
it.

## State

`PollLinearAd` returns the position, the duration and the ready state of the ad's media, whether it is paused or has
played to its end, and a VAST error code:

| Code | Cause |
|---|---|
| 401 | The media was not found |
| 402 | The request timed out |
| 403 | The scheme, the URL, the container or the codec is not supported |
| 405 | Any other failure, including playback that the platform did not allow to start |

## Bindings

| C++ (`umbra::player::internal`) | C ABI | Kotlin (`LuxPlayer`) |
|---|---|---|
| `PrepareLinearAd`, `DiscardPreparedLinearAd` | `lux_player_prepare_linear_ad` | `prepareLinearAd`, `discardPreparedLinearAd` |
| `PollPreparedLinearAd` | `lux_player_get_prepared_linear_ad` | `preparedLinearAd` |
| `StartLinearAd` | `lux_player_start_linear_ad` | `startLinearAd` |
| `PollLinearAd` | `lux_player_get_linear_ad` | `linearAd` |
| `SetLinearAdPaused` | `lux_player_set_linear_ad_paused` | `setLinearAdPaused` |
| `SetLinearAdBreakElapsed` | `lux_player_set_linear_ad_break_time` | `setLinearAdBreakTime` |
| `EndLinearAd` | `lux_player_end_linear_ad` | `endLinearAd` |

The Wasm module exports the C ABI calls, as it does every C ABI function. `LuxPlayer` has no member for them in
JavaScript or in Swift, where IMA plays its own ad media.

## Tests

[`client_side_player_test.cc`](../../test/umbra/player/client_side_player_test.cc) drives the pipeline against the
fake port: the hand-over, pods, failures, a prepared ad that is adopted, kept for the next start, discarded or
failed, and a pre-roll prepared before the content opens. [`c_api_test.cc`](../../test/c_api/c_api_test.cc) covers
the C ABI calls, their arguments and the owner thread, and
[`LuxPlayerMediaTest`](../../antumbra/android/core/src/test/kotlin/cat/lux/core/LuxPlayerMediaTest.kt) and
[`LuxPlayerBindingsTest`](../../antumbra/android/core/src/androidTest/kotlin/cat/lux/core/LuxPlayerBindingsTest.kt)
cover the Kotlin members.
