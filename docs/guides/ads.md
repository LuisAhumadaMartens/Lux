# Ads

You can play client-side IMA ads in a web player using `attachImaAds`, or pass inline VAST to the desktop player. This
web example uses Google's sample tag; the engine and player must already be attached to the element. See [The web](web.md)
to build the engine and serve its SDK modules. Map `lux/ima-ads` to `./lux/lux_ima_ads.mjs` in the page's import map.

```js
import { attachImaAds } from "lux/ima-ads";

const element = document.querySelector("lux-player");
const adTagUrl =
  "https://pubads.g.doubleclick.net/gampad/ads?iu=%2F21775744923%2Fexternal%2Fsingle_ad_samples&cust_params=" +
  "sample_ct%3Dlinear&sz=640x480&ciu_szs=300x250%2C728x90&gdfp_req=1&output=vast&unviewed_position_start=1&env=vp&correlator=";
const session = attachImaAds({ element, adTagUrl });
session.addEventListener("aderror", (event) => console.warn(event.detail.providerCode));
```

Attach one session per player and keep it for that player's source changes. Call `session.destroy()` when the player is
removed.

## What works today

| Integration | What it does |
|---|---|
| IMA client-side ads on the web | Requests and plays IMA HTML5 ads on MSE output, including ManagedMediaSource. On WebCodecs, it reports `ima_unavailable_on_webcodecs` and plays content. See [IMA client-side ads on the web](ima-ads-web.md). |
| Desktop VAST and VMAP | The desktop window can play an inline VAST response or VMAP breaks containing inline VAST. It does not fetch ad tags or wrappers; see [desktop VAST](#desktop-vast-and-vmap). |
| IMA DAI on the web | The helper requests a stitched stream and reports break events and cue points, but is not connected to the shared ad timeline. Its seek helper does not prevent seeks from system controls that bypass restricted breaks. See [IMA DAI](ima-dai-web.md). |
| HLS Interstitials and DASH Alternative MPD | Lux can schedule breaks and parse asset lists, but does not yet fetch and play their assets. |

Native IMA playback on Android, iOS, iPadOS and tvOS is not available yet.

## Choose an ad model

| Model | Who inserts the ad | Time shown by the player |
|---|---|---|
| Client-side (CSAI), such as VAST or VMAP | The player at a scheduled break | Content time |
| Server-guided (SGAI), such as HLS Interstitials or DASH Alternative MPD | The player follows the manifest | Content time |
| Stitched (SSAI), such as IMA DAI | The server inserts it into the stream | Stream presentation time |

A load uses one model. For client-side and server-guided breaks, `currentTime`, `duration` and `seekable` describe the
content. A stitched stream includes its ads in the timeline. During a client-side break, Lux reports ad errors
separately and resumes content at its saved position with the selected tracks and paused state.

<a id="ads-in-fullscreen-and-picture-in-picture"></a>

## Playback and controls

During a client-side ad, the web player keeps the ad separate from its controls and shows an ad band with its
countdown. IMA supplies Skip and click-through controls when the creative offers them. Pause, play, mute and volume
act on the ad. The seek bar, captions, settings and playback speed are hidden by default. See the [IMA guide](ima-ads-web.md)
for focus and keyboard behaviour.

Lux hides its PiP control during a client-side break and defers a PiP request until the break ends. Inline, element
fullscreen and pseudo-fullscreen keep the web ad controls available. On iPhone, native video fullscreen uses Safari's
controls, which can hide Lux's ad controls and overlays; use page fullscreen for interactive ads. See
[fullscreen behaviour](#how-the-web-player-chooses-fullscreen).

On iPhone Safari, playback with sound may require a tap. When Safari exposes ManagedMediaSource, H.264 video with AAC
audio in fragmented MP4 is a suitable stream to try. Set `viewport-fit=cover` on the host page if pseudo-fullscreen
needs to account for safe areas. Lux sets `playsinline`; Safari may allow muted autoplay, but a tap can still be
required. Safari may keep its browser bars visible and the page cannot force rotation. Opening the site as a Home
Screen web app gives pseudo-fullscreen more room.

Audio-track and quality changes during adaptive playback usually take effect about one second of media time ahead;
they can wait for the next segment when audio and video share segments. Automatic quality changes apply when Lux
requests the next segment, so buffered media plays through.

<a id="play-a-vast-response-on-the-desktop"></a>

## Desktop VAST and VMAP

`DesktopWindow::PlayVast` accepts an inline VAST response and an error callback. It returns `false` for malformed or
unsupported breaks, when ads are disabled, or when ads are unavailable in the build. While an accepted break plays,
keep calling `PumpEvents()` and `RenderFrame()`. The desktop window selects compatible media and plays it on the
content decoder. The content's time, duration and source remain unchanged; seeks are refused during the break. A
media error callback receives VAST code 401 for a missing file, 402 for a timeout, 403 when no media file is
supported or 405 when the creative cannot be shown. If a click-through pauses the ad, call `ResumeAd()` when the
viewer returns.

VMAP breaks must contain inline VAST, and the content duration must be known when scheduling. Pre-rolls wait for
playback, mid-rolls start at their offsets and post-rolls start at content end. A forward seek over breaks follows
`ads.seek.play_skipped_breaks`; a break that has played does not play again. Breaks with `AdTagURI` or VAST wrappers
are not fetched and report code 900. See the
[desktop UI reference](../architecture/desktop-ui.md#ad-scenarios) for implementation details.

## Settings

The [ad settings reference](../reference/settings/ads.md) lists every key, default, range and apply time.
`ads.enabled` is on by default and disables client-side requests and playback when turned off. The
`ads.seek.play_skipped_breaks` setting defaults to `last`: on a forward seek across breaks, play the last crossed
break; `all` plays each crossed break and `none` skips them. The policy also applies to stitched breaks.
HLS `restrict_jump` and `restrict_skip` restrictions can override it.

`ads.ui.keyboard_shortcuts_during_ads` defaults to `media_keys_only`, allowing play, pause and mute shortcuts.
`ads.ui.show_countdown` and `ads.ui.show_pod_position` default to `true`. Consent settings pass your choices to
providers; Lux does not interpret, store or log consent signals, or derive device and application identifiers.

## Limits

The web IMA adapter requires MSE or ManagedMediaSource; it does not play IMA ads on WebCodecs. Desktop VAST does not
fetch remote tags or wrappers. HLS Interstitial and DASH Alternative MPD assets are not played yet. Native IMA
integrations and connecting web IMA DAI to the shared ad timeline are also outstanding. Explicit ad-model offers,
fallback selection and a reported selection reason are not implemented.

## How the web player chooses fullscreen

The web player prefers fullscreen for the whole player when available. On phones without element fullscreen, native
video fullscreen can take over; set [`ui.fullscreen.mode`](../reference/settings/ui.md#ui.fullscreen.mode) to `pseudo`
to keep Lux's controls in the page. Detailed browser and device observations are in
[web fullscreen evidence](../architecture/web-ads-evidence.md#how-the-web-player-chooses-fullscreen).

## Regression matrix

The browser regression matrix and its results are maintained in
[web ads evidence](../architecture/web-ads-evidence.md#regression-matrix).
