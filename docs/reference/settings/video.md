# Settings: video

> **Generated file. Do not edit.** This page is generated from `settings/schema/*.toml` by `tools/settings/generate.py`. Change the schema and run `python3 tools/settings/generate.py`; hand edits are overwritten and fail the drift check.

2 settings in the `video` namespace. See the [settings reference index](README.md).

<a id="video.hdr.mode"></a>

## `video.hdr.mode`

Whether PQ and HLG video may be shown as HDR. With `auto` the port uses the display's HDR output where it has one and tone-maps to SDR otherwise. With `sdr` the port always tone-maps PQ and HLG to SDR. SDR video is unaffected. Each platform adds itself to this key when its HDR path lands (#261). On the desktop port only the SDL_GPU presenter applies it; the Metal presenter, the macOS default, shows PQ and HLG without HDR handling until its own HDR path lands.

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

<a id="video.tone_mapping.algorithm"></a>

## `video.tone_mapping.algorithm`

How the desktop port tone-maps PQ and HLG video to SDR. The brightest channel of each pixel is mapped and the others are scaled with it, so hue is kept. The SDR peak is the BT.2408 reference white of 203 cd/m². Only the SDL_GPU presenter applies it; the Metal presenter, the macOS default, does not yet.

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
