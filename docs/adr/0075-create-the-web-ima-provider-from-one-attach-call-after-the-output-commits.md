# 0075 — Create the web IMA provider from one attach call after the output commits

- **Status:** Accepted
- **Date:** 2026-12-22
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #25

## Context

[ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md) makes IMA the web ad
provider and requires MSE for it. Decision 86 (#173) says IMA runs only on a committed MSE output. When WebCodecs plays the
content, whether by preference or because MSE cannot play it, the SDK is not loaded, the player reports one `aderror`
and the content plays. Decision 145 asks what the first Play tap does when the display container is not ready, which
happens with an uncached SDK, audible playback and `preload="none"`.

The pieces exist on main: `loadImaSdk`, `LuxImaAds` and `bridgeImaAds`. Nothing creates them. Four questions were
open:

1. How does a page learn which output the engine committed to? The engine chooses in Penumbra when the media player
   is created. Until now only a log line recorded the choice.
2. Where does the ad container live, and who builds the provider?
3. What happens on the first Play tap?
4. Which settings does the page control?

## Decision drivers

- The package root and `@lux.cat/player/ui` must never import or load the IMA SDK ([ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md)).
- A change that stays in JavaScript needs no `kApiVersion` bump or C ABI change.
- An ad failure never delays or fails content.
- `AdDisplayContainer.initialize()` needs a user gesture on mobile browsers that restrict audible ads.

## Considered options

1. **A JavaScript commitment signal and a separate `attachImaAds` call** — the output path is observed where the
   port already calls into JavaScript. A function in the `ima-ads` subpath builds the provider.
2. **A C ABI getter for the chosen output path** — the engine reports the path through the C API and the bindings.
3. **`<lux-player>` creates the provider from attributes** — the element imports the IMA module and loads it on
   demand.

## Decision

Chosen option: **1**.

- **Commitment.** `web/output_commit.mjs` keeps one record per media element. The MSE driver reports `"mse"` when the
  port creates its controller, and the WebCodecs path reports `"webcodecs"` when it creates its first codec. Both
  happen only after the port has chosen the path. `LuxPlayer` exposes the record as `committedOutput` and dispatches
  `outputcommitted` with `{ path }`. The record clears on `emptied`, so each load commits again. Nothing in this
  needs the engine or the C ABI.
- **Container.** `<lux-player>` has a read-only `adContainer`: an element above the controls, in the
  `ad_sdk_container` layer of the design tokens. It ignores pointer events until a break starts, so it never covers
  the content surface. The element does not import the IMA module.
- **Provider.** `attachImaAds({ element, adTagUrl })` in `@lux.cat/player/ima-ads` returns a session. `player`,
  `videoElement` and `adContainer` can be given instead of the element. The session waits for `outputcommitted`:
  - `"mse"` loads the SDK, builds `LuxImaAds` with the player as the content playhead, connects `bridgeImaAds`, copies
    the cue points to the element's `cueMarkers` and requests the ads.
  - `"webcodecs"` skips the SDK and reports one `aderror` with the code `ima_unavailable_on_webcodecs`. Metadata
    arriving with no commitment at all, which is audio-only WebCodecs content, is treated the same way.
  - A new load (`emptied`) destroys the provider and starts again. `destroy()` leaves no listener, iframe or break
    state behind.
- **First tap (decision 145, defaulted to its recommendation).** Any gesture on the element initialises the display
  container once the provider exists. Play starts the ads once the manager has loaded. When Play arrives before the
  provider exists or before the manager has loaded, Play is honoured at once, the ads for that load are dropped and
  the session reports one `aderror` with the code `ima_first_tap_unavailable`. Autoplay is exempt: the session
  initialises without a gesture, sets `adWillAutoPlay` and `adWillPlayMuted` on the request, and starts the ads when
  playback begins. A page that wants the pre-roll on a first tap lets the output commit first, with `preload`
  other than `none`.
- **Settings.** The session reads `ads.ima.locale`, `ads.ima.ppid` and `ads.ima.debug.enabled` and the new
  `ads.ima.sdk_load_timeout_ms` (integer, 1000 to 30000, default 5000, next load) from the player when it starts.
  `vpaid_mode`, `max_redirects` and `disable_custom_playback_ios` stay out until D-24 and D-25 fix their defaults.

## Consequences

**Positive**
- Decision 86 is enforced on the real output, not on a prediction.
- Pages that never call `attachImaAds` pay nothing: no import, no request.
- No ABI or `kApiVersion` change, and the same session serves a bare `LuxPlayer` with a page-owned container.

**Negative / costs**
- Dropping the ads for a load when Play comes early loses mid-rolls too. A softer rule needs the SDK to start with a
  pre-roll skipped, which IMA does not offer.
- With `preload="none"` the pre-roll is always skipped until the maintainer changes decision 145.
- Real-browser checks (golden sequences, the network log, iPhone content restoration under D-25) are not covered by
  the unit tests and need hosted runs.

**Follow-ups**
- Playwright golden sequences for the IMA sample tags on the MSE path.
- iPhone custom playback: detach and restore the MSE source around ads, as D-25 decides.
- `vpaid_mode`, `max_redirects` and `disable_custom_playback_ios` once their defaults exist.

## Pros and cons of the options

### A JavaScript signal and `attachImaAds`
- Good, because the commitment is observed exactly where it happens, with no ABI change.
- Good, because the element stays free of the IMA module.
- Bad, because a second web SDK path would have to report its own commitment.

### A C ABI getter
- Good, because every SDK could read the path.
- Bad, because it adds a C ABI symbol and a bindings change for a web-only need.

### Element-owned provider
- Good, because pages need one attribute.
- Bad, because the element would import the IMA module, which the package layout forbids.

## References

- [ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md), [ADR-0048](0048-map-ad-timelines-explicitly-and-split-current-time-by-ad-model.md), [ADR-0057](0057-play-the-webcodecs-path-through-the-reference-player.md)
- [IMA `AdDisplayContainer.initialize()`](https://developers.google.com/interactive-media-ads/docs/sdks/html5/client-side/reference/class/google.ima.AdDisplayContainer)
- Decisions 86 and 145 in the maintainer's decision log, #173, #174
