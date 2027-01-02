# Sample and showcase videos

Lux's sample videos have one home: the Cloudflare R2 bucket `lux`, served at `media.lux.cat`. The files in
`tools/media/` rebuild everything in that bucket from the masters, which stay off the bucket. The maintainer uploads
the files by hand. The two filmed clips, `golden-gate` and `chile`, are published: the demo offers them first, and the
[sample films guide](guides/sample-films.md) lists their playlists for players and pages.

## The clips

`tools/media/clips.json` lists the clips and their credit lines:

| Identifier    | Source                                                 | Master                                 |
| ------------- | ------------------------------------------------------ | -------------------------------------- |
| `alpine-lake` | Drawn in code by `lux_render_clip`                     | 3840×2160 at 120 fps, PQ, 30 s         |
| `golden-gate` | Filmed by the maintainer on an iPhone in San Francisco | 3840×2160 at 29.97 fps, HLG, 54.855 s  |
| `chile`       | Filmed by the maintainer on an iPhone in Chile         | 1920×1080 at 29.97 fps, HLG, 117.117 s |

Both filmed clips have two sound tracks: "Music", the default, is a CC0 song by HoliznaCC0 over a quiet bed of the
places' own sound, and "Natural sound", tagged with the language code `zxx`, is that sound alone with every voice
removed. A clip's `music` line in `clips.json` credits the song.

The drawn clip is a dusk scene over a lake, 30 seconds long at up to 3840×2160 and 120 frames a second. It is written
as BT.2020 PQ with a sun disc at 1,000 cd/m². It is built to show the faults an encoder or a player makes:

- the sky and water are smooth gradients, where banding appears;
- the camera pans at constant speeds of 60, 960 and 1,920 pixels of a 1080p frame each second, where judder appears;
- the tree lines, stars and sun glints are fine detail that low bitrates smear.

## What you need

A build of this repository, Python 3, and `ffmpeg` and `ffprobe` with the `libx265`, `libsvtav1` and
`libx264` encoders. The HDR conversions use lookup tables that `tools/media/colour.py` computes, so `ffmpeg` needs
neither `zscale` nor `libplacebo`.

## Render the drawn clip

```sh
cmake --preset release
cmake --build --preset release --target lux_render_clip
python3 tools/media/encode.py render --renderer build/release/test/media/lux_render_clip --out lake-120.mov
python3 tools/media/encode.py render --renderer build/release/test/media/lux_render_clip --out lake-240.mov \
  --width 1920 --height 1080 --fps 240
```

Each master is ProRes 422 HQ in 10 bits.

## Filmed masters

Film in the phone's HDR mode (HLG, with Dolby Vision 8.4 on an iPhone), not in a log profile. The builder rejects a
BT.2020 master that has no PQ or HLG transfer, because it cannot know how to grade it.
For HDR, supply a limited-range master tagged with BT.2020 primaries, a BT.2020 non-constant-luminance matrix, and
either PQ or HLG transfer.
For SDR, supply a limited-range master tagged with BT.709 primaries, transfer, and matrix. Convert footage in other
SDR profiles to this profile before building.

The edit of both filmed clips drops the Dolby Vision metadata, so their masters are plain HLG and the build asks for no
Dolby Vision.

Every sound track of the master is carried, in its order. Its name comes from the stream's `title` tag, or its handler
name in a QuickTime file. Its language comes from the `language` tag and is left out when it is `und`. The track
marked as the default stays the default, and the first track is the default when none is marked. FFmpeg's QuickTime
writer drops language codes such as `zxx`, so copy such a master into Matroska with its tags before building:

```sh
ffmpeg -i chile-master-prores.mov -map 0 -c copy -metadata:s:a:0 title=Music \
  -metadata:s:a:1 title="Natural sound" -metadata:s:a:1 language=zxx chile-master-prores.mkv
```

## Plan, then build

`plan` prints the renditions and their estimated total size without encoding anything. Give `--master` more than once to
supply extra frame rates: the first master that is large and fast enough supplies each rendition.

```sh
python3 tools/media/encode.py plan --clip alpine-lake --master lake-120.mov --master lake-240.mov
python3 tools/media/encode.py build --clip alpine-lake --master lake-120.mov --master lake-240.mov --out media
```

A build reuses a complete rendition when its command, master, and lookup table match. For fragmented output, the media
playlist, its initialisation file and every referenced segment must be present. Rerun the same build to restore missing
files after an interruption.
`--speed draft` encodes quickly and badly, for checking the layout.

## The ladder

| Height | HEVC at 60 fps | AV1 at 60 fps | Also at 120 fps |
| -----: | -------------: | ------------: | --------------- |
|   2160 |    14,000 kbit/s |  10,500 kbit/s | yes             |
|   1440 |     8,000 kbit/s |   6,000 kbit/s | yes             |
|   1080 |     5,000 kbit/s |   3,750 kbit/s | yes             |
|    720 |     2,600 kbit/s |   1,950 kbit/s | yes             |
|    540 |     1,400 kbit/s |   1,050 kbit/s | no              |
|    360 |       450 kbit/s |     338 kbit/s | no              |

A rendition at 120 fps takes one and a half times the bitrate. A master at 240 fps also gives one HEVC rendition of
1080p at 240 fps in the master's own dynamic range.

No rendition is larger or faster than its master. A master at 30 fps or 29.97 fps gives every rendition at its own
rate, with the bitrates of the 60 fps column, and nothing at 120 fps. Each name carries the rounded rate it really
has, such as `hevc-hlg-1080p30`. Keyframes fall every two seconds of frames, rounded: 60 frames, or 2.002 seconds, at
29.97 fps, so every segment of every rendition is the same length.

An HDR master gives SDR, PQ and HLG renditions. An SDR master gives SDR only. A Dolby Vision 8.4 master, which is what
an iPhone records, keeps its metadata in the HEVC HLG renditions and in the reference file; a player without Dolby
Vision plays the same bytes as HLG. That path has not been run with a real Dolby Vision master yet. The build stops if
the encoder drops the metadata.

Beside the adaptive ladder, each clip has two plain MP4 files: H.264 SDR at 1080p and HEVC HDR at 1080p (HDR masters
only). Both carry every sound track. The build also writes a near-lossless HEVC reference at up to 2160p60, capped at
100 Mbit/s, which stays on the builder's disk and is never uploaded.

### Sound

Each sound track becomes one AAC rendition at 192 kbit/s, in `audio/aac-<name>/`. In HLS they form one alternate
group, with the track's name, its language and `DEFAULT=YES` on the default track only. In DASH each track has its own
adaptation set with a `Label`, a `lang` attribute and a `Role` of `main` for the default and `alternate` for the
others. A player lists them so the viewer can switch.

### Size budget

The free R2 tier holds 10 GB, so each clip has a budget of 1.5 GB (`--budget-gb`) for the files it uploads; the
reference does not count. When the ladder is larger, these groups are left out in this order until it fits: AV1 SDR,
HLG and PQ at 120 fps; HEVC SDR at 120 fps; AV1 HLG at 60 fps; HEVC PQ at 120 fps; AV1 PQ at 60 fps. A 30-second
clip at 3840×2160 and 120 fps in HDR keeps everything except AV1 SDR at 120 fps. Both filmed clips keep their whole
ladder: about 1.24 GB for `golden-gate` and 0.95 GB for `chile` by the estimate.

## Upload layout

The bucket keeps each clip under `samples/<clip>/`, so `golden-gate` plays from
`https://media.lux.cat/samples/golden-gate/master.m3u8`. The build writes the same tree:

```text
media/
  upload.tsv                 every object to upload: path, content type, bytes
  work/                      lookup tables and build stamps, never uploaded
  reference/alpine-lake/     the near-lossless reference, never uploaded
  samples/
    index.json               the manifest list: every clip with its playlists, sound tracks and files
    alpine-lake/
      clip.json
      master.m3u8            all codecs and ranges at the standard rate
      manifest.mpd           the same as DASH
      master-hfr.m3u8        adds 120 and 240 fps
      manifest-hfr.mpd
      master-hevc-pq.m3u8    one per codec and range, all frame rates
      manifest-hevc-pq.mpd
      video/hevc-pq-2160p60/ init.mp4, seg_00000.m4s, index.m3u8
      audio/aac-original/    one folder per sound track, when the master has sound
      files/                 the plain MP4 files
```

HLS and DASH share one set of CMAF segments of two seconds. Start a player on `master.m3u8` or `manifest.mpd`: the
faster renditions are in separate playlists, so a device that cannot decode them is not offered them by default.
DASH puts video renditions in the same adaptation set only when their segment timelines match.

## The bucket

The bucket `lux` has the custom domain `media.lux.cat` and the CORS rules in `tools/media/r2-cors.json`, which let
a player on `https://lux.cat` or `https://www.lux.cat` read the files and their byte ranges. Upload each line of
`upload.tsv` with its content type, because a native HLS player can refuse a playlist served with the wrong one.
Playlists are `application/vnd.apple.mpegurl`, DASH manifests `application/dash+xml`, sound segments and their
initialisation files `audio/mp4`, and the other segments and MP4 files `video/mp4`. Caches keep files by path, so when
a published clip changes, publish it under a new clip identifier instead of overwriting its folder.

## Licence and credits

The Lux project owns every clip published at `media.lux.cat`. The footage is filmed by the maintainer and the drawn
clip is produced by the code in this repository. The repository's Apache 2.0 licence covers that code, not the
published videos: they are copyright the Lux project, all rights reserved. Each clip's credit, music and licence
lines are in its `clip.json` and in `index.json`.

The builder removes all metadata and chapters from the masters, so a phone recording's location and device details are
never published.
