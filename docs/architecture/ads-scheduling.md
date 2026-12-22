# Ad scheduling

`umbra::ads` owns the client-side ad break schedule. Providers supply pods and
report playback progress; the manager owns pause, content snapshots, track
restoration, snapback and the deferred content `ended` notification. It uses a
content controller so provider adapters do not duplicate those decisions.

Break offsets resolve against the finite content duration. Start and end
offsets represent pre-roll and post-roll; absolute offsets are seconds and
percentage offsets range from 0 through 100. Cue points are available as
resolved content times for seek-bar markers. VMAP accepts `start`, `end`,
`hh:mm:ss.mmm`, percentages and positional `#n` offsets. Positional breaks are
honoured only when the VMAP has no timed offsets; because this scheduler
requires content times, positional ordinals are spaced proportionally over the
finite content duration. `repeatAfter` expands a linear break up to the content
duration. Non-linear and invalid breaks are omitted; invalid breaks are
returned as parser errors. Other valid breaks remain in the schedule. A VAST
document without a VMAP root
becomes one pre-roll. Inline VAST is parsed by the VAST parser, while AdTagURI
metadata is retained for the provider.

Break sources are requested once when the content clock enters the configured
`ads.prefetch_lead_ms` window. The default lead is 5000 ms and the allowed range
is 0–60000 ms. The settings integration supplies this value through
`AdManagerOptions::prefetch_lead`. Tracking URIs for `breakStart`, `breakEnd` and `error` are sent
through the manager's tracking callback in lifecycle order.

The `ads.seek.play_skipped_breaks` setting selects `last`, `all` or `none` for
breaks crossed by a forward seek. Crossed breaks not selected by the policy are
marked played so playback does not unexpectedly return to them. Completed
breaks are not replayed unless the manager is configured to replay played
breaks.

Breaks carry the HLS interstitial restrictions. `restrict_jump` marks a break
that a seek cannot pass without playing it: `Seek()` queues every unplayed
crossed `restrict_jump` break in schedule order, in addition to the break the
seek policy selects, even under `none`, and then continues at the target.
`restrict_skip` blocks forward seeks and playback rates above 1 while the break
plays: `Seek()` returns `accepted = false` and `AllowRate()` returns false, and
both report an `AdRestrictionEvent` through `AdManagerOptions::on_restriction`
so a renderer can disable the matching controls. Backward seeks and rates up
to 1 remain allowed, and the restriction ends with the break. DASH `noJump`
has no parser yet, so only HLS interstitials set these flags.

`Markers()` returns one `AdMarker` per break for the seek bar. A break with
`timeline_occupies = kRange` and a known duration draws a range; otherwise it
draws a point. `timeline_style` selects the highlight or primary emphasis.

Provider preparation, start and progress failures, as well as provider timeouts,
emit an ad error and finish the break. The manager resumes the saved content
position and selected tracks. Ad failures do not enter the content media-error
path. An empty pod is treated as a completed break.

The scheduler passes the break and zero-based pod index to `StartScheduledAd`.
Existing providers can keep implementing `Start` and keep their fixed
per-creative deadline. The built-in provider accepts an ad-only start for a
unique match. If several scheduled entries share the ID, the caller must pass
the break and index to identify the creative.

Desktop playback opts into the media-progress watchdog through `AdvanceMedia`.
Each poll returns the playback result, media time and pause state together.
The existing `Advance` result keeps its original four fields. Each tick polls
the creative before checking expiry. Forward media progress or an explicit resume
renews the timeout, and an explicit pause suspends it. Rebuild C++ applications
and provider libraries against the updated headers when upgrading. The new
virtual methods change the binary interface.

## Interstitial asset lists

An `X-ASSET-LIST` date-range attribute names a JSON document that lists the
assets of one interstitial. `ParseInterstitialAssetList` reads it as
specified in Appendix D of the HLS draft. The document must be a JSON object
with an `ASSETS` array; a missing or duplicated `ASSETS` key, malformed JSON,
trailing data, nesting deeper than 16 levels or a document above 1 MiB is an
`InvalidArgument` error, and the caller cancels the break with a resume offset
of 0. An empty array is valid: the break plays nothing and applies its resume
offset.

Each asset needs an absolute `http` or `https` `URI` and a non-negative
`DURATION` in seconds of at most seven days. Durations are decimal numbers
and are converted to microseconds with half-up rounding without floating-point
parsing. An entry that breaks these rules is skipped and recorded in
`InterstitialAssetList::warnings`; the other entries still play. The parser
keeps at most 64 assets. Unknown members are ignored at every level.

The optional `SKIP-CONTROL` object carries `OFFSET`, `DURATION` and `LABEL-ID`.
`ResolveSkipControl` merges it over the `X-SKIP-CONTROL-*` attributes of the
date range, field by field, so a list can override only the offset.

`AddInterstitialQuery` adds `_HLS_interstitial_id` (the date-range ID),
`_HLS_primary_id` (the primary session ID) and `_HLS_start_offset` (seconds,
millisecond precision) to a request URI. It keeps an existing query and
fragment, percent-encodes the values and never overrides a parameter the URI
already carries. Empty values are omitted. The same function builds the
requests for the list and for each asset in it.

`ads.interstitials.asset_list_timeout_ms` bounds the request for the list. The
default is 5000 ms and the range is 1000–30000 ms. The fetch and the player
integration are not part of the parser; the next section describes the break
session that drives them.

## Interstitial playback

`InterstitialSession` plays one scheduled interstitial. It holds no pipeline
and does no input or output: the player feeds it the clock, the asset list
response, asset progress, asset ends and failures, and the viewer's skip, and
it returns `InterstitialEvent` values that say what to fetch, what to play and
where to resume. The player owns the fetch, the decoder switch and the
transition, so the same session serves every platform.

A break with `X-ASSET-URI` plays that one asset. A break with `X-ASSET-LIST`
first asks for the list, with the query parameters described earlier and with
`_HLS_start_offset` when the viewer joins part way through, then plays the
assets in order. A join offset skips whole assets and starts the next one at
the remaining offset. When each asset starts, the session also names the next
one so the player can preload it.

Errors follow §D.5. A failed or timed-out asset list, a failed single asset or
a break without exactly one asset source is cancelled and resumes at the
break's start, a resume offset of 0. A failed asset inside a list is skipped
and the next one plays. When the elapsed break time reaches `X-PLAYOUT-LIMIT`
the break ends. A break that ends normally, by its limit or by a skip resumes
at the scheduled resume point.

The skip control is shown once the elapsed break time reaches its offset and
hidden when its duration has passed; the events carry the label ID. A skip is
only accepted while the control is shown. Every event carries the selected
audio and text languages, and the player passes them on to the next break, so
a choice made during one break holds for the ones after it.
`InterstitialForSeek` returns the break whose range covers a seek target, so
the player can replay it from the start.

`ads.interstitials.strategy` chooses how assets reach the output. `in_place`,
the default, appends the assets to the primary pipeline, as ADR-0048 chose
first. `second_pipeline` plays them on a separate pipeline and is used only
where the platform reports more than one concurrent decoder; elsewhere the
session falls back to `in_place`. The setting applies at the next load.

[Interstitial splicing](interstitial-splice.md) describes how assets reach the
output in place: `InterstitialSplicer` wraps the primary source, holds it at
each cut, rebases the asset samples and the primary samples after the break and
reports the break boundaries.

Snapping with `X-SNAP` and the `X-RESTRICT` rules wait for the snap
primitives of #249. The player does not yet drive the session and the splicer
from the manifest's date ranges, so the asset list fetch, the fixture streams,
the frame-capture checks for black frames and the API conformance cases remain
open.

## SCTE-35 signals in DASH

DASH carries SCTE-35 splice signals in `EventStream` elements and in `emsg` boxes. `umbra/manifest/scte35.h`
reads them into one list of ad breaks, so providers see the same `AdBreak` records as for HLS date ranges.

| Carriage | Scheme | Payload |
|----------|--------|---------|
| `EventStream` | `urn:scte:scte35:2014:xml+bin` | `Signal/Binary` holding a base64 `splice_info_section` |
| `EventStream` | `urn:scte:scte35:2013:xml` | `SpliceInfoSection`, alone or inside `Signal`, with `SpliceInsert` or `SegmentationDescriptor` attributes |
| `EventStream` | `urn:scte:scte35:2013:bin` | the base64 `splice_info_section` as event text |
| `emsg` | `urn:scte:scte35:2013:bin` | the binary `splice_info_section` |

`ParseScte35Section` checks the table identifier, the section length, the protocol version and the CRC-32, then
reads `splice_insert` commands and the segmentation descriptors of `time_signal` commands. Encrypted sections and
commands of unbounded length are rejected. Other commands carry no break and yield no signal.

A signal is one of three kinds:

- A break start: a `splice_insert` with `out_of_network_indicator` set, or a segmentation descriptor of type
  0x22, 0x30, 0x32, 0x34, 0x36, 0x38, 0x3A or 0x44. The break duration or segmentation duration is kept in
  90 kHz ticks converted to microseconds.
- A break end: a `splice_insert` without the indicator, or the matching end types 0x23, 0x31, 0x33, 0x35, 0x37,
  0x39, 0x3B and 0x45.
- A cancel: `splice_event_cancel_indicator` or `segmentation_event_cancel_indicator`.

The splice time inside the message is not used. The DASH timeline already places the event, so the start of the
break is the `EventStream` `presentationTime` (with the stream offset and Period start applied) or the `emsg`
presentation time. `AdBreaksFromScte35` turns the signals into breaks:

- The identifier is `scte35-<event id>`. A repeated start with the same identifier is dropped, which is the usual
  case when a live stream repeats the message in every segment.
- The duration is the event duration when the event carries one, otherwise the signal duration.
- A start without a duration stays open until an end signal. The end closes the open break with the same event
  identifier, or the latest open break that started before it. An end with no open break is ignored.
- A cancel removes the break with that identifier.

A payload that fails to parse is skipped and the manifest is still accepted, so a stream with broken ad signalling
plays its content. Events whose scheme is not an SCTE-35 scheme keep their earlier behaviour of becoming plain
breaks with the event identifier. The `scte35_fuzzer` target covers the binary parser and the pairing, and the
DASH MPD fuzzer corpus holds an MPD with both XML schemes.

livesim2 is the reference for these signals. The fixtures `livesim2-scte35-insert-xml.mpd`,
`livesim2-scte35-timesignal-xml.mpd` and `livesim2-scte35-timesignal-bin.mpd` were captured from it unchanged at a
fixed wall-clock time, with the options `scte35_30:15,90:20;mpd=xml;emsg=0;slate=0` and
`scte35_30:15;cmd=timesignal;seg=break,po;mpd=<form>;emsg=0;slate=0`. The two `.emsg` fixtures are the start and end
`emsg` boxes, copied byte for byte from video segments 11 and 18 of the in-band time signal stream. A nested break and
placement opportunity yield one break for each segmentation event, both starting at the same time. Wiring `emsg` boxes from the demuxer into the player is
not part of this change. The next section covers the Alternative MPD Replace event and the callback beacons.

## Alternative MPD Replace in DASH

Server-guided ad insertion in DASH uses the Alternative MPD Replace event from DASH 6th edition. An `EventStream`
with the scheme `urn:mpeg:dash:event:alternativeMPD:replace:2025` marks each break, and its `ReplacePresentation`
element names the ad MPD to fetch. The parser turns each event into a break that carries `alternative_mpd`:

- `uri`, resolved against the MPD base.
- `earliestResolutionTimeOffset`, `maxDuration` and `returnOffset` in the stream timescale, and `skipAfter` as an
  `xs:duration`. An invalid value, such as a negative tick count, leaves the break without an ad URI and records
  `invalid <name>` in `unsupported`, so the scheduler skips the break with a warning and the content plays.
- `executeOnce` and `clip`, with `clip` defaulting to true.
- The `RequestParam` of the event stream, which adds a query to the requests it names. With no
  `includeInRequests`, it applies to segment requests only.
- Attributes and child elements that Lux does not act on, such as `noJump` and `startWithOffset`, kept by name in
  `unsupported` so callers can report them.

`ExpandDashQueryTemplate` fills the query template as Annex I of the standard describes. `$querypart$` copies the
query of the main MPD URL, `$query:name$` copies one parameter, `$$` is a dollar sign, and the
`urn:mpeg:dash:state` identifiers ask the caller for `execution-delta` (seconds from the break start), `expected-
duration` (seconds left, or -1 when unknown) and `execution-count`. The session asks for these values for its own
break only, so the parameters of other breaks stay empty.

The ad server answers with a list MPD (`type="list"`). `ParseDashListMpd` reads each Period with an `ImportedMPD`,
its duration and `earliestResolutionTimeOffset`, and the callback events of that Period. A Period without an
`ImportedMPD` is skipped with a warning. `InterstitialAssetListFromDashList` turns the list into the asset list the
break session already plays, so the HLS and DASH breaks share one state machine:

- `ScheduleAlternativeMpdBreaks` places each break, starts a break the viewer joined part way through at the join,
  honours `executeOnce` and resumes at `returnOffset`, the event end or `maxDuration`, in that order.
- The session requests the list MPD with the expanded query, starts at the execution delta and limits playback to
  `maxDuration`, clipped to the event duration when `clip` is true. A `skipAfter` value shows the skip control.
- A failed list request cancels the break and the main content plays on.

Events with the scheme `urn:mpeg:dash:event:callback:2015` are beacons. Their text is a URL, and
`DashCallbackTracker` returns each one once when playback passes its time, with the `callback` request parameters
added. A seek backwards makes them due again.

The `ads.dash.alternative_mpd.enabled` setting turns scheduling of these breaks off. The livesim2 SGAI stream is the
reference: the fixtures `livesim2-sgai.mpd` and `livesim2-sgai-list.mpd` were captured from it unchanged, including
its 1970 availability start time. Wiring the session into the player and Alternative MPD Insert are left for later
changes.

The scheduler is deterministic: callers pass media-clock times into content
notifications and `Tick()`. No wall clock or platform header is used.

Stream-time and content-time mapping for stitched and server-guided breaks is described in
[Ad timeline](ad-timeline.md).
