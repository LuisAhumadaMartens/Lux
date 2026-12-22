# Interstitial splicing

`umbra::pipeline::InterstitialSplicer` plays server-guided interstitials in place, as
[ADR-0048](../adr/0048-map-ad-timelines-explicitly-and-split-current-time-by-ad-model.md) chose. It is a
`SampleSource` that wraps the primary source, opens each interstitial asset through a factory and hands the
playback state machine one continuous sample stream. The machine, its sample store, and the port see a single
timeline with a codec reconfiguration at each switch, so no second pipeline and no new port call are needed.
The splicer does not parse manifests, fetch asset lists or decide when to play a break. A controller does that
through `Expect`, `Resolve` and `Cancel`; `InterstitialSession` supplies the break rules.

## The stream the machine sees

Every sample the machine receives is on the stream timeline: the primary time plus the length of the breaks
before it, with the assets of a break occupying `[start, start + length)`. This is the timeline
`AdTimeline` and `AdClock` already describe for server-guided breaks, so `currentTime`, `duration` and
`seekable` keep their meaning.

- **Track identifiers.** Asset tracks are mapped by type to the primary video track and the primary audio
  track, and the asset's samples take the primary track identifier. An asset with no track of a type leaves a
  gap on that primary track for the length of the asset. An asset with neither video nor audio fails.
- **Configuration.** The first sample of each asset carries the asset's `StreamInfo` as `config_change`, with
  the primary track identifier, and `discontinuity`. The first primary sample after the break carries the
  primary configuration that was in effect before it, and `discontinuity`. The sample store already delivers a
  reconfiguration to the port whenever the announced configuration changes, and falls back to recreating the
  player where `CanChangeType` refuses it, so the splicer adds no port behaviour.
- **Duration.** The splicer reports the primary duration plus the length of every resolved break. It reports
  again when a break resolves, when a break finishes with an actual length that differs, and when a break is
  cancelled. The seekable range end moves with it.

## The splice rule

A break is described by `SpliceBreak`: the primary time of the cut (`start`), the primary time the break
consumes (`resume_offset`, 0 inserts and the asset length replaces) and an optional `playout_limit`. The
controller registers it with `Expect` before the primary reaches `start`, and `Expect` refuses a break the
primary has already passed or one that starts before the previous break resumes.

1. **Hold.** The primary is held at `start`: each track stops at its first sample whose presentation time is
   at or after `start`, and those samples stay queued. No primary sample at or after `start` reaches the
   machine until the controller calls `Resolve` or `Cancel`, so a late asset list stalls the stream instead of
   playing content the break should have replaced. The controller must answer within the asset list timeout.
2. **Cut.** A break that is not resolved when the primary reaches it is cancelled and the primary continues
   unchanged. A resolved break starts only when the first asset is ready or has failed, because the cut
   needs the asset's first samples. An audio sample that straddles `start` carries `trim_end` for the part
   past the cut.
3. **Assets.** Asset samples are shifted so that the asset's earliest sample, over its audio and video, lands
   on the asset's base time: the break start plus the lengths of the earlier assets. An asset's length is its
   media duration, then the duration the list declared, then what was observed at its end. Samples at or past
   `min(base + length, start + playout_limit)` are dropped, and an audio sample that straddles that edge
   carries `trim_end`. A failed or unopenable asset is skipped with length 0, and one that fails part way
   ends where its last emitted sample ended.
4. **Resume.** After the last asset each track drops primary samples until the resume point. The video track
   decides it: the first access point at or after `start + resume_offset`. Audio follows the video decision
   and drops its samples that end at or before it, with `trim_start` on a sample that straddles it. Dropping
   uses the primary's own fetches and does not seek the primary.
5. **Shift.** Primary samples after the break shift by `break length - (resume - start)`. When the resume
   point is an access point after the nominal one, the stream resumes there and the break reports the actual
   resume in `primary_resume`, so content between the nominal point and the access point is not shown.

Each track runs its own cursor through these steps, so audio and video cross every edge at the same stream
time while their samples arrive at different moments. The lead track (video when there is one) decides the
resume point, and it raises the events.

## Preload

The first asset of the next break opens as soon as the break is resolved, and its first batch of samples is
requested at once, so it is ready before the primary reaches the cut. The next asset of a list opens when the
current one is ready. Sources are closed when every track has left the break, when a break is cancelled and
when the splicer closes. At most one break's first asset is open ahead of the playhead.

## Seeking

The splicer maps seeks through the breaks it knows, using actual values for breaks that have played and
predicted ones, from declared and observed lengths, for the rest.

- A seek into a break's range is replayed from the break start. `ResolveSeek` returns the break start for
  both the presentation and decode time, and `Seek` reopens the assets and keeps the primary positioned at the
  keyframe before the resume point.
- A seek past a break treats it as played: the break contributes its shift to the mapping and does not play.
  An unresolved break before the target is cancelled.
- A fast seek after a break is clamped so it never lands in the content a break replaced.
- A seek back before a played break resets the break, so it plays again when reached.
- `RestartTrack` is refused while a break is resolved or active, and a window that crosses a break is
  refused. The state machine then uses its normal fallback.

Skipping a break is a seek to the break's `presentation_end`; the splicer needs no call for it.

## Events

The observer receives `kBreakStarted`, `kAssetStarted`, `kAssetEnded`, `kAssetFailed` and `kBreakEnded` with
the stream-time boundaries, which the controller feeds to `InterstitialSession` and to the public break
events.

## Limits and follow-ups

- Live primaries are not supported yet: the splicer forwards the live timeline unchanged and does not shift it.
- The resume snaps forward to an access point. Decoding from the preceding access point and discarding output
  up to the resume time needs a decode-only marker on samples, which is a port change.
- The primary content a replace break covers is fetched and dropped. A source seek would save the bandwidth
  but needs a second ticket space for the primary.
- An asset with no audio leaves the audio track empty for its length.
- Text streams in the primary description follow the audio rules and gain no assets.
- `ads.interstitials.strategy = second_pipeline` is not built; `in_place` is the only path.
