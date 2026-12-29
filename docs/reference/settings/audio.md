# Settings: audio

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

13 settings in the `audio` namespace. See the [settings reference index](README.md).

<a id="audio.downmix.mode"></a>

## `audio.downmix.mode`

Audio channel conversion policy. Automatic downmix uses ITU-R BS.775 coefficients; the default is auto.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Linux, macOS, Windows |
| Mutability | Next load |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `auto` | Downmix to the output channel count when needed. |
| `stereo` | Downmix to stereo. |
| `none` | Preserve the input channel count. |

<a id="audio.focus.enabled"></a>

## `audio.focus.enabled`

Requests Android audio focus while audible media plays, pauses when another application takes it and lets the system duck for short sounds. When false, the host application owns audio focus.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, Google TV |
| Mutability | Live |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.output.channels"></a>

## `audio.output.channels`

Requested audio output channel count. Zero selects the device default.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `0` |
| Range | `0` to `8` |
| Platforms | Linux, macOS, Windows |
| Mutability | Next load |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.output.device"></a>

## `audio.output.device`

Name of the audio output device that the desktop audio sink opens, as SDL reports it. The empty default opens the system default device, which SDL follows when the user changes it. A name that no device has makes the sink fail to start with a not-found error. The sink never falls back to the default device at start, only after a named device is removed during playback. `audio.output.buffer_frames` is not a key: the sink keeps SDL's device default until the sync measurements of #93 justify another value.

| Field | Value |
|-------|-------|
| Type | `string` |
| Default | `""` |
| Platforms | Linux, macOS |
| Mutability | Restart |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.output.latency_hint"></a>

## `audio.output.latency_hint`

Latency category that the audio output asks the platform for. On the web it is the `latencyHint` of the `AudioContext` that plays audio on the WebCodecs path; the MediaSource path leaves audio to the media element, where the key has no effect. Lux measures the output delay it gets and keeps audio and video in step whatever the value. The default is playback.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"playback"` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `interactive` | Ask for the lowest output latency the device offers, at the cost of more wake-ups. |
| `balanced` | Balance output latency against power use. |
| `playback` | Prefer uninterrupted playback and low power use over output latency. |

<a id="audio.output.queue_ms"></a>

## `audio.output.queue_ms`

Length of the queue of decoded audio that the output keeps ahead of the device. On the web it sizes the queue of the `AudioWorklet` on the WebCodecs path: the worklet fills the queue to this length and asks for more while half of it and one device buffer are still queued. A page that shares memory with the worklet (cross-origin isolated, on the threaded engine) needs no reply message for a refill and holds half of the value. The queue never holds less than two device buffers, whose size the latency hint decides. A longer queue rides out a busier main thread; a shorter one makes volume and rate changes audible sooner. The default is 200.

| Field | Value |
|-------|-------|
| Type | `integer` |
| Default | `200` |
| Range | `50` to `2000` |
| Unit | `ms` |
| Platforms | Web |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.pause_on_route_loss"></a>

## `audio.pause_on_route_loss`

Pauses playback when the audio route loses its previous output device, for example when headphones are unplugged. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, Google TV, iOS, iPadOS, tvOS |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.resampler.quality"></a>

## `audio.resampler.quality`

Quality preset used when converting audio sample rates. The default is high.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"high"` |
| Platforms | Linux, macOS, Windows |
| Mutability | Next load |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `low` | Use a short resampling filter for lower latency. |
| `medium` | Balance resampling quality and latency. |
| `high` | Use the highest quality resampling filter. |

<a id="audio.resume_after_interruption"></a>

## `audio.resume_after_interruption`

Resumes playback when an interruption ends: an Apple audio session interruption for which the system passes `shouldResume`, or a transient loss of Android audio focus. Playback that the user paused during the interruption stays paused. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | Android, Google TV, iOS, iPadOS, tvOS |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.session.category"></a>

## `audio.session.category`

Audio session category that Lux sets when `audio.session.manage` is true. The default is playback.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"playback"` |
| Platforms | iOS, iPadOS, tvOS |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `playback` | Use `AVAudioSessionCategoryPlayback`: audio continues with the silent switch on and in the background when the app allows it. |
| `ambient` | Use `AVAudioSessionCategoryAmbient`: audio mixes with other apps and follows the silent switch. |

<a id="audio.session.manage"></a>

## `audio.session.manage`

Lets Lux configure and activate the shared `AVAudioSession`. When false, Lux never calls `setCategory` or `setActive` and the host app owns the session entirely. Interruption and route-change handling stay active either way, because they only observe notifications. The default is true.

| Field | Value |
|-------|-------|
| Type | `boolean` |
| Default | `true` |
| Platforms | iOS, iPadOS, tvOS |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

<a id="audio.session.mode"></a>

## `audio.session.mode`

Audio session mode that Lux sets when `audio.session.manage` is true. The default is movie_playback.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"movie_playback"` |
| Platforms | iOS, iPadOS, tvOS |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `movie_playback` | Use `AVAudioSessionModeMoviePlayback`, which suits video content. |
| `default` | Use `AVAudioSessionModeDefault`. |
| `spoken_audio` | Use `AVAudioSessionModeSpokenAudio`, which pauses spoken content for short interruptions instead of ducking it. |

<a id="audio.session.route_sharing_policy"></a>

## `audio.session.route_sharing_policy`

Route sharing policy that Lux sets when `audio.session.manage` is true. The policy does not exist on tvOS, where the key has no effect. The long-form video policy needs the playback category and is ignored with the ambient category. The default is long_form_video.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"long_form_video"` |
| Platforms | iOS, iPadOS |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `default` | Use `AVAudioSessionRouteSharingPolicyDefault`. |
| `long_form_video` | Use `AVAudioSessionRouteSharingPolicyLongFormVideo`, which routes video to the same output as other long-form video apps. |
