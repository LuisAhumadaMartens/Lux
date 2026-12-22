# 0074 — Let a port ask Umbra to pause and resume, and pass audio session settings in the player config

- **Status:** Accepted
- **Date:** 2026-12-22
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #205

## Context

[#205](https://github.com/LuisAhumadaMartens/Lux/issues/205) asks that an audio interruption pause playback and fire
`pause`, that an interruption which ends with `shouldResume` resume it, that losing the old output device pause it,
and that six settings steer the audio session. The pieces for the Apple port exist: `AudioSessionController` decides
what a notification does, `AudioSessionNotificationBridge` feeds it from `AVAudioSession`, and
`AvAudioSessionBackend` calls `setCategory` and `setActive`. They cannot be wired up, for two reasons the port
contract ([ADR-0016](0016-penumbra-port-contract.md)) does not answer:

1. **No event asks Umbra to pause.** `PlayerEvent` carries `NeedsData`, `StateChanged`, `PortError` and
   `MediaChanged`. The element state, `paused`, the `pause` event and the `play()` promises belong to Umbra
   ([ADR-0049](0049-report-port-readiness-and-starvation-and-keep-the-forward-buffer-in-umbra.md)). A port that
   silenced its renderer on its own would leave the page showing a playing element with no sound and no `pause`.
2. **No field carries the settings.** Umbra owns settings and a port never reads them. `PlayerConfig` carries the
   sync and display policy, but nothing about the audio session, so `audio.session.*` cannot reach `penumbra/apple`.

## Decision drivers

- One owner of the element state: Umbra decides what `paused` is, whatever asked for the change.
- A late resume must never override the page. The user's last `play()` or `pause()` wins.
- The port stays free of Umbra headers and of settings storage.
- Settings reach a port in the way display settings already do, so a recreated player starts with the values in force.
- The contract change is additive and costs a port that has no audio session nothing.

## Considered options

For the request:

1. **A new `PlayerEvent` alternative, `PlaybackRequested`, with a pause and a resume request.** Umbra runs its own
   pause and play algorithms.
2. **Reuse `StateChanged`** with a new `PlayerState` for "paused by the platform". It overloads the presentation
   states, which describe the pipeline and not the element, and gives a resume no meaning.
3. **A callback interface on the port** that Umbra installs and the port calls from any thread. It adds a second
   delivery path beside `CallbackDispatcher`, with its own ticket and thread rules.
4. **The port silences itself** and Umbra notices the clock stopping. The element never fires `pause`, and the page
   cannot tell an interruption from a stall.

For the settings:

1. **A value structure in `PlayerConfig` and a live setter on `PlaybackControl`**, as for `DisplaySettings`.
2. **Port options**, read from the settings by the embedder. Umbra's settings would no longer be the single source,
   and the live keys would need a second route.

## Decision

Chosen options: **1 and 1.** The contract version becomes 29.

### The request

`PlaybackRequested` carries a `PlaybackRequest`, `kPause` or `kResume`, and travels in `PlayerEvent::detail` with the
current ticket, so `CallbackDispatcher`, the ticket rules and the delivery thread are the ones every other event
uses. Umbra's `PlaybackStateMachine` handles it on the control sequence:

- `kPause` while the element is playing runs the internal pause (`timeupdate`, `pause`, pending `play()` promises
  reject with `AbortError`, the rate goes to zero) and records that the port caused the pause.
- `kResume` runs the internal play (`play`, `playing`) only while that record stands, the element is paused, it has
  not ended, it has no error and the autoplay policy allows playback.
- Any `play()` or `pause()` call of the page and any load clear the record. A `kPause` on a paused element does not
  set it.

The port keeps no policy about the element. It reports `IsPlaying` from the rate Umbra last set and from its own last
request, which closes the window between asking and Umbra's rate change.

### The settings

`AudioSessionSettings` (`manage`, `category`, `mode`, `route_sharing_policy`, `resume_after_interruption`,
`pause_on_route_loss`) is a public value type in `port_types.h`, with an `operator==`. `PlayerConfig::audio_session`
carries it at creation. `PlaybackControl::SetAudioSessionSettings` carries a change, with a default that returns OK.
Umbra resolves the six keys when a source loads, calls the setter when one of the two live keys changes, and
repeats the values in force in a recreated player. `AudioSessionConfig` of the Apple port is an alias of the same
structure, so the port converts nothing.

### The Apple wiring

`CreateSampleBufferPlayer` takes an `AudioSessionFactory` among its dependencies and attaches a session only to a
player with an audio stream. The system factory builds the backend (`AvAudioSessionBackend` on iOS and tvOS, a
no-op on macOS, which has no `AVAudioSession`), a controller and the notification bridge, and runs all three on one
private serial operation queue, so the controller never races the control sequence. The player owns the attachment
and releases it, which deactivates a managed session, when it is destroyed. A failed activation is logged by the port
and leaves a working player without a session, because a session that another app holds must not make a video
unplayable. The URL player takes no session: AVPlayer handles its own interruptions.

## Consequences

- Good, because `pause` fires exactly once per interruption and the page's `paused` stays true to the audio.
- Good, because a user who pauses during a call is not resumed against their choice.
- Good, because the Web, desktop and reference ports need no code; the new event alternative and the setter have
  defaults, and a port that names the event variant follows the wider type.
- Good, because a future Android port can send the same request for audio focus loss and noisy-intent events.
- Bad, because `kApiVersion` changes and every port is rebuilt against it.
- Bad, because Umbra pauses through a port message, one control-sequence hop after the system's own pause, so there
  is a short window where `paused` is still false. The renderer is already silent by then.
- Bad, because the simple `IsPlaying` hides a user `play()` during an interruption until Umbra's rate change arrives.

## Pros and cons of the options

**`PlaybackRequested` (chosen).**

- Good, because the ticket and ordering guarantees are the existing ones.
- Bad, because it widens `std::variant` in the places that spell it.

**`StateChanged` with a new state.**

- Bad, because presentation states describe the pipeline, and a platform pause would collide with `kReady`.

**A callback interface.**

- Bad, because it duplicates the dispatcher.

**Silencing in the port.**

- Bad, because the element and the page diverge.

## References

- [Apple: AVAudioSession interruptions](https://developer.apple.com/documentation/avfaudio/avaudiosession/interruptionnotification)
- [Apple: routeChangeNotification](https://developer.apple.com/documentation/avfaudio/avaudiosession/routechangenotification)
- [ADR-0016](0016-penumbra-port-contract.md), [ADR-0045](0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md),
  [ADR-0049](0049-report-port-readiness-and-starvation-and-keep-the-forward-buffer-in-umbra.md),
  [ADR-0067](0067-play-apple-sample-buffers-through-a-port-owned-player-that-reuses-the-presentation-controller.md)
- [Port contract](../architecture/port-contract.md#platform-playback-requests), [Apple audio](../architecture/apple-audio.md)
