# Android Kotlin SDK

The Kotlin SDK is the `:core` module (`cat.lux:lux-core`). `cat.lux.core.LuxPlayer` follows the shape of
`HTMLMediaElement` and sits on the [JNI bindings](android-jni.md). It draws nothing and holds no advertising code.
`cat.lux.core.LuxUi` gives a renderer the state of the controls, described under [UI projection](#ui-projection).

## Threads

A player belongs to the looper it was created on, the main looper by default. Create it, use it and close it on
that thread. State and events are published from the same thread. The suspending functions may be called from any
dispatcher, because they move to the player's looper themselves.

## State and events

| Member | Type | Content |
|--------|------|---------|
| `playbackState` | `StateFlow<LuxPlaybackState>` | Source, paused, ended, seeking, ready and network state, autoplay, loop, muted, volume, rate and error |
| `timeline` | `StateFlow<LuxTimeline>` | Current time, duration, buffered and seekable ranges |
| `tracks` | `StateFlow<LuxTrackList>` | The audio, video and text tracks |
| `events` | `SharedFlow<LuxQueueEntry.Event>` | Media events in order, each with its detail text |

`playbackState` and `timeline` are refreshed after a change made through the player and before each event is
published. `tracks` is read again after a new source, `load()`, a track selection, a change of a text track's mode
or a track added through the player, and before a track event, `emptied` or `loadedmetadata` is published. The
state flows hold the latest state, so a collector of `events` that runs late can read a later one. Position follows
the `timeupdate` cadence. `events` has no replay and drops nothing for a slow collector, whose entries wait in
memory. As in HTML, a new source or `load()` discards the events that Lux has not yet delivered. After `close()`
the state flows keep their last values.

Java callers, and Kotlin callers that do not use coroutines, set `LuxPlayer.listener` instead.
The [instrumented Java playback sample](../../antumbra/android/core/src/androidTest/java/cat/lux/core/JavaPlaybackTest.java)
shows how to create a player on the main looper, set an HTTP source, play it, receive the terminal event and
close the player. The test waits on the instrumentation thread, leaving the player looper free to deliver events.

Run the sample with an Android emulator connected.

```sh
cd antumbra/android
./gradlew :core:connectedDebugAndroidTest -Pandroid.testInstrumentationRunnerArguments.class=cat.lux.core.JavaPlaybackTest
```

Errors have the shape that [the JNI bindings](android-jni.md) describe.

## Suspending calls

- `prepare(source)` sets the source, loads it and returns at `loadedmetadata`. A load error throws
  `LuxPlaybackException`. A new source, `load()`, a second `prepare` or `close()` cancels the call.
- `awaitPlay()` is `play()` as a promise: it returns when playback is allowed and throws `LuxPlayException` with the
  `play()` result otherwise. `close()` cancels it. The request identifiers from 2^62 up belong to this call, and
  `play(requestId)` rejects them.

## Tracks and cues

Collect `tracks` to follow the track lists. `audioTracks`, `videoTracks` and `textTracks` return snapshots, so
read them again after the matching track event.
`selectAudioTrack`, `selectVideoTrack` and `clearVideoTrackSelection` return whether the request was accepted.

A text track is addressed by its position in `textTracks`, which `addTextTrack` and `addTextTrackFromUrl` return.
The positions change when a new source replaces the tracks. `setTextTrackMode`, `activeCues`, `cues`, `addCue`,
`addBitmapCue` and `removeCue` take that position. A `LuxTextCue` or `LuxBitmapCue` without an `id` receives one,
and `addCue` and `addBitmapCue` return `null` when the track rejects the cue. `cues` lists styled cues only.
`addTextTrackFromUrl` throws with `LuxStatus.Unsupported` while the port has no HTTP transport.

## An application's own HTTP stack

Pass a `LuxHttpTransport` to the constructor to carry every request of one player through the application's stack,
for example to add authentication, certificate pinning or a cache.

```kotlin
val player = LuxPlayer(httpTransport = { request, exchange -> myStack.start(request, exchange) })
```

`start` returns a `LuxHttpTask` that the player cancels, pauses and resumes. The application answers through the
`LuxHttpExchange` from any thread: `respond`, `receive` for each part of the body, then `finish`, or `fail`.
The transport replaces the stack of the port, so the application takes over what
[the networking page](android-networking.md) describes, including certificate checks, proxies, cookies and
redirects. See [the JNI bindings](android-jni.md#host-http-transport) for the rules at the boundary.

## Ad breaks, timed metadata and captions

The `set…AdBreaks` calls, `reportClientSideAdBreak`, `endClientSideAdBreak`, `adBreaks`, `currentAdBreak`,
`canSkipAdBreak` and `skipAdBreak` mirror the C API. `currentAdBreakTime` is `NaN` outside a break.

`setAdTimeMapping` installs a `LuxAdTimeMapping` for a provider, such as server-side insertion, that alone knows how
stream time relates to content time. `null` removes it. Lux calls the mapping on the thread of the player, during its
own calls, and often: each method must answer at once and must not call back into the player. An exception from a
method is logged and cleared. A time that could not be converted is `NaN`, so `contentTime` is `NaN` and
`seekToContentTime` returns `false`. The identifier of a break may hold at most 256 bytes of UTF-8, and a longer one
counts as no break.

`prepareLinearAd`, `startLinearAd`, `setLinearAdPaused`, `setLinearAdBreakTime` and `endLinearAd` play ad media on
the content's decoder and surface ([linear ad playback](linear-ad-playback.md)). They are what a provider such as
the IMA `VideoAdPlayer` calls. `linearAd` and `preparedLinearAd` are snapshots that the provider reads when it reports
progress; the player sends no events for an ad. A `LuxLinearAd` has a `null` duration until the media reports one.

`adRestrictions` and `timedMetadata` are cold flows. Lux records these items only while at least one collector is
active, and both flows complete when the player closes.

`takeCaptionFrame()` returns the caption frame as JSON when it changed since the last call, and `null` otherwise.

## Lifecycle

`LuxLifecycleObserver` is optional. Add it to a `LifecycleOwner` to pause at `onStop`, subject to
`playback.lifecycle.pause_on_stop` (default true) and `playback.background.enabled` (default false), and to close
the player at `onDestroy`. A rotation destroys an
activity, so keep a player that must survive it in a `ViewModel` and leave the observer out. `LuxPlayer` is also
`AutoCloseable`.

## Video

`setVideoSurface` gives the player the `Surface` that it draws into, and `null` takes it away. It may be called
before or after a source is set. The [Android port](android-port.md) says what the port does with it.

## System media integration

The media session, audio focus and picture-in-picture are in the optional `:session` module; see
[Android system media integration](android-media-session.md).

## Settings

`cat.lux.settings.LuxSettings` is generated from [the settings schema](../reference/settings/README.md) and holds a
typed `LuxSettingKey` for every Android and Google TV key. Enumerated settings have their own Kotlin enumeration.
`getSetting`, `setSetting`, `setAppSetting` and `resetUserSetting` accept either a typed key or the key name.

## Logs and traces

`LuxPlayer` takes an optional `LuxLogSink` and an optional `LuxTraceSink` when it is created. They receive the
records that `PlayerOptions::log_sink` and `PlayerOptions::trace_sink` receive in C++, which are the records of the
player itself. Records that other parts of the engine write through `umbra::observability` go to the port's log output
and do not reach these sinks.

```kotlin
val player = LuxPlayer(
    logSink = { record -> Log.i("Lux", "${record.category} ${record.message} ${record.fields}") },
    traceSink = { record -> Log.d("Lux", "${record.phase} ${record.name} ${record.value}") },
)
player.setSetting(LuxSettings.OBSERVABILITY_TRACE_CATEGORIES, listOf("player"))
```

`observability.log.level` and `observability.log.categories` filter the log records. No trace record is produced until
`observability.trace.categories` names a category. The native callback runs inside a call into the engine, so the SDK
copies each record and posts it to the looper of the player. A sink may therefore call the player, and a record that
was already posted is still delivered after `close`.

## UI projection

`LuxUi(player, layout, rightToLeft, drawsThemeLayout)` attaches the [headless UI state machine](ui.md) to a player
through the C ABI
of the [UI projection](ui-projection.md). It is the Android counterpart of the web `LuxUi` class: a renderer, such as
[the Compose one](android-compose.md), draws what it publishes and sends intents back. It decides no behaviour.

| Member | Content |
|--------|---------|
| `controls`, `menu`, `seekBar`, `focus`, `announcements`, `modes` | One `StateFlow` for each section of the view model |
| `themeLayout` | The [`layout` section](ui-projection.md#layout): the regions, rows and items of the layout that the theme selected for the layout class, with the controls placed |
| `send(intent, argument, value)`, `dispatchKey(name)` | Input, with the generated `LuxUiIntent` kinds and the shared keyboard map |
| `effects`, `listener` | Host effects, such as a fullscreen request or a custom control activation, in order |
| `getSetting(key)` | A setting of the player, for a renderer that reads how the application configured it |
| `notifyPresentation(mode)` | The presentation mode that the platform reached |
| `reportPresentationAvailable(mode, available)` | Whether the host can enter fullscreen or picture-in-picture. The `pip` control is shown only after the application reports it available, and the SDK does not report it itself |
| `registerControl`, `updateControl` | Application controls |
| `reportContexts`, `reportGamut` | The colour scheme, contrast, density, motion, dynamic range and gamut of the host, for the theme |
| `reportAdEvent` | What a provider that the host runs observed, so that the machine enters and leaves ad mode |
| `nowUs()` and `LuxUiSeekBar.positionUsAt(nowUs)` | The playhead between frames, on the machine's clock |

A `LuxUi` follows the thread rule of its player. It takes a new frame after each of its own calls and each time the
player drains its queue, and only a section that changed is read and published again. A renderer that collects
`seekBar` apart from `controls` therefore does not redraw the controls when the position moves. A player has at most
one `LuxUi`. `close()` detaches it and the player keeps playing; closing the player releases it.

A `SharedFlow` does not replay, so set `listener` or collect `effects` before the first intent that can raise one.

`reportAdEvent` takes the vocabulary of
[ADR-0077](../adr/0077-report-provider-ad-events-to-the-ui-over-the-c-abi.md). `podPosition` starts at zero, and a
time that is negative or `NaN` is unknown. The skip, pause and resume requests come back as effects.

`drawsThemeLayout` is the `draws_theme_layout` member of `lux_ui_config`. It is `true` by default, because the
[Compose renderer](android-compose.md#theme-layouts) places its controls from `themeLayout`, and the order of
`controls` and the focus graph then follow the layout of the theme. A renderer that places controls by their `slot`
passes `false`: `themeLayout` stays inactive, and the controls and their focus graph are those of a UI without a
layout. Either way the binding takes every section of a frame, so a section that a later release decodes needs no
change to the native code.

Of the theme sections of the view model, only `layout` is decoded so far.

[`LuxUiGoldenTest`](../../antumbra/android/core/src/test/kotlin/cat/lux/core/LuxUiGoldenTest.kt) decodes every
[shared state-machine vector](../../test/umbra/ui/golden) and writes it back, so a member that the decoder drops or
changes fails the test. [`LuxUiTest`](../../antumbra/android/core/src/test/kotlin/cat/lux/core/LuxUiTest.kt) covers
refresh, effects and lifetime against fake bindings, and
[`LuxUiBindingsTest`](../../antumbra/android/core/src/androidTest/kotlin/cat/lux/core/LuxUiBindingsTest.kt) runs
against the native library on an emulator.

## Themes

A UI draws the theme that `ui.theme.id` and `ui.theme.options` select, and follows them while it lives.
`LuxPlayer.registerTheme` adds a `.lux` bundle to the themes of a player and `LuxPlayer.themeReport` says why a
registration or a selection was refused ([UI projection](ui-projection.md#switching-and-registering-themes)). The
Compose renderer draws the [layout of the theme](android-compose.md#theme-layouts) and follows a live switch. It does
not draw the other theme values yet.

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

## API coverage

[Kotlin binding coverage](../api/kotlin/bindings-coverage.md) records the Kotlin surfaces, exclusions and
follow-up issues for the installed headers. `tools/android/kotlin_coverage.py` scans the source include directories
that CMake installs and checks the declarations, JNI sources and recorded Kotlin API. The scan includes desktop
and port headers that only some packages install. The `kotlin_bindings_coverage_test`
CTest and the Android tooling tests fail when something new is neither bound nor excluded, when a named Kotlin member
is missing, or when the report is out of date. Each bound player or text track declaration also needs a reference
to one of its Kotlin entry points in an Android instrumented test. The source check matches the owning type and member
on explicitly typed local variables and simple parameter declarations. A plain property assignment counts as a write.
The emulator tests verify behaviour through JNI.

`tools/android/kotlin_cpp_classifications.json` records the remaining names by installed header and scope.
Repeated names record overloads. When a declaration changes the inventory, classify it through a Kotlin binding,
name its follow-up issue or submit a reason to exclude it. The check rejects new declarations and stale inventory
entries before report generation. A bound entry names its Kotlin class, and each listed constant must have a member
of that class in the recorded public API.

Public forward declarations of classes, primary class templates, unions, and opaque enums count towards the
inventory. At namespace scope, the scan also counts unqualified class and union tags in simple return and
parameter types. Those tags can declare a type on first use. Repeated declarations in the same scope and
header share a single entry with the definition. The scan joins continued source lines before reading
declarations and directives.

For more complex declarators, including class members that use an elaborated type, declare the type separately
and refer to it by name without the class key. The scan rejects those elaborated forms and forward
declarations of template specialisations.

The scanner is not a C++ compiler, so it stops on anything it does not recognise instead of leaving it out. It
accepts one public header install rule, `install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")`,
and rejects other forms, such as single header files, file sets or header properties. It also rejects installed
files without a header suffix and declarations it cannot name, such as those written through a function-like
macro. The only single files it accepts are `.cmake` package files, installed under their own names. A
`cmake_language` call has to name the command it runs, so that the command is never `install` or a variable.

Reading the CMake files cannot follow every way a build can reach `install`, such as generated code. The
`lux_installed_consumer` CTest therefore also installs the build and fails on any installed header that the scan did
not find.

Names in a `detail` or `internal` namespace are not part of the API. An inline namespace with either name is rejected,
because its names are visible from the enclosing namespace.

Friend functions are part of the API in any section, including those of private nested classes, because
argument-dependent lookup finds them. The scan counts them all and rejects a `friend` it cannot attribute to a class.

The scanner reads every branch of a preprocessor conditional. Each branch has to hold whole declarations, with
balanced brackets and no access label of its own, apart from the `extern "C"` wrapper under `#ifdef __cplusplus`.
A macro may only be empty or stand for a literal value. Extend `tools/android/cpp_inventory.py`, with a test, when a
header or an install rule needs a new form.

After adding the binding or the exclusion, regenerate the report:

```sh
python3 tools/android/kotlin_coverage.py --output
```

## API reference

[ADR-0022](../adr/0022-documentation-site-and-api-reference.md) keeps the descriptions out of the sources.
[`docs/api/kotlin/sdk.md`](../api/kotlin/sdk.md) holds one entry for each public declaration that is written by hand.
The declarations in `antumbra/generated` take their text from the settings schema, the error catalogue, the ABI
schema and the [C API reference sidecar](../api/cpp/lux/c_api.md). `tools/android/kotlin_reference.py` adds the text
as KDoc to a copy of the sources under `core/build`, which Dokka reads with undocumented declarations and warnings
treated as failures. The `cat.lux.port` package is the platform port and is left out.

The `kotlin_reference_test` CTest fails, without an Android toolchain, when a public declaration has no description,
when an entry names no declaration or appears twice, and when an entry repeats a generated description. After adding
a public declaration, add its entry:

```sh
python3 tools/android/kotlin_reference.py --check
```

With an Android toolchain, build the pages into `core/build/dokka/html`:

```sh
cd antumbra/android
./gradlew :core:dokkaGeneratePublicationHtml
```

The Android workflow builds them and uploads the `kotlin-api-reference` artefact. They are not on the site yet.

## Tests

The JVM tests in `core/src/test` drive the player through fake bindings and a fake looper, including a Java caller.
The instrumented tests in `core/src/androidTest` run the same surface against the native library on an emulator.
