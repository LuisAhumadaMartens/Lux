# Text and captions

Lux models text the way `HTMLMediaElement` does: a list of text tracks, each with a kind, a label, a language, a mode
and a list of cues. This guide covers where tracks come from, how to show one, how the viewer's preferences apply and
which limits protect the engine. The [settings reference](../reference/settings/README.md) lists every key.

## Where tracks come from

- **In-band tracks.** A demuxer or an adaptive source adds a track for each text stream it finds: WebVTT, TTML and
  IMSC1 in HLS and DASH, and CEA-608 and CEA-708 closed captions carried in video. When a rendition changes, each CEA
  channel or service keeps its track and cue timeline. Closing the source removes the tracks it added.
- **Sideloaded files.** `Player::AddTextTrackFromUrl(url, label, language, kind)` fetches a subtitle file and parses it
  as WebVTT, SubRip (`.srt`), TTML or an ASS or SSA subset, which it recognises from the content and not from the
  file name. For a local media file,
  `text.sideload.auto_discover` (on by default) also finds sibling subtitle files.
  `text.sideload.max_bytes` bounds the size of one file, and `text.srt.fallback_encoding` and
  `text.charset.auto_detect` choose the encoding of SubRip text that has no byte order mark.
- **Your own cues.** `Player::AddTextTrack(kind, label, language)` returns an empty track. Add `TextCue` values to it,
  with an id, start and end times, text and the optional positioning fields of WebVTT. The program below builds a
  captions track and checks its cues.

```cpp title="test/consumer/examples/use_text_cues.cc"
#include <cstddef>
#include <exception>
#include <iostream>

#include "umbra/player/text_track.h"

int main() try {
  constexpr std::size_t kTrackBudget = 4096;
  umbra::player::TextTrack track(umbra::player::TextTrackKind::kCaptions,
                                 "Captions", "en", kTrackBudget);
  umbra::player::TextCue cue;
  cue.id = 1;
  cue.end_time = 1.0;
  if (!track.AddCue(cue)) {
    return 1;
  }

  cue.id = 2;
  cue.start_time = 1.0;
  cue.end_time = 2.0;
  cue.size = 75.0;
  cue.snap_to_lines = false;
  cue.constrain_size_to_anchor = true;
  if (!track.AddCue(cue)) {
    return 1;
  }

  const auto cues = track.cues();
  if (cues.size() != 2 || cues[0].id != 1 || cues[0].constrain_size_to_anchor ||
      cues[1].id != 2 || !cues[1].constrain_size_to_anchor ||
      cues[1].size != cue.size) {
    return 1;
  }
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
```

An added track stays when the source changes, so call `Player::RemoveTextTrack()` when it belongs to the previous video.
The web SDK offers the same calls as `addTextTrack`, `addTextTrackFromUrl` and `removeTextTrack`. The cue memory of a player is
bounded by `text.cue_memory_budget_kb` (1024 by default), and each parser has its own bound: `text.ttml.max_document_bytes`
and `text.webvtt.max_cue_text_bytes`.

## Show a track

A track's mode is `disabled`, `hidden` or `showing`, as in the browser. `TextTrack::set_mode(TextTrackMode::kShowing)`
presents the track, and a `hidden` track still fires its cue events, which is how you build your own caption view.
Two settings choose a default for you:

- `text.enabled` is the viewer's wish to see captions at all.
- `text.auto_select` says which track to pick: `forced` (the default) selects forced tracks, `preferred_language`
  selects a track that matches the configured language, and `none` selects nothing.

For in-band CEA captions and for the subtitle tracks that a manifest declares, Lux selects a default only after the viewer has enabled `text.enabled` in the user layer. An
integrator default or a platform preference alone does not select a track. `text.cea608.default_channel` (`cc1` by
default) and `text.cea708.prefer_over_608` pick the channel or service and the format. The
[CEA caption decoding](../architecture/cea-caption-decoding.md) design has the matching rules.

The headless UI offers a captions menu and a `c` key that toggles the last shown track, and every renderer shares it;
see [UI projection](../architecture/ui-projection.md).

## WebVTT in MP4

A `wvtt` track in an MP4 file or a DASH stream preserves cue times, text runs, and cue settings. The `STYLE` and
`REGION` blocks come from the header in the sample entry that describes each sample, so a track that changes its sample
description takes the new blocks from that sample on.

Samples cannot overlap, so a packager cuts overlapping cues into pieces. Pieces that carry the same source ID (`vsid`)
and the same identifier, settings, and text join back into one cue when their sample entries carry the same header and
source label (`vlab`). A source ID is only unique within its source. Without a source ID, each piece stays a separate
cue.

`TextCue::id` identifies a cue within its track and depends on the source:

| Source | `TextCue::id` |
|---|---|
| WebVTT file added as a track | Assigned by the track in the order the cues are read |
| `wvtt` samples | Assigned by the track in the order the cues arrive, so a seek can change the numbering |
| WebVTT segments in HLS or DASH | Derived from the cue's identifier, start time, and position in the segment |

The identifier line of a WebVTT cue, carried in MP4 as `iden`, is not exposed. Do not match cues across sources by ID.

## Apply the viewer's preferences

Caption preferences resolve one field at a time. A value the app set explicitly beats the platform preference, which
beats the author's cue style. A field that neither sets keeps the author's value. `text.style_source` chooses whether
the platform accessibility preferences are consulted (`platform`, the default) or ignored (`settings`).

| Preference | Settings |
|---|---|
| Colour | `text.text_colour`, `text.background_colour`, `text.window_colour` |
| Opacity | `text.text_opacity_percent`, `text.background_opacity_percent`, `text.window_opacity_percent` |
| Size and font | `text.font_size_percent`, `text.font_family` |
| Edge | `text.edge` |
| Position | `text.position_offset_percent`, `text.layout.safe_area_percent`, `text.layout.avoid_controls` |

These cover the display features of 47 CFR 79.103(c); [text styling](../architecture/text-styling.md) maps each one to
its key and platform field. Colours are `#RRGGBB` strings.

The [accessibility guide](accessibility.md) puts these preferences next to the other things a viewer may need.

## Attach a caption style

A [caption style](../reference/caption-styles.md) sets the look of captions that carry no styling of their own: the
text colour, the edge and the box. It is a JSON file apart from the player theme, selected with
`text.caption_style.id`. The viewer's preferences above and the author's styling both come before it, so a style
never removes either.

## How captions are drawn

Each renderer draws the laid-out cues in its own surface, so the look matches the platform:

- On the desktop, Lux paints captions in its own renderer, including the ASS subset (`text.ass.enabled`); see
  [desktop UI](../architecture/desktop-ui.md) and the [ASS subset renderer](../architecture/ass-subset-renderer.md).
- On the web, the `<lux-player>` element paints the projected cues as DOM over the video; see the
  [web caption layer](../architecture/web-caption-layer.md). During Picture in Picture it mirrors captions to a native
  text track, which `ui.pip.mirror_captions` controls, because the page overlay is not visible in that window.

## When nothing shows

Check, in this order, that `text.enabled` is on, that a track exists in the track list, that its mode is `showing`, and
that the file passes the limits above. A SubRip file with an invalid cue block skips that block and keeps the rest. Run
the player with `--log-level debug` and read the [troubleshooting guide](troubleshooting.md) for the evidence log
and the error catalogue. The desktop caption renderer has golden-frame tests; see
[text rendering golden tests](../architecture/text-golden-testing.md).
