# 0092 — Let a port whose platform waits for every stream starve on any of them

- **Status:** Accepted on merge
- **Date:** 2026-12-29
- **Deciders:** Lux maintainers
- **Issue:** [#2457](https://github.com/LuisAhumadaMartens/Lux/issues/2457)

## Context

[ADR-0049](0049-report-port-readiness-and-starvation-and-keep-the-forward-buffer-in-umbra.md) says that only the
clock master starves playback: while audio plays, late video is dropped and the clock runs on. A port that decodes
for itself can keep that rule, because it owns the clock.

A Media Source output cannot. The media element owns the clock and decides how far it advances past a stream that
has no media. Browsers differ: Chromium keeps the audio going for a few seconds when video runs out, and WebKit
stops at once. Neither lets the audio drain while the video `SourceBuffer` stays open and far behind, so the
conformance case in which a video stream receives only its preroll can never see the audio track end.

## Decision drivers

- The port contract must be one that a Media Source output can keep in every browser.
- Ports that own their clock must stay held to the stricter rule.
- Umbra needs no new behaviour: it already leaves `HAVE_FUTURE_DATA` on `kStarved` and returns on `kReady`.

## Considered options

1. **Let such a port report `kStarved` for any stream.** The contract states the exception and the conformance kit
   lets a port claim it.
2. **End the media source when the master has no more input.** `endOfStream()` lets the element play the audio out
   past the video.
3. **Keep the rule and exclude the case for the web port.**

## Decision

Chosen option: **1**. A port whose platform player waits for every stream may report `kStarved` when any stream
whose input has not ended runs out of media. It holds the rest of the rules of
[presentation states](../architecture/port-contract.md#presentation-states): it reports `kReady` when it recovers,
either because the stream has media again or because its input ended, and each track still reports
`kEndOfStream` once. A port claims this in the conformance kit with `Capability::kWaitsForEveryStream`. The
capability changes what `VideoWithoutDataDoesNotStarveWhileAudioPlays` accepts, and nothing else.

Option 2 was rejected because it turns a slow video download into the end of the stream: the element reports `ended`
when it reaches the end of the audio, and video that arrives afterwards reopens a source whose playback has already
finished. Option 3 was rejected because it leaves the difference unstated.

## Consequences

**Positive**

- The web port claims the behaviour that browsers give it, and its conformance run excludes no `MediaSource` case.
- Ports that do not claim the capability are checked as before.

**Negative / costs**

- With a Media Source output a video download that falls behind stops the audio, where other ports drop frames.
- The contract version rises to 48.

## References

- [Media Source Extensions](https://www.w3.org/TR/media-source-2/)
