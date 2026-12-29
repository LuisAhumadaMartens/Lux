# 0091 — Pass audio output settings in the player config under platform-neutral keys

- **Status:** Accepted on merge
- **Date:** 2026-12-29
- **Deciders:** @LuisAhumadaMartens
- **Definition issue:** #2439

## Context

[#149](https://github.com/LuisAhumadaMartens/Lux/issues/149) specified two settings for the Web Audio sink of the
WebCodecs path, `web.audio.latency_hint` and `web.audio.ring_buffer_ms`. Neither reached the schema. The sink
created its `AudioContext` with the browser's default hint, `interactive`, and the `AudioWorklet` fixed its queue at
200 ms ([#2439](https://github.com/LuisAhumadaMartens/Lux/issues/2439)).

Adding them raises four questions that the existing decisions answer only in part:

1. **What the keys are called.** [ADR-0017](0017-settings-schema-and-configuration.md) keeps platform names out of
   keys: `engine.web.task_budget_ms` entered the schema as `engine.threads.yield_budget_ms`.
2. **How the values reach the port.** Umbra owns settings and a port never reads them
   ([ADR-0074](0074-let-a-port-ask-umbra-to-pause-and-resume-and-pass-audio-session-settings-in-the-player-config.md)).
   The `AudioContext` takes its latency hint in its constructor only, and the sink is created through
   `ComponentFactory::CreateAudioSink`, which takes no arguments.
3. **What the queue length means on the two transfer paths.** The shared-memory ring first held half of what the
   message path holds, because a refill needs no reply message. A capture on a loaded machine then delivered a
   demand 82.67 ms late and the ring underran, so both paths now hold the same queue
   ([#2696](https://github.com/LuisAhumadaMartens/Lux/issues/2696),
   [Web WebCodecs path](../architecture/web-webcodecs-path.md#the-demand-protocol)).
4. **What the latency hint does to the queue.** The hint decides how much audio the browser takes from the worklet
   at once. With `interactive`, Chromium 161 on macOS takes 256 frames at 48 kHz; with `playback` it takes 1024, or
   21.3 ms. The worklet then drains in bursts, and a refill mark that is a fixed share of the queue leaves the main
   thread up to one device buffer less time to answer a demand.

## Decision drivers

- Keys read the same on every platform and survive a second port adopting them.
- Umbra's settings stay the single source; the port stays free of settings storage.
- One key means one length, whichever transfer path the page gets.
- The contract change is additive and costs the other ports nothing.
- No second route for values that cannot change during a load.
- The default hint must not cost the queue its margin against a busy main thread.

## Considered options

For the keys:

1. **`audio.output.latency_hint` and `audio.output.queue_ms`**, beside `audio.output.channels` and
   `audio.output.device`, with `platforms = ["web"]`.
2. **`web.audio.*`**, as #149 wrote them. It opens a platform area that ADR-0017 rules out.

For the transport:

1. **A value structure in `PlayerConfig`**, as for `AudioSessionSettings`, without a live setter.
2. **Port options that the embedder fills from the settings.** The web port is created before the first load, so
   the keys would become `restart` keys, and the embedder would read settings on Umbra's behalf.
3. **Arguments to `CreateAudioSink`.** It changes a pure virtual call that every port and the reference player
   implement, for values only one port uses.

For the queue length on the two paths:

1. **Both paths hold the length of the key.**
2. **The shared ring holds half of the key.** It restores the split that #2696 measured as too short, and the value
   of the key would not be the queued duration on an isolated page.
3. **Two keys.** An integrator would tune a transfer detail that the engine picks by itself.

For the refill mark:

1. **Half of the queue plus one device buffer, and a queue of at least two device buffers.**
2. **Half of the queue, as before.** The margin shrinks by up to one device buffer with every hint but
   `interactive`, and a queue shorter than a device buffer underruns on every callback.
3. **Keep `interactive` as the default.** #149 and #2439 ask for `playback`, which wakes the audio thread a quarter
   as often on the configuration measured here.

## Decision

Chosen options: **1, 1, 1 and 1.** The contract version becomes 48.

### The keys

`audio.output.latency_hint` is an enumeration of `interactive`, `balanced` and `playback`, with `playback` as the
default. It names the latency category the audio output asks the platform for. The three values are those of the
Web Audio `AudioContextLatencyCategory`, and they also describe the performance modes of an Android `AudioTrack`,
which is why the key does not name the web.

`audio.output.queue_ms` is an integer from 50 to 2000 with a default of 200. It is the length of the queue of decoded
audio that the output keeps ahead of the device.

Both keys apply at the next load and list `web` as their only platform. Elsewhere they are accepted and ignored, as
ADR-0017 describes. The desktop sink keeps the device default of SDL, and `audio.output.buffer_frames` stays out of
the schema, as the description of `audio.output.device` records.

### The transport

`AudioOutputSettings` (`latency_hint`, `queue_ms`) is a public value type in `port_types.h` with an `operator==`,
and `AudioLatencyHint` is its enumeration. `PlayerConfig::audio_output` carries the structure at creation. Umbra
resolves the two keys when a source loads and repeats the values in force in a recreated player. There is no setter
on `PlaybackControl`: an `AudioContext` cannot change its latency category, and both keys are `next_load`.

The web port keeps the structure with the WebCodecs session it creates for the player. `CreateAudioSink` hands it to
the `WebAudioSink`, which opens the driver with it and holds the queue length to the range of the key. The driver
passes the hint to the `AudioContext` constructor and the queue length in frames to the worklet. An audio sink that
is created outside a player, as the component conformance suite does, uses the defaults of the structure. The
MediaSource path has no `AudioContext`, so it ignores both values.

### The queue length on the two paths

The worklet fills its queue to the length of the key on both paths. Shared memory removes the PCM reply, but the
demand still crosses the main thread, so the ring of a cross-origin isolated page needs the same room as the
message queue.

### The refill mark

The driver reads the size of the device buffer from `AudioContext.baseLatency` once the context exists. The worklet
asks for more while half of its queue and one device buffer are still queued, so half of the queue is left when the
device has finished the buffer during which the worklet asked, whatever the hint. The mark never exceeds the queue.
The driver also raises a queue that would hold less than two device buffers to that size, because a shorter queue
runs dry on every callback. A browser that reports no base latency gets the mark at half of the queue.

With the default settings on Chromium 161 on macOS both paths ask at 121.3 ms.

## Consequences

- Good, because the hint and the queue length come from the schema, and `playback` becomes the default that #149
  specified.
- Good, because the port contract already carries settings this way, and the desktop, Apple, Android and reference
  ports need no code.
- Good, because a later Android or desktop output can take the same keys by adding its platform to them.
- Good, because the value of the key is the queued duration on every page.
- Good, because the main thread has at least as long to answer a demand with `playback` as it had with
  `interactive`.
- Bad, because `kApiVersion` changes and every port is rebuilt against it.
- Bad, because the refill mark now depends on a value the browser reports, so two browsers refill at different
  depths.
- Bad, because a longer queue delays a volume or rate change by its length, since both are applied before the
  queue. The default does not change that delay.

## Pros and cons of the options

**`audio.output.*` keys (chosen).**

- Good, because they sit with the other output keys and follow ADR-0017.
- Bad, because the names differ from the ones #149 used.

**A structure in `PlayerConfig` (chosen).**

- Good, because a recreated player starts with the values in force, as for the display and audio session settings.
- Bad, because the structure travels to ports that ignore it.

**Port options.**

- Bad, because the settings would have two readers and the keys would need a new player to take effect.

**Arguments to `CreateAudioSink`.**

- Bad, because every component factory changes for one port.

**One length on both paths (chosen).**

- Good, because the key needs no factor in its description.
- Bad, because an isolated page queues more audio than a refill without a reply strictly needs.

**A refill mark that counts the device buffer (chosen).**

- Good, because the margin holds for every hint and every device buffer the browser picks.
- Bad, because refills are smaller and more frequent with a large device buffer.

## References

- [Web Audio API: AudioContextLatencyCategory](https://webaudio.github.io/web-audio-api/#enumdef-audiocontextlatencycategory)
- [Web Audio API: baseLatency](https://webaudio.github.io/web-audio-api/#dom-audiocontext-baselatency)
- [ADR-0016](0016-penumbra-port-contract.md), [ADR-0017](0017-settings-schema-and-configuration.md),
  [ADR-0037](0037-wasm-threading-and-cross-origin-isolation.md),
  [ADR-0074](0074-let-a-port-ask-umbra-to-pause-and-resume-and-pass-audio-session-settings-in-the-player-config.md)
- [Port contract](../architecture/port-contract.md#audio-output-settings),
  [Web WebCodecs path](../architecture/web-webcodecs-path.md#the-demand-protocol),
  [Settings: audio](../reference/settings/audio.md)
