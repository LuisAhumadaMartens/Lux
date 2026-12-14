# Ad timeline

`umbra::ads::AdTimeline` is the pure time mapping that [ADR-0048](../adr/0048-map-ad-timelines-explicitly-and-split-current-time-by-ad-model.md)
asks for. It connects the **stream** timeline, which is what plays and what the
seek bar of a stitched stream shows, to the **content** timeline, which is the
primary asset's media time. It has no clock, no platform header and no
allocation after construction.

## Break table

Each break becomes a `TimelineBreak` with four times:

| Field | Meaning |
|---|---|
| `stream_start`, `stream_end` | The span the break occupies on the stream timeline. |
| `content_start` | The content time reported while the break plays. The content timeline is frozen there. |
| `content_resume` | The content time at which content continues after the break. |

Content time never runs backwards. The table is built from one of three sources:

- `FromStreamBreaks` for stitched (SSAI) streams. Breaks are given in stream
  time, the stream carries the ad, and `content_resume` equals `content_start`.
  Content time is stream time minus the ad time before it.
- `FromContentBreaks` for server-guided (SGAI) breaks, given in primary time.
  The content advance is the resume offset. An advance of zero inserts the break
  and leaves content time unchanged. An advance equal to the duration (the
  default when `X-RESUME-OFFSET` is absent) replaces that much primary content.
  Any other advance is allowed, so a replacement may be shorter or longer than
  the ad.
- `FromLiveStreamBreaks` for live stitched streams. IMA defines content time as
  stream time for live DAI, so both mappings are the identity. The table still
  answers the break queries.

Breaks are sorted by start. A table is rejected with `InvalidArgument` when a
time is unknown, infinite or negative, when stitched breaks overlap, or when a
break starts inside content that the previous break replaces.

`ContentBreaksFromInterstitials` turns an `InterstitialSchedule` into content
breaks. The duration is the break duration capped by `X-PLAYOUT-LIMIT`, and the
advance is the scheduled resume offset. Breaks without a known duration, and
breaks that start inside replaced content, are left out with a warning. They are
not rejected, because a later schedule refresh may resolve them.

## Mappings

- `ContentTimeForStreamTime` returns `content_start` while a break plays and
  `content_resume` plus the time since the break ended afterwards.
- `StreamTimeForContentTime` returns the stream time of a content position. A
  content time that falls on a break boundary, or inside content that a break
  replaces, has no single stream time. `BoundaryPreference` decides: `kAfterBreak`
  (the default) gives the end of the break, as content resumes there, and
  `kBeforeBreak` gives its start.
- `PreviousBreakForStreamTime` returns the last break that started at or before
  a stream time, which snapback uses. `BreakAtStreamTime` returns the break that
  is playing and the offset into it.

Unknown and infinite times pass through unchanged.

The two time mappings invert each other for every stream time outside a break
and every content time outside replaced content. The unit tests prove this for
random stitched and interstitial layouts, and check golden tables for stitched
VOD with pre-, mid- and post-rolls, stitched live, and interstitial insert and
replace.

## What the element reports

ADR-0048 splits the public `currentTime` by ad model. `AdModel` names the three
models and `ElementTimesForStreamTime` applies the rule to a stream time. It
returns the `currentTime` the element reports, the content time and, while a
break on the stream timeline plays, the break and the offset into it.

| `AdModel` | Ads | `currentTime` | `duration` and `seekable` |
|---|---|---|---|
| `kClientSide` | CSAI: VAST and VMAP played by the client | Content time | Content |
| `kServerGuided` | SGAI: HLS Interstitials and the DASH equivalent | Content time | Content |
| `kStitched` | SSAI: IMA DAI and other stitched streams | Presentation (stream) time | The stitched stream |

- **Client-side.** Client-side ads never occupy the content's stream timeline,
  so stream time is content time and no stream break is reported. The
  `AdManager` playhead holds content time while its own breaks play.
- **Server-guided.** The element reports content time. While an interstitial
  plays, `currentTime` holds at the break's content start and moves on from the
  resume point afterwards. `ElementDuration` gives the content duration.
- **Stitched.** The element reports the stream's own position and duration, so
  `currentTime` runs through the ads. Content time comes from the mapping and
  holds at the break's content start while an ad plays.

`StreamTimeForCurrentTime` maps a value written to `currentTime` back to stream
time with the same rule, and `ContentDuration` gives the content duration of
any model. Non-finite times and durations pass through unchanged.

### Which clock to read

- **Seek bars and the elapsed and remaining time** read `currentTime` and
  `duration`. They then match what the source describes: the content for
  client-side and server-guided ads, and the whole stitched stream for SSAI,
  with ad markers from the break table.
- **Content analytics, resume points, chapters and cue points** read content
  time. It is the same for every ad model, so an app that does not know which
  model a stream uses gets one time base. The `contentTime` extension of
  ADR-0048 exposes it.
- **Ad analytics and ad UI** read the current break and the offset into it,
  never `currentTime`.

## Not yet built

The public `contentTime` extension and the break accessors on the player, with
their member-table rows, take their names from #248, and the element-level
conformance cases that also assert the events need the ad timeline wired into
the player. Both remain in #374. Routing timed metadata to providers, storing
resume positions in content time, and preferring a provider's own mapping (the
IMA stream manager, per D-25) remain in #248.
