# 0098 — Project Replay as a built-in centre control

- **Status:** Accepted on merge
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Issue:** #2878

## Context

The shared transport already restarts a finished on-demand video when the viewer presses Play. The official themes
give that action a Replay icon in the bar and a second button over the video. Both need the same playback and focus
rules.

## Decision

The headless state machine switches the existing transport to Replay and publishes a built-in centre control while
an on-demand video is ended outside an ad break. Both controls invoke the regular playback action. The centre control
has its own focus target. Focus returns to the bar when activation removes the centre button.

Renderers place the centre button independently of the theme layout, over a shade. The Replay icon is a fixed
glyph in the shared icon catalogue. Existing theme bundles keep resolving without an additional required icon.

## Consequences

Hosts receive the centre button through the existing controls section and activate it with the existing control
intent. The Up next card and the transition from a finished live stream are separate parts of #2878.
