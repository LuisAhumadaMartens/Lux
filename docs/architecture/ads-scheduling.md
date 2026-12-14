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
default is 5000 ms and the range is 1000–30000 ms. The fetch, the pipeline
strategy for playing the assets and the player integration are not part of the
parser; they follow the interstitial playback design.

The scheduler is deterministic: callers pass media-clock times into content
notifications and `Tick()`. No wall clock or platform header is used.

Stream-time and content-time mapping for stitched and server-guided breaks is described in
[Ad timeline](ad-timeline.md).
