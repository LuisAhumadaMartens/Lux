# Web ads evidence

This file preserves browser, device and regression evidence moved from the integrator guides.

## How the web player chooses fullscreen

With `auto`, Lux first requests fullscreen for the whole player where the browser supports it. The controls,
styled captions and ad container stay with the video. On a phone without element fullscreen, Lux tries native
fullscreen for video content. Safari then shows its system controls. A canvas or a refused native request
uses a modal dialog that fills the available viewport.

During a client-side IMA break, Lux keeps the ad controls on the page. If the video was in native fullscreen,
Lux asks Safari to leave it and opens the dialog when the video confirms exit. If Safari still shows native
video after a second, Lux retries once while the break is active. If Safari keeps the video fullscreen,
use its exit control to reach the ad controls on the page.

At the end of the break, Lux requests native video once for a dialog opened by this switch and keeps the
dialog until Safari confirms entry. Leaving fullscreen cancels the return. A dialog opened by the viewer
during the break stays open for content. A stitched stream can stay in native fullscreen across an ad boundary.

Set [`ui.fullscreen.mode`](../reference/settings/ui.md#ui.fullscreen.mode) to `pseudo` to keep Lux controls
throughout playback. The demo's statistics panel lists the document flags, the element methods and the native
video method so a device report can identify the available modes.

### iPhone 17 Pro simulator, iOS 27.2

Mobile Safari (runtime build `24B8117`) returned `undefined` for both `document.fullscreenEnabled` and
`document.webkitFullscreenEnabled`. A non-video element had neither `requestFullscreen` nor
`webkitRequestFullscreen`. The video exposed `webkitEnterFullscreen`.

Tapping **Full screen** in the demo with its local fragmented MP4 stream raised `webkitbeginfullscreen` and set
`webkitDisplayingFullscreen` to `true`. In portrait and landscape, a simulated client-side break sent through
the player API switched to the modal dialog. A landscape recheck recorded the dialog closed during native
exit and open after `webkitendfullscreen`. Ending the break without a new tap left the dialog open.
The screenshots show the test pattern in [native fullscreen](../research/ios-fullscreen/content.jpg) and
[in the dialog during the break](../research/ios-fullscreen/client-break.jpg).

For a separate native HLS check, Safari played a two-second fragmented MP4 playlist to `ended`. An
`EXT-X-DATERANGE` with class `com.apple.hls.interstitial` scheduled a two-second asset one second into
the stream. The local server recorded the content playlist and both content segments, with no request for
the separate `X-ASSET-URI`. Interstitial playback is unconfirmed on this runtime. A physical iPhone check
is tracked in [#2250](https://github.com/LuisAhumadaMartens/Lux/issues/2250).

## IMA browser observations

For the linear pre-roll tested on desktop Chromium and WebKit, IMA rendered the click-through as an overlay
outside the tab order. Tab navigation from Skip never reached it. In the macOS WebKit run, Option+Tab moved
focus among the other controls. Clicking the creative opens the landing page. Google documents the desktop
click-through and the focus behaviour of the SDK.

## IMA fullscreen layout measurements

An ad break keeps its layout in every presentation. The browser tests in
`tools/site/scripts/player-element.browser.test.mjs` start a break with a full-bleed creative, enter and leave fullscreen,
and assert from a screenshot that the creative covers the container, the band and the control bar are not covered, and
`probeAdLayering` reports no obstruction. They run in a desktop browser (element fullscreen), in iPad and Android phone
emulation, and with a break that starts while the player is already fullscreen. In iPhone emulation without element
fullscreen, the break runs in pseudo-fullscreen with emulated safe-area insets in portrait and landscape, and the creative
never reaches an inset. Each transition sends IMA the size of the container and the matching view mode once.
A request for native video fullscreen during a break falls back to the automatic mode, so the browser never takes over the
content element while an ad plays.

The desktop renderer keeps the same band geometry from the design tokens at every window size and display scale, which
the desktop UI tests check for fullscreen viewports and high-density displays.

## Layout probe

`probeAdLayering({ container, steps })` is a debug and test aid. It samples a `steps` by `steps` grid (4 by default,
at most 16) inside the container with `elementsFromPoint` and reports every point where the top element is not the
container or one of its descendants. It also reports any visible, positioned element that intersects the container and
is stacked above it. The result has `rect`, `samples`, `clear` and `obstructions`, each of kind `"hit"` or
`"overlap"` with the `part` or class of the element.

Pass `layoutProbe: true` (or `{ steps }`) to `attachImaAds` to run the probe when a break starts, when an ad starts and
after every refit. A failing probe raises one `adlayoutviolation` event on the session with the trigger and the result.
The probe is off by default.

## Regression matrix

The [Web ad matrix workflow](../process.md#continuous-integration) runs
`tools/site/scripts/ad-matrix.browser.test.mjs`, which plays the built engine and the real IMA SDK behind
`<lux-player>`. Playwright answers the ad tag from a fixture, so no scenario depends on a live ad server.

| Scenario | What it proves |
|---|---|
| Skip | Skip is offered only after the skip offset, a real click on it ends the break, and the content plays |
| Learn more | A real click opens the landing page, the break stays usable, and the content resumes |
| Fullscreen | A break that starts in fullscreen fills it, can be skipped, and leaving fullscreen keeps the content playing |
| Keyboard | Play and Skip work with the keyboard alone: focus moves to Skip, `Escape` does not skip and focus returns |
| Remote | On the TV layout the up arrow brings focus back to Skip and Enter presses it |
| Shortcut | `k` during a break does not start the content |
| Breaks | A mid-roll and a post-roll hold the content, and the content ends after the post-roll |
| Pod | Hit-test sampling finds nothing over the ad at the first, middle and last position of a pod, before and after Skip is offered |
| Resize | A narrower viewport, the old viewport, fullscreen and inline each resize the ad within one frame of the player |
| OMID | A verification script run by IMA reads the access mode `limited` by default, and `full` when the setting asks for it |
| Canary | An invisible overlay is reported, and a painted one takes the click, so the matrix cannot miss a masked ad |

The desktop Safari job in the [Web MSE conformance workflow](../process.md#continuous-integration)
also checks IMA Skip and the canary using Safari WebDriver and a locally served MP4 creative.
An inline VMAP schedule checks that content holds during a mid-roll, resumes afterwards, and stays ended after the
post-roll, with the ad container clear in both breaks.
It sends the click from the page viewport so the canary can intercept it. After the canary is
removed, a second click ends the break and content playback resumes. The job saves a screenshot
with the conformance traces if the check fails.

The desktop suite also starts a pre-roll with the keyboard and tries to tab from Skip to the IMA click-through.
If focus reaches the click-through, Enter must open the landing page, request the click-tracking beacon and emit
`adclick` while the content stays paused. The test then uses the keyboard to skip. If the SDK supplies only a
pointer target, the test reports the limitation in the run log and still verifies keyboard Skip.

The same file also checks the loader against the real SDK in the desktop profile: the settings above reach
`google.ima.settings` and change on the next load, the Skip control follows the browser language and `ads.ima.locale`,
a blocked or silent SDK gives one `aderror` and the content starts, and tearing a break down leaves no SDK frame.
It follows `addEventListener` and `removeEventListener` in the page to check that destroying the session leaves no
listener of the adapter anywhere and no listener of the SDK on the player, that further sources add no lasting SDK
listener to the page, and that the ad answer for a replaced source is dropped. Handler properties such as `onmessage`
and listeners inside the SDK's own frames are outside that check.

It also compares each sample tag with a golden recording in `tools/site/scripts/ad-matrix-golden.json`, in every
profile of the browser:

| Sample tag | What is recorded |
|---|---|
| Skippable pre-roll | The break is offered for skipping, skipped and closed |
| Linear pre-roll | The pre-roll plays through its quartiles to completion |
| VMAP | The three cue points, then a pre-roll, a mid-roll and a post-roll |
| Wrapper | A wrapper redirects to an inline ad, which plays through; the impression, start and completion beacons of both |
| Pod | Three ads play through in one break, with their positions in the pod and each ad's beacons |
| Empty response | One `aderror` and no break |

A recording holds the ordered Lux events, with break, ad and pod position, and the number of requests for the ad tag and
for each tracking beacon. Every beacon is counted once. IMA fires its own beacons, so a second request for one would mean
that Lux code had sent it too. A skipped ad's recording leaves out quartiles, which depend on when the viewer presses
Skip. A further test checks that content resumes after a mid-roll at the position it had before the break and, where the
content has a second audio track, with the track the viewer chose.

When an IMA SDK release or a change to the provider alters a sequence, the failed comparison prints both. Check the new
order against the [event table](../guides/ima-ads-web.md#events) before you edit the recording.

Chromium, Chrome and Edge play VP9 and Opus content with WebM ads; Firefox does the same. WebKit plays H.264 content
with MP4 ads. The desktop profile runs everywhere, Chromium and Chrome add Android phone emulation, and WebKit adds
iPhone emulation. Set `LUX_AD_MATRIX_CANARY=1` to mask the ad in the scenarios, which must fail the run, and
`LUX_AD_MATRIX_LIVE=1` to run [Google's sample tags](https://developers.google.com/interactive-media-ads/docs/sdks/html5/client-side/tags)
instead of the fixtures, as the nightly run does. To run one browser after building
`wasm-release`:

```sh
cd tools/site
LUX_TEST_WASM_BINDINGS=1 LUX_BROWSER=chromium node --test scripts/ad-matrix.browser.test.mjs
```

The live run plays these sample tags in every profile, and each must give no `aderror`:

| Sample tag | What is asserted |
|---|---|
| Single skippable inline | The pre-roll is skipped and the content plays |
| Single inline linear | The pre-roll plays through and the content plays |
| Single redirect linear (wrapper) | The pre-roll behind the redirect plays through and the content plays |
| VMAP pre-roll, mid-roll pod of three and post-roll | Each of the three breaks starts and ends, one of them holds more than one ad, the content plays after the first two and has ended before the last |

The VMAP tag puts its mid-roll at 15 seconds, so that run plays a 20 second clip, made by
`test/fixtures/web/ad_content/generate.sh`, in place of the shorter fixtures.

The iPhone profile is emulation, not evidence about an iPhone. With `ads.ima.custom_playback.enabled` on, IMA raises
`Illegal constructor` inside its own script there and the content element keeps playing during the break, so that path
has no passing evidence yet ([#174](https://github.com/LuisAhumadaMartens/Lux/issues/174)).

Chrome and Edge send a click to IMA's frame past an overlay that paints nothing, so for an invisible overlay the
layering probe, not the click, is what fails the run.

The matrix sets aside an error only when its top stack frame is in the IMA SDK, and logs it. Each run writes one JSON
report per browser, which the [compatibility matrix](../../tools/compatibility/README.md) can take as evidence.

## Not covered yet

This matrix has no desktop rows. The
[desktop window cases](desktop-ui.md#ad-scenarios) run its scenarios against the built-in
provider, apart from VMAP scheduling, which the desktop window lacks. Real devices wait for D-22.

The golden recordings do not cover Safari itself. IMA does not run on the WebCodecs path, so there is no sequence for
it ([ADR-0075](../adr/0075-create-the-web-ima-provider-from-one-attach-call-after-the-output-commits.md)). Restoring
the MSE source after IMA has used the content element matters only with `ads.ima.custom_playback.enabled` on, and is
not covered. The matrix samples hit tests and reads the access mode in Playwright builds, Chrome and Edge against
fixture tags, and the run against Google's live sample tags clicks only Skip. The sample-tag clicks in mobile
emulation and the check that the access mode reaches a live request URL need hosted browser runs against IMA itself
([#175](https://github.com/LuisAhumadaMartens/Lux/issues/175)).

Both iPhone custom-playback modes need a physical device, because emulation has neither Safari's element behaviour nor
its safe areas. Run this checklist for an iPhone in Safari with `ads.ima.custom_playback.enabled` off and then on:

1. Open a page with `<lux-player>` and an ad tag, and tap Play.
2. During the ad, tap the fullscreen control. The player covers the whole screen, the ad stays visible, and nothing of the
   ad or the band sits under the notch, the Dynamic Island or the home indicator.
3. Rotate to landscape and back. The ad and its band follow the new safe area without a jump.
4. Tap Skip or Learn more when the ad offers them, then leave fullscreen. The break continues or ends as the ad decides.
5. Note the iOS and Safari versions and whether the ad played inside the content element, then repeat once with Low Power
   Mode on.
