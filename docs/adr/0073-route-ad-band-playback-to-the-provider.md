# 0073 — Route ad band playback to the provider

- **Status:** Proposed
- **Date:** 2026-12-21
- **Definition issue:** #1725

## Context

A pre-roll can play before the viewer starts the content. A click on an advertiser's link can pause a creative
while the content still has a play request. During a post-roll the content has already ended. In each case the
content's paused flag can give the band the wrong label and send its next activation to the wrong player.

## Decision

The band takes its label, icon and toggle direction from the current creative's phase. A paused creative offers
Play. Loading, playing and buffering creatives offer Pause. Explicit Play and Pause requests produce an effect
only when the requested state differs from the phase. The provider confirms changes through its pause and resume
events. A refusal leaves the control ready to retry.

This amends the [ADR-0065 bridge](0065-draw-learn-more-in-the-ad-band-and-keep-the-click-through-url-with-the-provider.md#bridge).
The band owns input inside its bounds even when an SDK owns the ad rectangle. Its playback requests go to the
provider on either side of that ownership boundary. The built-in provider emits one tracking event per transition.

Host calls to `Player::Play()` and `Player::Pause()` retain the behaviour in
[ADR-0072](0072-hand-one-output-between-the-content-and-a-creative-state-machine.md). A host can change both the
content's playback intent and the player-rendered creative. The band affects only the creative.

## Consequences

An activation during a break preserves the content's playhead, paused flag and outstanding play requests.
The C ABI appends two payload-free host effects. Hosts that own an SDK adapter forward them to its playback
controls and report the resulting phase. Web hosts receive the effects through `uieffect`, and Swift hosts
receive them through `LuxUIModel.effectHandler`.
