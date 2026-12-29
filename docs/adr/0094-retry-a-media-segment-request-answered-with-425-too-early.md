# 0094 — Retry a media segment request that the server answers with 425 Too Early

- **Status:** Accepted on merge
- **Date:** 2026-12-29
- **Deciders:** @LuisAhumadaMartens
- **Issue:** [#2122](https://github.com/LuisAhumadaMartens/Lux/issues/2122)

## Context

A live DASH player works out which segment is the newest from its own estimate of the server's clock. A server that
is asked for a segment a moment before publishing it may answer `425 Too Early`; the DASH-IF `livesim2` simulator
does so for every request that it processes before the publication time.

[ADR-0018](0018-error-model-and-recovery.md#retries) puts `425` under "other HTTP 4xx: not retried". With one
rendition and one pathway, one request that arrived 133 ms early therefore stopped playback with `LUX-1003`.
Correcting the clock ([#2126](https://github.com/LuisAhumadaMartens/Lux/pull/2126)) makes an early request much less
likely, but it cannot rule one out: the estimate has a finite resolution, and the server's idea of the publication
time is its own.

[RFC 8470](https://www.rfc-editor.org/rfc/rfc8470#section-5.2) defines `425` for a request that a server will not
risk processing from TLS early data, and asks the client to retry it. Lux does not send early data, but servers also
use the status for content that is not yet available. A segment `GET` is safe to repeat in both cases.

## Decision drivers

- One early request must not end a live stream.
- The number and spacing of requests stay bounded by the existing settings.
- A status that means something is wrong must still end quickly.

## Considered options

1. **Retry `425` for every media segment `GET`** within the existing backoff and attempt limits.
2. **Retry it only near the live edge**, as ADR-0018 does for `404`.
3. **Keep `425` final** and rely on the corrected clock.

## Decision

Chosen option: **retry `425` for every media segment `GET`**, because the status already says that the request may
succeed later, and a bounded retry costs a few requests when it does not.

This replaces the "other HTTP 4xx" row of ADR-0018's retry table for this one status and this one kind of request:

- A media segment request, demanded or prefetched, including an LL-HLS part and an open-ended byte range, is
  retried as a `408` or `5xx` is: `network.retry.max_attempts` times with jittered exponential backoff, honouring a
  valid `Retry-After`.
- When the attempts are used up, the request follows the usual recovery ladder: fail over to another pathway,
  exclude the rendition, then end with a fatal error.
- An initialisation segment, a segment index, a key and a playlist keep the ADR-0018 rule. The DRM licence exchange
  and the progressive source keep their own rules.

## Consequences

**Positive**
- A segment requested slightly early is played after one backoff instead of ending playback.
- No new setting, error code or recovery step.

**Negative / costs**
- A server that answers `425` to a segment for ever is found to have failed one retry budget later than before.

## Pros and cons of the options

### Retry only near the live edge
- Good, because an unexpected `425` on stored content would end sooner.
- Bad, because it makes recovery depend on the live position estimate, which is the value that was wrong when the
  request went out early.

### Keep `425` final
- Good, because nothing changes.
- Bad, because a single early request still ends a stream that would have played a fraction of a second later.

## References

- [ADR-0018: Error model and recovery](0018-error-model-and-recovery.md)
- [RFC 8470: Using Early Data in HTTP](https://www.rfc-editor.org/rfc/rfc8470)
- [livesim2](https://github.com/Dash-Industry-Forum/livesim2)
