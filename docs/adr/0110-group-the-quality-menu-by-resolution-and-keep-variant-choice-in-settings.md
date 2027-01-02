# 0110 — Group the quality menu by resolution and keep the variant choice in settings

- **Status:** Accepted
- **Date:** 2026-12-30
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2744

## Context

A stream that offers each resolution in several codecs and dynamic ranges fills the quality menu with rows that look
alike. The sample films do this. The player API told the rows apart by height, bit rate and codec string only, and the
view model carried nothing but labels, so a theme could not draw a tag.

## Decision

- `VideoTrack` carries the width, frame rate, codec family, dynamic range and whether the platform can play the
  rendition. The C ABI appends the same fields to `lux_video_track`; a caller with the earlier, shorter structure
  keeps working.
- The shared quality menu lists each resolution once. It ranks the variants of a resolution by playability, the
  viewer's choices, the display's dynamic range, codec efficiency, frame rate and bit rate, in that order.
- A menu row in the view model carries the attributes of its variant. The Auto row carries those of the playing one.
- The picture and codec choices are the live settings `video.preferred_range` and `video.preferred_codec`. Automatic
  selection narrows its candidates by them, and ignores a choice that no playable rendition matches. When the current
  DASH switching set has no match, it adapts within a video set of the same period that has one.

## Consequences

- Rows that differed only by bit rate are now one row. Automatic selection still uses every rendition, and
  `SelectVideoTrack` still pins any one of them.
- Themes decide how much to show. The drawing of tags and of the two submenus belongs to the settings panel work.
- A preference is a request, not a guarantee: playback continues with other renditions when nothing matches.
