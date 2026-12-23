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
| `video_tracks()` | `VideoTrack` | `id`, `kind`, `label`, `language`, `selected`, `height`, `bitrate_bps`, `codec` |

For an adaptive stream each entry of `video_tracks()` is a rendition, so a quality menu is a list of heights and bit
rates. A progressive file offers one entry. Pick from the lists with the id of an entry:

- `SelectAudioTrack(id)` switches to another audio language or an audio description.
- `SelectVideoTrack(id)` pins one rendition and turns the choice into a manual one.
- `ClearVideoTrackSelection()` hands the choice back to the automatic selection.

Each call returns whether the id was accepted. A selection fires one `change` event, and it causes no `seeking`,
`seeked` or `waiting` event. The buffered media of that track is replaced from a point just ahead of the playhead, so
the new track shows soon instead of after the whole forward buffer drains. The
[track switching](../architecture/track-switching.md) design has the rules and the limits.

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
