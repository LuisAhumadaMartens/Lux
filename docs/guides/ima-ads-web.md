# IMA client-side ads on the web

`attachImaAds` loads IMA after the player selects its output, requests client-side ads and keeps the break in step
with `<lux-player>`. Build the engine and SDK folder as described in [The web](web.md), and map `lux/ima-ads` to
`./lux/lux_ima_ads.mjs` in the page's import map; the package is not published on npm yet.

```js
import { attachImaAds } from "lux/ima-ads";

const element = document.querySelector("lux-player");
const adTagUrl =
  "https://pubads.g.doubleclick.net/gampad/ads?iu=%2F21775744923%2Fexternal%2Fsingle_ad_samples&cust_params=" +
  "sample_ct%3Dlinear&sz=640x480&ciu_szs=300x250%2C728x90&gdfp_req=1&output=vast&unviewed_position_start=1&env=vp&correlator=";
const session = attachImaAds({ element, adTagUrl });
session.addEventListener("aderror", (event) => console.warn(event.detail.providerCode));
```

The `<lux-player>` must already have a player attached. Its `adContainer` is used for IMA's display. Pass `player`,
`videoElement` and `adContainer` yourself when not using the player element. Supply either `adTagUrl` or `adsResponse`.
Attach one session per player, keep it across source changes and call `destroy()` when removing the player.

## Loading and choosing the output

The session waits until the engine commits its output. On MSE or ManagedMediaSource, it loads the IMA SDK, creates the
provider and requests ads. The SDK is not loaded on WebCodecs: the session emits one `aderror` with
`ima_unavailable_on_webcodecs` and content plays. Content with metadata but no committed output is handled the same
way. If `ads.enabled` is `false`, the session skips ads without an error; this setting is read on each load.

The session reuses the SDK loader and display container across source changes. Some IMA page listeners are not removed
when a loader is destroyed, so do not attach a new session for every source. A change to locale, PPID, VPAID mode,
redirect limit or custom playback replaces the SDK objects.

## Building the provider

For direct SDK control, `loadImaSdk()` loads IMA's HTML5 SDK and resolves to its `google.ima` API. It rejects with a
`LuxImaError` at stage `load` if the request fails, is blocked or exceeds the timeout. A failed script is removed so a
later call can retry.

Create `new LuxImaAds({ api, videoElement, adContainer, contentPlayback })`. `contentPlayback` supplies live
`currentTime` and `duration` values and defaults to `videoElement`; use the player as `contentPlayback` when ads must
follow its content timeline. Optional settings include `locale`, `ppid`, `playerVersion`, `renderingSettings`,
`vpaidMode`, `maxRedirects` and `customPlayback`.

Call `initialize()` from a user gesture on browsers that require one for audible ads. With `attachImaAds`, the session
initialises the display container on the first gesture after the provider exists.

## Requesting ads

Call `requestAds({ adTagUrl })` or `requestAds({ adsResponse })`. It resolves with IMA cue points once the ads manager
loads and rejects with a `LuxImaError` at stage `request` on failure. Request size defaults to the ad container, then
the content element. Optional request fields include `width`, `height`, `nonLinearHeight`, `adWillAutoPlay`,
`adWillPlayMuted`, `continuousPlayback` and `vastLoadTimeoutMs`. A newer request replaces the previous manager and
rejects the earlier pending request.

Call `start()` when the manager is ready. It returns `false` and emits `aderror` if IMA cannot start. `contentComplete()`
signals the end of content so IMA can play post-rolls. With the session helper, Play starts ads once they are ready.
If Play arrives before the provider or ads manager is ready, the helper honours Play, skips ads for that load and emits
`ima_first_tap_unavailable`. This can happen with `preload="none"`; autoplay instead sends IMA the autoplay and
muted-playback flags.

`ads.cuePoints` contains IMA cue points: `0` is the pre-roll and `-1` the post-roll. The element's `cueMarkers` uses
seconds for mid-rolls and the content duration for a known post-roll.

## Keeping the player in step

`attachImaAds` connects `bridgeImaAds` automatically. If you create the provider directly, call
`bridgeImaAds({ ads, player })`. It publishes the cue points as client-side breaks in content time, pauses content when
a break begins, reports ad progress to the player and ends the break when IMA resumes content. It resumes playback
only when it had paused playing content, or after a pre-roll; content that was already paused stays paused.
`ended` signals `contentComplete()` once, and a new source clears the played-break list.

During a client-side break, `currentTime`, `duration` and seeks continue to describe the content. The session forwards
provider events and reports them to the player UI. Important events include `adbreakstart`, `adbreakend`, `adstart`,
`adprogress`, `adskip`, `adcomplete` and `aderror`. Each event is a `CustomEvent`; its `detail` includes `type`.
Times and durations are seconds, and `NaN` means unknown. IMA fires its own tracking beacons; Lux does not send a
second set.

## Events

The session forwards the following provider events. Ad events also carry identifiers, skip state and pod position when
IMA provides them.

| IMA event | Session event |
|---|---|
| `ADS_MANAGER_LOADED` | `adsloaded` |
| `CONTENT_PAUSE_REQUESTED`, `CONTENT_RESUME_REQUESTED` | `adbreakstart`, `adbreakend` |
| `STARTED`, `AD_PROGRESS` | `adstart`, `adprogress` |
| `FIRST_QUARTILE`, `MIDPOINT`, `THIRD_QUARTILE` | `adquartile` |
| `CLICK`, `SKIPPABLE_STATE_CHANGED`, `SKIPPED` | `adclick`, `adskippablestatechange`, `adskip` |
| `COMPLETE`, `ALL_ADS_COMPLETED` | `adcomplete`, `alladscompleted` |
| `PAUSED`, `RESUMED` | `adpause`, `adresume` |
| `VOLUME_MUTED`, `VOLUME_CHANGED` after mute | `admute`, `adunmute` |
| `AD_BUFFERING`, `AD_ERROR` | `adbuffering`, `aderror` |

`aderror` includes `providerCode` and `message`. The code is IMA's VAST error code when available, otherwise IMA's
error code. If an error happens during a break, the session ends the break so content can resume.
Ad events include IMA's ad and creative identifiers, break identifier, skippable state, duration and skip offset when
available. `adprogress` includes current time and duration; `adclick` includes the click-through URL.

In linear ad mode, the player shows its ad band and keeps controls below the ad container. Play, pause, volume and mute
act on the creative; a non-linear ad does not put the player in ad mode. The default
`ads.ui.keyboard_shortcuts_during_ads` setting allows play, pause and mute. When a linear ad becomes skippable, the
session can move keyboard or remote focus to IMA's Skip control and returns focus when the ad ends or is skipped.
The session uses [`AdsManager.focus()`](https://developers.google.com/interactive-media-ads/docs/sdks/html5/client-side/reference/interface/google.ima.AdsManager#google.ima.AdsManager.focus)
to request that focus move.
`session.focusAd()` requests focus during a break and returns `false` when there is no break to focus. Enter and Space
activate IMA's focused Skip button; Escape does not skip the ad. On the TV layout, Up can return focus to Skip.

## Settings

The session reads these IMA settings from the player for each load. See the
[settings reference](../reference/settings/ads.md) for all ad settings.

| Setting | Default | Effect |
|---|---:|---|
| `ads.ima.locale` | empty | IMA interface language; empty uses the browser language |
| `ads.ima.ppid` | empty | Publisher-provided identifier |
| `ads.ima.vpaid_mode` | `enabled` | `disabled`, `enabled` or `insecure`; insecure mode gives the creative access to the page |
| `ads.ima.max_redirects` | 4 | VAST wrapper redirects to follow, from 1 to 10 |
| `ads.ima.custom_playback.enabled` | `false` | Allows IMA to use the content element where supported, including iPhone |
| `ads.ima.debug.enabled` | `false` | Loads IMA's debug SDK |
| `ads.ima.sdk_load_timeout_ms` | 5,000 | SDK load timeout, from 1,000 to 30,000 ms |
| `ads.ima.omid_access_mode` | `limited` | Open Measurement script access; `creative` falls back to `limited` outside an iframe |

`limited` keeps verification scripts sandboxed; `creative` gives the viewability partner full access in an iframe;
`full` gives scripts access to the creative and page. An empty PPID leaves the identifier unset. VPAID `enabled`
runs the creative in a separate-origin iframe; `insecure` allows access to the page. IMA shares language, identifier,
VPAID mode, redirect limit and playback settings across the page. If multiple players load, the most recently started
load can set those shared values. `ads.ima.custom_playback.enabled` defaults to off: IMA then uses its own ad element
and can offer skippable ads. On iPhone, enabling custom playback uses the content element and IMA may not offer
skippable ads.

## Closing

`session.destroy()` removes session and bridge listeners and destroys its provider. Provider `destroy()` removes its
listeners, destroys the ads manager, loader and display container, and rejects a pending request. Both are safe to call
more than once. Destroying a provider or replacing its request drops an active break without an `adbreakend`.

## Regression matrix

The browser scenarios, recorded results and outstanding device checks are in
[web ads evidence](../architecture/web-ads-evidence.md#regression-matrix).
