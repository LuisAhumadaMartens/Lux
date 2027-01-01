# Quality, tracks and buffering

An HLS or DASH stream offers several renditions of the same content, and Lux chooses between them while it plays. This
guide shows how to steer that choice, how to pick an audio or video track yourself, how much media the player holds
and how to see what happened. It applies to both formats. The [live streaming guide](live-streaming.md) covers the
live accessors, and the [settings reference](../reference/settings/README.md) is the source of truth for every default
quoted here.

## Let the player choose

Adaptive rendition selection is on by default (`abr.enabled`). Lux measures the link while it fetches segments, keeps a
fast and a slow bandwidth estimate and switches at a segment boundary. It never switches up before
`abr.switch_buffer_ms` (8000 by default, and at most half the target latency in a live stream) of media is buffered, and it applies the caps below before anything else
votes. Until the first sample exists it assumes `abr.default_bandwidth_bps` (1 Mbit/s by default).

Three settings limit what the choice may select:

| Setting | Effect |
|---|---|
| `abr.cap_to_viewport` | Limit the rendition height to the output viewport in device pixels. On by default |
| `abr.max_height` | Largest rendition height in pixels. `0` means no cap |
| `abr.max_bitrate_bps` | Largest rendition bit rate. `0` means no cap |

A port can also lower the ceiling when the decoder cannot keep up, so the player does not keep a rendition that it
drops frames on. [Adaptation limits](../architecture/adaptation-limits.md) explains the flow, and the
[ABR decisions](../architecture/abr-decisions.md) page explains how the estimate becomes a decision.

Set `abr.enabled` to false to keep the rendition that is playing. The settings are applied at the next load, so
write them before you set the source, as the [C++ guide](cpp-cmake.md) and [the web guide](web.md) do. From the
command line:

```sh
lux-cli --set abr.max_height=720 --set abr.max_bitrate_bps=3000000 https://example.test/vod/master.m3u8
```

## Choose a rendition or a track

The player lists what the stream offers through two accessors that mirror `HTMLMediaElement.audioTracks` and
`videoTracks`:

| Accessor | Entry | Notable fields |
|---|---|---|
| `audio_tracks()` | `AudioTrack` | `id`, `kind`, `label`, `language`, `enabled` |
| `video_tracks()` | `VideoTrack` | `id`, `selected`, `height`, `bitrate_bps`, `codec` and the tags listed below |

For an adaptive stream each entry of `video_tracks()` is a rendition. A progressive file offers one entry. Pick from
the lists with the id of an entry:

- `SelectAudioTrack(id)` switches to another audio language or an audio description.
- `SelectVideoTrack(id)` pins one rendition and turns the choice into a manual one.
- `ClearVideoTrackSelection()` hands the choice back to the automatic selection.

Each call returns whether the id was accepted. A selection fires one `change` event, and it causes no `seeking`,
`seeked` or `waiting` event. The buffered media of that track is replaced from a point just ahead of the playhead, so
the new track shows soon instead of after the whole forward buffer drains. The
[track switching](../architecture/track-switching.md) design has the rules and the limits.

## Group renditions that share a resolution

A stream can offer one resolution in several codecs and dynamic ranges, so the same height appears more than once. Each
`VideoTrack` carries the values that tell them apart. They come from the manifest, or from the demuxed stream for a
progressive file.

| Field | Values | Source |
|---|---|---|
| `width`, `height` | Pixels, `0` when unknown | `RESOLUTION`, or the DASH `width` and `height` |
| `frame_rate` | Frames per second, `0` when unknown | `FRAME-RATE`, or the DASH `frameRate` |
| `codec_family` | H.264, HEVC, AV1, VP9, VP8, Theora or unknown | `CODECS` or `codecs` |
| `dynamic_range` | SDR, PQ (HDR10), HLG or Dolby Vision | `VIDEO-RANGE`, `SUPPLEMENTAL-CODECS`, DASH colour properties |
| `bitrate_bps` | Declared bit rate, `0` when unknown | `BANDWIDTH` or `bandwidth` |
| `playable` | Whether the platform reports that it can play the rendition | The port's decoding query |

A range that the stream does not declare counts as SDR.

### The quality menu

The player controls list each resolution once, after Auto. Behind a row is the variant that ranks highest on these
points, in order:

1. The platform can play it.
2. It matches the viewer's picture and codec choices.
3. It is HDR when the display is HDR and `video.hdr.mode` allows it, and SDR otherwise.
4. Its codec is the most efficient: AV1, then HEVC, VP9 and H.264.
5. It has the highest frame rate, then the highest bit rate.

Each port says whether its display is HDR. Players built on the C interface report it with their theme contexts; the
web player takes it from the `data-lux-dynamic-range` attribute. The desktop player asks its presenter on every frame:
the display counts as HDR when the window can show PQ (HDR10) or extended linear output, so moving the window to another
screen changes the choice. The Metal presenter tone-maps HDR to SDR and reports neither, so on macOS the menu keeps the
SDR variant of each resolution.

Choosing a row pins that variant. A row without a resolution, such as an audio-only rendition, stays on its own.
Each row of the menu in the view model carries a `video` object with the width, height, frame rate, codec, range and
bit rate of its variant, so a theme can draw tags or a chart. The Auto row carries those of the rendition that plays,
so that it can read "Auto" with "1080p" beside it.

### Picture and codec choices

The menu adds a **Picture** submenu (Auto, HDR, SDR) when the stream has both HDR and SDR renditions that can play, and
a **Codec** submenu when it has more than one codec. The choices are the settings `video.preferred_range` and
`video.preferred_codec`, which apply to a playing stream. An integrator can set them without showing any menu.

Automatic selection then stays among the renditions that match. A preference that no playable rendition matches is set
aside, so playback never stops for it. In DASH each codec and range usually has its own `AdaptationSet`, and adaptive
selection moves to the set that matches.

### Worked example: the sample films

The [Chile sample](sample-films.md) has 24 renditions: resolutions repeated in HEVC and AV1, each in SDR, HDR10 and
HLG. Its quality menu lists each resolution once. On an SDR display the row picks the SDR variant in AV1, or in HEVC
where AV1 cannot be decoded. Choosing HDR under Picture moves Auto and a pinned resolution to the HDR variants.

A player that wants another grouping can build its own menu from `video_tracks()` and call `SelectVideoTrack` with the
variant it prefers.

If a rendition fails, Lux retries, fails over to a redundant source when the stream has one and then excludes the
rendition for `abr.rendition_exclusion_ms` (60 seconds by default). `streaming.failover.enabled` gates the last two
steps; see [error recovery](../architecture/error-recovery.md).

## Pick audio by language

Without a preference, Lux takes the default audio rendition that the stream marks, and otherwise the first playable one. Give it a preference and it chooses a match instead:

- `tracks.audio.preferred_languages` is a list of language ranges in priority order, matched by RFC 4647 basic
  filtering. An empty list uses the platform locale.
- `tracks.audio.prefer_descriptions` asks for an audio description track when the stream has one. The platform
  accessibility setting is combined with it, so either one is enough.

Both apply at the next load. [Accessibility](accessibility.md) lists the other preferences that Lux reads from the
platform.

## Control how much is buffered

Lux keeps the buffer in Umbra, and the settings below set its goals. The defaults suit a desktop; a port with a smaller
memory budget lowers the byte limits, and the [memory profiles](../architecture/memory-profiles.md) lower the goals as
well.

| Setting | Default | Meaning |
|---|---|---|
| `buffer.forward_goal_ms` | 30000 | Media to hold ahead of the playhead; the loader stops fetching at this depth |
| `buffer.back_goal_ms` | 10000 | Media to keep behind the playhead, counted from the last keyframe |
| `buffer.start_threshold_ms` | 1000 | Media required before playback starts or resumes after a seek |
| `buffer.rebuffer_threshold_ms` | 4000 | Media required before playback resumes after a stall |
| `buffer.video_max_bytes` | 128 MiB | Byte limit for buffered video |
| `buffer.audio_max_bytes` | 16 MiB | Byte limit for buffered audio |

A shorter start threshold starts playback sooner and risks an early stall; a longer rebuffer threshold trades a longer
pause for fewer repeated ones. The forward goal also bounds how far ahead the adaptive source requests segments.
Setting `preload` to `metadata` makes the player fetch only what `HAVE_ENOUGH_DATA` needs while it is paused. The
[buffering](../architecture/buffering.md) design describes the accounting and the response to memory pressure.

## See what happened

Read the quality of experience from a snapshot of the player statistics:

| Statistic | Meaning |
|---|---|
| `average_initial_startup_time_s` | Mean startup time in seconds, over the sessions that started |
| `average_playback_stalled_count`, `average_stalled_time_percentage` | How often and for how long playback stalled |
| `average_playback_bitrate_kbps`, `average_segment_bitrate_bps` | Bit rate of what played, and of what was downloaded |
| `rendition_switch_count` | Number of rendition switches |
| `dropped_frames` | Frames the renderer dropped |

Every statistic is optional and is empty until it has a value. The unstable debug block adds the display size, the
current rendition cap and the reason for it (`display`, `decode` or `setting`). To record which rendition each segment
used, run `lux-cli` with `--evidence`; the [troubleshooting guide](troubleshooting.md) shows how to read the log.
