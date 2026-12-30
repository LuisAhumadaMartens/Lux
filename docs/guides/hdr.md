# HDR and colour

Lux reads the colour description of a stream, shows HDR video as HDR where the display can, and tone-maps it to SDR
everywhere else. This guide says what the player does on each platform today, how to steer it and what is not done yet.
The [settings reference](../reference/settings/README.md) is the source of truth for every default quoted here.

## What Lux reads

Each video stream carries a colour space, and an HDR stream adds static metadata:

- the transfer characteristic, as an H.273 code: 16 is PQ (SMPTE ST 2084) and 18 is HLG;
- the mastering display and the `MaxCLL` and `MaxFALL` light levels, when the container has them;
- a Dolby Vision configuration with its profile, level and base-layer compatibility identifier. A `dvh1` or `dvhe`
  sample entry is demuxed as HEVC, and an HLS variant whose `CODECS` or `SUPPLEMENTAL-CODECS` lists Dolby Vision keeps
  its profile and level.

A stream whose transfer is neither 16 nor 18 is SDR and is never converted. The
[codec configuration](../architecture/codec-config.md) page lists the boxes and attributes that supply the metadata,
including the rules for the HDR10 or HLG base layer of a Dolby Vision stream.

## Desktop output

On the desktop, the presenter chooses a path for every PQ or HLG frame:

1. If the window supports an `HDR10_ST2084` swapchain, the video is shown as HDR10. A PQ signal goes through unchanged,
   and an HLG signal is converted with the BT.2100 reference transfer for a 1000 cd/m² display and encoded as PQ.
2. Otherwise, if the window supports an extended-linear swapchain (macOS with extended dynamic range, or scRGB on
   Windows), the video is shown as linear light scaled to the window's SDR white, with its brightest channel compressed
   towards the screen's peak when the screen reports its headroom.
3. Otherwise the video is tone-mapped to SDR. The brightest channel of each pixel is compressed and the others are
   scaled with it, so hue is kept, and BT.2020 is mapped to BT.709. The SDR peak is the BT.2408 reference white of
   203 cd/m².

The choice is made again when the display state changes, so moving a window between screens or switching HDR on in the
system settings takes effect without a reload. The interface, which includes the captions and the controls, is drawn at
the 203 cd/m² reference white, so it does not glare on an HDR display. The
[desktop video](../architecture/desktop-video.md#hdr-output-and-tone-mapping) page has the details.

## Choose the behaviour

Two settings apply to the desktop platforms:

| Setting | Values | Effect |
|---|---|---|
| `video.hdr.mode` | `auto` (default), `sdr` | `auto` uses the display's HDR output where it has one. `sdr` always tone-maps PQ and HLG |
| `video.tone_mapping.algorithm` | `bt2390` (default), `clip` | How the SDR mapping compresses highlights: the ITU-R BT.2390 curve, or a hard clip |

Set `video.hdr.mode` to `sdr` when a capture or a screen share has to match what a viewer on a standard display sees. From
the command line:

```sh
lux-cli --set video.hdr.mode=sdr --set video.tone_mapping.algorithm=clip https://example.test/hdr/master.m3u8
```

## Choose a stream that the device can show

An HLS or DASH presentation can offer SDR and HDR renditions of the same content. Lux asks the platform whether it can
decode each one, and it does not select a rendition that the device cannot play. The Apple port reports an HDR format as
supported only when `AVPlayer.eligibleForHDRPlayback` is true, accepting PQ and HLG for HEVC, AV1 and VP9 and Dolby
Vision for HEVC; see [Apple capabilities](../architecture/apple-capabilities.md#hdr). Publish an SDR rendition next to
the HDR ones, so that a device without HDR still has something to play.

## What is not done yet

- On the web, the WebCodecs path never plays HDR, because a canvas cannot match the element's tone mapping. HDR video
  needs Media Source Extensions, so it depends on the browser; see the
  [WebCodecs path](../architecture/web-webcodecs-path.md).
- The Apple sample-buffer path does not map the HDR static metadata or the Dolby Vision configuration yet, and the
  Android port does not pass them to `MediaCodec` yet.
- On an HDR10 target the interface is blended on PQ values, not in linear light. This is close for the opaque shapes
  that the interface draws, and a linear blend is a planned improvement.
- Dolby Vision is detected and described, and the HDR10 or HLG fallback for a stream whose decoder lacks it is not wired
  into adaptive playback yet.
