# Media clock components

ADR-0024 assigns shared clock and frame-selection policy to the Penumbra
reference player. The reusable timing components live in
`penumbra/reference_player/` and take monotonic time as an explicit argument,
so unit tests can drive them without sleeps or a platform clock.

## Media clock

`MediaClock` anchors media time to monotonic time, playback rate and resample
ratio. It freezes while paused and clamps reads to a monotonic value between
resets. In monotonic fallback, adding an elapsed-time increment to the anchor
saturates at the finite media-time bounds. Clock advancement, audio
interpolation and re-anchoring retain the full unsigned range of elapsed
monotonic intervals across signed timestamp boundaries. Latency and offset
compensation retains its full integer range through slew interpolation and
position calculations. Slew interpolation truncates the change from the
starting offset towards zero. Audible and corrected clock positions
saturate at the finite media-time bounds after applying the compensation and
elapsed-time increment.
Audio updates carry the media
position of the most recently rendered sample, its observation time, output
latency and the configured audio offset.
Between reads, the clock steers towards the last audible prediction by at most
0.25 per cent of the playback rate. Each read anchors the clock at the position
it has already reached. The new prediction steers it over the next interval.
It compares its position with the audio timeline 40 ms earlier and
60 ms later. These bounds use wall time, including when the interval crosses
a change in the audible rate. If audio leads by more than 40 ms the clock
advances to the audible position. If audio lags by more than 60 ms the clock
holds its position until audio catches up. Once audio drives the clock, a delayed report starts the hold
at the callback time. Positions already returned to a reader remain committed,
and audio can catch up while the report is in transit. A change in latency or offset can
be spread over an explicit interval.
The clock holds that transition as an offset that decays to zero over the
interval, on top of the latency and offset of the latest audio update. It
applies the decay to its anchor as well as to the raw audio position,
including across audio updates. An update during a transition keeps its own
latency. A new latency target supplied without a read starts from the compensation
already reached. Hard resynchronisation resumes after the transition ends.
Slew progress uses elapsed monotonic time
and its duration, even when the end would exceed the timestamp range or a
later observation crosses the signed timestamp boundary. An audio observation
older than the current audio anchor or reset is ignored, so delayed reports
cannot undo newer timing or a seek.

The state is published through atomic fields and a sequence counter so readers
do not take a mutex. Mutations belong to the player's control sequence. A seek
uses `Reset` and is the only operation that permits media time to move
backwards.
The reference player retains its running or paused clock state across seeks and
flushes; a running clock resumes at the existing playback rate.

## Audio-master wiring in the reference player

The reference player feeds the media clock from the audio its sink actually
consumes. Decoded audio is converted and pushed into a per-track `AudioRing`
together with its source media time and the media time that one output frame
covers, so time stretching and resampling keep their mapping. The sink's
real-time `Read` call maps the first frame it takes to a media time, then
publishes that time, the frame count and the monotonic time of the call through
a sequence-protected record. The call takes no lock and posts no task.

A seek flushes the ring while the device thread may still be inside `Read`. The flush moves the read position with an
atomic exchange, which orders it after a read that has finished, and `Read` loads that position with acquire ordering,
so it never sees a flushed position without the audio written before it. The sample slots are relaxed atomics: a read
still in progress may overlap audio pushed after the flush without a data race, and it then fails to take its frames
and returns none.

`GetSnapshot` and the output poll read the latest record and pass it to
`MediaClock::UpdateAudio` together with the sink's reported output latency, so
`currentTime` follows the sound being heard rather than the system clock. The
clock is audio-driven only while playback is active and the rate lies inside
the audible range (`minimum_audible_rate` to `maximum_audible_rate`); outside it
the monotonic clock drives media time. `UpdateAudio` returns `true` only when the update takes the
resynchronisation branch: the clock is running at an audible rate, no latency slew is under way, and the audio and the clock differ by more than the resynchronisation
threshold. A difference inside a latency slew, and a continued hold for audio that is still behind, return `false`.
The player records such a jump as [playback evidence](playback-evidence.md).

The WebCodecs port requests a startup hold when an audible worklet starts with an empty queue. The player holds
media time until the first demand while leaving the ring ready to serve the read. The presentation state stays
`kPresenting` during this hold.

- **Start and underrun.** The clock runs only while the presentation controller reports `kPresenting`. While the
  sink reads and finds no audio, the player holds the clock at once and the controller reports `kStarved` on the
  next update. After the preroll completes, the clock resumes when the next read returns audio, so the clock stays
  at the start position, or after a seek, until the first real sample reaches the sink.
  By default, a sink that has never called
  `Read` does not hold the clock.
- **First read.** The first read that drives the clock, at the start and after a seek, a pause or an inaudible rate,
  is heard later than the position the clock has reached: by the output latency, and by any time the clock ran before
  the sink first read. The clock holds the position it has reached until the sound reaches it and follows the sound
  from there. This rule does not hold the clock before that read: until the sink first reads, the clock advances.
  Holding the clock keeps the picture from running ahead of the sound for seconds. `UpdateAudio` returns `false`
  for a first-read hold within the resynchronisation bounds. When audio starts ahead of the clock within those bounds,
  the clock steers towards it as it would for a later read.
- **Latency changes.** The web audio worklet reports the time from a read to
  its first audible frame, including any frames still queued. The player
  compares successive audible predictions even when both reads find the queue
  empty and report the same latency. If the predictions differ by more than
  five milliseconds, it slews to the new prediction over 300 ms. The desktop
  sink reports device latency. A late callback there can shift the prediction
  while the device plays continuously, so the player steers through callback
  jitter. It checks for a slew when device latency changes by more than one
  millisecond. Both comparisons use the media time and rate of the read.
- **How far a slew moves the clock.** The clock starts a read-driven slew at its current position and moves towards
  the audible position predicted by the new read. Small variations in when the sink reads can leave the clock a few
  milliseconds from the previous prediction. Moving the clock by the difference between successive predictions
  would carry that error into the next slew. When the clock is holding for audio, it uses the previous audible prediction as the starting point so
  the hold lasts until the sound catches up. Queued audio uses the rate at which it was written. The clock falls
  back to the compensation in force if the comparison crosses an audio rate boundary or either position is clipped.
- **Reads during a slew.** The clock keeps a slew as an offset that decays to zero over the 300 ms, and adds it to
  the latency of whichever read is the latest. A read that arrives during a slew therefore keeps its own latency,
  and `AudioUpdateAgrees` compares it with the previous read under the same offset, exactly as it would with no slew
  under way. A read that agrees goes through without touching the slew, and the slew ends on time. This matters for
  a sink whose latency includes its queue, because that latency differs from one read to the next while the sound
  stays where it is. Holding such reads to the latency the slew was heading for would misplace each of them by the
  change in the queue, restart the slew at every read and move the clock with each restart: on a device that takes
  10 ms buffers the clock lost about four milliseconds a second against the sound for as long as that went on.
- **Pause.** The ring starts paused and is paused whenever the clock is held: before the preroll completes, while
  paused and while starved. It fades out over five milliseconds and stops consuming, so buffered audio resumes where
  it stopped. Resuming fades in, which includes the start of playback.
- **End of stream.** Once a sink is reading, the end of an audio track is
  reported when the ring has drained. After the audio ends the monotonic clock
  carries video to its end.
- **Backpressure.** See [output backpressure](#output-backpressure-and-readiness).
- **Flush.** A seek or flush clears the ring and ignores records taken before
  it. A read that races a flush is discarded.

The converter's own delay is not part of this wiring yet.

## Output backpressure and readiness

The reference player follows [presentation flow](presentation-flow.md#reference-player-rules). It owns one
`PresentationController` and ends every decoder event, rate change, seek, flush and output poll with one update on
the control sequence. Umbra's writes go straight to the decoder chain, and a decoder's `NeedsData` reaches Umbra only
for a track in the controller's `grantable` set, so the amount of decoded output bounds the amount of input.

- **Levels.** Each update measures every audio and video track against the media clock. `buffered` is the end of the
  last decoded output minus the clock, never below zero. `units` is the number of video frames in the staging list
  and the frame queue. `input_ended` is set when Umbra wrote the track's end of stream, `drained` when the decoder
  chain reported it, and `underrun` is the audio ring's starved flag.
- **Limits.** Audio holds one second, video eight frames or one second, whichever comes first. A paused player with
  `allow_preroll` therefore stops granting after about one second of audio and eight frames of video plus one
  grant, and drops nothing.
- **Staging.** A decoded frame or converted audio block that does not fit the frame queue (sixteen frames) or the
  ring (six seconds) waits in a per-track staging list on the control sequence and moves when the sink has made room.
  Nothing ahead of the clock is dropped.
- **Seek position.** After a seek or flush, video frames before the position are discarded on arrival and do not
  count towards a level, except the last of them when a gap shorter than its duration leaves the position between it
  and the next frame (see [presentation flow](presentation-flow.md)). Audio before the position is trimmed by the
  continuity plan.
- **Expiry.** A frame that the clock has passed without a sink pull, by the lateness threshold of
  `playback.sync.frame_drop_lateness_percent` of its duration, is removed by the output poll and counted as dropped.
  A frame without a duration is judged against 100 ms. A sink that never pulls therefore cannot stop playback or the
  end of stream.
- **Polling.** The player polls every ten milliseconds while the clock runs or output waits in a staging list. A
  paused player with nothing staged does not poll.
- **Clock and ring.** The clock is held and the audio ring paused in every phase but presenting. A seek returns the
  player to prerolling with the clock at the seek position.

End of stream follows the levels. A track ends when its input has ended, its decoder has drained and the clock has
passed the end of its last output. The track-less end follows the last track, so a paused player that holds the tail
never ends, and every sample delivered is presented at the media clock's pace before `ended` can become true.

The controller reports `kReady` once the preroll of every stream is held (a video frame and 200 ms of audio), `kReady`
and `kPresenting` when a positive rate was already set, and `kStarved` when the clock master has no output left.
Umbra's ready state stays at `HAVE_METADATA` until the first `kReady` of a generation arrives.

## Audio continuity and aligned start

`AudioContinuity` compares the media time of each decoded audio buffer with the
end of the previous one, using the buffer's duration in media time, so a
converter that stretches audio does not create false gaps. The reference player
applies its plan before pushing to the ring:

- **Gap.** A buffer that starts more than ten milliseconds after the expected
  time is preceded by silence for the missing interval, so the ring keeps one
  continuous media timeline and the clock does not jump when the gap is played.
  The silence carries the expected media time and never exceeds the ring
  capacity.
- **Overlap.** A buffer that starts more than ten milliseconds before the
  expected time loses the overlapping leading frames. A buffer that lies
  entirely before the expected time is discarded.
- **Discontinuity.** A difference of more than two seconds in either direction
  is not repaired. The buffer is pushed as it arrives and the clock
  resynchronises, as it does for any large audio jump.
- **Aligned start.** After `Seek`, discard every buffer that ends at or before
  the target, even if it starts more than two seconds early. Trim the buffer
  that crosses the target to the nearest sample. If the first output starts
  late, fill the gap with silence within the limits above. Jitter tolerance
  resumes once a buffer contributes audio. A `Flush` and the first load have
  no expected time because a stream may start at an arbitrary timestamp.

Differences below ten milliseconds are ignored and absorbed by the clock's own
correction.

### Audio that starts after the video

Some files begin with video alone: the first audio sample is seconds later than
the first frame. A sink that received that sample at once would pull the clock
forward to it, and every frame before it would be dropped as late.

In a stream with video, the reference player therefore holds each audio track
until the first decoded frame says where the picture starts. That start, or the
seek target when it is later, is compared with the first staged audio buffer. If
the audio is more than ten milliseconds behind it, the player leads the audio in
with silence that carries the missing media times, so the clock runs through the
lead-in as it does through a gap. This meets the ADR-0024 rule that media time
advances before the first audio sample without a jump at the handover.

The silence is produced as the ring drains and at most half a second of it is
queued, so a rate change takes effect during the lead-in. A lead-in longer than
60 seconds is taken for a timestamp fault and is not filled: the buffer is
written as it arrives and the clock resynchronises. A stream whose video and
audio both start late is not padded, and nor is an audio-only stream.

## Synchronisation settings

`PlayerConfig::sync` carries the resolved `playback.sync.audio_offset_ms` and
`playback.sync.frame_drop_lateness_percent`. Umbra reads both when it loads a
source and the port applies them for the life of that player, so a change
applies from the next load. The defaults, an offset of zero and a threshold of
100 percent, reproduce the behaviour before the field existed, so the port
contract version is unchanged. Updating them during playback needs a new
`Player` method and a contract bump, which is follow-up work.

The reference player passes the offset to `MediaClock` with every audio update
and latency slew. The clock subtracts the sink latency and the offset from the
age of the audio observation. It multiplies that wall-time difference by the
playback rate and the resample ratio before adding it to the observed media
position. At 2× speed, a 120 ms output delay is 240 ms of media time. The clock
uses the same conversion as it slews between latencies. A positive offset delays
audio against video.

The rate of that conversion is the rate of the audio that is queued, not the
current playback rate. `SetPlaybackRate` changes the converter at once, but the
ring and the sink's device queue keep the frames they already hold at the old
rate for the length of the output delay. Each read record therefore carries the
media rate of the first frame it took, taken from the ring segment (media
microseconds per frame times the sample rate). `MediaClock::UpdateAudio` takes
that rate as a third argument and keeps two linear segments of the audio
timeline: the latest observation, and the last observation at the previous rate
with the time at which the new rate was first read. The audible position is the
timeline at the wall time of the sample being heard, which is the clock time
minus the output delay and offset. A read inside the delay window before the rate
change is placed on the old segment, so the position does not jump when the
rate changes. The clock's own interpolation switches from the old rate to the new
one at the same moment, one output delay after the first read at the new rate.
Until a record reports a rate, or when the caller passes none, the clock falls
back to the playback rate and the resample ratio. A second rate change inside one
output delay discards the older segment; the next record corrects the difference.

The frame queue gives the threshold to its `VideoFrameSelector`. The reference
player refuses to start with a threshold outside 0 to 1000 percent or an offset
beyond 10 seconds in either direction.

## Verification

The reference-player tests run on a fake clock and a fake sink. They cover
audio-only and video-only timing, offsets in both directions, a decoder that
delivers frames late while the sink keeps receiving whole reads, and a seeded
property test that `currentTime` never decreases across latency changes, pauses,
resumes and underruns, and silence insertion, trimming and aligned start after
seeks. `ReferenceKeyframeSkipTest` drives audio and video on the fake clock and
decoder: a lag 1 microsecond beyond the threshold discards the samples before
the next keyframe, a lag equal to it decodes every sample, a larger configured
threshold is honoured and a seek ends a skip; in each case video resumes at the
keyframe's timestamp while every audio read is filled and the clock advances by
the elapsed time. The ten-minute MP4, TS and WebM matrix on macOS and Linux
remains the job of the weekly sync harness.

## Cadence and frame selection

`VideoCadenceEstimator` searches repeating patterns of up to five refreshes per
frame. It prefers the lowest average drift, compacts repeating patterns, and
requires a candidate to remain unchanged for two seconds before switching.
This keeps boundary jitter from changing the pattern on every refresh.

`VideoFrameSelector` picks the newest due frame that is no more than the
configured percentage of one frame interval late. Every frame queued before the
selected one is removed without being shown, so each counts as a drop, whether
or not it has passed the threshold. The default threshold is 100 percent,
matching `playback.sync.frame_drop_lateness_percent` in the settings schema. The
caller removes the dropped prefix from its frame queue and keeps audio
consumption independent of video selection. A late prefix is removed even when the next
frame is still early, so it is counted only once and does not occupy queue
capacity. Late frames beyond the consumed prefix are counted when removed.
The bounded reference-player queue also counts decoded frames rejected when
it is full. This accounts for frames that were never presented, but does not
provide backpressure: early frames can still be lost when decoding outruns
presentation.

## Keyframe skip

When the reference player decodes a video frame while its clock runs, it
measures the lag as the clock time minus the frame's presentation time. A lag
greater than `SyncSettings::keyframe_skip_lag_ms`, the value of
`playback.sync.keyframe_skip_lag_ms` (500 ms by default), starts a keyframe skip
for that track. A lag at or below the threshold leaves the frame to the
late-frame policy above.

During a skip the player keeps granting video samples but discards every
encoded sample before the next keyframe instead of writing it to the decoder,
and counts each one as a dropped frame. The first keyframe, or the first sample
that carries a configuration change, ends the skip: it and the samples after it
in the same write reach the decoder, and video resumes at that keyframe. Frames
already in the decoder when the skip began still arrive and follow the
late-frame policy, but cannot start another skip, because the lag is checked
again only from a frame at or after the resumed keyframe. A keyframe that is
itself more than the threshold behind starts the next skip. The decoder is not
flushed, since a flush belongs to a seek ticket. A seek or a flush ends a skip
in progress.

Only video samples are discarded. Audio grants, decoding and sink consumption
carry on, so the audio clock advances through the catch-up without a gap.

These components provide the clock, cadence, late-frame policy and keyframe
skip. The vsync deadline source remains an integration point for the full
reference-player path. Platform present timing is also needed before desktop
display resampling can be enabled, as ADR-0024 and ADR-0030 specify.

## Display resample

`playback.sync.mode` set to `display_resample` asks the reference player for
the opt-in desktop mode of ADR-0024; `playback.sync.resample_max_change_percent`
limits the speed change, 1 per cent by default. Umbra passes both in
`SyncSettings`, and the player refuses a limit outside 0 to 100 per cent.

On every update the player reads `VideoSink::GetDisplayTiming` from its video
output and gives it, with the content frame rate and the playback rate, to
`DisplayResampleController`. `FitDisplayResample` tries every cadence of one to
five frames: for each it rounds the number of refreshes those frames would
cover, and the ratio is the measured refresh rate times the frames, divided by
the refreshes times the content rate at the playback rate. The smallest speed
change within the limit wins, and on a tie the cadence with fewer frames. For
23.976 fps on 120 Hz that is five refreshes per frame and a ratio of 1.001; for
24 fps on 60 Hz it is five refreshes per two frames and a ratio of exactly 1.
While a cadence holds, a new measurement that keeps the same cadence and moves
the ratio by no more than 0.0001 keeps the ratio in use, so refresh jitter
does not re-anchor the clock or restart the converter's boundary smoothing.

The player gives the chosen ratio to `MediaClock::SetResampleRatio` and,
through `ReferenceAudioConverterProvider::SetAudioDisplayResampleRatio`, to
every audio converter, which applies it on top of the time-stretch rate.
Converters created later take the same ratio. Media time therefore still
follows the audio clock, now at the playback rate times the ratio, and the
playback rate the application set stays as it was: the converter's rate and
the clock's playback rate keep the requested value.

The player returns to audio master, with a ratio of exactly 1, when the sink
reports no timing (`kNoDisplayTiming`), when the timing is unstable or outside
1 to 1000 Hz (`kInvalidDisplayTiming`), when the content declares no frame rate
(`kVariableFrameRate`) or when no cadence fits within the limit
(`kNoCadenceWithinLimit`). The reason is in `PlaybackSnapshot::sync`, and each
change of mode, ratio or reason is written to the port log as one line, for
example `sync mode audio requested display_resample reason
no_display_timing`. The setting stays as set, so the next update with eligible
timing, for example after the window moves to a display whose refresh fits,
restores display resample. A configuration change that reaches presentation
updates the frame rate the controller uses.

On macOS 14 and later the desktop sink reports the refresh rate the Metal
presenter measures from `CAMetalDisplayLink`
([desktop video](desktop-video.md)); on Linux the SDL_GPU presenter has no
platform timing, so a session asked for display resample reports
`kNoDisplayTiming` there. The reference-player tests drive the whole path with
a fake timing source.

These components provide the clock, cadence and late-frame policy. The
vsync deadline source and the decoder keyframe-skip request remain integration
points for the full reference-player path.
