# 0061 — Commit one output mode per load and filter every rendition against it

- **Status:** Accepted
- **Date:** 2026-12-14
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #1075

## Context

[ADR-0057](0057-play-the-webcodecs-path-through-the-reference-player.md) gave the web port two players for one
element: Media Source Extensions (punch-out) and the reference player on a canvas (texture). The port chooses between
them for each player configuration, and a player never changes path. ADR-0057 kept the port contract unchanged, so a
capability answer names one mode, `DecodingCapability::preferred_output_mode`, and the rendition filter read it as the
only mode: a switching set that mixed the two kept its punch-out renditions.

One mode per answer cannot describe a stream that both paths play. Wiring the canvas path into the port (#1073)
showed three failures of that rule:

1. **Two answers that look alike play on different outputs.** H.264 plays through MSE and through WebCodecs. A VP9
   profile that the browser's `VideoDecoder` refuses plays through MSE only. Both answer punch-out. When
   `engine.output_path` is `webcodecs` the port builds the canvas player for H.264, and the VP9 rendition that the
   filter admitted cannot play on it.
2. **Audio decides the path, and the filter never sees audio.** H.264 with Vorbis audio must take the canvas, because
   MSE cannot carry Vorbis. The video answers are the same as in an H.264 and AAC presentation that takes the element.
3. **The rule covered automatic choices only.** With every punch-out rendition above a height cap, startup kept the
   texture rendition that the filter had excluded, and manual selection accepted any rendition of the set.

The maintainer chose (decision 83) to replace the switching-set rule instead of pinning playback to its starting
rendition whenever the paths might differ.

## Decision drivers

- A rendition the output cannot play is never fetched. A failed switch costs a stall or a failed load.
- The first segment is requested before a player exists, so the output must be known before `CreatePlayer`.
- Audio and video take the same output, as [ADR-0036](0036-web-output-selection-and-ffmpeg-wasm-addon.md) requires.
- The rule lives in Umbra in the contract's terms, and holds for any port that presents a stream in two ways.
- Ports with one output mode behave as before.

## Considered options

1. **Umbra commits an output mode per load from per-mode capability answers, and the port honours it.**
2. **The port reports the mode of its player, and Umbra filters against the report.**
3. **A port query for a whole presentation:** Umbra passes the audio selection and the switching set, and the port
   answers with a mode.
4. **Keep contract 22 and pin playback to the starting rendition** when the paths of a set might differ.

## Decision

Chosen option: **Umbra commits one output mode per load and the port honours it.** Port contract 23 carries it.

### The contract

- `OutputModes` is the set of output modes. `DecodingCapability::output_modes` lists every mode that can present the
  stream. `preferred_output_mode` stays, and is the mode the port would choose for the stream on its own. A supported
  answer includes its preferred mode. Umbra reads an answer that names no mode as its preferred mode alone, so a port
  with one output mode needs no other change.
- `PlayerConfig::output_mode` is the committed mode. When it is set, the port builds a player that presents every
  audio and video stream through that mode, or `CreatePlayer` fails with `kUnimplemented`. When it is unset, the port
  chooses as before. A source with one configuration, such as a progressive file, leaves it unset.
- `StreamConfig::output_mode` of a video stream carries the same mode.

### The commitment

[ADR-0108](0108-select-ordered-content-sources-within-one-load.md) applies the early output choice to each source
attempt. The load publishes the winning mode when the source reaches usable metadata.

`umbra::abr::ChooseOutputMode` takes the answers for the streams every rendition plays with (the selected audio) and
the answers for the video switching set:

1. A mode is possible when every required stream plays in it and at least one supported rendition does.
2. One possible mode is the commitment. No possible mode leaves the load uncommitted, and the port reports the stream
   that no path plays.
3. With two possible modes, the first stream that plays in both states the preference: the required streams in order,
   then the renditions in ladder order. `preferred_output_mode` already carries the port's preference, so `auto`
   commits the element and `webcodecs` commits the canvas.
4. With two possible modes and no stream that plays in both, the commitment is punch-out. This is ADR-0036's "MSE
   unless it can play nothing", and the rule that ADR-0057 applied to every mixed set.
5. Answers that state no mode leave the load uncommitted.

A rendition whose codec list names audio codecs (an HLS variant with muxed or grouped audio) plays only in the modes
that those codecs and its video share. An audio answer that is unsupported changes nothing, as before.

The adaptive source commits once, before it chooses the startup rendition, and keeps the commitment for the load. A
manifest refresh or a new period queries the new renditions and filters them against the same mode. A player that is
recreated receives the same `PlayerConfig::output_mode`.

### Every choice is checked before it is fetched

- **Automatic.** `FilterPolicy::output_mode` carries the commitment. The filter excludes a rendition that does not
  play in it with `kOutputMode`, and the viewport cap counts only renditions that do. A caller that passes no mode
  gets the commitment of the set alone.
- **Startup.** When the policy chooses nothing, for example because every playable rendition is above a cap, the
  source moves from a rendition the output cannot play to the lowest one it can. The output is a hard limit and a cap
  is a preference.
- **Manual.** Selecting a video or audio rendition that does not play in the committed mode is refused, and the
  selection does not change.
- **Recovery and periods.** Every selection handed to the fetcher passes the same check, so a fallback rendition or
  the first rendition of a new period that the output cannot play fails with a clear status instead of being fetched.

### The web port

`QueryDecoding` reports punch-out when MSE plays the stream and texture when WebCodecs decodes it and no hard rule of
ADR-0057 applies (encryption, HDR, a device with only `ManagedMediaSource`, or no canvas). `preferred_output_mode` is
the canvas when it is possible and either `engine.output_path` is `webcodecs` or MSE cannot play the stream. `smooth`
describes the preferred mode. `CreatePlayer` maps a committed punch-out to the MSE player and a committed texture to
the reference player, and checks every stream against that path first. `SelectOutputPath` still chooses for a
configuration without a commitment.

## Consequences

**Positive**
- A rendition that the committed output cannot play is excluded before the first request, for automatic, manual,
  startup and recovery choices alike.
- Audio constrains the output at startup, so a presentation whose audio only the canvas plays keeps only the video
  renditions the canvas plays.
- The `webcodecs` preference now reaches adaptive streams whose renditions both paths play.
- Ports with one mode are unaffected: every answer states that mode, and the commitment equals it.

**Negative / costs**
- Port contract 23. Every port and every fake that builds a `DecodingCapability` or a `PlayerConfig` is rebuilt.
- The source asks the port about audio codecs, which it did not do before: one query for the selected audio rendition
  and one for each audio codec a video rendition names.
- The commitment covers the switching set the source opens with. Choosing between switching sets by output, and
  replacing an unplayable first rendition of a later period instead of failing, are not part of this change.
- A WebCodecs probe that changes its answer after the commitment fails the load at `CreatePlayer` instead of falling
  back to the other path.

**Follow-ups**
- #151 reports the committed path and its reason in telemetry.
- #1074 covers the browser evidence for the canvas path.

## Pros and cons of the options

### Umbra commits and the port honours it
- Good, because the commitment exists before the first request and cannot differ from what the port builds.
- Good, because the rule is one pure function with unit tests, and every selection site applies one check.
- Bad, because the port's preference reaches Umbra indirectly, through the preferred mode of a stream both paths play.

### The port reports the mode of its player
- Good, because the port keeps the whole decision.
- Bad, because the report arrives after the startup rendition is fetched, which is the choice it must constrain.
- Bad, because a prediction in Umbra and a decision in the port can disagree when a background probe changes an
  answer between them.

### A port query for a whole presentation
- Good, because ADR-0036's presentation rule would sit in the port beside `SelectOutputPath`.
- Bad, because Umbra still needs the per-rendition modes to filter, so the contract would carry the same facts twice.

### Pin playback to the starting rendition
- Good, because the contract does not change.
- Bad, because it removes automatic and manual quality selection from every stream that the canvas plays.

## References

- [ADR-0036](0036-web-output-selection-and-ffmpeg-wasm-addon.md),
  [ADR-0054](0054-publish-output-conditions-in-the-port-snapshot-and-let-the-source-pull-its-adaptation-limits.md),
  [ADR-0057](0057-play-the-webcodecs-path-through-the-reference-player.md)
- [Rendition filter](../architecture/abr-filter.md), [the WebCodecs path](../architecture/web-webcodecs-path.md),
  [web port](../architecture/web-port.md), [port contract](../architecture/port-contract.md)
