# Apple audio

[ADR-0045](../adr/0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md) makes the
audio renderer and the `AVSampleBufferRenderSynchronizer` the master clock of the Apple sample-buffer path.
[#205](https://github.com/LuisAhumadaMartens/Lux/issues/205) builds the audio half of that path in
`penumbra/apple`. Everything here builds only with `LUX_PORT=apple` and uses no Umbra header. The options arrive as
`AudioSessionConfig`, an alias of `penumbra::AudioSessionSettings`, which Umbra fills from the settings and hands
over in `PlayerConfig::audio_session`.

| Piece | Target | Purpose |
|-------|--------|---------|
| `CreateAudioFormatDescription`, `CreateAudioSampleBuffer` | `penumbra::apple_core_media` | Turn compressed audio into `CMSampleBuffer` objects. |
| `SampleBufferAudioOutput` | `penumbra::apple_audio` | Owns the renderer and the synchroniser; maps volume, mute, rate, and pitch. |
| `AudioSessionController` | `penumbra::apple_audio` | Decides what interruptions and route changes do to playback. |
| `AudioSessionNotificationBridge` | `penumbra::apple_audio` | Feeds `AVAudioSession` notifications to the controller. |
| `AudioSessionAttachment` | `penumbra::apple_audio` | Runs the controller, the bridge and the backend of one player on a private serial queue. |
| `AvAudioSessionBackend` | `penumbra::apple_audio` (iOS and tvOS only) | Calls `setCategory` and `setActive`. |

## Format descriptions and sample buffers

AAC, AC-3 and E-AC-3 are supported; any other codec returns `Unimplemented`, and the port has to decode it to PCM
before it reaches the renderer. Each description carries the sample rate, the channel count,
a channel layout chosen from the channel count (mono to 7.1, otherwise discrete) and the packet size of the codec
(1,024 frames for AAC, 1,536 for AC-3 and E-AC-3).

- **AAC** needs the `AudioSpecificConfig` as `StreamInfo::codec_config`. Core Audio expects it wrapped in an MPEG-4
  elementary stream descriptor, so the converter builds that wrapper and passes it as the magic cookie. A missing
  or oversized configuration is refused with `InvalidArgument`. When `aac_framing` is `kAdts`, the seven or nine
  byte ADTS header is dropped and a frame whose declared length differs from the sample is refused.
- **AC-3 and E-AC-3** carry no cookie. Core Audio reads the stream parameters from the syncframe.
- A sample buffer holds one packet. The presentation time comes from `EncodedSample::pts`; the duration is the
  codec's frame count at the stream sample rate. Encrypted samples are refused with `Unimplemented`, as for video.

Lux hands compressed AC-3 and E-AC-3 packets to the renderer and makes no passthrough choice of its own. Whether a
route passes them through or the system decodes them to PCM is a system decision that still needs a manual check on
an Apple TV.

## Renderer output

`SampleBufferAudioOutput` attaches one `AVSampleBufferAudioRenderer` to one `AVSampleBufferRenderSynchronizer`.
The video renderer of #204 attaches to the same synchroniser, which is what keeps the two in step.

- `SetVolume`, clamped to the range zero to one, and `SetMuted` map onto the renderer properties of the same names.
- `Play(time, rate, preserve_pitch)` starts the synchroniser at a media time and rate; `SetRate` changes the rate;
  `Pause` sets it to zero. Rates are finite and not negative.
- Pitch preservation selects `AVAudioTimePitchAlgorithmSpectral`; turning it off selects `Varispeed`, so the pitch
  follows the rate. Pitch preservation is on by default, as `HTMLMediaElement.preservesPitch` is.
- `Rate()` and `CurrentTime()` read the synchroniser's timebase. Apple applies rate and time changes to that
  timebase asynchronously. The clock tests use its effective rate change notification to wait for the requested
  rate and allow the test renderer to start without queued audio.
- A renderer that fails reports its error through `Status()`, and `Enqueue` returns that status.

## Audio session

`AudioSessionController` runs on one serial context, normally the main queue, and never blocks. It owns the policy;
the backend and the playback object are injected, so the unit tests drive it with spies.

| Event | Behaviour |
|-------|-----------|
| `Activate` | When `audio.session.manage` is true, sets category, mode and route sharing policy, then activates the session. Does nothing for an unmanaged session. |
| Interruption began | Pauses playback if it was playing and remembers that. A second began notification is ignored. |
| Interruption ended | Resumes only when playback was running before, the system passed `shouldResume`, `audio.resume_after_interruption` is true and, for a managed session, reactivation succeeds. Playback that the user restarted in the meantime is left alone. |
| Route change, old device unavailable | When `audio.pause_on_route_loss` is true, pauses playback and cancels a pending resume, so that headphones unplugged during a call do not start playing through the speaker. |
| Other route changes | Ignored. |
| `Deactivate` | Releases a managed session and tells other audio apps they may resume. |

The controller does not touch playback itself. Its `PlaybackControl` is the player: `IsPlaying` is true after Umbra
set a non-zero rate and after a resume request, and false after a pause request or a zero rate. `Pause` and `Resume`
send `PlaybackRequested` with the player's current ticket on the control runner, and Umbra runs its own pause and
play algorithms, so the element fires `pause` and `play`
([platform playback requests](port-contract.md#platform-playback-requests),
[ADR-0074](../adr/0074-let-a-port-ask-umbra-to-pause-and-resume-and-pass-audio-session-settings-in-the-player-config.md)).
A page that calls `play()` or `pause()` after the request cancels the resume.

With `audio.session.manage` set to false the controller never calls the backend, so Lux calls neither `setCategory`
nor `setActive`; it still observes notifications, because that changes nothing in the session.

The long-form video route sharing policy exists only on iOS and requires the playback category, so the backend uses
the default policy with the ambient category and ignores the policy on tvOS.

## Attaching the session to a player

`CreateSampleBufferPlayer` takes an `AudioSessionFactory`, and `ApplePort` supplies `CreateSystemAudioSession` unless
the embedder sets `ApplePortOptions::audio_session_factory`. A player attaches a session only when it has an audio
stream. The attachment activates a managed session when the player is created and deactivates it when the player is
destroyed.

- The system attachment runs the controller, the bridge and the backend on one private serial `NSOperationQueue`, so
  notifications, activation and policy changes never overlap, and the player's own state is read through an atomic.
- Destroying the attachment removes the observers first, then deactivates on the queue and waits for it, so no
  notification reaches a controller that is gone.
- `PlaybackControl::SetAudioSessionSettings` reaches the controller as a policy change, so
  `audio.resume_after_interruption` and `audio.pause_on_route_loss` apply to the next notification. The other four
  keys apply at the next load.
- When activation fails, for example because another app holds the session, `ApplePort` logs a warning and the
  player works without a session.
- macOS has no `AVAudioSession`: the attachment there uses a backend that does nothing and observes notifications
  that nothing posts, so the same code path runs in the macOS tests.
- The URL player takes no session; AVPlayer handles its own interruptions.

## Settings

The keys live in `settings/schema/audio.toml`. The issue named them `apple.*`, but ADR-0017 keeps platform names out
of key names and the schema validator enforces it, so they carry the `audio.` prefix.

| Key | Default | Applies |
|-----|---------|---------|
| `audio.session.manage` | true | Next load |
| `audio.session.category` | `playback` | Next load |
| `audio.session.mode` | `movie_playback` | Next load |
| `audio.session.route_sharing_policy` | `long_form_video` | Next load |
| `audio.resume_after_interruption` | true | Live |
| `audio.pause_on_route_loss` | true | Live |

## Tests

`penumbra_apple_audio_test` covers the controller with spies, the notification bridge and the attachment with a private
`NSNotificationCenter`, and the output against the real renderer and synchroniser. `penumbra_apple_player_test` covers
the requests and `IsPlaying` of the player, and `penumbra_apple_port_test` covers the factory and the live settings. The notification names and keys
and the raw values of the interruption and route-change enumerations are literals on macOS, where `AVAudioSession`
does not exist. On iOS and tvOS the same file uses the SDK constants and `static_assert`s that the literals match,
so a drift fails the build of those slices. `penumbra_apple_core_media_test` adds the audio conversions, including
a decode of an AAC packet through `AudioConverter` with the generated cookie.

Build and run them on macOS with:

```sh
cmake --preset debug -DLUX_PORT=apple -B build/apple
cmake --build build/apple --target penumbra_apple_audio_test penumbra_apple_core_media_test
ctest --test-dir build/apple -R 'penumbra_apple_(audio|core_media)'
```

The Swift package simulator tests play a local AAC clip with session management off. They post interruption
and route-change notifications and check the public playback events and paused state. The backend spy tests verify
that an unmanaged session makes no configuration or activation calls. Device A/V sync and HDMI passthrough
measurement remain separate checks under [#205](https://github.com/LuisAhumadaMartens/Lux/issues/205).

## Not covered yet

- The A/V offset at rates from 0.5 to 2.0 needs the measurement tool of #93 on a device.
- The enqueue loop with back-pressure, seek flushes and the wiring of the output to the playback state machine
  belong with the renderer work in [#204](https://github.com/LuisAhumadaMartens/Lux/issues/204).
- `AvAudioSessionBackend` and real interruptions need a device or a simulator, because macOS has no `AVAudioSession`;
  that belongs with [#202](https://github.com/LuisAhumadaMartens/Lux/issues/202).
- Passthrough on an HDMI receiver is a manual check on an Apple TV.
