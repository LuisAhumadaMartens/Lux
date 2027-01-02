# Conformance assets

Conformance tests read their media from [`manifest.yaml`](manifest.yaml), a
versioned list of test streams with provenance, licence evidence and integrity
data, as [ADR-0021](../../docs/adr/0021-testing-strategy.md) requires. Large media
is referenced, never committed ([ADR-0012](../../docs/adr/0012-repository-topology-and-packaging.md)):
[`tools/conformance/assets.py`](../../tools/conformance/assets.py) downloads or
generates each asset into a local, content-addressed cache and verifies it.
Third-party works are credited on the generated
[attribution page](ATTRIBUTION.md).

## Fixture replacements

| Former parser fixture | Coverage | Replacement case in `PublishedDashMpdTest` |
| --- | --- | --- |
| `dashif-livesim2-testpic-2s-vod.mpd` | Numbered audio and video segments over one hour, inferred adaptation set IDs, rational frame rate | `lux-dash-number-vod` |
| `dashif-livesim2-segtimeline-1-testpic-2s-live.mpd` | Rolling live `SegmentTimeline`, uneven audio segments, repeated video segments, 64-bit timestamps and `$Time$` URLs | `lux-dash-timeline-live` |
| `dashif-livesim2-testpic-2s-multi-period-live.mpd` | Inferred duration at a period boundary, large `startNumber` and `presentationTimeOffset`, open segment series in the final period | `lux-dash-multi-period-live` |

Run `python3 test/conformance/generators/dash_parser.py` from the repository root to regenerate the three MPDs.
Add `--check` to verify the checked-in files byte for byte.
The MPDs describe fictional media and run offline in the manifest parser suite. The conformance catalogue still
registers the corresponding remote streams for end-to-end playback.

The desktop end-to-end playback test for the DASH-IF AAC-LC stereo SegmentBase vector now uses
`lux-dash-audio-segment-base`, a generated stream with the same audio-only AAC-LC stereo format,
comparable duration (656 seconds) and SegmentBase/SIDX addressing. The Apple sample still uses the published vector until
generated media can be bundled for simulator playback.

| Published stream | Coverage | Offline test |
| --- | --- | --- |
| `dashif-testvector-multi-period` | 594 seconds of H.264 and AAC in numbered fragmented MP4 segments, with continuous audio and video across the period boundary at 250 seconds | `conformance.dash_playback.lux-dash-multi-period` |
| `tears-of-steel-720p-h264-mp3-mov` | Progressive QuickTime over HTTP with H.264 Main Level 3.1 at 1280×534 and 24 fps and stereo MP3 at 44.1 kHz | Apple sample `SmokeTests.testBundledQuickTimePlaysWithoutAnExternalHost` |

The generated multi-period stream uses AAC-LC. The published stream declares HE-AAC v2 and remains in
the scheduled desktop suite and the Apple sample. To regenerate the offline fixture, run
`python3 tools/conformance/assets.py --offline fetch --ids lux-dash-multi-period` from the repository root
with FFmpeg and an FFprobe build that supports DASH.

The bundled QuickTime clip uses a ten-second test pattern and stereo tones.
Regenerate it with `bash test/fixtures/apple_sample/generate_progressive.sh test/fixtures/apple_sample`
from the repository root. The Apple sample packages the clip in the simulator test bundle and serves it over
loopback HTTP. The published QuickTime test and its download verification stay in place pending simulator
coverage of the generated clip across Apple platforms.

## Entry kinds

| Kind | Source | Integrity | Where it runs |
|------|--------|-----------|---------------|
| `download` | A file fetched from one of its `urls`, tried in order. | `sha256` and `size` are required and checked while downloading and on every cache hit. | Blocking tests, once fetched. |
| `generated` | A committed FFmpeg `lavfi` script in [`generators/`](generators/). | The output is probed with `ffprobe` against `expected` (codecs, profile and level, dimensions, frame rate, frame count, sample rate, channels, duration). DASH generators write an MPD and its sibling segments; the cache retains the complete generated directory. Encoder versions change the bytes, so no digest is pinned. | Blocking tests, offline. |
| `remote` | A public HLS or DASH presentation streamed from its publisher. | The `urls` must answer with an HLS playlist or a DASH MPD. Live and moving content has no fixed digest or duration. | **Apple HLS playback** probes HLS. **Probe remote conformance vectors** probes DASH. |

## Manifest format

The manifest is a strict YAML subset, so the fetcher and CMake need only the
Python standard library: block mappings and sequences, one-line flow sequences
(`[a, b]`), double-quoted strings (escapes `\"` and `\\` only), decimal
integers, `true` and `false`. Comments, anchors, aliases, tags, block scalars,
flow mappings, single quotes, tabs, trailing spaces and plain scalars that YAML
would read as another type (`yes`, `null`, `1.5`, `2024-01-01`, `0x1f`, …) are
rejected with a line number; quote such strings. CI checks that PyYAML parses the
manifest to the same data.

The top level has three keys:

- `schema`: the format version, currently `1`. It changes only when the field
  layout changes; it is not a result identity. Results identify the manifest by
  the source revision ([ADR-0021](../../docs/adr/0021-testing-strategy.md)).
- `tags`: the tag vocabulary, mapping each tag to its meaning. Every declared
  tag must be used, and every used tag declared.
- `entries`: the cases.

Each entry has these fields:

| Field | Required | Meaning |
|-------|----------|---------|
| `id` | always | Stable lowercase identifier joined by hyphens, such as `tears-of-steel-stereo-opus`. Never reuse or rename an id. |
| `title` | always | Human-readable name. |
| `kind` | always | `download`, `generated` or `remote`. |
| `urls` | `download`, `remote` | Distinct `https` URLs. Downloads try them in order; every one must serve the same bytes. |
| `sha256`, `size` | `download` | Lowercase hex SHA-256 (quoted) and size in bytes, computed from a real download. |
| `file` | `download`, `generated` | File name inside the cache; the extension matters to some tools. |
| `generator` | `generated` | Script under `test/conformance/generators/` that writes its single argument. |
| `provenance` | always | Who made it, where it came from and its canonical location. |
| `licence` | always | See below. |
| `redistributable` | always | `true` only when the licence evidence grants asset-specific permission to redistribute these bytes. |
| `protocol` | always | `progressive`, `hls` or `dash`. |
| `container` | always | Container of the file or of the segments: `mp4`, `mov`, `ogg`, `flac`, `srt`, … |
| `codecs` | always | RFC 6381 `codecs` values (`avc1.4d401f`, `mp4a.40.2`); where none exists, the WebCodecs registry name (`mp3`, `opus`, `flac`) or the text format (`srt`, `wvtt`). Download and generated entries may only use codecs the media check maps to an FFmpeg decoder (`manifest.CODEC_PREFIXES` and `CODEC_NAMES`). |
| `tags` | always | Feature tags from the vocabulary. They must include the `protocol`; `generated` and `remote` are required exactly for those kinds, and `live` only appears on remote entries. |
| `platforms` | always | Platforms the expectation covers, from the [settings platform list](../../settings/meta-schema.toml). |
| `expected` | always | See below. |
| `drm` | protected entries | Key system, encryption scheme and keys. See [Protected entries](#protected-entries). |

`licence` has these fields:

- `url` (required): the licence text or the publisher's terms of use.
- `evidence` (required): the page that states those terms for this asset. A
  licence of the hosting site, tool or repository alone is not evidence.
- `spdx`: the SPDX identifier, or `LicenseRef-…`. Omit it when no licence is granted.
- `attribution`: the credit line the licence asks for. Required for every
  third-party entry.
- `notes`: exclusions and restrictions, such as excluded logos or "stream only".

`expected` describes the behaviour of a conforming player:

- `outcome` (required): `plays`, or `error` with `error` naming an
  [error catalogue](../../errors/catalogue.toml) entry such as `CodecUnsupported`.
- `duration`: `value` ticks of a `timescale` per second, so `17620` at `24` is
  17620 frames of 24 fps. Live entries have none.
- `tracks`: in stream order, each with `type` (`video`, `audio` or `text`), a
  `codec` from `codecs` and optional `width`, `height`, `frame_rate`
  (integer frames per second), `frames`, `sample_rate`, `channels` or `cues`.
  When `tracks` is present, every listed codec needs a track.

`text_golden_cases` registers rendered caption cases separately from media
stream entries. Each record names its format, source, PNG reference and the
style keys exercised by the case. The validator requires every supported text
format and every display style key to appear in the registered corpus, every
referenced PNG to exist in `test/antumbra/desktop_ui/golden/`, every
`caption_*.png` there to be registered, and `caption_golden_test.cc` to name
each golden. Formats and style keys that the desktop renderer cannot draw yet
are listed in `docs/architecture/text-golden-testing.md` instead of being
claimed here.

## Protected entries

An encrypted entry has a `drm` mapping:

- `key_system` (required): `org.w3.clearkey`, `com.widevine.alpha`,
  `com.microsoft.playready.recommendation` or `com.apple.fps`.
- `scheme` (required): `cenc`, `cbcs` or `sample-aes`.
- `keys`: the content keys, each a `kid` and a `key` as 32 lowercase
  hexadecimal digits in double quotes. Generated and downloaded entries need
  them, so that the media can be checked offline. Remote entries may leave them
  out when the presentation names a licence server.

The tags must name the scheme and, for ClearKey, `clearkey`, and an entry with
such a tag needs a `drm` mapping. Only ClearKey keys belong in the manifest;
commercial key systems get their licences from their own servers.

A generated or downloaded `cenc` MP4 with one key is also decoded with FFmpeg
and that key (`-decryption_key`, stopping at the first error), so a wrong key
in the manifest fails the fetch.

| Entry | Content |
|-------|---------|
| `clearkey-cenc-h264-aac-mp4` | Four seconds of the frame counter and a 1 kHz tone, in an MP4 that FFmpeg encrypts with the `cenc` scheme and one ClearKey key. |
| `dashif-livesim2-eccp-cenc-testpic-2s-live` | The DASH-IF livesim2 live `testpic_2s` stream encrypted with `cenc`, with its ClearKey licence URL in the MPD. |
| `dashif-livesim2-eccp-cbcs-testpic-2s-live` | The same stream encrypted with `cbcs`. |

## Rules for adding an entry

1. Prefer a generated clip. Use third-party media only for behaviour a
   generator cannot produce.
2. Verify the licence on the publisher's own page and record that page as
   `licence.evidence`. Being reachable at a public URL, or being shipped with a
   tool, does not grant rights. If the terms are unclear, do not add a
   download; at most add a `remote` entry with `redistributable: false`, and
   ask in the pull request.
3. Downloads need verified redistribution permission (`redistributable: true`
   with a permissive or Creative Commons Attribution SPDX licence), because the
   cache, CI caches and mirrors copy the bytes.
4. Compute `sha256` and `size` from an actual download, and fill `expected`
   from the file, for example with
   `ffprobe -count_packets -show_streams -show_format`, then run
   `python3 tools/conformance/assets.py fetch --ids <id> --probe`.
5. Regenerate the attribution page with
   `python3 tools/conformance/assets.py attribution` and commit it.

## Fetching and verifying

```sh
python3 tools/conformance/assets.py validate
python3 tools/conformance/assets.py list --tags progressive,h264
python3 tools/conformance/assets.py fetch --tags progressive,h264
python3 tools/conformance/assets.py --offline fetch --tags generated
python3 tools/conformance/assets.py path --ids frame-numbered-h264-mp4
python3 tools/conformance/assets.py probe --tags remote
```

- **Selection.** `--tags a,b` selects the entries that have every listed tag,
  `--ids` names entries, and `--kind` filters by kind. Unknown tags, kinds or ids
  and empty selections are errors.
- **Cache.** `--cache`, else `LUX_ASSET_CACHE`, else
  `$XDG_CACHE_HOME/lux/assets` (default `~/.cache/lux/assets`).
  Downloads live at `sha256/<digest>/<file>`; generated clips at
  `generated/<id>/<recipe>/<file>`, where the recipe hashes the id and the
  generator script, so editing a script regenerates its clips. Files are written
  to `tmp/` and moved into place only after verification.
- **Integrity.** A digest or size mismatch fails with the entry id, the URL and
  both digests, and never leaves a file in the cache. A cached file is
  re-hashed on every use; a corrupt one is removed and fetched again.
- **Offline.** `--offline` or `LUX_ASSET_OFFLINE=1` forbids network access.
  Cached downloads and generated clips still work; an uncached download fails
  visibly. A second run is served from the cache without network access.
- **Retries.** Each URL gets `--attempts` tries (default 3) with exponential
  backoff of 1 s, 2 s, 4 s, … capped at 30 s, for connection errors and HTTP
  408, 425, 429 and 5xx. Other HTTP errors, integrity failures and local write
  errors move straight to the next URL. Redirects from `https` to another
  scheme are refused. `probe` checks download URLs with `HEAD`, falling back to
  a one-byte ranged `GET` when a server refuses `HEAD` or omits the length.
- **Exit status.** `0` success; `1` failure, including integrity, local errors
  and an uncached download in offline mode; `2` invalid manifest or selection;
  `77` when every source was only unreachable (a network outage after all
  retries, or `probe` in offline mode).
- **Generated clips.** A cached clip is re-probed on every use and regenerated
  when it no longer matches `expected`. A missing or failing `ffprobe` is
  reported as a tool error and leaves the cache alone.
- **Generated HLS playlists.** The generator may create its playlist and its
  referenced key and segment files beside the requested output. The cache keeps
  those files together, and `ffprobe` validates the playlist and selected media
  tracks. Live simulator fixtures are read for a bounded eight-second interval.

Generating clips needs `bash` and an FFmpeg build with `libx264` and the
`lavfi` sources on `PATH`, or set `FFMPEG` and `FFPROBE`. FFmpeg runs as a host
tool: it is not linked into or shipped with Lux, and its output is not
committed. CI installs the Ubuntu `ffmpeg` package for this.

## Synthetic clips

| Script | Entry | Content |
|--------|-------|---------|
| [`dash_audio_segment_base.sh`](generators/dash_audio_segment_base.sh) | `lux-dash-audio-segment-base` | 656 seconds of 48 kHz stereo AAC in a single fragmented MP4 file with a global SIDX and SegmentBase index. |
| [`dash_multi_period.sh`](generators/dash_multi_period.sh) | `lux-dash-multi-period` | Two independently encoded H.264 Main and stereo AAC-LC periods with numbered two-second segments. At 64 kHz, the segments and both periods contain whole AAC frames. |
| [`frame_numbered.sh`](generators/frame_numbered.sh) | `frame-numbered-h264-mp4` | 300 frames of 640x360 at 30 fps; FFmpeg's `testsrc` counter shows each frame's index. H.264 High 3.0 with a key frame every second and no B-frames. |
| [`tone.sh`](generators/tone.sh) | `tone-1khz-2khz-aac-m4a` | 10 s of 48 kHz stereo at -20 dBFS, 1 kHz on the left and 2 kHz on the right, in AAC-LC. |
| [`av_sync.sh`](generators/av_sync.sh) | `av-sync-flash-beep-h264-aac-mp4` | The frame counter with a full white frame on every 30th frame, and a one-frame (1600-sample) 1 kHz beep that starts at the same instant, for 10 s. |
| [`clearkey.sh`](generators/clearkey.sh) | `clearkey-cenc-h264-aac-mp4` | 4 s of 320x180 H.264 Constrained Baseline at 30 fps and mono AAC-LC, encrypted with the `cenc` scheme and the key in the manifest. FFmpeg can only write `cenc` (AES-128-CTR) with one key, so `cbcs`, multiple keys and key rotation need another packager. |
| [`hls_fixtures.sh`](generators/hls_fixtures.sh) | `hls-aes128-generated`, `hls-aes128-frame-comparison-generated`, `hls-discontinuity-generated`, `hls-timestamp-rebase-generated`, `hls-packed-audio-generated`, `hls-gap-generated`, `hls-byte-range-generated`, `hls-live-simulator-generated` | Short H.264/AAC HLS playlists with AES-128 encryption, clear and encrypted pairs of one encode (see [Encrypted HLS frame comparison](#encrypted-hls-frame-comparison)), discontinuities, a discontinuity between two encodes whose timestamps are an hour apart, packed AAC audio, a gap marker, single-file byte ranges and a bounded sliding-window simulator state. The playlist, key and media segments are generated into the local cache and are never committed. |
| [`stamped.sh`](generators/stamped.sh) | the `stamped-*` entries | Clips whose pictures carry a machine-readable frame stamp. See [Stamped clips](#stamped-clips). |

`testsrc` draws its counter with built-in segments, so no font is involved.

The built-in ad parser fixtures live in [`test/umbra/ads/fixtures/conformance/`](../umbra/ads/fixtures/conformance/).
They use Lux-authored XML to keep pull-request tests deterministic and
record the IAB and IMA source URLs without redistributing their response bodies.
The scheduled **Ad response drift** workflow compares the live IAB and IMA
sample responses with pinned digests and uploads a report when a response
changes structurally or cannot be reached. Rotating response URLs and opaque
identifiers are removed from the structural digest.

## Stamped clips

A stamped clip names the picture of every frame in the picture itself, so that a presentation log can be checked
against what was meant to be shown. The stamp is the 8 by 8 grid in the top-left quarter that the
[playback evidence design](../../docs/architecture/playback-evidence.md#frame-stamp) defines: a 32-bit word of
`10`, a 6-bit stream number and a 24-bit frame index in presentation order, followed by its complement. The rest
of the picture is FFmpeg's moving `testsrc2`, so inter prediction is exercised. The audio is a continuous tone, 1 kHz
on the left and 2 kHz on the right, whose first sample belongs to the first frame.
[`stamped.sh`](generators/stamped.sh) draws the stamp with FFmpeg's `geq` filter on an 8 by 8 picture that it scales
to the grid with nearest-neighbour sampling and overlays, and it decides the clip from the output file name.

The clips have closed GOPs and 48 kHz stereo audio. The short clips last 10 s.

| Entry | Content |
|-------|---------|
| `stamped-h264-aac-mp4` | H.264 High 3.0 and AAC in MP4, 30 fps, a key frame every 30 frames, no B-frames. |
| `stamped-h264-aac-ts` | The same in an MPEG transport stream. The video starts at 1920 ticks (21 333 µs), one AAC frame after zero, because the muxer cannot start the audio before zero. |
| `stamped-h264-aac-10min-mp4` | Ten minutes of 320 by 180 video at 25 fps in MP4, with 15 000 numbered frames and a key frame every second. |
| `stamped-vp9-opus-webm` | VP9 and Opus in WebM, 30 fps, a key frame every 30 frames. |
| `stamped-h264-aac-60fps-mp4` | H.264 High 3.1 and AAC in MP4, 60 fps, a key frame every 60 frames. |
| `stamped-h264-aac-bframes-mp4` | H.264 High 3.0 with up to three consecutive B-frames, so that decode order differs from presentation order. |
| `stamped-ladder-hls-ts`, `stamped-ladder-hls-fmp4`, `stamped-ladder-dash` | A ladder of three renditions for switch tests, as an HLS multivariant playlist with transport stream segments, one with fragmented MP4 segments, and a DASH presentation with a segment timeline. Rendition 0 is 320 by 180 at 400 kb/s, rendition 1 is 480 by 270 at 900 kb/s and rendition 2 is 640 by 360 at 1800 kb/s. Each frame carries its rendition number as the stream number. A key frame every 30 frames and two-second segments keep the segments of all renditions aligned. The audio is muxed into every HLS variant and is a separate adaptation set in the DASH presentation. |
| `stamped-display-cap-dash` | A DASH ladder at 360p, 720p and 1080p for the headless viewport cap tests. The stamps identify the rendition and frame index. |
| `stamped-rebase-hls-ts` | A single HLS media playlist that joins two separate H.264 and AAC encodes of 6 s and 4 s with `EXT-X-DISCONTINUITY`. The second encode starts at transport stream time 3600 s, an hour after the first, and its frame stamps and tone continue where the first ended. The first encode's last AAC frames end 37 ms after the playlist boundary, so the player discards 1792 audio frames at the join and the play-through test allows exactly that many. |

Each entry has an expectation for [`tools/evidence/check.py`](../../tools/evidence/check.py) in
[`evidence/<id>.expect.json`](evidence/): the frame rate, the frame count, the key frame interval and, for every
stream, the presentation time of frame 0 (`first_pts_us`) and, for a ladder, the `rendition` index. The `require`
list holds only `C0`; a test that plays the clip adds the rules it needs. The video starts at 0 for MP4, WebM
and DASH. Video starts at 21 333 µs in both the standalone transport stream and the multiplexed HLS transport
stream ladder, and at 21 354 µs in the multiplexed fragmented MP4 ladder. The separate-audio HLS ladders start
video at 0 in both containers.

### Ten-minute playback at half and double speed

The long runs play the complete ten-minute MP4 at each rate. At half speed playback takes about 20 minutes
and at double speed it takes about five minutes. Enable the long conformance tests before running them.

```sh
cmake --preset debug -DLUX_CONFORMANCE_ASSETS=ON -DLUX_CONFORMANCE_LONG_TESTS=ON
cmake --build --preset debug --target lux-cli-capture
ctest --preset debug -R '^conformance[.]evidence[.]stamped-h264-aac-10min-mp4[.]'
```

### Reading the stamps back

A clip is accepted only if every stamp reads back. `frame_stamp_tool WIDTH HEIGHT` (built from
[`test/penumbra_reference_player/frame_stamp_tool.cc`](../penumbra_reference_player/frame_stamp_tool.cc)) reads 8-bit
luma frames from standard input and prints `<position> <stream> <frame>` for each frame whose stamp reads. It prints
nothing for a frame without a stamp and exits with 1 after the last frame; an unusable argument or a truncated frame
is exit 2 or 3. [`tools/conformance/verify_stamps.py`](../../tools/conformance/verify_stamps.py) decodes every video
track of a stamped entry with FFmpeg, passes the luma plane to the tool and checks that frame `n` of the track at
position `s` reads stream `s`, frame `n`, in presentation order and without a missing or extra frame. With
`--scale 320x180` it scales each picture down before reading it, as a small window or a browser does.

```sh
cmake --preset debug -DLUX_CONFORMANCE_ASSETS=ON
cmake --build --preset debug --target frame_stamp_tool lux-cli
ctest --preset debug -R '^conformance\.(stamps|desktop_playback)\.stamped-'
```

The tests `conformance.stamps.<id>` and `conformance.stamps.<id>.scaled` verify the read-back, and
`conformance.desktop_playback.<id>.<transport>` plays the clip with `lux-cli --headless` (a file for the
progressive clips, loopback HTTP for the ladders). Reading a DASH presentation needs an FFmpeg built with the `dash`
demuxer (`libxml2`). Some distributions, among them Homebrew's, omit it. Without it, no DASH entry can be generated or
verified, the existing ones included, and the read-back of the DASH ladder skips with exit 77.

## DASH addressing playback

[`dash_playback.py`](dash_playback.py) plays a DASH presentation with `lux-cli --headless --evidence` and checks the
evidence log: the player reports `ended` at the end of the presentation, and audio and, unless `--audio-only` is
given, video reach their sinks from the start to the end of the presentation, within 500 ms, with no lost records.
The offline suite covers each addressing scheme and the two-period transition.

| Test | Presentation | Scheme |
| --- | --- | --- |
| `conformance.dash_playback.dash-generated-segment-template` | FFmpeg `dash` muxer, one-second segments | `SegmentTemplate` with `$Number$` |
| `conformance.dash_playback.dash-generated-segment-timeline` | FFmpeg `dash` muxer, 2.1-second segments | `SegmentTemplate` with `$Time$` and `SegmentTimeline` |
| `conformance.dash_playback.dash-generated-segment-list` | The muxer output rewritten to the full profile | `SegmentList` |
| `conformance.dash_playback.dash-generated-segment-base` | One fragmented MP4 file per track with a global `sidx` | `SegmentBase` with `indexRange` and `indexRangeExact` |
| `conformance.dash_playback.lux-dash-audio-segment-base` | Lux-generated 656-second stereo AAC-only presentation | Audio-only `SegmentBase` with `indexRange` and `indexRangeExact` |
| `conformance.dash_playback.lux-dash-multi-period` | Lux-generated 594-second H.264 and AAC presentation | Two periods with independent numbered `SegmentTemplate` URLs |

The generated presentations are served from a loopback server that answers range requests. The remaining published DASH-IF playback vectors `dashif-testvector-segmenttemplate-number`,
`dashif-testvector-segmenttimeline` and `dashif-testvector-multi-period` play from the start to the natural end
in tests of the same name. They stream from the publisher, carry the `network` label and skip with exit 77 unless
`LUX_RUN_REMOTE_DASH_PLAYBACK=1` is set. DASH-IF publishes no `SegmentList` vector in the manifest, so the generated
presentation is the only `SegmentList` check. The Apple sample's SegmentBase playback still uses the published
audio-only vector.

The scheduled or manually dispatched Linux job retains one JUnit result per vector. Each VOD test checks
continuous timed output at the applicable sinks, rejects seeks, playback errors and lost evidence, and requires
an `ended` event at the expected duration. The two-period case checks that both sinks present before and after
the period boundary at 250 seconds.

The CI step plays the four vectors together, which takes about 11 minutes. To do the same locally, pass
`--parallel 4` to `ctest`. A machine too busy to keep up drops late frames or lets a sink run dry, and either one
fails the test.

The same scheduled desktop conformance step plays
`conformance.dash_playback.dashif-livesim2-testpic-2s-multi-period-live` for just over six minutes.
This stream puts its period boundaries on whole minutes of the presentation timeline. The test requires audio
and video timestamps to meet within 1 ms at each of at least five shared boundaries. It also rejects playback
errors, port starvation, `waiting` or `stalled` events after playback starts, and pauses of more than
500 ms between consecutive outputs at either sink.

The same step plays the published basic stream `dashif-livesim2-testpic-2s-live` and the `SegmentTimeline` stream
`dashif-livesim2-segtimeline-1-testpic-2s-live` for one minute each with `lux-cli-capture`, three times: with the host
clock, and with a player clock 30 seconds ahead and 30 seconds behind (`--wall-clock-offset-ms`). The tests are named
`conformance.dash_playback.<id>.clock-on-time`, `.clock-fast` and `.clock-slow`. [`dash_relay.py`](dash_relay.py) relays
the stream over loopback and records the status of every request, so each run requires at least 15 requests for the
MPD, segments of both media types and no request the publisher refused, which includes a segment asked for before
it is published (425) or after it has left the time shift buffer (410). Both sinks must keep advancing for the whole
minute, with no playback error, starvation, `waiting` or `stalled` after playback starts, no jump in the audio and no
pause of more than 500 ms. `UTCTiming` requests go to the time server named by the MPD, not through the relay.
`lux_cli_clock_offset` checks offline that the offset moves the live edge the player asks for.

Tests driven by `dash_playback.py` keep the evidence log (`log.jsonl`), the player output (`lux-cli.log`), for a relayed
run the requests (`requests.jsonl`) and, for a live
run, the scenario in `<build>/test/conformance/evidence-runs/dash.<name>/` after playback. The next run of the same test
replaces them. The scheduled Linux GCC job uploads that directory in its reports artefact.

The windowed `conformance.dash_playback.dashif-livesim2-testpic-2s-stpp` test
downloads the first three segments of the [DASH-IF subtitle vector](https://livesim.dashif.org/vod/testpic_2s/Manifest_stpp.mpd)
to a temporary directory and serves them over loopback. It keeps the original
subtitle fragments and bounds the manifest to six seconds. The desktop player
must complete playback and present video and the authored caption for each
second at its corresponding media time. The test uses the same network
opt-in as the other published DASH vectors and requires a desktop display.

## DASH-IF validation

The four generated DASH presentations are checked by the
[DASH-IF conformance software](https://github.com/Dash-Industry-Forum/DASH-IF-Conformance), release v2.4.1 (commit
`4f818a06ea10861e33e2f42ec24ce4026e4d938f`). The [`dash_validator`](dash_validator/Dockerfile) image pins that commit,
the Ubuntu 26.04 base image and the Java 8 runtime by digest. The validator is GPL-3.0 software. It runs only as a test
tool in the container, and nothing from it is part of Lux. The 3.x releases are not used because their segment checks
are incomplete.

To reproduce the run on a machine with Docker, from the repository root:

```sh
docker build --tag lux-dash-validator test/conformance/dash_validator
mkdir -p build/dash-validator
docker run --rm --volume "$PWD:/src:ro" --volume "$PWD/build/dash-validator:/out" lux-dash-validator \
  python3 -I /src/test/conformance/dash_validator/validate.py --output /out
```

The script generates the fixtures with [`dash_muxer.sh`](generators/dash_muxer.sh) and the FFmpeg of the image
(8.0.1), serves them over loopback, and exits with a failure on any error. It leaves one JSON report for each fixture
in `build/dash-validator`. The `DASH-IF validation` workflow runs it when the generator, the script, or the image
changes.

Every MPD is checked against the DASH schema, XLink resolution, and Schematron rules. Media is checked against the
profile the MPD declares. The validator's own driver does not fetch `SegmentList` or `SegmentBase` media, so the script
passes those segments to the validator's `ValidateMP4` checker with the arguments the driver would use. It also fails
if a generated file was never checked.

| Fixture | Declared profile | Media checks | Result |
| --- | --- | --- | --- |
| `dash-generated-segment-template` | `isoff-live:2011` | Initialisation and all four media segments, against the MPD timing | No errors |
| `dash-generated-segment-timeline` | `isoff-live:2011` | Initialisation and both media segments, against the timeline | No errors |
| `dash-generated-segment-list` | `full:2011` | Initialisation and all four media segments | No errors |
| `dash-generated-segment-base` | `isoff-on-demand:2011` | Both files, split at the `Initialization` range, with the `sidx` box inside `@indexRange` | No errors |

For `SegmentBase`, the script also requires `@indexRange` to be exactly the `sidx` box and the `Initialization` range
to be exactly the `ftyp` and `moov` boxes before it.

All four report these warnings, which come from the boxes FFmpeg writes and do not fail the run:

- `udta` holds a `meta` box;
- the audio `tkhd` has `alternate_group` 1;
- the audio `ES_Descriptor` has `ES_ID` 1;
- the audio sample entry holds a `btrt` box.

The first validation found errors that the generator now avoids:

- AAC priming was hidden by an edit list, so the first audio `sidx` did not describe its segment. The generator now
  starts the audio timestamps at zero and keeps the priming samples in the timeline.
- The audio ran past the two-second presentation into a third segment. The generator trims its input to 93 AAC frames,
  which with the priming frame fill two segments.
- The `SegmentList` presentation claimed the on-demand profile, which allows one segment per representation. The main
  profile does not fit either, because FFmpeg leaves `SAP_type` unset in `sidx`. It declares the full profile.

## Apple HLS examples

[`tools/conformance/apple_hls_playback.py`](../../tools/conformance/apple_hls_playback.py) plays every variant of
`apple-bipbop-advanced-ts-hls` and `apple-bipbop-advanced-fmp4-hls` through the desktop player. The transport stream
example carries its audio as packed AAC, AC-3 and E-AC-3 renditions, and the fragmented MP4 example offers the same
three codecs. The player picks one variant of a multivariant playlist by itself, so the tool reads Apple's playlist and
serves one reduced playlist per variant from a loopback server: the variant, the audio renditions of its audio group and
the subtitle and caption renditions. Every reference in it stays on Apple's servers, so no media is copied.

Each variant plays headless to 7 s using a [scenario](../../docs/architecture/playback-evidence.md). The player must
reach `playing` without an `error`. The evidence must show both presented video and rendered audio before the 6 s
segment boundary and after 6.5 s. The [expectation](apple_hls_playback.expect.json) also requires a complete log
(C0), current-generation output (C4), a valid state and event sequence (C10), and a `currentTime` that never decreases
(C12).

The output reports frame counts, audio continuity (C7), and rebuffering (C11) for each variant. Network delays and
the runner's decode capacity affect those results. The [A/V synchronisation harness](../av_sync/README.md) measures
synchronisation.

The basic 16:9 example uses the original master and a
[track selection scenario](scenarios/bipbop-audio-switch.json). It requests the first video quality before playback,
selects the alternate audio at 4 s, requests the second video quality at 15 s and returns to muxed audio at 26 s. SDL sends the
decoded stereo samples through a pipe. The test measures how often a 20 ms block contains sound. The muxed audio
contains a short tone each second. The alternate audio contains speech during the first few seconds of each ten-second
interval. The test checks for speech before and after the video selection and for the return of the tones. It also checks
that video output changes from rendition 0 to rendition 1 during the alternate audio and advances through both audio switches.

```sh
cmake --preset release -DLUX_CONFORMANCE_ASSETS=ON
cmake --build --preset release --target lux-cli
ctest --preset release -R '^conformance[.]apple_hls[.]' --output-on-failure
```

The `conformance.apple_hls.<id>` tests carry the `conformance`, `network`, and `slow` labels. A full run takes about
eight minutes. The tests skip with exit status 77 in offline mode or when the master playlist fetch exhausts its
network retries. Playback failures include the variant and its audio group in the report.

The weekly and manually dispatched [Apple HLS workflow](../../.github/workflows/apple-hls.yml) also plays the
original TS, fMP4, AVC/HEVC and 16:9 masters from startup to the natural `ended` event. Each run checks the
expected ten- or thirty-minute duration and confirms that both sinks receive output near the start and end.
The video sink must also present a change in automatic video quality. The 16:9 alternate audio ends about ten
seconds before video, so its audio tail check
allows an eleven-second difference. This master selects its alternate audio before releasing the startup
video choice to automatic selection. The checker matches rendered audio to its rendition before and after
a presented video switch. The three advanced masters each offer separate codec-specific audio groups with
one track per group. The short variant suite exercises those groups independently.

The workflow retains the scenario, player diagnostics, presentation log and JSON result for each master
under `full/<asset-id>/` in the evidence artefact, including logs from playback failures. Each master has
a 45-minute limit.

## Quality switches on published vectors

The two `quality_switch` cases stream a bounded prefix of each vector in the scheduled Apple HLS and DASH jobs.
Each case compares every presented timestamp with a golden timeline derived from FFprobe. It checks the rendition
record in effect for that frame and rejects a missing, repeated, or dropped frame, a seek, or a wait after startup.

| Vector | Segment boundaries tested | Golden video timeline |
| --- | --- | --- |
| Apple advanced fMP4 (AVC v2 and v3 with aud1) | 6, 12, and 18 s | 180 frames per segment at 30 fps. The first video PTS is 10.033333 s. The first stream to arrive sets the common decode origin, 9.956 s for audio or 10 s for video. |
| DASH-IF SegmentTemplate Number | 2, 4, 6, and 8 s | 48 frames per segment at 24 fps. Subtracting the MPD presentation time offset of 1024 ticks at 12288 Hz places frame zero at 0 s. |

The scenario requests each change before the target boundary. On desktop the committed video can lead the
playhead by more than a second. The restart adds a one-second fetch lead to that committed position, and a
position trigger runs on the next `timeupdate`. The scenarios allow 2.75 s for these effects once playback
is under way. The first DASH selection runs after startup with the first group partly buffered.

The C9 evidence check compares the presented video with the audio sink's reported timing. ADR-0024 also
requires a calibrated measurement at the physical outputs for D-02 acceptance.

```sh
LUX_RUN_REMOTE_DASH_PLAYBACK=1 ctest --preset release -R '[.]quality_switch$' --output-on-failure
```

The DASH-IF Number ladder also has an `automatic_switch` case. Its loopback relay streams the published
MPD and segments unchanged, limits video transfers to 2.35 Mbit/s for segments 6 through 13, and uses
a 16 Mbit/s limit before and after. The player makes its own decisions with ABR enabled. The test matches
presented video frames to their renditions and requires the highest rung at startup, the lowest rung
during the slow phase, and a return to the highest rung after recovery. It checks every video timestamp,
continuous rendered audio, and playback without waits or starvation after startup. Each sink must deliver
its first output within 200 ms of entering playback and leave at most 200 ms between outputs.

The scheduled DASH job requires this case to pass and retains the presentation log, player diagnostics,
and per-request transfer log under `evidence-runs/dash.dashif-testvector-segmenttemplate-number.automatic_switch`.

```sh
LUX_RUN_REMOTE_DASH_PLAYBACK=1 ctest --preset debug -R '[.]automatic_switch$' --output-on-failure
```

## Encrypted HLS frame comparison

`conformance.desktop_playback.hls-aes128-frame-comparison` plays one clear HLS playlist and three AES-128 encrypted
copies of it with `lux-cli --headless`, and requires every run to end normally with the same decoded video frames.
[`hls_frame_comparison.py`](hls_frame_comparison.py) is the driver and
[`test_hls_frame_comparison.py`](test_hls_frame_comparison.py) tests it with a fake player.

The `hls-aes128-frame-comparison-generated` entry is one 4 s encode of 96 frames in four transport stream
segments. OpenSSL encrypts the same clear segments for each playlist:

| Playlist | Key declarations |
|----------|------------------|
| `-explicit-iv` | One key with an `IV` attribute |
| `-sequence-iv` | One key without an `IV`, so each IV is the media sequence number of its segment |
| `-key-rotation` | A key with an `IV` attribute for two segments, then a second key without one |

`lux-cli-capture`, the player that only builds with tests produce, writes the frames with
`--capture-video-digests <file>`.
The desktop port passes every frame that a video decoder emits to the capture before the frame reaches the output
queue, so a frame that playback later drops as late is still recorded and the result does not depend on the load of
the machine. Each line of the file is the presentation time in microseconds, the picture size and the SHA-256 of
the visible rows of each plane in order, without row padding. The driver turns off the skip to the next key frame
and the decoder fallback on late drops, which would otherwise leave frames undecoded on a slow runner. An
encrypted run passes when its lines equal those of the clear run, all 96 of them, and the player fetched every
segment and key of the playlist.

CBC decryption with a wrong IV damages only the first 16 bytes of a segment. FFmpeg starts each segment with a
service description packet that no player needs, so a plain comparison would pass with any IV. The generator
therefore removes that packet and, in every segment after the first, moves the first video packet ahead of the
program tables. The first block of the first segment is then the program association table and the first block
of each later segment starts a key frame. The media sequence numbers run from 254 to 257, so that the derived IVs
of neighbouring segments differ in two bytes at 256.

Four control playlists declare the wrong IV or key for the same encrypted segments. The test fails unless each of
them ends with an error or with different frames, which shows on every run that the comparison can fail:

| Control | Fault it stands for |
|---------|---------------------|
| `-ignored-explicit-iv` | The `IV` attribute is ignored and the sequence number is used |
| `-reused-sequence-iv` | The IV of the first segment is used for every segment |
| `-kept-explicit-iv` | The `IV` of the first key is kept after the key rotates |
| `-ignored-key-rotation` | The second key declaration is ignored |

One difference stays invisible: a wrong IV that differs from the right one only in the low four bits of its last
byte, in a segment after the first. That byte is the stream identifier of the first video packet, which the
demuxer does not read. A derivation that is wrong for every segment still fails at the first one.

```sh
cmake --preset debug -DLUX_CONFORMANCE_ASSETS=ON
cmake --build --preset debug --target lux-cli-capture
ctest --preset debug -R '^conformance\.desktop_playback\.hls-aes128-frame-comparison$'
```

The scheduled playback jobs on Linux and macOS run the test with the evidence tests and require its result.

## Keys in logs and traces

`conformance.desktop_playback.hls-aes128-key-redaction` plays the generated AES-128 playlist over loopback in
`lux_key_redaction_player`, a desktop player built only for this test. It runs with
`observability.log.level=verbose` and with every log and trace category, writes the player and engine records to
standard error and then dumps the engine's trace ring to standard output. The test requires the key to be
fetched, the `key_requested` and `key_received` trace events and, where debug records are compiled in, the
`segment key requested` and `segment key received` log records. It fails if either stream holds the fixture key
as raw bytes, hexadecimal, with or without separators, or base64. It needs no network beyond loopback:

```sh
ctest --preset debug -R '^conformance\.desktop_playback\.hls-aes128-key-redaction$'
```

## CTest labels

Every entry is registered as the CTest test `conformance.asset.<id>`, labelled
`conformance` plus the entry's tags. Downloads and generated entries run
`assets.py fetch --ids <id>`; remote entries run `assets.py probe --ids <id>`
and report an outage as skipped (exit 77), never as a pass. Downloads are
required inputs, so any exit other than 0, including 77, fails their test, as
ADR-0021 requires for unavailable offline inputs. Each test is also
a fixture (`FIXTURES_SETUP conformance.asset.<id>`) that later conformance
tests can require.

The tests are registered but disabled unless the build is configured with
`-DLUX_CONFORMANCE_ASSETS=ON`, because they fetch media. Tag selection maps
directly to labels; anchor the expressions, since `ctest -L` matches regular
expressions and repeated `-L` options must all match:

```sh
cmake --preset debug -DLUX_CONFORMANCE_ASSETS=ON
python3 tools/conformance/assets.py fetch --tags progressive,h264
ctest --preset debug -L '^progressive$' -L '^h264$'
ctest --preset debug -L '^generated$'
```

The always-enabled `conformance_tools` label covers the manifest validation,
the attribution-page check, the tool unit tests and `conformance_tag_labels`,
which runs `ctest --show-only` for every tag and for `progressive,h264` and
fails unless the CTest label selection equals `assets.py list --tags`.

## Continuous integration

- **Validate conformance manifest** (blocking, part of `ci-ok`): validates the
  manifest, rejects a stale attribution page, runs the tool unit tests (a local
  `http.server` fixture, no real network) with PyYAML parity required, and
  generates and verifies every synthetic clip with `LUX_ASSET_OFFLINE=1`,
  then fails unless a second run serves every clip from the cache.
- **Apple HLS playback** runs weekly and on demand outside `ci-ok`. It reports availability for every published
  HLS entry in the job summary. An independent job builds the player on Linux and runs the
  `conformance.apple_hls` playback tests.
- **Probe remote conformance vectors** runs on full CI and probes the remote DASH streams and every download URL, then
  downloads and probes the downloads of up to 16 MiB. A failure reports an outage or link rot and fails `ci-ok`.

## Evidence tests

An evidence test plays a stamped clip with `lux-cli --headless --evidence`, checks the log it wrote with
[`tools/evidence/check.py`](../../tools/evidence/check.py) and passes when every required rule passes
([playback evidence](../../docs/architecture/playback-evidence.md)). They exist only with
`-DLUX_CONFORMANCE_ASSETS=ON` on a desktop build and need FFmpeg to generate the clips.

```sh
cmake --preset debug -DLUX_CONFORMANCE_ASSETS=ON
cmake --build --preset debug --target lux-cli-capture
ctest --preset debug -R '^conformance\.evidence\.' --output-on-failure
```

### Adding a test

Declare it in [`CMakeLists.txt`](CMakeLists.txt):

```cmake
lux_add_evidence_test(NAME play_through CLIP stamped-h264-aac-mp4
  REQUIRE C0 C1 C2 C4 C5 C6 C7 C10 C11 C12 C13
  ALLOW clock_rate_ppm=70000)
```

- The test is named `conformance.evidence.<clip>.<NAME>` and has the label `conformance`. It needs the clip's
  `conformance.asset.<clip>` fixture, and its own name is a fixture that later tests can require.
- The clip's `evidence/<clip>.expect.json` states what the content is. `REQUIRE` adds the rules that decide the
  result to the ones that file requires, and `ALLOW key=value` sets a field of the expectation's `allow` object
  (a pair is written `av_offset_us=-60000,40000`). The merged expectation is saved with the run.
- `SCENARIO` is a scenario file that `lux-cli --scenario` applies, relative to this directory. `SET` passes a
  setting with `--set`. Headless playback selects software decoding (`decode.prefer_hardware=never`) so that
  stamps are readable. A progressive clip plays from a file URL and any other clip from a loopback HTTP server
  that answers range requests.
- `WINDOWED` uses the desktop window and the default decoder preference. Set `LUX_RUN_WINDOWED_CONFORMANCE=1`
  and keep the window visible. Hardware frames can lack readable stamps. The `windowed_plain` cases require
  at least 298 of 300 frames to reach the sink, playback completion and zero `waiting` events after startup.
  The two-frame allowance covers skips observed near startup when more than one frame is due for a refresh.
- `PLAIN_MANIFEST` serves the entry manifest at the extensionless path `/manifest` with media type `text/plain`.
  The `headless_plain` cases use this transport for the stamped HLS MPEG-TS and DASH ladders and check that
  all frames reach the sink in order without playback stalling. The DASH case is registered when the configured
  `ffprobe` supports the DASH demuxer. Set `FFPROBE` before configuring and running the tests if needed.
- `ATTEMPTS <n>` (default 3) repeats a run whose check fails, up to n times, and passes when one attempt passes: the
  rules measure real time, which a busy machine disturbs. A fault that is really there fails every attempt, and the
  earlier attempts stay in `attempt-<n>/` next to the last one. Playing tests take a lock, so that they do not
  disturb one another.
- A **negative test** takes the log of an earlier test of the same clip, edits it, and expects the checker to
  notice: `FROM play_through FAULT <fault> EXPECT_FAILED <rules>`. The faults are `drop-frame`,
  `duplicate-frame` and `audio-gap` (100 ms). It passes when the named rules fail, and fails when the checker
  accepts the edited log or fails other rules only.

- `NO_END` states that the run stops at a `quit` step before the clip ends, so C10 does not ask for `ended`.
- `CHECK_SEEKS all` requires logged seek targets and modes to match the scenario in order.
  `CHECK_SEEKS last` checks the final target and mode when a scenario intentionally coalesces seeks.
- `STREAM_SEQUENCE` gives the expected stamp stream for each segment in order.
  Use `*` to accept any stamped stream in a segment.
  Where the expectation maps a stream to a rendition, video rendition records in that segment must agree.
  `FRAMES_PER_SEGMENT` gives the number of frames in each segment.
- `THEME_SEQUENCE` is a comma-separated list of theme identifiers for a `WINDOWED` run: the theme the window
  starts with, then each theme a [`theme` step](../../docs/architecture/playback-evidence.md#scenario) switches to.
  The run fails unless the window drew exactly those themes, switched while frames were being presented, kept one
  port ticket and never sought. After the first switch it also fails on a dropped frame, or on an `emptied`,
  `loadstart`, `seeking`, `pause`, `ratechange` or `error` event. The `theme_switch` case also requires C1 and C11 and
  decodes in software so that stamps are readable. Its two-frame allowance applies before the first presented frame.
  It is registered for optimised single-configuration builds. An unoptimised build spends more than a frame
  interval loading a theme.
  Run it with `LUX_RUN_WINDOWED_CONFORMANCE=1 ctest --preset release -R theme_switch`.
- `DISPLAY_SIZE` passes the headless viewport dimensions to `lux-cli --display-size`.
- `CLOCK_RATE_MILLIONTHS` gives C13 the expected playback rate for a fixed-rate run. The half-speed and
  double-speed scenarios set the rate before play. C13 checks the running clock reports that rate and measures
  its slope against monotonic time.
- `lux_make_seek_scenario(<name> SEED <n> COUNT <n> DURATION_US <us> OUT_VAR <variable> [SETTLE_MS <ms>] [PAUSED] [STORM] [MODE fast])`
  writes a scenario of seeks to pseudo-random positions at configure time with
  [`make_seek_scenario.py`](../../tools/evidence/make_seek_scenario.py), so the same seed gives the same seeks on
  every machine. The randomised seek tests in this file use it.

The [accurate seek scenario](scenarios/accurate-seek-mid-frame.json) plays the stamped H.264/AAC MP4
to 2 s, then seeks to 7.005 s. The target is inside both a video frame and an AAC packet. C3 checks
that the first presented frame after the seek contains the target. C8 requires the first rendered
audio span to start within one sample of the target. The
[ladder scenario](scenarios/accurate-seek-mid-frame-ladder.json) seeks the two stamped HLS ladders
(MPEG-TS and fMP4 segments, served over loopback HTTP) to 3 s, which falls inside a frame of every
rendition. Reverting the accurate-seek rules of the reference player fails all three tests.

The [switch scenario](scenarios/switch-at-every-boundary-ladder.json) cycles through the
three qualities of the stamped DASH and separate-audio HLS ladders while each segment plays. The
`switch_every_segment` tests require C0, C1, C2, C5, C11 and C14. Playback must reach the end with all
300 frames presented and zero drops. Each stamp must match the expected stream for its 60-frame segment.
The three cases run once each. When a pull request changes the switch scenario, fixture catalogue,
fixture generator or playback harness, the Linux desktop job saves the player output, evidence logs
and checker reports in the `adaptive-switch-evidence` artefact.
On macOS the evidence harness starts the player with `taskpolicy -a -l 0 -t 0`, the same resource
policy used for the desktop A/V capture. A background worker can otherwise delay the headless video
poll while the media clock advances. Frames that miss their presentation window appear as late drops.
Fixture generation, the loopback server and the checker keep their caller's scheduling policy.
Both HLS containers use the same scenario and share an AAC audio rendition, so the player can restart
the video track independently. The separate-audio fMP4 ladder uses Constrained Baseline and High at
320 by 180 for renditions 0 and 1, and High at 640 by 360 for rendition 2. The 0-to-1 transitions
exercise a profile change at fixed dimensions, and the 1-to-2 transition exercises a resolution
change within High. The asset check verifies the profiles and dimensions with ffprobe before playback.
In both separate-audio HLS ladders, the generator shifts audio timestamps by the encoder's 1024
priming samples. The first encoded audio and video packets then both start at zero, whichever playlist
the player reads first. The original HLS ladders retain multiplexed audio and exercise the player's
automatic choices in `rendition_records`.

[`evidence_playback.py`](evidence_playback.py) is the driver. Its exit status is 0 for a pass, 1 for a failed
check and 2 for a mistake in the test itself. A player that crashes, is killed by a signal, exits with a failure
status or does not finish within its time limit gives a failed C0 whatever its log holds, because a partial log
could still look complete. [`test_evidence_playback.py`](test_evidence_playback.py) tests the driver with fake
players and runs without the assets.

### Seek tests

The seek tests of [#91](https://github.com/LuisAhumadaMartens/Lux/issues/91) play a seek scenario and require the
rules that read seeks.

| Test | Clips | Scenario | Rules |
|------|-------|----------|-------|
| `seek_random_accurate_frames` | MP4, MPEG-TS, WebM | 200 accurate seeks while paused, 75 ms apart for MP4 and WebM and 200 ms apart for MPEG-TS | C3: the first frame is the one that holds the target |
| `seek_random_fast_frames` | MP4, MPEG-TS, WebM | 100 fast seeks while paused, 75 ms apart for MP4 and WebM and 200 ms apart for MPEG-TS | C3: the first frame is the key frame at `resolved_us`, at most one group of pictures from the target; C12 |
| `seek_random_fast_nearest_frames` | MPEG-TS | The same 100 targets with the nearest-key-frame setting | C3, C12 |
| `seek_storm_frames` | MP4, MPEG-TS, WebM | 100 accurate seeks with no wait, while paused | C3 for the last seek, C4: no frame of an old ticket after the new one |
| `seek_random_accurate_audio` | MP4, MPEG-TS, WebM | 200 accurate seeks while playing, 75 ms apart | C8: the first audio span starts within one sample of the target |

- Outside the storm, the scenario waits a fixed time on the monotonic clock after each seek. The first frame
  can arrive after `seeked`, and the next seek can replace it before it presents. `ALLOW replaced_seeks=<n>`
  bounds those replacements. The MPEG-TS random paused tests give timestamp bisection more time and require a
  frame for every seek. C3 and C8 report how many of the requested seeks produced output they could check.
- The seeks are made while paused for the frame tests, because a paused seek presents its frame when the player is
  ready, whereas a playing seek takes its first frame from a 60 Hz sink that can pass over a frame with less than
  one period left. The playing test requires C8. For a fast seek on MPEG-TS, the source can read buffered key
  frames or scan the stream for them before the port seeks.
- The positions stay below 9 s of the 10 s clips, so that no seek lands at the end.

### Values measured for the headless run

- `clock_rate_ppm=70000` (7 %) for C13 and `clock_rate_ppm=100000` (10 %) for the ten-minute rate tests. Both were
  measured while headless audio used SDL's dummy driver, whose clock runs a few per cent slow against the monotonic
  clock. Headless audio is now the [timed headless sink](../../docs/architecture/desktop-audio.md#headless-operation-and-capture),
  which follows the monotonic clock, so the allowances are wider than a current run needs. A windowed run with real
  audio keeps the clock within 300 ppm over a long clip, so a windowed test would keep the default.
- `lateness_us=33333` for the 60 frames per second clip. The headless sink takes due frames on a 60 Hz timer, so a
  frame is taken up to one timer period after its time: the largest lateness measured was 20 600 µs, more than one
  frame at 60 frames per second.
- C9 reports the offset at the last software hop using the headless sink's one period (20 ms) of latency. A delayed headless
  presentation can put an individual frame outside the −60 to +40 ms bounds. The [flash and beep capture
  tests](../av_sync/README.md) gate the measured marker offsets, including the ±20 ms steady-state target.

### Reading a failing run

Each run leaves its files in `<build>/test/conformance/evidence-runs/<clip>.<NAME>/`: `log.jsonl` (the evidence
log), `expect.json` (the merged expectation), `report.json` (every rule with its status, its message, and the log lines
it names), `report.txt` (the checker's output) and `lux-cli.log` (what the player printed). A failing test prints
the report and the player output. A line such as

```text
C1 failed (required): every frame once and in order: ticket 1: frame 20 is missing [lines 75, 80]
```

names the rule, what was wrong and the lines of `log.jsonl` to read. The rules are in
[playback evidence](../../docs/architecture/playback-evidence.md#rules-of-the-checker). The Linux GCC and macOS
build jobs upload the same directory in their reports artefacts.
