# 0071 — Replay the API conformance traces through each SDK with a test-only C driver

- **Status:** Accepted
- **Date:** 2026-12-20
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #209

## Context

The API conformance suite (#100, [ADR-0023](0023-public-api-surface-and-media-error.md)) replays event traces
against `umbra::player::Player` on the fake port. Each SDK owes the same proof through its own surface: #153 for
TypeScript, #191 for Kotlin and #209 for Swift. The traces are data, and their README already says that a binding
reads the same files, drives its own player and does not link the C++ harness.

A trace step is one of two kinds, and some steps are both:

- An **element** step is a call on the player: `play`, `pause`, `seek`, `set_rate`. Every SDK can make it.
- An **environment** step moves the world under the player: the source opens or fails, the port takes samples and
  reports a state, the fake clock advances. Only the fake port, the fake source and the test task runner can do it.

An SDK reaches the engine through the C ABI ([ADR-0038](0038-sdk-bindings-through-a-public-c-abi.md)), and
`lux_player_create` builds the player on the real port. The Apple XCFramework holds the release archive of the C ABI
and nothing from the test tree. So the Swift suite could not run a single environment step, and three smaller gaps
sat behind that one:

1. The player's timers go through the C ABI's task queue, which reads the steady clock. A trace that waits three
   seconds for `stalled` would have to wait three seconds, against [ADR-0021](0021-testing-strategy.md).
2. `LuxPlayer.play()` returned as soon as the request was made. Five of the ten traces expect `result:ok` or
   `result:rejected`, and the Swift surface had no way to report either.
3. `lux_player_set_source` refused an empty source, so no C ABI SDK could replay `empty-src-fails`, although the
   C++ player and the HTML Standard both answer an empty `src` with `loadstart` and `error`.

## Decision drivers

- The release XCFramework, AAR and npm package carry no test code and no test entry point.
- The C ABI stays as small as ADR-0038 left it; SemVer covers every symbol in it after 1.0.
- An SDK suite goes through the same C ABI scheduling as an application: notify, then pull, on the owner thread.
- Deterministic time, with no sleeps.
- One mechanism for Swift, Kotlin and TypeScript, not three.

## Considered options

1. **A — Test entry points in the public C ABI**, with the fake port linked into every package.
2. **B — A test-only C driver beside the C ABI**, built from the test tree and packaged only for SDK test targets.
3. **C — Link the C++ harness into each SDK suite** through Swift–C++ interoperability, JNI and embind.
4. **D — Record real playback on each platform** and compare the recorded events with the traces.

## Decision

Chosen option: **B.**

### The driver

`test/conformance_driver` builds `lux_conformance_driver`, a static library with four C functions in
`lux_conformance/driver.h`:

| Function | Purpose |
|---|---|
| `lux_conformance_driver_create` | Arms the driver: the next `lux_player_create` on this thread builds its player on the fake port. |
| `lux_conformance_driver_attach` | Gives the driver the handle of that player. It refuses any other player. |
| `lux_conformance_driver_step` | Runs the environment half of one trace step, named as the trace names it. |
| `lux_conformance_driver_destroy` | Releases the driver and disarms it if no player was created. |

They return the `lux_status` values of the C ABI. A driver is owned by the thread that created it, as a player is.

The driver hooks in through `umbra::c_api::testing::SetPlayerCreator`, the internal seam that the C ABI's own tests
already use. The SDK therefore creates its player through its public initialiser, and nothing in the SDK or in the
public C ABI knows that a driver exists. Only one driver can be armed at a time, and it disarms itself when its player
is created, so every later player is an ordinary one.

The driver builds the same player as the C++ `PlayerFixture`: the fake port, a `FakeSampleSource` over the source
description of `fixture_source.h`, a three-sample fetch batch and the same buffer settings. The C++ fixture and the
driver share that description, so a trace cannot pass on one and fail on the other because the media differs.

### Fake time without a second task queue

The driver's control runner sends a task with no delay straight to the C ABI's own queue, so the SDK's calls are
scheduled exactly as in an application. It keeps a delayed task in a list ordered by fake time. `advance` releases
those tasks one at a time, each into the C ABI queue at its due time, and pumps the player after each. A timer that
re-arms itself is therefore due relative to the moment it fired, as with `TestTaskEnvironment::FastForwardBy`. The
C ABI's queue, its clock and its public surface are unchanged.

### Who runs which half of a step

| Trace step | Driver | Element call, in the SDK's own API |
|---|---|---|
| `set_src <duration_ms>` | first, prepares the source | then sets the source to a URL |
| `set_src_empty` | — | sets the empty source |
| `open`, `fail_open`, `preroll`, `presenting`, `complete_seek`, `advance <ms>` | the whole step | — |
| `seek <seconds>` | first, holds the source | then sets the current time |
| `finish_playback` | second, grants data to the end | first sets preload to `auto` |
| `play`, `pause`, `load`, `set_rate`, `set_volume`, `set_muted`, `set_loop`, `set_autoplay` | — | the whole step |

The driver rejects a step that has no environment half, so a new trace action fails loudly in every SDK suite until
its interpreter learns it.

### What an SDK suite compares

- The suite compares the media element events, the 24 names that the C++ `EventLog` listens to. The C ABI also
  queues track-list events, which HTML fires at the lists and not at the element, and the suite leaves them out.
- The C ABI suite (`lux_conformance_driver_test`) reads `lux_player_poll_entry`, where events and play results share
  one queue, and compares them in one sequence, as the C++ suite does.
- An SDK whose `play()` is a language-level asynchronous result compares events and play results separately for each
  step. The order between the resumption of an awaiting task and the delivery of a stream element is not something
  the language defines. This is the rule that the traces' README already states for EME promises.

### Swift

- `LuxPlayer.play()` becomes `async throws`. It returns once the player reports the play result as OK and throws
  `LuxPlayError`, with a reason and the media error when there is one, when the result is a rejection. The wrapper
  now drains `lux_player_poll_entry_with_detail` and matches results to requests by the request identifier. This is
  the shape that #209 asks for. It breaks the earlier signature, which the wrapper may do before 1.0
  ([ADR-0041](0041-releases-and-package-publication.md)); the API baseline is regenerated with it.
- Cancelling the awaiting task throws `CancellationError` and leaves the play request in place, because a cancelled
  wait is not a `pause()`. Closing the player rejects every pending request as aborted.
- A fatal error after metadata can leave an HTML play promise pending. Swift promises to return when playback
  starts, so the wrapper settles outstanding waits at the error's position in the event queue. It throws
  `LuxPlayError` with the resource's media error and rejects new calls while that error is current. Before
  metadata, the native play result supplies the cause of a failed open.
- The Swift suite takes one new event stream per step and reads all of them after it has closed the player. Each
  stream holds the events delivered from its step onwards, so the difference between two neighbours is the events of
  one step. The suite needs no sleep, no polling and no assumption about task scheduling to collect them.
- `tools/apple/build_xcframework.py` builds the driver in every slice and packages it as
  `LuxConformance.xcframework`, which holds only the archives that the driver adds to the engine's link closure. Only
  the package's test target depends on it. The release package step still zips `Lux.xcframework` alone.

### The empty source

`lux_player_set_source` now accepts a zero byte count, with or without a pointer, and sets the empty source. The
player then reports `loadstart` and `error`, as the C++ player and a media element do. This widens what the function
accepts and changes no signature.

## Consequences

**Positive**
- The #100 traces run through Swift on the iOS and tvOS simulators, and through the bare C ABI on every pull
  request.
- Kotlin (#191) and TypeScript (#153) reuse the driver: link it into the JNI test library or the test Wasm module and
  write the same small interpreter.
- No test symbol ships, and the public C ABI gains none.
- The first run of the suite through the C ABI found the empty-source gap; the suite does the job it was built for.

**Negative / costs**
- The driver depends on two internal headers of the C ABI, `testing.h` and `player_bridge.h`. A change to either must
  keep the driver building, and the Apple workflow builds it in every slice.
- `SetPlayerCreator` is process-wide and supports one armed driver at a time. Player creation on other threads keeps
  using the ordinary factory while the driver is armed. The Swift suite runs on the main actor.
- A second XCFramework lengthens the Apple build by one small archive per slice.
- An SDK with an asynchronous `play()` does not prove the order between a play result and its neighbouring events.
  The C ABI suite proves it for the layer below.

**Follow-ups**
- Replay the traces through the Kotlin and TypeScript SDKs with the same driver (#191, #153).
- Add the attribute values at each event to the trace format (#100), then compare them in the SDK suites too.
- Replay the DRM session traces and the ad timelines' seeks through the driver once it can stand in for a key system
  and a seekable source.

## Pros and cons of the options

### A — Test entry points in the public C ABI
- Good, because an SDK suite needs no second binary.
- Bad, because the fake port and its entry points ship in every release package and fall under SemVer after 1.0.

### B — A test-only C driver beside the C ABI
- Good, because the release packages and the public C ABI stay as they are.
- Good, because one driver serves every SDK that binds the C ABI.
- Bad, because the driver reaches into two internal headers.

### C — Link the C++ harness into each SDK suite
- Good, because the harness already exists.
- Bad, because ADR-0038 rules out Swift–C++ interoperability, and the harness drives the C++ player, not the SDK's.

### D — Record real playback on each platform
- Good, because it exercises the real port.
- Bad, because it is not deterministic, needs an Apple playback port that does not exist yet, and cannot produce a
  stalled source or a failed open on demand.

## References

- [API conformance suite](../../test/api_conformance/README.md)
- [Apple binary packaging](../architecture/apple-packaging.md)
- [HTML Standard: media elements](https://html.spec.whatwg.org/multipage/media.html)
