# 0108 — Select ordered content sources within one load

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Issue:** [#2840](https://github.com/LuisAhumadaMartens/Lux/issues/2840)

## Context

An app may offer the same programme as AV1 and H.264 in separate files. The maintainer wants the first playable
version and an explanation if every version fails. The single URL in ADR-0023 cannot express that preference.
Calling `set_src` in an error listener starts a new load. By that time the first error is public and the pending
play may already have failed. A new load also clears the requested start position and the ad schedule.
[Playback state machine](../architecture/playback-state-machine.md#events).

## Decision

Amend the resource selection part of [ADR-0023](0023-public-api-surface-and-media-error.md). Umbra owns the
ordered list for both its sample pipeline and the platform URL player. The app offers equivalent content at the
same content times. Selection inside a file and rendition selection inside a manifest still run for that candidate.
Implement the following contract after this record is accepted.

### Source configuration

| C++ member in `umbra::player` | Effect |
|---|---|
| `SourceCandidate` | An owning value with `std::string src` and `std::optional<std::string> type`. The type is a MIME type with optional codecs. An absent or empty type requests inspection. |
| `Player::SetSources(std::vector<SourceCandidate>)` | Replace the configured list. The next load snapshots it. An app can prepare a replacement list during playback. |
| `Player::Load()` | Use the explicit `src` if present, including an explicitly empty string. Otherwise select from the snapshot in order. An empty list with no explicit source uses the existing empty-load behaviour. |
| `Player::RemoveSrc()` | Remove an explicit source and run the load algorithm against the configured list. A call with no explicit source has no effect. |
| `Player::current_src() const` | Return the selected content URL as a `const std::string&`. Copy it to retain the value across selection or a new load. |

The existing `set_src` starts a load immediately and `src()` reads the explicit source. With only candidates
configured, `src()` reads as empty throughout playback. Each load clears `current_src`, then sets it when it
selects a URL for opening, including an offer URL or a deferred open under `preload=none`. Skipped entries
never set it. At exhaustion it retains the last attempted URL, or the empty string if every entry was skipped.
The value can name an attempt before its metadata is usable. A client-side creative plays on behalf of the
content and leaves this value alone.

Add three owner-thread calls following the [C ABI](0038-sdk-bindings-through-a-public-c-abi.md):

```c
lux_status lux_player_set_sources(lux_handle player,
                                  const lux_source_candidate* candidates, size_t count,
                                  const char* text, size_t text_size);
lux_status lux_player_remove_source(lux_handle player);
lux_status lux_player_get_current_source(lux_handle player, char* url, size_t* url_size);
```

A `lux_source_candidate` contains three `uint32_t` fields in order: `struct_size`, `src_size` and `type_size`.
The UTF-8 byte buffer holds each URL followed by its type, in record order, without terminators. A zero type
length omits the hint. Use the extensible-record stride convention of `lux_player_set_stitched_ad_breaks`.
Check the handle, owner, array stride and byte lengths before replacing any state. Reject a short record, mixed
strides, arithmetic overflow, a missing buffer with a positive length, or unconsumed bytes. Copy the values
before returning. A null array and buffer with zero lengths clears the configuration. The getter follows the
length query and copy convention of `lux_player_get_source`. Selection failures arrive through the player.

### Candidate lifetime and errors

1. Start normal resource selection once. Visit each entry at most once within each offer or clean-content pass.
   Skip an empty or invalid URL, or a declared type known to be unplayable, before opening a reader, issuing
   an HTTP request or creating a URL
   player. Use the same type and decoder evidence as `CanPlayType`. An unprobed decoder or a failed capability
   query is inconclusive. HLS and DASH MIME types identify manifests whose renditions need inspection. The
   progressive-container table alone cannot decide those cases.
2. Try each eligible entry through the existing path selection, open and decoder checks. A failure to open this
   resource, or `LUX-4001` when its video cannot be decoded, advances to the next entry. A playable audio track
   in that video does not make the resource usable. Policy refusals, licence failures, cancellation and internal
   engine faults retain their own handling.
3. Commit when the output has accepted the content streams and the machine can publish `HAVE_METADATA`.
   The URL-player path uses the corresponding usable media description from the port. Merely choosing a route
   or creating a URL player cannot commit a candidate. Make this decision before exposing the candidate's
   tracks, duration, ad model or metadata. Once committed, a decode or network failure follows the usual
   recovery rules even if the app has paused, has yet to press play or later seeks. This keeps the timeline
   and track identities stable once the app can use them.
4. On an eligible failure before commitment, close the attempted output and source. Invalidate their callbacks,
   queued candidate events and timed metadata. Post the next selection on the control sequence, checking both
   the load and attempt generations. A callback may run inline, replace the load or destroy the player. Carry
   the original pending plays, pause state, preload hint and requested start position across attempts. Emit
   one `loadstart` for the load. Intermediate failures neither publish a player error nor reject a pending play.
5. At exhaustion publish one terminal error and settle pending plays by the existing failed-open rules. Preserve
   the last attempted resource's catalogue detail and HTTP status, even if later entries were skipped. With only
   skipped entries, report the last skip reason using `NetworkUrlInvalid` for an invalid URL or `CodecUnsupported`
   for a refused type. Use the existing error context redaction. This final player error is an intentional Lux
   behaviour for a finite list. HTML can wait for another source child after all its current children fail.

With `preload=none`, type checks and URL resolution can run before opening. The existing play, autoplay and
preload transitions resume the pending attempt. Until then, issue no media requests and publish no output or
ad commitment. Apply a pending seek once against the winning content timeline.

### Ad offers and output selection

The load snapshots its ordinary sources and consumes the offer list under
[ADR-0086](0086-commit-one-ad-model-per-load-from-explicit-offers.md). Ordinary sources are the explicit `src`,
when present, or the ordered snapshot otherwise. Offer order takes precedence over ordinary source order.

- A URL-bearing offer tries its own URL and type. If the model is unavailable for that attempt, record the
  refusal and advance to the next offer. If the URL itself fails to open or its media cannot play, follow the
  media recovery ladder in [ADR-0018](0018-error-model-and-recovery.md). An exhausted recovery ends the load
  with that media error under either ad policy. A refused type hint for the offer URL is also a media failure.
- An offer with an empty URL uses the ordinary sources in order. Advance within that offer after an eligible
  media failure or a refusal of its model on that candidate. If the sources run out after a media failure,
  report the last media error. If every candidate was skipped by type or URL, report the ordinary selection
  error. Advance to the next offer when the eligible candidates all refused the model. Record one abandonment
  for the offer with the first model refusal in source order. A disabled offer is skipped before source selection.
- When model refusals or disabled models exhaust the offers, `play_content` starts an ordinary-source pass with
  model `none`. Use the original explicit `src` or list, with ordinary source fallback and ads suppressed.
  `fail` ends with `AdModelUnavailable` before opening any clean fallback. Without offers, ordinary selection
  applies and the first-signal and unsupported-model rules of ADR-0086 govern the attempt's ad choice.

An attempt fixes its playback path and output choice locally. Keep ADR-0086's support check at its original
point. On the pipeline, decide whether the model is supported after choosing the output mode under
[ADR-0061](0061-commit-one-output-mode-per-load-and-filter-every-rendition-against-it.md) and before requesting
the first media segment. On the URL path, decide before creating the URL player and use that choice for
`present_interstitials`. Keep the URL player paused until source commitment and hold its ad reports within the
attempt. Those decisions govern the attempted output for its lifetime.

When usable metadata commits the source, install the winning output and any provisional ad choice together
before publishing their events or `loadedmetadata`. The public output and ad getters, `outputcommitted`, ad
decision event and statistics describe that winner. A load without offers or a signal still reports the default
uncommitted ad state. A first signal after the attempt chooses its output and before usable metadata follows ADR-0086
against that attempt's output. Its decision is provisional until the attempt wins. A first signal after usable
metadata follows ADR-0086 on the committed output. Start ad providers and activate breaks only after source
commitment, with pre-roll still ahead of content playback.

A discarded attempt drops its output, provisional ad choice, manifest breaks, derived mappings and pending
reports. Keep caller-supplied startup signals in arrival order for the load and evaluate them against the next
attempt. Any callback from an abandoned source or output must be discarded before it can report a decision
or start a break. After source commitment, the winner's output stays fixed under ADR-0061 and a failed break
or media error cannot restart either list.

### Web and SDK delivery

Deliver the C++ and C calls with the engine, then expose `setSources`, `removeSource` and read-only `currentSrc`
in the M4 TypeScript SDK. The custom element takes its direct HTML `source` children in document order, using
each child's base URI for relative URLs. A present `src` attribute wins. Collect parser-inserted children before
initial selection, including when the player attaches before the children arrive. An element attached to an
already configured player with no source markup preserves that player's configuration.

Read the children again on an explicit element `load()` or when removing its explicit source. Appending the
first source to an empty element can start selection. Editing children during an active load affects the next
snapshot. This finite-list contract covers `src` and `type`. HTML's live child pointer, media queries and
per-child error events would require a larger DOM contract. The internal output video's source children used
for AirPlay are separate from the application's list.

Expose the same value type and operations through Kotlin in the M6 SDK and Swift in the M7 SDK. Each wrapper
copies the list through the C ABI and shares the engine's decision. Until its wrapper ships, record the gap in
that SDK's coverage table. The conformance table changes to implemented when the public member and its tests land.

## Alternatives and consequences

A loop in each SDK would duplicate the decision and reset playback between attempts. Selecting only in the
source resolver would omit URL-player opens and decoder failures. Keeping the choice in Umbra requires two
lifetimes inside one load, but gives both playback paths and every SDK the same error and event ordering.

Verify the first candidate succeeding, a refused AV1 declaration with zero requests, a genuine open or
`LUX-4001` failure followed by H.264 playback, and exhaustion with one error carrying the cause. Exercise both
paths, a late callback from a discarded attempt, a new load during retry, deferred open, initial seek, ad signals
and a failure after commitment. In the browser, play an H.264 fixture through the real `<lux-player>` with AV1
denied. Observe the request log, advancing media time, `src`, `currentSrc`, pending play and the error events.

Exercise an explicit HLS `server_guided` offer and ordinary progressive sources, with no explicit `src`:

| Attempt outcome | Expected result |
|---|---|
| HLS offer is supported and reaches usable metadata on the URL path | The URL player is created with `present_interstitials` on. `currentSrc` names the HLS URL during the attempt. The winning output and `offered` decision become observable with usable metadata. The progressive URLs receive no requests. |
| HLS manifest opens on the pipeline, but its output cannot present the offer, under `play_content` | The HLS attempt requests no media segment. Skip a progressive entry by type and play the next one. Only the winning output and one `none` / `unsupported` decision become observable, with the offer's refusal recorded. No abandoned break activates. |
| The same model refusal under `fail` | Report `AdModelUnavailable`. No progressive request, output event or ad commitment occurs. |
| The HLS offer URL returns a terminal 404 under `play_content` | Report the media open error with its HTTP status. No progressive request, output event or ad commitment occurs. |

Also test a URL-less offer whose first ordinary source passes the early ad check and fails before metadata.
The next source uses the same offer. Only that source's output and one ad decision are published. In a separate
case, deliver a stale output callback from the failed source after the winner commits and verify it is ignored.
Offer only disabled models to exercise the unsupported-model policy without opening an offer URL. In a load
without offers, submit a first ad signal after an attempt chooses its output. Discard that attempt and verify
the signal is evaluated again on the winner, with a single public decision.

Chromium and WebKit both played the H.264 fixture from the first eligible child in a native video element.
An unsupported declared type produced zero requests for that child. A 404 on the first URL led to a request for
the second and one `loadstart` overall. A present `src` won over both children, and `preload=none` issued zero
requests before the hint changed. With two 404s both browsers reported errors on the children and left
`video.error` empty. These observations provide a comparison for the Lux element tests.
[HTML resource selection algorithm](https://html.spec.whatwg.org/multipage/media.html#concept-media-load-algorithm).
