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

## Public clock per ad model

`umbra::ads::AdClock` applies the `currentTime` rule of ADR-0048 on top of a
break table. It takes the ad model and a stream time, which is the presentation
time of what plays, and returns `AdTimes`: the public current time, the content
time and the break that is playing with the offset into it.

| `AdModel` | `current_time` | Duration and seekable range |
|---|---|---|
| `kClientSide` (VAST and VMAP) | Content time | Content |
| `kServerGuided` (HLS Interstitials and the DASH equivalent) | Content time | Content |
| `kStitched` (SSAI, IMA DAI) | Stream time | Stream |
| `kNone` | Stream time, which equals content time | Stream |

`CurrentTimeForStreamTime` applies the same rule to the end of the stream and
to the ends of the seekable range, so the duration and the seekable range always
use the clock that `currentTime` uses. `StreamTimeForCurrentTime` maps a value
written to `currentTime` back to a stream time. For client-side and
server-guided breaks it uses `kAfterBreak`, so a seek to a break boundary lands
on the content after the break, and the seek policy of #249 decides whether the
skipped break plays. Content time is the value to store for resume positions
and analytics positions under every model, because it does not move when the
break layout changes.

Client-side breaks play outside the content timeline, so their table is empty
and the AdManager reports the break. A table of insert breaks can still be used
when an integration plays client-side ads in place.

### Provider-owned mapping

Under D-25, a provider that maps the stream itself, such as the IMA DAI stream
manager, owns the mapping. It implements `ProviderTimeMapping` and is set with
`AdClock::SetProviderMapping`. While `HasMapping` is true, its content time,
stream time and previous break win over the table. Before the provider has its
cue points, and after it is removed, the table answers.

### Public names

These are the names of the read-only extensions when the player exposes them.
They are labelled `experimental` under ADR-0023's stability rule:

| Name | Value |
|---|---|
| `contentTime` | Content time in seconds under every ad model. |
| `currentAdBreak` | The break that is playing (id, stream start and end, content start and resume), or none. |
| `currentAdBreakTime` | Seconds since the start of the playing break, or NaN outside a break. |

The C++ player names are `content_time()`, `current_ad_break()` and
`current_ad_break_time()`.

## Timed metadata

`umbra::ads::TimedMetadataRouter` hands ID3 frames (MPEG-TS and packed audio)
and `emsg` boxes (fMP4 and DASH) to the provider with their stream time, through
`ProviderLifecycle::OnTimedMetadata`. The demuxer pushes items as it parses
them, and the player calls `Advance` with the stream time of each presented
frame. An item goes out on the first frame at or after its time, so it reaches
the provider within one frame of its presentation time. Items with an unknown
time, and items that arrive after their time, go out on the next frame.

- An `emsg` with the same scheme, value and id goes out once, as DASH requires.
  ID3 frames are not deduplicated.
- `Seek` drops items that the seek skips over and keeps those after the target.
  It also forgets which `emsg` boxes were sent, so a box that plays again after a
  backward seek is sent again.
- At most 256 items wait. Past that, the item with the latest time is dropped
  and counted.

## Not yet built

The player does not yet drive the ads module, so `AdClock` and
`TimedMetadataRouter` are not wired to `umbra::player::Player`, the C ABI or the
web element, and the extensions above are not exposed yet. The member table
entries, the per-model documentation and the conformance cases belong to #374.
