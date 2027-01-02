# VAST parser and wrapper resolution

`umbra::ads` parses a VAST response into its own value types. The types retain
the ad id, sequence and ad type; inline media files and mezzanine files;
universal ad ids; verification resources; tracking and click URLs; and raw XML
for extension elements. The `sequence` value remains on each ad so the AdManager
can form pods without making this parser depend on the ad-break model.

The parser accepts VAST 4.x and compatible 2.0 and 3.0 responses. It does not
load a schema or another XML library. It rejects DTD declarations, unsupported
entity references, malformed XML, input over the configured byte limit,
elements deeper than the configured nesting limit and documents over the
configured element count. XML external resources are never resolved.

A creative may carry several `UniversalAdId` elements, one for each registry
that identifies it. The parser keeps all of them, in document order, on the ad.

`ResolveVastWrappers` accepts a fetch callback. The callback receives the
wrapper URI and its timeout budget; the resolver applies the response-size and
depth limits, detects repeated wrapper URIs, and merges impression, error,
tracking, click, verification and extension data into the inline ad. A failed
fetch maps to VAST error 301, a depth overrun to 302 and a response with no ads
to 303. The caller supplies the fetch callback so the provider integration can
use the platform HTTP stack and the AdManager lifecycle.

Verification tracking URLs are read from `Verification/TrackingEvents` and
only `verificationNotExecuted` events are retained. The tracking session sends
them once on ad start with `[REASON]` set to 2, because the built-in path does
not execute verification resources. Wrapper verification events are included
after resolution. Desktop playback sends start and impression beacons once the
creative playhead advances.

The settings schema defines the wrapper depth, request timeout and response
size. Their defaults are five wrappers, 5000 ms and 1 MiB. The parser and
resolver accept explicit options so tests can exercise limits without changing
global settings.

`ExpandVastMacros` substitutes bracketed names from an explicit value map.
Unknown and incomplete tokens remain unchanged, so callers can expand only the
macros they have values for without damaging a URL.

## IAB sample corpus

Every VAST 4.0, 4.1 and 4.2 response in the
[IAB VAST samples](https://github.com/InteractiveAdvertisingBureau/VAST_Samples)
is parsed and compared with a golden model. The samples carry no redistribution
licence, so Lux does not contain them.
`test/umbra/ads/fixtures/iab_vast/corpus.json` pins one commit of the sample
repository, the SHA-256 of each file and the model expected from it. In the
model, specification vocabulary such as event names, MIME types and durations
is readable. Every other string, such as a URL or an identifier, is replaced by
the first 16 hexadecimal digits of its SHA-256.

The `IAB VAST corpus` workflow runs the comparison when the parser or its
goldens change, and once a week. To run it locally:

```sh
cmake --build --preset debug --target umbra_ads_vast_model_dump
python3 tools/conformance/vast_corpus.py fetch --samples /tmp/iab-vast
python3 tools/conformance/vast_corpus.py check --samples /tmp/iab-vast \
  --dump build/debug/test/umbra/ads/umbra_ads_vast_model_dump
```

After an intended model change, or after moving the pinned commit and its
digests, replace `check` with `record` and review the difference.

The models cover what the parser retains: linear creatives, media and mezzanine
files, universal ad ids, verification resources, tracking and click URLs, and
extensions. Companion and non-linear creatives, icons, closed caption files,
interactive creative files and viewable impressions are outside this parser.

## Linear media selection

Media files with malformed or unrepresentable numeric dimensions or bitrates
are excluded rather than passed to capability checks with truncated values.
Missing metadata retains its existing unknown-value behaviour.

The built-in selector skips mezzanine files, VPAID files, files with an unsupported delivery type, and MIME types that are not video or a supported streaming playlist. It queries the Penumbra capability provider for each remaining file and keeps only files marked supported and smooth. The ad media bitrate cap and estimated bandwidth are hard limits. Among eligible files, selection prefers the configured delivery, then the dimensions nearest the player viewport, then the highest bitrate. If no file remains, selection returns VAST error 403.

The VAST `bitrate` attribute is expressed in kilobits per second. Parsed media files store it in bits per second so selection can compare it with the capability query and bandwidth estimate. `ads.media.max_bitrate_kbps` converts to bits per second when the setting snapshot is read.

For inline schedules, creative duration and clock or percentage skip offsets
are converted to ad times. A percentage requires a valid creative duration.
The built-in provider reports skip availability at the offset and rejects early
skip requests. The desktop player supplies progress from the creative clock.
The window selects frames using the active decoder's presentation clock.
This lets it drain a final frame whose timestamp falls beyond the duration
declared by a playlist. Tracking stays bounded by the creative's media
duration, and the public content playhead stays fixed until the break ends.

## VMAP schedule parsing

The VMAP parser uses the same bounded XML reader. It converts linear breaks to
the scheduler model, retains inline VAST data and AdTagURI metadata, records
break tracking URIs and expands repeatAfter intervals. A malformed document is
rejected as a whole; a malformed individual break is recorded and skipped so
the remaining schedule remains usable. `ParseAdSchedule` recognises VMAP and
also wraps a single VAST response as one pre-roll.

## Desktop linear playback

On an ads-enabled desktop build, a host can pass an inline VAST response to
`DesktopWindow::PlayVast` on the player control sequence. The host chooses
when to start the break and supplies any error callback. The same call takes a
VMAP playlist: the window feeds the ad manager the content playhead, seeks and
the end of the content, publishes the breaks with
`Player::SetClientSideAdBreaks` and parses each break's inline VAST when the
break starts. A loaded source needs
a buffered restart point or a way to seek back to the current position. The
player also accepts a pre-roll before content metadata arrives. Each pod
position identifies one creative, including when several entries have the
same ad ID. The built-in provider checks the declaration against the desktop
decoder, viewport, media settings and current bandwidth estimate. HLS and
DASH candidates use the declared video codec for the decoder check and the
adaptive source path for playback. Media and beacon URLs use HTTP or HTTPS.

The viewport is the window's size in pixels. The window passes each change of it
to the ad session, so the next creative of a pod and the `[PLAYERSIZE]` macro use
the current size, after entering or leaving fullscreen as after any resize.

During the break, `current_ad_break()` identifies the active break and
`current_ad_break_time()` reports its elapsed media time across the pod.
The content source and track selection stay with the content state machine.
Requests to change the content audio or video track are refused while the
creative holds the output. The host can select a different track after the break.
The creative uses a private event queue. The player releases the active
decoder before the creative can acquire the output, and the desktop window
presents frames against the creative's clock. On skip, completion or ad error,
the player gives the output back to content at its saved position.

Continue pumping the window during a break. Skip counts down against media
progress and click tracking follows the active creative. Learn more opens
the click-through in the desktop host. When pause-on-click is enabled, the
host can call `DesktopWindow::ResumeAd` to resume the creative. A paused
creative keeps its inactivity budget until playback resumes. An unsupported
file reports VAST 403, a missing file reports 401 and a timeout reports 402.

`Player::Pause` and `Player::Play` hold and start the creative as well as
setting the content's paused state, so the pause control in the ad band, the
media keys and the host all pause what is on screen. The session compares
the creative's state with the provider's on every tick and reports the
difference through `PauseAd` or `ResumeAd`, which sends the pause and resume
beacons and moves the ad band between its paused and playing phases. The
content resumes after the break only when its paused state allows. When a
held creative is skipped, the next creative of the pod starts held.

Closing the window during a creative ends the session before the window
detaches. The creative releases the output and the content acquires it
while the window can still present. No error callback runs for the closed
break.
[ADR-0072](../adr/0072-hand-one-output-between-the-content-and-a-creative-state-machine.md)
records the handoff.
