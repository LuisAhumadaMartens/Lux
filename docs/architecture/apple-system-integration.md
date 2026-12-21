# Apple system integration

[ADR-0045](../adr/0045-render-apple-playback-from-sample-buffers-with-an-avplayer-capability-in-m7.md) renders Apple
playback from sample buffers, so the system does not see a playing item unless Lux tells it. Two parts of
`penumbra/apple` do that: the Now Playing controller and the Picture in Picture model. Both are free of Umbra types. They
reach the engine through the small `TransportControl` interface (`Play`, `Pause`, `SeekTo`, `CurrentTimeSeconds`)
and take every input as a plain value, so the same logic runs against a fake in tests and against the real engine
in an app. They build only with `LUX_PORT=apple`.

## Now Playing and remote commands

`NowPlayingController` keeps `MPNowPlayingInfoCenter` and `MPRemoteCommandCenter` in step with the engine through a
`NowPlayingBackend`. `MediaPlayerNowPlayingBackend` is the Media Player implementation; tests use a spy.

**Published fields.** Title, artist, album, elapsed time, playback rate and the live flag are published. The
duration is published only for on-demand content of known length. The rate is the engine rate while playing and
zero while paused, which is what the system needs to extrapolate the lock-screen position. Artwork is not
published yet.

**Update policy.** The system advances the position itself from the published elapsed time and rate. The
controller therefore publishes again only when something the system cannot predict changes: the metadata, the
effective rate, the live flag, the duration, or an elapsed time that differs from the extrapolated position by
more than 250 ms. This tolerance matches the default `player.events.timeupdate_interval_ms`. If the host uses
a shorter interval, pass that interval in seconds as `position_tolerance_seconds` when constructing the
controller. The caller passes a monotonic wall-clock reading with each state. A tick that agrees with the
extrapolated position within the tolerance keeps the current publication.

**Remote commands.** Play, pause, toggle, skip forward, skip backward and change playback position are handled.

| Situation | Play, pause, toggle | Skip forward and backward | Change position |
|-----------|---------------------|---------------------------|-----------------|
| No item published | Not enabled; refused as having no actionable item | Not enabled | Not enabled |
| On demand | Enabled | Enabled | Enabled |
| Live with a DVR window | Enabled | Enabled | Off, because the duration is unknown |
| Live without a DVR window | Enabled | Off | Off |
| Non-skippable ad break (`seek_locked`) | Enabled | Off | Off |

A seek command that still arrives while its command is switched off returns a command-failed status and changes
nothing. Skips are relative to the engine's current time, not to the last published time, and every seek target
is clamped to zero and, for on-demand content, to the duration. Non-finite values are refused. The skip interval
offered to the system comes from `ui.controls.seek_step_ms`.

**Threading.** The Media Player framework calls the command handlers on an arbitrary queue. The controller is not
thread-safe: the integration that owns it must forward calls to the thread that owns the engine, as it does for
every other Penumbra entry point.

**Setting.** `ui.now_playing.enabled` (default true) turns the whole integration off. A controller that is switched off
registers no handlers and publishes nothing.

## Picture in picture

`PictureInPictureModel` holds the decisions behind the sample-buffer Picture in Picture window, and
`SampleBufferPictureInPicture` binds it to `AVPictureInPictureController` through
`AVPictureInPictureSampleBufferPlaybackDelegate`.

| Delegate callback | Behaviour |
|-------------------|-----------|
| Time range for playback | On demand: zero to the duration. Live with a DVR window: the seekable window. Live without a window, or an unknown duration: an indefinite range, which hides the scrubber. |
| Is playback paused | The inverse of the engine's playing state. |
| Set playing | Calls `Play` or `Pause` on the engine. |
| Skip by interval | Seeks relative to the engine time, clamped to the range. Always calls the completion handler. Does nothing while the seekable window is locked by a non-skippable ad or when the content is live without a window. |

`ui.pip.enabled` and `ui.pip.auto_enter` already exist and configure the model. Automatic entry from inline
playback applies only on iOS and iPadOS, where `canStartPictureInPictureAutomaticallyFromInline` exists, and only
while playback is running. The host app must declare the `audio` background mode, or the system refuses to start
Picture in Picture and background audio.

Captions that Lux draws as overlay views are not part of the video layer, so they are not visible in the
Picture in Picture window. The text-track mirroring setting `ui.pip.mirror_captions` is not wired here.

## Tests

`penumbra_apple_now_playing_test` covers position correction at the default and a shorter update interval,
publish throttling, command availability for each situation in the table, clamping, refused input, and teardown. The
Media Player cases run on macOS against the real info and command centres. The delegate cases call the delegate
methods directly, and the controller cases run only where `AVPictureInPictureController` reports support.

```sh
cmake --preset debug -DLUX_PORT=apple -B build/apple
cmake --build build/apple --target penumbra_apple_now_playing_test
ctest --test-dir build/apple -R penumbra_apple_now_playing_test
```

## Not covered yet

- Starting Picture in Picture from the UI and automatically on backgrounding needs the SwiftUI renderer and a real
  device ([#210](https://github.com/LuisAhumadaMartens/Lux/issues/210)).
- Checking the Picture in Picture time range against live and DVR streams waits for the live timeline
  ([#218](https://github.com/LuisAhumadaMartens/Lux/issues/218)).
- Lock-screen, system control and headphone behaviour needs a reference iPhone.
- The AirPlay route picker and the documentation of observed AirPlay behaviour need a device. Video hand-off needs
  the `AVPlayer` capability ([#364](https://github.com/LuisAhumadaMartens/Lux/issues/364)).
- Mirroring captions into the Picture in Picture window.
- Artwork for Now Playing.
