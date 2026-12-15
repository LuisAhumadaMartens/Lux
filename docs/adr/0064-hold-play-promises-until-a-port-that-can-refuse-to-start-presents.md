# 0064 — Hold play promises until a port that can refuse to start presents

- **Status:** Accepted
- **Date:** 2026-12-14
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #149

## Context

A browser can refuse to start audible playback that no user gesture asked for. `HTMLMediaElement.play()` then returns
a promise rejected with `NotAllowedError`, and the element stays paused. #149 requires the same of a Lux player, and
[ADR-0057](0057-play-the-webcodecs-path-through-the-reference-player.md) already says how the web port reports it: a
`PortError` with `PermissionDenied`, the platform category and the transient hint, on the WebCodecs path and on the
MSE path alike.

Nothing in Umbra acted on that report (#1074 found it in a browser):

1. **The machine ignored it.** `PlaybackStateMachine` treated every transient port error as telemetry. After a
   refusal `paused` stayed false and the player claimed to play.
2. **The promise was already resolved.** The machine resolved the pending play promises when `readyState` reached
   `HAVE_FUTURE_DATA`, and only then set a positive rate on the port. The port's answer always came later: the MSE
   path learns of a refusal when the promise of the element's own `play()` rejects, which is after the call returns.
3. **The WebCodecs path played on.** The port started the reference player's clock before it asked the browser to
   start the `AudioContext`, so a refused start advanced the clock and drew frames without sound.

The browser decides, and only when it is asked. No query tells a page beforehand whether a start will be allowed:
`navigator.userActivation` covers the `AudioContext` in current browsers but not the media element, whose policy also
weighs the muted state and the site's history. A rule in Umbra therefore has to work with an answer that arrives
after the request.

## Decision drivers

- `play()` on a Lux player must reject with `NotAllowedError` when the platform refuses, on both web output paths,
  and the next `play()` must be free to try again.
- Ports that never refuse (desktop, Apple, Android) must keep resolving play promises exactly when they do today.
- The machine must not depend on which web path is in use, or on how a port learns of the refusal.
- A refused start must not leave a clock running that Umbra believes is stopped, or the reverse.

## Considered options

1. **Ask before starting.** Add a synchronous query to the port, as `PlayerOptions::allow_playback` is for the
   embedder, and reject in `Play()` when it says no.
2. **Pause on the report, leave the promises alone.** Treat the transient `PermissionDenied` as a pause. A promise
   that was already resolved stays resolved.
3. **Hold the promises until the port presents, on ports that declare they can refuse.** The port declares the
   property in its limits. The machine holds the play promises of such a port until the port reports `kPresenting`,
   and a refusal that arrives first pauses the machine and rejects them.
4. **Hold the promises until the port presents, on every port.**

## Decision

Chosen option: **3**, because it is the only one that gives the right promise on both web paths without changing the
others.

**The port contract (version 25).** `PortLimits::may_refuse_start` says that the platform can refuse to start
playback. A port that sets it follows three rules:

- It reports a refused start as `PortError{PermissionDenied, kPlatform, kTransient}`. That triple has no other
  meaning on any port.
- It holds the clock after a refusal and does not report `kPresenting` for that start.
- Every `SetPlaybackRate` that takes the rate from zero to a positive value is a new start, which the platform may
  allow or refuse independently of the last one.

**The machine.** A start is confirmed when the port reports `kPresenting` or `kEndOfStream` for the whole player
while the applied rate is positive. The confirmation lasts until the applied rate returns to zero or the port is
replaced.

- On a port that declares `may_refuse_start`, play promises are resolved only while a start is confirmed. A promise
  that would have been resolved at `HAVE_FUTURE_DATA` waits for the confirmation instead. Events are not held:
  `play`, `waiting` and `playing` fire as before.
- A refusal received while `paused` is false runs the pause steps: `paused` becomes true, `timeupdate` and `pause`
  fire, and the pending promises reject with `kNotAllowed` in place of `kAbort`. The port's rate returns to zero.
  Nothing else changes: no error is set, the position and the buffers stay, and the next `Play()` starts again.
- A refusal received while `paused` is true is ignored. The pause that came first has already rejected the promises
  with `kAbort`.
- A refusal pauses the machine on any port, declared or not. The declaration only decides whether promises wait.

**The web port.** It declares `may_refuse_start`. On the WebCodecs path it asks the audio sink to resume before it
passes a positive rate to the reference player, and when the sink reports that an audible start was refused it leaves
the reference player at a rate of zero. The MSE path needs no change: an element whose `play()` was rejected does not
advance, so the player never reports `kPresenting` for that start.

## Consequences

**Positive**
- `play()` rejects with `NotAllowedError` on both web paths, the player stays paused and usable, and a later
  `play()` inside a gesture plays.
- The rule lives in one place in Umbra and reads nothing but the port contract.
- Ports that do not declare the property behave as before, to the event.

**Negative / costs**
- On the web port a play promise resolves when the platform presents, which is later than `HAVE_FUTURE_DATA` by the
  time the platform needs to start. `playing` still fires at `HAVE_FUTURE_DATA`, so on this port the event and the
  promise are no longer queued together.
- A refused `play()` fires `play`, then `playing` if data was buffered, then `timeupdate` and `pause`. A media
  element fires none of them. Withholding them would mean holding every event behind an answer that may never come.
- A refused autoplay fires the same events with no promise to reject.
- A port event that was already queued when the machine paused and started again can confirm the second start early.
  The refusal that follows still pauses the machine; only the promise is wrong, and only in that race.
- The contract version rises to 25.

**Follow-ups**
- None. The browser tests of #1074 cover both paths.

## Pros and cons of the options

### 1. Ask before starting
- Good, because a refused `play()` would fire no events, as on a media element.
- Bad, because the MSE path cannot answer: the element's policy is not exposed to the page.
- Bad, because an answer given before the request can differ from what the browser then does.

### 2. Pause on the report, leave the promises alone
- Good, because it is the smallest change.
- Bad, because `play()` resolves and the player then pauses, which is not what #149 requires and not what a page
  that awaits the promise can act on.

### 3. Hold the promises on ports that declare they can refuse
- Good, because the promise carries the platform's real answer.
- Good, because ports that never refuse pay nothing.
- Bad, because the promise and `playing` separate on the web port.

### 4. Hold the promises on every port
- Good, because every port would behave alike.
- Bad, because it delays every play promise by the platform's start-up time for a refusal that only browsers issue.

## References

- [HTML Standard, `play()`](https://html.spec.whatwg.org/multipage/media.html#dom-media-play)
- [ADR-0023](0023-public-api-surface-and-media-error.md), the play result codes
- [ADR-0057](0057-play-the-webcodecs-path-through-the-reference-player.md)
- [Port contract](../architecture/port-contract.md#refused-starts) and
  [the playback state machine](../architecture/playback-state-machine.md#errors-and-recovery)
