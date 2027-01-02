# API conformance suite

Proves that `umbra::player::Player` behaves like `HTMLMediaElement` for the v1 subset
([ADR-0023](../../docs/adr/0023-public-api-surface-and-media-error.md), issue #100).
The WPT-derived cases and trace replays use deterministic fake-port fixtures
([ADR-0021](../../docs/adr/0021-testing-strategy.md)). The desktop suite runs core media events
against a local file on the headless desktop port.

## Layout

| Path | Purpose |
|------|---------|
| `wpt_media_elements_test.cc` | Web-platform-tests media cases ported to GoogleTest. Each suite is named after the WPT file it ports (`WptSeekingSeekToCurrentTime` ports `seeking/seek-to-currentTime.html`). |
| `wpt-index.md` | The mapping file: every WPT case as adopted, adapted, deviation, not-applicable or deferred, with its reason and its Lux tests. |
| `traces/*.trace` | Expected event sequences as data, replayed by `event_trace_test.cc`. |
| `event_trace.h`, `event_trace.cc` | The trace parser and the sequence comparator. |
| `element_harness.h`, `element_harness.cc` | `ElementHarness`: the fake-port fixture plus an event log and the trace step interpreter. |
| `event_trace_test.cc` | Replays every trace, and tests the parser and the comparator. |
| `drm_traces/*.trace` | Expected EME session lifecycle sequences as data, replayed by `drm_trace_test.cc` against the ClearKey backend. |
| `drm_session_harness.h`, `drm_session_harness.cc` | `DrmSessionHarness`: the DRM step interpreter over `KeySystemAccess`, `MediaKeys` and `MediaKeySession` with the ClearKey backend. |
| `drm_trace_test.cc` | Replays every DRM trace and tests the DRM step interpreter. |
| `ad_model_conformance_test.cc` | `AdModelConformance`: `currentTime`, `contentTime`, the ad break accessors and the events per ad model (ADR-0048). Only the stitched model exists so far. |
| `ad_timelines/*.timeline` | Break layouts as data, with the break table and the content time after a seek that every platform reports for them (#248). |
| `ad_timeline_fixture.h`, `ad_timeline_fixture.cc`, `ad_timeline_fixture.mjs` | The timeline parser in C++ and in JavaScript. |
| `ad_timeline_conformance_test.cc` | `AdTimelineConformance`: replays every timeline on the C++ player. |
| `live_timeline_conformance_test.cc` | Runs the same sliding window and seek-to-live assertions for HLS and DASH against the public player with scripted HTTP responses and virtual time. |

`umbra_api_conformance` (alias `lux_test::api_conformance`) is the reusable library: the trace format, the comparator
and the harness. The SDK suites (#153, #191, #209) read the same `traces/` files and the same `wpt-index.md`, and drive
their own player through the step vocabulary below; a binding does not link the C++ harness. It links the
[conformance driver](#replaying-the-traces-through-an-sdk) instead.

## Running it

```sh
cmake --workflow --preset debug
ctest --preset debug -L api_conformance
```

The label `api_conformance` selects both API conformance suites and the index checks. The `fake_port` label
selects the existing portable suite.

The table in [HTMLMediaElement conformance](../../docs/reference/html-media-element-conformance.md) is generated from
`umbra/player/conformance.toml`. Its rows name these tests, so the coverage figures at the top of that page come from
this suite.

## Porting rules

- The WPT path is cited by the suite name and by `wpt-index.md`, never by a comment.
- A browser test that waits for an event becomes a test that calls `DispatchEvents` (`Pull()` in the harness) and reads
  the state carried by the event, because events are queued and carry the values of the moment they fired.
- A setter that throws in the browser (`TypeError`, `IndexSizeError`, `NotSupportedError`) returns `false` here, and the
  test asserts that the value is unchanged.
- A case that fails on Lux today is ported with its original assertions under a `DISABLED_` name, listed as a
  `deviation` row, and linked from `conformance.toml` with an issue. Enabling the test is part of fixing the issue.
- A case that needs a DOM, source children, text tracks, a manual check or a browser-only API is `not-applicable`
  with the reason written out. A case that needs decoded media on a real port is `deferred`.

## Known deviations

No known deviations are tracked here.

## Event traces

A trace is a text file of `key: value` lines:

```
scenario: seek-while-playing
provenance: html-spec 4.8.12.9 seeking algorithm; not recorded from a browser
ignore: progress suspend
step: seek 1
expect: seeking timeupdate waiting
```

- `scenario` equals the file name without `.trace`.
- `provenance` starts with `html-spec` or `chrome-recorded`, followed by where the sequence comes from.
- `ignore` lists event names removed from the observed sequence before comparing: timer-driven events whose count the
  HTML Standard leaves to the user agent.
- Each `step` names an action and is followed by one `expect` line, which may be empty. Events are pulled with
  `DispatchEvents` after every step, so one `expect` line holds the events that step produced, in order. Play results
  appear as `result:ok` and `result:rejected` at their place in the sequence.
- Steps: `set_src <duration_ms>`, `set_src_empty`, `open`, `fail_open`, `preroll`, `presenting`, `play`, `pause`,
  `seek <seconds>`, `complete_seek`, `finish_playback`, `load`, `set_rate <x>`, `set_volume <x>`, `set_muted <0|1>`,
  `set_loop <0|1>`, `set_autoplay <0|1>`, `advance <ms>`.

### DRM session traces

The files in `drm_traces/` use the same format for the EME-shaped key-system API (#235, ADR-0005). Their `provenance`
starts with `eme-spec`, followed by the sections of the
[Encrypted Media Extensions](https://www.w3.org/TR/encrypted-media-2/) specification they follow.

- Steps: `request_access <init data types> <content type>`, `create_session`,
  `generate_request <keyids|cenc> <keys>`, `update licence <keys>`, `update malformed`, `close` and `inspect`. Init
  data types are a comma-separated list of `keyids`, `cenc` and `skd`. Keys are named `A` and `B`, and each SDK suite
  uses the same key IDs and keys as `drm_session_harness.cc`. `cenc` init data is a version 1 PSSH box with the common
  system ID.
- Events: `message:<type>` (`license-request`, `license-renewal`, `individualization-request`),
  `keystatuseschange:<statuses>` with the status of each key in order, or `none`, and the result of the step:
  `result:ok`, `result:invalid-state`, `result:not-supported`, `result:licence-invalid` or `result:failed`. `inspect`
  reports `state:<open|closed>` and `statuses:<statuses>`.
- The order is the order in which the session delivers them: a generated request completes before its message, and an
  update or a close reports its key statuses before it completes. A browser resolves the promise first and fires
  `keystatuseschange` after it, so a binding over EME compares the events and the results separately.

The C++ suite replays them with a crypto provider that grants a cipher but never decrypts, because no step decrypts a
sample. The SDK suites replay the same files once their bindings expose key-system access.

### Provenance

No trace in this directory was recorded from Chrome. Recording needs a desktop browser driven to play a known file, and
none was available when the suite was written. Every sequence is written down from the HTML Standard algorithms that
the `provenance` line cites, and cross-checked against the WPT cases that assert the same order (the `error-sequence`,
`load-events-networkState` and `seek-to-currentTime` files). Treat them as the specification's expectation, not as
observed browser behaviour.

To replace one with a recording: play the same scenario in Chrome with a listener on every event type in
`umbra/player/include/umbra/player/events.h`, write the observed names into the `expect` lines, change the `provenance`
to `chrome-recorded` with the Chrome version and date, and keep the file only if the replay still passes or the
difference is explained in `wpt-index.md`. ADR-0023 makes browsers the oracle, so where Chrome and the specification
disagree the recording wins.

The comparator checks event order only. ADR-0023 also asks for the attribute values seen at each event; the harness
already keeps them (`ObservedEvent::state`), and adding them to the trace format is a follow-up on #100.

## Replaying the traces through an SDK

An SDK suite makes the element calls of a trace through its own API and leaves the rest to the conformance driver in
[`test/conformance_driver`](../conformance_driver)
([ADR-0071](../../docs/adr/0071-replay-the-api-conformance-traces-through-each-sdk-with-a-test-only-c-driver.md)). The
driver is a test-only C library beside the C ABI. It puts the next player that the SDK creates on the fake port, with
the same source and settings as `ElementHarness`, and keeps the player's timers in fake time.

1. Call `lux_conformance_driver_create`, create the player through the SDK's public initialiser, and pass its handle
   to `lux_conformance_driver_attach`.
2. For each step, call `lux_conformance_driver_step` with the trace's action name where the table gives the driver a
   part, and make the element call where it gives the SDK one.
3. Drain the SDK's events after every step and compare them with the `expect` line.
4. Destroy the player, then call `lux_conformance_driver_destroy`.

| Trace step | Driver | Element call |
|---|---|---|
| `set_src <duration_ms>` | first, with the duration | then set the source to any URL |
| `set_src_empty` | — | set the empty source |
| `open`, `fail_open`, `preroll`, `presenting`, `complete_seek`, `advance <ms>` | the whole step | — |
| `seek <seconds>` | first | then set the current time |
| `finish_playback` | second | first set preload to `auto` |
| `play`, `pause`, `load`, `set_rate`, `set_volume`, `set_muted`, `set_loop`, `set_autoplay` | — | the whole step |

The driver returns `LUX_STATUS_INVALID_ARGUMENT` for a step that has no driver part and `LUX_STATUS_UNSUPPORTED` for a
step that has nothing to act on yet, such as `open` before `set_src`.

A suite compares only the media element events, the names that `EventLog` listens to. The C ABI also queues track-list
events, and a suite leaves them out. A suite that reads the C ABI's entry queue compares play results at their place
in the sequence. An SDK whose `play()` is an asynchronous result of the language compares the events and the play
results of each step separately, for the reason given for EME promises above.

`lux_conformance_driver_test` replays every trace through the bare C ABI on every pull request and
tests the driver itself. The Swift wrapper's `testSharedEventTracesReplayThroughTheSwiftAPI` replays them on the iOS
and tvOS simulators. The Swift cases are generated into `EventTraceCases.swift`, because the Apple test run has no
checkout to read the files from: after changing a trace, run `python3 tools/apple/event_trace_cases.py`, and the
`swift_event_trace_cases` test fails until you do.

The web SDK suite discovers the same trace files at test time. It runs through `LuxPlayer` under Node.js
and in the Playwright browsers and Android Chrome in Web MSE conformance. A single-threaded test
module, `lux_web_conformance_bindings`, links the driver. Use the `wasm-release` preset for a local Node.js replay.

```sh
cmake --preset wasm-release
cmake --build --preset wasm-release --target lux_web_conformance_bindings lux_web_bindings
ctest --preset wasm-release -R '^web_api_conformance_wasm_test$'
```

## Ad timelines

A timeline is a text file of `key: value` lines, like a trace:

```
scenario: stitched-pre-mid-and-post
provenance: ADR-0048 stitched model; content time is presentation time minus the ad time before it
model: stitched
break: pre start=0 duration=10
break: mid start=30 duration=15
expect_break: pre start=0 end=10 content_start=0 content_resume=0
expect_break: mid start=30 end=45 content_start=20 content_resume=20
expect_seek: to=40 current=30 content=20
```

- `scenario` equals the file name without `.timeline`, and `provenance` starts with `ADR-0048`, followed by the rule
  the expectations come from.
- `model` is `stitched`, `stitched-live`, `server-guided` or `client-side`, and comes before the breaks. A
  `stitched-live` timeline plays on a live source, so content time is presentation time.
- Each `break` names its id and the fields of its model: `start` and `duration` for stitched breaks, live or not,
  `content_start`, `duration` and an optional `resume_offset` for server-guided breaks, and `content_start` for
  client-side breaks.
- Each `expect_break` is one entry of the break table the player reports, in order, with every time in seconds.
- Each `expect_seek` sets `currentTime` to `to` and expects `currentTime` and `contentTime` straight after. A seek past
  breaks that have not played lands on the start of the last of them, because `ads.seek.play_skipped_breaks` defaults
  to `last`.

The C++ suite (`AdTimelineConformance`) and the C ABI suite (`CApiAdTimelineTest`) replay every line on the fake port.
The web suite (`web/ad_timeline.wasm.test.mjs`) and the Swift wrapper's `testSharedAdTimelinesReportTheirBreakTables`
run with no source, so they check the break table and leave the seeks out. With no source there is no live stream
either, so they also leave out `stitched-live` timelines. The Swift cases are generated into
`AdTimelineCases.swift`, because the Apple test run has no checkout to read the files from: after changing a timeline,
run `python3 tools/apple/ad_timeline_cases.py`, and the `swift_ad_timeline_cases` test fails until you do.

## Desktop port

The native Linux and macOS CI jobs run `desktop_api_conformance_tests` alongside the fake-port suite.
The desktop cases use the public player API, the headless desktop port and the generated
`vp9_profile0.webm` fixture. Its two seconds of video also play in patent-free desktop builds.
A controlled playback clock lets the tests advance media time without wall-clock sleeps.

| Desktop case | Related fake-port coverage |
|--------------|----------------------------|
| `LoadReportsDurationAndReadyStates` | `load-to-canplaythrough.trace` |
| `PlayAdvancesTimeAndPauseHoldsIt` | `play-then-pause.trace` |
| `PausedSeekUpdatesTimeBeforeSeeked` | `WptSeekingSeekToCurrentTime.FiresSeekingTimeupdateSeekedInOrder` |
| `MissingLocalFileReportsPublicMediaError` | `open-failure-rejects-the-pending-play.trace` |

Use the CTest name filter to run the desktop cases on their own.

```sh
ctest --preset debug -R '^desktop_api_conformance_tests\.' --no-tests=error
```
