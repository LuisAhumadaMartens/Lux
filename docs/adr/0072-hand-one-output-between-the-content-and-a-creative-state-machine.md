# 0072 — Hand one output between the content and a creative state machine

- **Status:** Accepted
- **Date:** 2026-12-21
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #169

## Context

[ADR-0043](0043-normalise-ads-in-one-ad-manager-with-capability-negotiating-providers.md) says that on the desktop
the built-in provider plays the ad media, on one decoder and one surface. It does not say how the player shares that
decoder between the content and a creative. #169 builds it, and three earlier decisions bound the answer:

- **The element reports the content** ([ADR-0023](0023-public-api-surface-and-media-error.md)). During a client-side
  break `current_time()`, `duration()`, `src()` and the media events stay with the content.
- **A decoder can be refused** ([ADR-0016](0016-penumbra-port-contract.md)). Running out of decoder instances is an
  expected, reportable error.
- **An ad failure is never a content error** (ADR-0043). The break ends and the content resumes.

The installed provider contract also had two gaps that playback exposes. `AdProvider::Start` receives only an ad, so
two pod entries with the same ID cannot be told apart. The scheduler's timeout is a fixed deadline for each creative,
so it cannot tell a stalled creative from a long one that plays well or from one the viewer paused.

## Decision drivers

- One decoder at a time, so a device with a single hardware decoder plays ads.
- The content keeps its source, buffered media, playhead, selected tracks and event history through a break.
- Providers written against the installed contract keep compiling and keep their behaviour.
- Each creative of a pod is identified by its position, not by an ID that an ad server may repeat.
- The viewer's play, pause, volume and mute act on what is on screen.

## Considered options

1. **Swap the source inside the content state machine.** The machine closes or parks the content source, opens the
   creative as its source and swaps back. This is the in-place model that ADR-0043 chose for Android.
2. **A second state machine, with the output handed over.** The content machine releases its port player and keeps
   everything else. A private machine plays the creative on the same output and gives it back.
3. **A second player beside the first.** Two port players and two decoders run for the length of the break.

## Decision

Chosen option: **2**. Option 1 would make every state of the content machine conditional on which media is loaded,
and its events, statistics and evidence would have to be filtered by hand. Option 3 fails on a single decoder.

### The handoff

`PlaybackStateMachine` gains four operations, used only by the player:

- `PrepareOutputHandoff()` refuses when the content plays through a URL player, has failed or is seeking. Otherwise
  it needs a way back: a source that says it can seek on resume (`SourceDescription::seekable_on_resume`, set by the
  progressive and adaptive sources for seekable, bounded media), or a buffered restart point at the playhead. A
  source that has not opened yet always qualifies.
- `ReleaseOutput()` stops the port player and the timers. The source, the sample store, the playhead, the paused
  flag and the selected tracks stay. Samples that arrive are stored, and a description, track list, duration,
  seekable range or live timeline that arrives before the first open is kept for later.
- `CreateAdPipeline()` builds the creative's machine from the content's configuration and port. It has no
  transition, metric, dropped-frame or evidence hooks and does not observe memory pressure, so nothing about the
  creative reaches the content's events, statistics or evidence.
- `AcquireOutput(previous)` waits until the previous port player has finished stopping, then opens. For the content
  it rebuilds the port and seeks to the saved playhead, from the store when the store still covers it.

At most one port player exists at any time, also between two creatives of a pod. A refused decoder for the creative
is an ad error. The player ends the creative and the content acquires the output again. Loading a new source during
a creative ends the creative first.

A port failure that asks for a new decoder takes the same path, a release followed by an acquire, so a recovery
also waits for the old port player before it opens the next one.

### What the player reports and accepts during a creative

- `current_ad_break()` and `current_ad_break_time()` describe the break, without changing a schedule the host set
  with `SetClientSideAdBreaks()`. Seeks, fast seeks and seeks to the live edge are refused.
- `Play()` and `Pause()` change the content's paused flag as always and also start or hold the creative. The content
  resumes after the break only when that flag says so. A creative that follows a held one in the same pod starts
  held. `set_volume()` and `set_muted()` reach both.
- `SelectAudioTrack()`, `SelectVideoTrack()` and `ClearVideoTrackSelection()` return false, so the content keeps the
  tracks it had when the break began.
- A host that picks frames by media time reads the time of the machine that holds the output.

### Provider contract

The maintainer decided the contract change on 2026-12-20 (decision 85). It is additive:

- `AdProvider::StartScheduledAd(ad_break, pod_index)` and `ProviderLifecycle::StartScheduledAd(...)` receive the
  break and the zero-based position. The defaults check the index and call the existing start operation.
- The built-in provider's `StartAd(ad)` returns `ambiguous_ad` when the ID matches more than one scheduled entry.
- `AdProvider::AdvanceMedia(now)` opts a provider into a timeout that follows the media. It returns one
  `ProviderMediaProgress` per tick with the playback result, `media_time`, `paused` and `resumed`. The scheduler then
  polls before it checks expiry. Forward media time or an explicit resume renews the timeout and an explicit pause
  suspends it. The default returns an empty optional, which keeps the fixed deadline and the `Advance` call.
- `ProviderProgress` keeps its four fields, so code that unpacks an `Advance` result with a structured binding still
  compiles.

The C++ API stays source compatible, which is all Lux promises for it
([ADR-0041](0041-releases-and-package-publication.md)). The new virtual functions change its binary
interface, so applications and provider libraries rebuild.

### Desktop host

`DesktopWindow::PlayVast(response, on_error)` plays one inline VAST response as a break and `ResumeAd()` resumes a
creative that a click-through paused. The session behind them joins the scheduler, the built-in provider, the
tracking session and the ad UI bridge ([ADR-0065](0065-draw-learn-more-in-the-ad-band-and-keep-the-click-through-url-with-the-provider.md)).
It reports VAST codes: 401 for a missing file, 402 for a timeout, 403 when no media file is supported and 405 when
the creative cannot be shown, which includes a refused decoder and content that cannot hand its output over. When
the window closes during a creative, the session ends first, so the content has its output back before the window
detaches.

## Consequences

**Positive**
- A break never needs a second decoder, and the content is never reloaded.
- The content's buffered media survives a break, so it resumes without a network round trip when the store covers
  the playhead.
- The way back is the port rebuild that decoder recovery already uses.
- Pods with repeated ad IDs track and report each creative correctly.

**Negative / costs**
- Each boundary stops one port player and creates another, so a short gap shows where an in-place swap could be
  seamless.
- Content that plays through a URL player, and content that is neither seekable nor buffered at the playhead,
  cannot take a break. The break fails with 405 and the content plays on.
- The evidence stream records nothing while a creative plays.
- The ad band decides between play and pause from the content's paused flag. A pre-roll that starts before the
  content plays, a creative paused by a click-through and a post-roll therefore need a second activation, or change
  what the content does after the break.

**Follow-ups**
- Give the UI machine an ad-directed play and pause that follows the ad phase, on every platform.
- Move the session from the desktop renderer into Umbra when a second port renders its own ads.
- Remote wrappers and VMAP schedules reach desktop playback through the same session.

## Pros and cons of the options

### 1 — Swap the source inside the content machine
- Good, because a codec-compatible creative could start without a decoder flush.
- Bad, because the machine's ready state, buffered ranges, tracks, live state, statistics and events would all need
  an "is this the creative" branch, and the content source would have to be parked and restored by every source
  type.

### 2 — A second machine with an output handoff
- Good, because each machine keeps one meaning, the creative is private by construction and the content side is
  three small operations beside an existing rebuild.
- Bad, because of the gap at each boundary.

### 3 — A second player
- Good, because the creative can preload and the switch is instant.
- Bad, because it needs two decoders, which ADR-0043 rules out for the default path.

## References

- [IAB VAST 4.3](https://github.com/InteractiveAdvertisingBureau/VAST4.x/blob/main/4.3.md), linear media files and
  error codes
- [ADR-0008](0008-ads-architecture.md), [ADR-0042](0042-keep-player-chrome-off-the-ad-and-reduce-it-to-an-ad-band.md),
  [ADR-0048](0048-map-ad-timelines-explicitly-and-split-current-time-by-ad-model.md)
- [Ad scheduling](../architecture/ads-scheduling.md), [VAST parser](../architecture/vast-parser.md)
