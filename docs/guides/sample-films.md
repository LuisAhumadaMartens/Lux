# Sample films

Lux has two films of its own, filmed for the project and published at `media.lux.cat` in HLS and MPEG-DASH. They are
the first presets in the [demo](https://lux.cat/demo/?preset=golden-gate-hls), and you can use them to try adaptive
playback, HDR and sound track switching on your own pages.

## The films

| Film        | Size      | HLS                                                     | MPEG-DASH                                                |
| ----------- | --------- | ------------------------------------------------------- | -------------------------------------------------------- |
| Golden Gate | 3840×2160 | `https://media.lux.cat/samples/golden-gate/master.m3u8` | `https://media.lux.cat/samples/golden-gate/manifest.mpd` |
| Chile       | 1920×1080 | `https://media.lux.cat/samples/chile/master.m3u8`       | `https://media.lux.cat/samples/chile/manifest.mpd`       |

Both were filmed in HLG and run at 29.97 frames a second. Golden Gate lasts 55 seconds and Chile just under two minutes.
The footage is original and filmed for Lux. The music is by HoliznaCC0 and is in the public domain (CC0).

## Which playlist to use

`master.m3u8` and `manifest.mpd` hold every rendition: HEVC and AV1, each in SDR, PQ and HLG, from 360p up to the
film's own size. A player picks the codec and dynamic range that the device can show, so start with these.

Beside them, each film has one playlist per codec and dynamic range. Use one of these to test a single path:

| Codec | SDR                                             | PQ (HDR10)                                    | HLG                                             |
| ----- | ----------------------------------------------- | --------------------------------------------- | ----------------------------------------------- |
| HEVC  | `master-hevc-sdr.m3u8`, `manifest-hevc-sdr.mpd` | `master-hevc-pq.m3u8`, `manifest-hevc-pq.mpd` | `master-hevc-hlg.m3u8`, `manifest-hevc-hlg.mpd` |
| AV1   | `master-av1-sdr.m3u8`, `manifest-av1-sdr.mpd`   | `master-av1-pq.m3u8`, `manifest-av1-pq.mpd`   | `master-av1-hlg.m3u8`, `manifest-av1-hlg.mpd`   |

They sit in the film's folder, so the HEVC PQ playlist of Chile is
`https://media.lux.cat/samples/chile/master-hevc-pq.m3u8`. The SDR playlists suit a display without HDR, and the
PQ and HLG playlists show how a device handles each HDR transfer. See [HDR and colour](hdr.md) for what Lux does with
each one.

## Sound tracks

Each film has two sound tracks in AAC:

- **Music**, the default: the song over a quiet bed of the place's own sound;
- **Natural sound**: the place's sound alone, with every voice removed. Its language code is `zxx`, which means no
  linguistic content.

In HLS they are one alternate audio group, and in DASH each has its own adaptation set with a label. The player's audio
menu lists both, so you can switch while the film plays.

## Where they play

The files allow cross-origin reads only from `https://lux.cat` and `https://www.lux.cat`. A browser on any other origin,
`localhost` included, refuses to load them, so use them through the demo or host your own copy for a page of your own.
Native players have no such rule, so `lux-cli` opens the addresses directly.

```sh
lux-cli https://media.lux.cat/samples/golden-gate/master.m3u8
```

The films are copyright the Lux project, all rights reserved. The repository's Apache 2.0 licence covers the code that
builds them, not the films. [Sample and showcase videos](../sample-videos.md) explains how they are built and
published.
