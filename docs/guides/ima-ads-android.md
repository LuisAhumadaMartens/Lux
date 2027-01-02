# IMA ads on Android and Google TV

The optional `cat.lux:lux-ima` module connects the Google IMA SDK to a `LuxPlayer`. IMA schedules the breaks, draws
the ad user interface and sends the beacons. Lux plays the ad media on the content's decoder, surface and audio
output, so a television with one decoder shows ads without a second player
([ADR-0043](../adr/0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md),
[ADR-0095](../adr/0095-play-a-host-providers-ad-media-through-linear-ad-calls-on-the-player.md)).

An application that does not add the module carries no IMA code. An application that does accepts Google's terms for
the IMA SDK.

The IMA SDK needs core library desugaring, so an application that adds `lux-ima` turns it on in its own build, as
[Google's setup guide](https://developers.google.com/interactive-media-ads/docs/sdks/android/client-side) describes.

## Add ads to a player

Give the provider a `ViewGroup` that lies over the video surface. IMA draws its skip button, countdown and click
target in it. Call every member on the main thread, with a player that uses the main looper.

```kotlin
val ads = LuxImaAds(context, player, adContainer, ui)
ads.listener = object : LuxImaAdsListener {
    override fun onAdError(code: Int, message: String) {
        Log.w("Ads", "$code $message")
    }
}
player.source = contentUrl
ads.requestAds(adTagUrl)
player.play()
```

- Set the content's source before you request ads. Each source assignment or call to `player.load()` drops the
  previous ad session, including when the URL is the same. Request ads again for the new load.
- `requestAdsFromResponse` takes a VAST or VMAP document that the application already holds.
- Do not pause the content for a break. The provider gives the decoder to the ad and returns it afterwards, and the
  content resumes from its position when it was not paused.
- An ad that fails never becomes an error of the player. `onAdError` reports it, the content plays and later breaks
  stay scheduled. A failed request drops the whole response.
- Call `close` before you close the player.

## Views over the ad

Open Measurement counts a view over an ad as an obstruction unless the application declares it. Register every view
that can cover the ad container, such as the view that hosts the player controls:

```kotlin
ads.addFriendlyObstruction(controls, LuxImaObstructionPurpose.VideoControls, "Player controls")
```

The provider registers the views at the start of each break and unregisters them at its end. A reason has 1 to 50
letters, digits or spaces.

## Hosting IMA in fullscreen

In a host using `LuxPlayerComposeView`, place the player and the IMA container in a shared parent. Draw the IMA
container in front of the Compose player within the ad rectangle so the SDK can receive taps there. Keep any host
controls that need to receive input during the break clear of the SDK controls.

When entering or leaving fullscreen, resize the shared parent in place and report the new presentation with
`ui.notifyPresentation`. Keep the IMA container attached to that parent throughout the transition. On TV, the
SDK requests focus when Skip becomes available, so leave focus with it during the break.

## Settings

| Key | Use |
|-----|-----|
| `ads.enabled` | `false` makes a request do nothing |
| `ads.preload.enabled` | Loads the next ad of a break ahead of its start |
| `ads.ima.load_video_timeout_ms` | How long the SDK waits for an ad's media to open |
| `ads.vast.request_timeout_ms` | How long the SDK waits for an ad tag response |
| `ads.media.max_bitrate_kbps` | Bitrate the SDK aims for when it chooses a media file; 0 leaves the choice to the SDK |
| `ads.ima.locale`, `ads.ima.ppid`, `ads.ima.max_redirects`, `ads.ima.debug.enabled` | Passed to the SDK |

The provider reads them when it requests ads. It does not yet pass the `ads.consent.*` values to the SDK. IMA reads
a consent management platform's TCF string itself.

## Advertising identifier

The IMA SDK's dependencies declare the permissions for the Android advertising identifier. `lux-ima` removes them
from the merged manifest, so adding ads does not by itself give an application a permission that it has to declare
to its users. An application that needs the identifier declares the permission in its own manifest:

```xml
<uses-permission android:name="com.google.android.gms.permission.AD_ID" />
```
