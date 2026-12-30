# Settings: video

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

4 settings in the `video` namespace. See the [settings reference index](README.md).

<a id="video.hdr.mode"></a>

## `video.hdr.mode`

Whether PQ and HLG video may be shown as HDR. With `auto` the port uses the display's HDR output where it has one and tone-maps to SDR otherwise. With `sdr` the port always tone-maps PQ and HLG to SDR. SDR video is unaffected. Each platform adds itself to this key when its HDR path lands (#261). On the desktop port only the SDL_GPU presenter honours it; the Metal presenter, the macOS default, has no HDR output yet and always tone-maps PQ and HLG to SDR, so `auto` and `sdr` behave alike there.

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
| `auto` | Show HDR where the display supports it, otherwise tone-map to SDR. |
| `sdr` | Always tone-map PQ and HLG video to SDR. |

<a id="video.preferred_codec"></a>

## `video.preferred_codec`

The video codec a viewer asks for when a stream offers several. Adaptive selection stays among renditions of that codec and uses the others only when none of them can be played.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `auto` | No preference. |
| `h264` | Prefer H.264 renditions. |
| `hevc` | Prefer HEVC renditions. |
| `av1` | Prefer AV1 renditions. |
| `vp9` | Prefer VP9 renditions. |

<a id="video.preferred_range"></a>

## `video.preferred_range`

The dynamic range a viewer asks for when a stream offers both. Adaptive selection stays among renditions of that range and uses the others only when none of them can be played. It does not tone-map: see `video.hdr.mode` for that.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"auto"` |
| Platforms | Linux, macOS, Windows, Android, Google TV, iOS, iPadOS, tvOS, Web |
| Mutability | Live |
| Audience | End user |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `auto` | No preference. |
| `hdr` | Prefer PQ, HLG and Dolby Vision renditions. |
| `sdr` | Prefer SDR renditions. |

<a id="video.tone_mapping.algorithm"></a>

## `video.tone_mapping.algorithm`

How the desktop port tone-maps PQ and HLG video to SDR. The brightest channel of each pixel is mapped and the others are scaled with it, so hue is kept. The SDR peak is the BT.2408 reference white of 203 cd/m². Both the SDL_GPU and the Metal presenter apply it.

| Field | Value |
|-------|-------|
| Type | `enum` |
| Default | `"bt2390"` |
| Platforms | Linux, macOS, Windows |
| Mutability | Next load |
| Audience | Integrator |
| Stability | Experimental |
| Since | 0.1.0 |

| Value | Meaning |
|-------|---------|
| `bt2390` | The ITU-R BT.2390 EETF: highlights roll off smoothly towards the SDR peak and shadows keep their detail. |
| `clip` | Light above the SDR peak is clipped. Useful for comparing against the BT.2390 curve. |
