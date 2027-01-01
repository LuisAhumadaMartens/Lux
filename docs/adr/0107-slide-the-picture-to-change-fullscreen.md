# 0107 — Slide the picture to enter and leave fullscreen

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Decider:** @LuisAhumadaMartens
- **Issue:** [#2891](https://github.com/LuisAhumadaMartens/Lux/issues/2891)

## Context

The web player already accepts an opt-in swipe over the video. The picture stays still until release and the
setting takes vertical scrolling away from the whole video surface. Viewers need continuous feedback during a
slide and must still be able to scroll the page from the picture in the opposite direction.

## Decision

Keep `ui.fullscreen.swipe_gesture` off by default. When enabled, a touch slide up on an inline picture enters
fullscreen on release. A touch slide down on a fullscreen picture leaves it. Start with the web renderer and
keep the behaviour independent of the theme. The renderer sends the existing fullscreen intent on release.

- The first 14 CSS pixels leave the picture at rest. The motion must be at least twice as far vertically as
  horizontally and go in the useful direction. Other directions can scroll the page.
- Controls, settings, statistics, messages and ads cannot start the slide. A second finger cancels it. In
  fullscreen, a touch beginning in the top or bottom 24 CSS pixels belongs to the system.
- Translate the picture once per animation frame, clipping it to the player's fixed black frame. Controls fade
  as the picture moves. The picture follows roughly half the finger's travel, with more resistance at larger
  distances. At 72 CSS pixels the slide arms, easing in a 14-pixel pull and requesting a brief vibration where
  supported. Returning to 52 CSS pixels disarms it. Releasing an unarmed slide returns the picture without
  overshoot.
- Animate between the inline and pseudo-fullscreen bounds over 280 milliseconds. With reduced motion, apply
  the same thresholds, keep the picture still during the drag and switch presentation immediately on release.
- On a touch-screen Mac, recognise a finger slide delivered as scroll events and end it at momentum or after
  420 milliseconds of inactivity. Where momentum is not exposed, estimate the lift from the decay.
- Ask for real fullscreen first. A slide or a scroll is not a tap, so a browser may refuse it, as iPad Safari
  does. The player then fills the page on every device and reports no error. Other fullscreen requests keep
  rejecting on tablets and computers.
- If the browser closes fullscreen during a slide, end the slide without another request.

## Consequences

The shared UI retains authority over presentation. The browser still chooses the fullscreen surface as described
in [ADR-0088](0088-prefer-native-video-fullscreen-on-phones-without-element-fullscreen.md). Native video
fullscreen uses the platform's controls and gestures. Verify the feel on a physical iPhone before closing
the issue, and carry the interaction to the native phone and tablet renderers when they are ready.
