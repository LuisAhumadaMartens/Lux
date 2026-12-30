# Android JNI bindings

The Kotlin SDK reaches Umbra through one boundary: the public C ABI in `umbra/c_api`
([ADR-0038](../adr/0038-sdk-bindings-through-a-public-c-abi.md)). The JNI layer in
[`antumbra/android/core/src/main/cpp`](../../antumbra/android/core/src/main/cpp) is handwritten, has no
fbjni dependency and adds no behaviour of its own. Each native method forwards to one `lux_*` function and turns a
failed status into a Kotlin exception. The [UI projection](android-sdk.md#ui-projection) has its own class,
`cat.lux.core.LuxUiNative`, registered beside `cat.lux.core.LuxNative`.

The coroutine, lifecycle and typed settings surface above these calls is described in
[Android Kotlin SDK](android-sdk.md).

## Registration

`JNI_OnLoad` caches the `JavaVM`, the `LuxException` class and constructor, and `Runnable.run`, then registers
every native method of `cat.lux.core.LuxNative` with `RegisterNatives`. No `Java_*` symbol is exported, so the
library keeps hidden visibility apart from `JNI_OnLoad`. A failure in any step makes `System.loadLibrary` throw.

The consumer R8 rules keep `LuxNative`, its native methods and the `LuxException(int)` constructor, because
native code looks them up by name.

## Threads

The C ABI binds a player to the thread that created it, and every call from another thread returns
`LUX_STATUS_WRONG_THREAD`. `cat.lux.core.LuxPlayer` therefore requires a `Looper` (the main looper by default)
and must be created, used and closed on that thread.

The notify hook of ADR-0015 may fire on any Umbra thread and carries no payload. The JNI layer attaches the
calling thread on demand, calls `Runnable.run` on a global reference to the listener, and detaches the thread
when it exits through a `pthread` key destructor. `LuxPlayer` coalesces notifications into one posted drain on
its looper. A pending Java exception raised by the listener is described, cleared and logged, so it never
unwinds into Umbra. A timer on the same looper (16 ms by default) also drains the queue, because Umbra tasks
with a delay only run inside C ABI calls.

## References and ownership

- The listener global reference belongs to a native notifier that lives in a registry keyed by an opaque number,
  not by a pointer. The number is the `user_data` given to the C ABI, so a late notification for a destroyed
  player finds nothing and returns, and a reused address can never reach the wrong listener.
- `LuxPlayer.close()` destroys the native player first and then releases the notifier, which deletes the global
  reference. Closing twice is harmless. Using a closed player throws `IllegalStateException` before any native
  call.
- No JNI call creates local references in a loop; temporary references are deleted straight away.
- An ad time mapping crosses as a global reference to an adapter object. The C ABI releases it through the table's
  `release` function when the mapping is replaced or removed, or the player is destroyed. A call that the C ABI
  refuses releases it at once.
- `LuxNative.diagnostics()` returns the number of live native players and live global references, which the
  instrumented leak test compares before and after creating and closing 200 players. Leaked handles are
  reported, never used for cleanup.

## Data crossing the boundary

- Strings cross as UTF-8 `ByteArray`s, never as modified UTF-8, so supplementary characters and NUL survive.
- Calls that fill a caller buffer (`get_source`, settings, errors, event detail) ask for the size, allocate and
  retry up to four times if the value grew in between.
- Values that may be absent return `NaN` (live latency) or a two-element array (dates); Kotlin exposes them as
  nullable properties.
- The event queue is drained with `lux_player_poll_entry_with_detail` into two reusable primitive arrays, and
  Kotlin builds the generated `LuxEvent` classes from them. Unknown event types are skipped.

## Tracks, cues, ad breaks and metadata

A text track handle never crosses the boundary. Each call takes the position of the track, acquires the C handle
and releases it before it returns, so no Java object can leak one.

Styled cues cross as primitive arrays for the fixed fields of `lux_styled_cue` and `lux_styled_run`, and as one byte
array with the strings in the order the C API defines. `LuxCueCodec` writes and reads that array, including the
length of each class name in the byte order of the device.

## Host HTTP transport

`LuxPlayer(httpTransport = …)` hands the player a `LuxHttpTransport`, the Kotlin form of the `lux_http_transport`
table of [ADR-0078](../adr/0078-let-an-application-supply-the-http-transport-through-the-c-abi.md). The table's
functions call an internal `LuxHttpTransportAdapter` through one global reference, which the table's `release`
function deletes. When the C API refuses to create the player, the JNI layer deletes it itself.

- `start` passes the request as primitive values and byte arrays inside its own local frame. If the application's
  transport throws, the exception is logged and cleared and the request fails with a connection failure.
- The answer comes back through `lux_http_request_respond`, `_receive`, `_finish` and `_fail`, from any thread.
  These four return their status to Kotlin instead of throwing, because a late answer to a cancelled request is
  expected: `LuxHttpExchange` returns `false` for it and throws `LuxException` only for an answer that an open
  request cannot take.
- Body bytes are copied out of the Java array before the engine reads them, so the array can be reused at once.
- The adapter remembers a cancellation that overtakes `start`, so the application's task is still cancelled.

## Errors

A status other than `LUX_STATUS_OK` becomes `cat.lux.core.LuxException`, which carries the numeric status and the
generated `LuxStatus`. Kotlin throws only for programmer errors (a bad argument, a stale handle, the wrong
thread). Playback errors arrive as `LuxErrorEvent`s and through `LuxPlayer.error`.

`LuxPlayerError.code` is the media error code of HTML's `MediaError`: aborted, network, decode or source not
supported. `detail` is the catalogue code, read from the `LUX-` number that starts the message, and `rawCode` is the
number that the C API reports.

The four media error codes and their names are listed in
[`media_error_codes.txt`](../../test/fixtures/media_error_codes.txt). A C++ test compares the list with the player's
`MediaErrorCode`, a JVM test compares it with `LuxMediaErrorCode`, and a compile-time check in the C API keeps the
number it reports equal to the C++ one. A code that changes on one side only fails CI.

`cat.lux.ErrorCode` is generated from `errors/catalogue.toml`, like the C header. The instrumented tests compare
the native list of `LUX_ERROR_*` codes with the Kotlin enumeration, so a catalogue entry missing from either side
fails CI.

## Tests

[`LuxPlayerBindingsTest`](../../antumbra/android/core/src/androidTest/kotlin/cat/lux/core/LuxPlayerBindingsTest.kt)
runs with CheckJNI enabled on every image of the [emulator matrix](android-packaging.md#emulator-tests). CheckJNI
aborts the process on a JNI error, which fails the run. The tests cover the version handshake, status and error
code parity, property and settings round trips, exception mapping (wrong thread, bad index, stale handle), use
after close, the leak check and event delivery on the main looper.

The surface tests pass a live Android surface through JNI with a wrong thread and a destroyed handle and check
the resulting status codes. The playback test attaches a replacement surface before loading a video, verifies
that frames reach the replacement and that playback ends, then detaches it and checks the previous surface
for frames.

[`LuxPlayerPlaybackTest`](../../antumbra/android/core/src/androidTest/kotlin/cat/lux/core/LuxPlayerPlaybackTest.kt)
also plays an MP4 and an HLS stream through an application transport that answers from the test assets, at a host
name that does not resolve, and checks that closing the player releases the transport.

The `androidTest` dependencies (`androidx.test:runner`, `androidx.test.ext:junit` and `junit`) are
test-only and are not packaged into the AAR.

## Not bound yet

The UI's theme sections have no JNI binding. The [coverage report](../api/kotlin/bindings-coverage.md) lists the C++
declarations that the C ABI does not carry and the reason for each. The `Surface` reaches the
[Android port](android-port.md) through `LuxPlayer.setVideoSurface`.
