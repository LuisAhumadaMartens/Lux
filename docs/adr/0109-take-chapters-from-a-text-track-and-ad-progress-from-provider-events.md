# 0109 — Take chapters from a text track and ad progress from provider events

- **Status:** Accepted
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2941

## Context

The official themes draw a bar for the running advertisement and cut chapters out of the seek bar. The view model
carried neither. Chapters can come from the container, from the manifest or from the application, and no one of the
three covers every stream.

## Considered options

1. A `chapters` text track, as `HTMLMediaElement` has it.
2. A new chapter list on the player, filled by the demuxers, the manifest parsers and the application.
3. A chapter list that only the interface layer takes from the application.

## Decision

Chosen option: **1**. It needs no new player API, it is what a web application already does, and a container or
manifest parser can later add its chapters to a track of the same kind without changing the interface.

- The chapters are the cues of the first text track of kind `chapters` whose mode is not `disabled`. The text of a cue
  is the title. A track loaded from a URL turns `hidden` when its cues are in. An application that builds a track sets
  the mode after it adds the cues.
- The interface sorts the chapters, ends each one where the next begins, drops empty ones and keeps 256 at most. Gaps
  stay gaps. Live content shows no chapters.
- `seek_bar.chapters` lists them with `start_us`, `end_us` and `title`. The key is absent when there are none.
- `seek_bar.ad` is present during an ad break, with `position_us`, `rate`, `anchor_us` and `duration_us`. The renderer
  moves the bar between reports from the anchor and the rate. `duration_us` is `null` while the provider has not said
  how long the ad is, and the bar then shows its rail only.
- Position and duration come from the provider events that put the interface into ad mode, for the built-in provider,
  IMA and host-reported ads. `lux_ui_ad_event` gains `duration_seconds`. A caller that passes the earlier, smaller
  `struct_size` is still accepted.
- The ad bar is display only. The seek bar control stays absent during a break, so nothing can seek the content.
- With `ui.progress.segments` set to `chapters`, the web and desktop renderers cut the bar at each chapter boundary.

## Consequences

- Chapters inside a file or a manifest are not shown until a parser publishes them as a track.
- A stitched break that no provider reports does not enter ad mode, as before, and so has no ad bar.
- Cues added to an enabled track after the mode change appear at the next change of tracks or duration.
