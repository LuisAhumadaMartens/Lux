# HLS program date time skew

Last verified: 2026-12-13

[ADR-0046](../adr/0046-hold-live-latency-with-one-controller-and-a-narrow-catch-up-rate-band.md) measures HLS latency
against the playlist's live edge and treats `EXT-X-PROGRAM-DATE-TIME` (PDT) skew as a diagnostic only, until it is
shown to be reliable enough to drive catch-up. This note records a first measurement on public live streams and the
decision that follows from it (#370).

## Decision

PDT stays a diagnostic. The HLS catch-up controller (#219) keeps measuring latency against the playlist's live edge.

The tags themselves are trustworthy as a clock written by the packager: on every stream they were internally
consistent and identical across renditions. What they cannot give a controller is an absolute wall-clock position.
The offset between a stream's PDT clock and true UTC was not stable from stream to stream, and a client has no
trustworthy UTC to compare it with (see [Findings](#findings)). A controller steered by that difference would chase
an error it cannot observe.

PDT may drive catch-up only after all of the following hold on partner streams that Lux must play:

1. Every segment carries its own tag, or tags sit often enough that no span between tags exceeds one target duration.
2. The residual between PDT spacing and `EXTINF` spacing stays within 10 ms between tags, and any jump coincides with
   an `EXT-X-DISCONTINUITY`.
3. The offset between PDT and the time the segment becomes fetchable has a spread under 250 ms over at least an hour,
   measured against a UTC source that has its own error under 50 ms.
4. The device obtains UTC from a source better than an HTTP `Date` header (`live.clock_sync.source`, #218).

Until then the PDT skew is reported in statistics and logs, which is what the diagnostic is for.

## Method

- Five public live HLS streams that carry PDT were polled for 16 minutes in one run on 2026-12-13, from a Mac whose
  clock was within 2 ms of `time.apple.com` (`sntp`, uncertainty 14 ms).
- For each stream the lowest and the highest bitrate media playlists were fetched every two seconds, so each segment
  was first seen within about two seconds plus the request time of its publication. The raw playlists, with the
  request start and end times and the `Date` header, were kept for analysis. The tools were throwaway scripts and are
  not part of the repository.
- The *published latency* of a segment is the local time of the first response that listed it, minus the segment's
  PDT plus its duration. Segments already listed in the first response were excluded. Because of the polling interval
  each value is late by up to about two seconds, so the lower end of the spread is the informative part. The table
  also gives the minimum over each three-minute window and the slope fitted through those minima.
- Internal consistency compares the PDT difference between two tagged segments with the sum of the `EXTINF` values
  between them. Stability compares the PDT of one segment across polls. Rendition agreement compares the PDT of one
  media sequence number across the two playlists.

| Stream | Segments | Playlist window | Low latency |
|--------|----------|-----------------|-------------|
| Deutsche Welle, three streams (`dw102`, `dw103`, `dw104`) | 6 s | 30 minutes | no |
| Al Jazeera English (`aje`) | 6 s | 36 s | no |
| Mux test stream (`mux_ll`) | 2 s with parts | 20 s | yes |

No partner stream was available. Candidate Akamai, Apple, Red Bull, and Wowza test streams answered anonymous
requests with 403 or 404.

## Findings

| Stream | Rendition (bit/s) | Tagged segments | New segments | Published latency median (s) | Lower to upper bound of the middle 90 % (s) | Minimum of each three-minute window (s) |
|--------|-------------------|-----------------|--------------|------------------------------|----------------------------|-----------------------------------------|
| `aje` | 793450 | all | 146 | 1.37 | -0.31 to 4.61 | -0.43, -0.48, -0.37, -0.53, -0.50, -0.47 |
| `aje` | 6128079 | all | 147 | 2.20 | 0.70 to 5.28 | 0.70, 0.53, 0.75, 0.55, 0.51, 0.69 |
| `dw102` | 1061313 | all | 147 | 5.07 | 2.12 to 8.35 | 3.28, 1.47, 0.97, 1.51, 2.10, 5.01 |
| `dw102` | 6221313 | all | 147 | 5.32 | 2.36 to 8.30 | 2.39, 2.29, 2.00, 1.61, 1.82, 2.23 |
| `dw103` | 1061313 | all | 147 | 3.93 | 2.05 to 8.07 | 2.14, 1.51, 1.53, 1.99, 1.11, 2.37 |
| `dw103` | 6221313 | all | 148 | 4.55 | 2.21 to 7.79 | 3.00, 0.48, 1.82, 0.48, 1.51, 3.27 |
| `dw104` | 1061313 | all | 146 | 4.53 | 1.57 to 8.45 | 0.35, 1.43, 1.33, 2.40, 0.16, 1.55 |
| `dw104` | 6221313 | all | 146 | 4.79 | 1.99 to 7.97 | 0.58, 1.67, 1.55, 2.40, 0.89, 3.44 |
| `mux_ll` | 700700 | all | 440 | 3.55 | 2.51 to 4.62 | 2.41, 2.41, 2.36, 2.42, 2.44, 2.46 |
| `mux_ll` | 4712400 | all | 440 | 3.58 | 2.54 to 4.62 | 2.56, 2.45, 2.50, 2.44, 2.38, 2.47 |

1. **The tags are consistent.** Every segment of every playlist carried its own tag (over 400 000 segment
   observations). The spacing between tags matched the `EXTINF` sum exactly, no segment changed its PDT between
   polls, and the two renditions of a stream agreed to the millisecond on 2 000 media sequence numbers. No
   discontinuity, encoder reset or time jump occurred in the 16 minutes, so this run says nothing about how tags
   behave across one.
2. **The offset to the real time of publication is not constant between streams.** The minimum published latency
   is about 2.4 s for `mux_ll` and about 0.5 s for `aje`'s high rendition, but -0.5 s for its low rendition. A
   negative value means the tag claims a time after the moment the segment appeared, so the packager clock is
   ahead of the true time by at least that much, or the tag is not the segment's end. The same stream gives a
   1 s difference between renditions that carry identical tags, so the tag cannot be tied to when a rendition becomes
   fetchable.
3. **The offset moves within a stream.** The three-minute minima of the Deutsche Welle streams vary between 0.2 s
   and 5 s with no trend, which exceeds the polling error. `mux_ll`, whose publication follows the parts, stays
   within 0.2 s. Fitted slopes of the minima range from -25 to +122 ms per minute and are dominated by those steps,
   so 16 minutes cannot separate a drift from them.
4. **A client has no better clock.** The `Date` header has one-second resolution, and the median difference between
   the local clock and it was 0.44 to 0.51 s on four hosts, the value expected from truncation. On `aje` it was
   1.35 s with a maximum of 2.97 s, which is a cached response, not a clock error. A controller that takes the device
   clock on trust would also inherit every error of that clock on a TV or phone.

## Limits

- Five public streams from three origins, one 16-minute run. No partner stream, no discontinuities, no encoder reset,
  no hour-long run, so criteria 2 and 3 are untested.
- Polling every two seconds limits the resolution of the published latency to about two seconds. The conclusion
  rests on the spread between streams and renditions, which exceeds that.
- The measurement cannot separate the packager clock error from variation in how long a stream takes to publish a
  segment after its end. Both matter to a controller, and neither is observable at the client.

## Follow-up

Repeat the run on partner streams for at least an hour, ideally with a discontinuity, before reopening the decision.
Apply the four criteria to that run. The statistics already carry the PDT skew as a diagnostic, so no code change
follows from this note.
