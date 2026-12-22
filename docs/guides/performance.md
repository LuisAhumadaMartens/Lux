# Performance

This guide says where Lux spends its time and memory, how to measure a session before you change anything, and which
settings move the numbers. It is about what the engine does today. The
[settings reference](../reference/settings/README.md) is the source of truth for every default quoted here, and the
last section lists what has not been measured yet.

## Measure first

Run the stream you care about and look at what the player reports before you tune it.

```sh
lux-cli --headless --stats --evidence run.jsonl stream.m3u8
```

`--stats` prints the dropped-frame count and the `timeupdate` summary when playback ends, and `--evidence` records one
JSON line per playback record, as the [troubleshooting guide](troubleshooting.md#record-evidence) describes. In your own
program, the statistics snapshot gives the same picture while the player runs:

| Statistic | What it tells you about performance |
|---|---|
| `average_initial_startup_time_s` | How long viewers wait for the first frame |
| `average_playback_stalled_count`, `average_stalled_time_percentage` | Whether the buffer or the network is the limit |
| `dropped_frames` | Whether the decoder or the presenter is the limit |
| `rendition_switch_count` | Whether adaptation is settling or oscillating |

The [quality, tracks and buffering guide](quality-tracks-and-buffering.md#see-what-happened) has the full list. The
unstable debug block splits dropped frames into decode-late drops, which point at the decoder, and present-late drops,
which point at the presenter, the display or a loaded machine. It also reports the display size and the rendition cap
with its reason (`display`, `decode` or `setting`). A cap that says `decode` means the player lowered the quality
itself because the device could not keep up, so check it before you raise any limit.

Measure on the device you ship to and with the build you ship. A debug build, a laptop on battery or a build machine under
load gives numbers that say little about a viewer's device. The tests in this repository say the same about their own
timing: several presentation tests are known to fail only when the machine is busy.

## Decoding

### Which decoder runs

Lux tries decoders in a fixed order for each stream and moves to the next one when a decoder fails to start or falls
behind ([ADR-0029](../adr/0029-decoder-selection-and-fallback.md), [decoder chain](../architecture/decoder-chain.md)):

1. hardware decoders;
2. software decoders that the platform provides;
3. software decoders that Lux bundles (FFmpeg's native decoders, and dav1d for AV1).

| Platform | Video decoding today |
|---|---|
| macOS | VideoToolbox for H.264, HEVC and AV1 where the machine supports it, with the bundled software decoders behind it. In a window, frames reach the Metal presenter without a copy |
| Linux and Windows | Bundled software decoders. Hardware decoding on Linux waits for a verified zero-copy presenter ([#917](https://github.com/LuisAhumadaMartens/Lux/issues/917)), and the desktop hardware decoding issue ([#341](https://github.com/LuisAhumadaMartens/Lux/issues/341)) is still open |
| Apple devices | The platform sample-buffer path; see [Apple platforms](apple.md) |
| Web | The browser's decoders, through Media Source Extensions or WebCodecs; see [the web guide](web.md) |
| Android | Not available yet |

The player applies these settings each time it loads a source:

| Setting | Default | Effect |
|---|---|---|
| `decode.prefer_hardware` | `auto` | `auto` keeps the built-in order, `always` tries hardware first and uses software only after hardware fails, `never` uses software only |
| `decode.fallback.enabled` | `true` | With `false`, the first decoder's failure is reported instead of moving to the next decoder, which is how a test asks for hardware only |
| `decode.blocklist.extra_decoders`, `decode.blocklist.ignored_entries` | empty | Add decoders to, or remove built-in entries from, the reviewed blocklist of decoders known to misbehave |

Use `decode.prefer_hardware=never` to separate a hardware-decoder problem from a stream problem: if the stream plays
cleanly in software, the hardware path or its blocklist entry is the cause. Use `always` to prove that a session really
used the hardware decoder. A player that ran with hardware offered logs one line when it is destroyed, with the decoder
that ran and how many frames took each presenter path:

```text
[decode] video decoder videotoolbox.h264 (hardware): frames cpu=0 imported=0 mapped=60 refused=0
```

The schema also defines keys for software decoder threads (`decode.video.threads`), dav1d (`decode.av1.apply_film_grain`,
`decode.av1.max_frame_delay`), a preferred decoder order (`decode.video.preferred_decoders`) and height limits
(`decode.video.max_height` and `decode.excluded_codecs` on the desktop, `decode.software_max_height` on the web). The
desktop port takes the thread and AV1 values as construction options, and the Player does not read these keys from its
settings yet, so setting them through `lux-cli --set` or `Player::settings()` does not change the decoder today.

### When frames are dropped

The player drops a video frame that is too late to show, and it counts the drop by cause. When more than
`decode.dropped_frames.max_percent` (10) of the frames due in a `decode.dropped_frames.window_ms` window (5000 ms) were
dropped for decoding late, the player asks the decoder chain for the next decoder, and it restarts the video track at a
lower rendition when the overload says that the device cannot decode the current height. Present-late drops do not
trigger a change, because a slower decoder does not help a slow display. A rendition ladder with a modest top rung is
the cheapest way to keep a weak device out of that situation.

The same drop attribution is used by the [web MSE player](../architecture/web-mse-player.md#output-conditions), so the
statistics mean the same thing in every browser.

### What the device can show

Before a rendition is selected, Lux asks the platform whether it can play it, and `smooth` and `power_efficient` in the
answer feed adaptation and `canPlayType()`. On the desktop, `smooth` compares the luma sample rate (width, height and
frame rate) with a budget for each codec, and is true for a codec that VideoToolbox decodes in hardware.
`power_efficient` is true only for hardware-decoded H.264 and HEVC on macOS. The
[desktop capability query](../architecture/desktop-capabilities.md) lists the rules. The upshot for an integrator is
simple: a ladder with a 4K HEVC rung is safe on a Mac with hardware decoding and is not a good default for a desktop
that decodes in software.

## Memory

Memory is spent mostly on buffered samples, so the [buffer settings](quality-tracks-and-buffering.md#control-how-much-is-buffered)
set most of the budget: `buffer.forward_goal_ms` (30 s), `buffer.back_goal_ms` (10 s), `buffer.video_max_bytes`
(128 MiB) and `buffer.audio_max_bytes` (16 MiB). Whichever limit is reached first stops the fetching. A port that knows
its own limit, such as the quota of a browser's source buffer, lowers the byte budgets for you.

For constrained devices there is a memory profile, `perf.profile`: `auto`, `standard` or `low_memory`. The low-memory
profile starts with a 10 s forward goal, a 2 s back goal, 32 MiB of video samples and 4 MiB of audio samples, and it
caps video height at `perf.low_memory.max_video_height` (1080). `auto` chooses it when the port reports a low-memory
flag, 1 GiB of physical memory or less, or a browser memory estimate of 1 GiB or less. Moderate and critical memory
pressure lower the height cap further, to 720 and 480 pixels, and a normal signal restores it. All of these figures are
provisional starting values until the device budgets of [#263](https://github.com/LuisAhumadaMartens/Lux/issues/263) are
measured. The [memory profiles](../architecture/memory-profiles.md) page describes the policy, including what it cannot
yet do: the engine trims its own sample store behind the playhead, and it cannot release samples that a decoder or a
renderer already owns. The Player does not read `perf.profile` from its settings yet, so the profile follows the port's
signals.

To fit a smaller budget today, lower `buffer.forward_goal_ms` and the two byte limits yourself. A shorter forward goal
costs rebuffering margin on a poor network, so lower it by steps and watch `average_stalled_time_percentage`.

## Startup

Startup time is the time to the first frame, which is the sum of the manifest and first segment downloads, the buffer
start threshold and the decoder start.

- Lower `buffer.start_threshold_ms` (1000) to start with less buffered, and accept a higher chance of an early stall.
- The startup rendition comes from the bandwidth estimate, so a player that has measured the link starts higher than a
  new one. A reload in the same player keeps its measurement, and a separate player starts from
  `abr.default_bandwidth_bps`; see [quality, tracks and buffering](quality-tracks-and-buffering.md#let-the-player-choose).
- `preload=metadata` fetches only what is needed while the player is paused.

## The web bundle

On the web, the first cost is the engine download. The release build is a WebAssembly module of about 2.8 MB raw and
about 0.8 MB with Brotli on the Linux CI measurement, plus a small JavaScript file. Serve both with Brotli or gzip and
with the `application/wasm` type so that the browser compiles the module while it streams. The CI job fails when a
change grows either bundle past its limit, and it publishes a size report that names the 30 largest functions. The
[web build](../architecture/web-build.md) page has the limits and the startup report, which measures streaming
instantiation and module creation in headless Chromium.

Two builds exist:

- the single-threaded build runs the engine's tasks on one thread, needs no special response headers and is the one to
  start with;
- the threaded build moves work to workers and needs a cross-origin isolated page
  ([ADR-0037](../adr/0037-wasm-threading-and-cross-origin-isolation.md)).

Choose between them with `settings: { threading: "single" }` or the equivalent option of `loadWasm`, as
[the web guide](web.md) shows. The threaded build needs a page that is cross-origin isolated, and
ads and embeds can stop working on a site that cannot isolate, so measure on the target device before you move to it.

The output path matters more for playback cost than the build. Media Source Extensions let the browser decode and render
and are the cheapest path, and the only one that plays HDR or encrypted media. WebCodecs decodes in the browser and
draws to a canvas that the engine owns, so the engine does the presentation work that the browser does for MSE. With
`engine.output_path` left at `auto`, Lux uses MSE whenever one complete rendition plays through it; see
[web output selection](../architecture/web-output-selection.md). Software decoding through the optional FFmpeg add-on is
off unless `decode.addon_enabled` is true, and `decode.software_max_height` bounds its height.

## Diagnostics cost

Logging and tracing are cheap when they are off, and a release build can compile out the lowest levels. Tracing at the
`demux` category has a budget of at most 3% of CPU time over the same code with capture off, and a benchmark in the
test suite measures it. Leave `observability.trace.categories` empty in production, turn on the one category you need
while you investigate, and turn it off again. `observability.log.level` and `observability.log.categories` apply while
the player runs. See [logging and trace instrumentation](../architecture/observability.md#benchmarks) for the benchmarks.

## Not measured yet

- Device budgets. Startup time, memory and frame-rate limits for reference devices wait on
  [#263](https://github.com/LuisAhumadaMartens/Lux/issues/263), so the numbers in this guide are defaults and
  measurements from developer machines and CI runners, not guarantees. The
  [performance budgets](../architecture/performance-budgets.md) page lists which budgets have a baseline and which
  are still pending.
- Hardware decoding on Linux, Windows and Android, and the zero-copy path that goes with it.
- The effect of memory pressure on platform-owned allocations, such as decoder surfaces and textures.
- A long-session soak on a constrained device.

If you measure one of these on your hardware, an issue with the evidence log attached is the most useful report; the
[troubleshooting guide](troubleshooting.md#report-it) lists what to include.
