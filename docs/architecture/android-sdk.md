# Android Kotlin SDK

The Kotlin SDK is the `:core` module (`cat.lux:lux-core`). `cat.lux.core.LuxPlayer` follows the shape of
`HTMLMediaElement` and sits on the [JNI bindings](android-jni.md). It holds no UI and no advertising code.

## Threads

A player belongs to the looper it was created on, the main looper by default. Create it, use it and close it on
that thread. State and events are published from the same thread. The suspending functions may be called from any
dispatcher, because they move to the player's looper themselves.

## State and events

| Member | Type | Content |
|--------|------|---------|
| `playbackState` | `StateFlow<LuxPlaybackState>` | Source, paused, ended, seeking, ready and network state, autoplay, loop, muted, volume, rate and error |
| `timeline` | `StateFlow<LuxTimeline>` | Current time, duration, buffered and seekable ranges |
| `events` | `SharedFlow<LuxQueueEntry.Event>` | Media events in order, each with its detail text |

Both state flows are refreshed after a change made through the player and before each event is published. They
hold the latest state, so a collector of `events` that runs late can read a later one. Position follows the
`timeupdate` cadence. `events` has no replay and drops nothing for a slow collector, whose entries wait in memory.
As in HTML, a new source or `load()` discards the events that Lux has not yet delivered. After `close()` the state flows keep their last values.

Java callers, and Kotlin callers that do not use coroutines, set `LuxPlayer.listener` instead.

Errors have the shape that [the JNI bindings](android-jni.md) describe.

## Suspending calls

- `prepare(source)` sets the source, loads it and returns at `loadedmetadata`. A load error throws
  `LuxPlaybackException`. A new source, `load()`, a second `prepare` or `close()` cancels the call.
- `awaitPlay()` is `play()` as a promise: it returns when playback is allowed and throws `LuxPlayException` with the
  `play()` result otherwise. `close()` cancels it. The request identifiers from 2^62 up belong to this call, and
  `play(requestId)` rejects them.

## Tracks and cues

`audioTracks`, `videoTracks` and `textTracks` return snapshots, so read them again after the matching track event.
`selectAudioTrack`, `selectVideoTrack` and `clearVideoTrackSelection` return whether the request was accepted.

A text track is addressed by its position in `textTracks`, which `addTextTrack` and `addTextTrackFromUrl` return.
The positions change when a new source replaces the tracks. `setTextTrackMode`, `activeCues`, `cues`, `addCue`,
`addBitmapCue` and `removeCue` take that position. A `LuxTextCue` or `LuxBitmapCue` without an `id` receives one,
and `addCue` and `addBitmapCue` return `null` when the track rejects the cue. `cues` lists styled cues only.
`addTextTrackFromUrl` throws with `LuxStatus.Unsupported` while the port has no HTTP transport.

## Ad breaks, timed metadata and captions

The `set…AdBreaks` calls, `reportClientSideAdBreak`, `endClientSideAdBreak`, `adBreaks`, `currentAdBreak`,
`canSkipAdBreak` and `skipAdBreak` mirror the C API. `currentAdBreakTime` is `NaN` outside a break.

`adRestrictions` and `timedMetadata` are cold flows. Lux records these items only while at least one collector is
active, and both flows complete when the player closes.

`takeCaptionFrame()` returns the caption frame as JSON when it changed since the last call, and `null` otherwise.

## Lifecycle

`LuxLifecycleObserver` is optional. Add it to a `LifecycleOwner` to pause at `onStop`, subject to
`playback.lifecycle.pause_on_stop` (default true), and to close the player at `onDestroy`. A rotation destroys an
activity, so keep a player that must survive it in a `ViewModel` and leave the observer out. `LuxPlayer` is also
`AutoCloseable`.

## Settings

`cat.lux.settings.LuxSettings` is generated from [the settings schema](../reference/settings/README.md) and holds a
typed `LuxSettingKey` for every Android and Google TV key. Enumerated settings have their own Kotlin enumeration.
`getSetting`, `setSetting`, `setAppSetting` and `resetUserSetting` accept either a typed key or the key name.

## API compatibility

The module compiles in Kotlin's explicit API mode. Its public API is recorded in
`antumbra/android/core/api/lux-core.api`, and the Android workflow fails when the compiled classes differ from it.
After an intended change, update the file and commit it with the change:

```sh
cd antumbra/android
./gradlew :core:apiDump
```

Without an Android toolchain, take the file from the `kotlin-api-dump` artefact of the failed run.

The dump is built with the task classes of JetBrains' binary compatibility validator, registered by hand because
its plugin creates no tasks with the Kotlin support built into Android Gradle Plugin 9. The generated
`cat.lux.settings` package is left out: the schema's alias and removal rules already govern settings keys, and each
new setting would otherwise change the dump.

## Tests

The JVM tests in `core/src/test` drive the player through fake bindings and a fake looper, including a Java caller.
The instrumented tests in `core/src/androidTest` run the same surface against the native library on an emulator.
