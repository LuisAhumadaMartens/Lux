# Published manifest fixtures

Each file here is named after an entry in the [conformance manifest](../../../../conformance/manifest.yaml). A
parser test reads the fixture and compares the presentation model with the `.golden` file of the same name. The
files are manifest data only; no media is stored and no test here uses the network.

## DASH manifest snapshots

`dash_published_mpd_test.cc` parses each `.mpd` file. Apart from the
[SegmentBase stand-in](#segmentbase-stand-in), they are unmodified responses from the DASH-IF livesim2 service,
retrieved on 27 December 2026.

| Entry | Request URL | SHA-256 |
|-------|-------------|---------|
| `dashif-livesim2-testpic-2s-vod` | <https://livesim.dashif.org/vod/testpic_2s/Manifest.mpd> | `d7347dbe4904e80129f436d8b04da1caad202abd4892b13b1f3a57d5dfbdb612` |
| `dashif-livesim2-segtimeline-1-testpic-2s-live` | <https://livesim2.dashif.org/livesim2/segtimeline_1/testpic_2s/Manifest.mpd?nowMS=1700000050000> | `6ce1f852e41d773a7a02a6ddfef4111276e12f3d17dac057beefbcbaf8d25219` |
| `dashif-livesim2-testpic-2s-multi-period-live` | <https://livesim.dashif.org/livesim2/periods_60/testpic_2s/Manifest.mpd?nowMS=1700000050000> | `2c856e2b3b8d2748be60abd9dfb72d99701efe8ea3ee22208a112777a8520628` |

The `nowMS` query parameter fixes the service clock, so the live manifests can be requested again.

### Licence

The manifests describe the `testpic_2s` asset of
[livesim-content](https://github.com/Dash-Industry-Forum/livesim-content/blob/e747a3de00c94f5089fb53f031ea65e689c47a24/README.md)
by the DASH Industry Forum, under the
[Apache License 2.0](https://github.com/Dash-Industry-Forum/livesim-content/blob/e747a3de00c94f5089fb53f031ea65e689c47a24/LICENSE).

The `dashif-testvector-*` entries of the conformance manifest have no snapshot. Their terms are
[CC BY-NC-ND 4.0](https://creativecommons.org/licenses/by-nc-nd/4.0/), which does not give the redistribution
permission that [ADR-0021](../../../../../docs/adr/0021-testing-strategy.md) asks of a stored copy. The livesim2
snapshots cover the Number, `SegmentTimeline` and multi-period addressing that three of those entries register.

### `SegmentBase` stand-in

The livesim2 snapshots use `SegmentTemplate`, so `dashif-testvector-segmentbase-stand-in.mpd` takes the place of a
snapshot of `dashif-testvector-segmentbase`. It was written for Lux and is under the
[Apache License 2.0](../../../../../LICENSE), like the rest of the repository. It is not a copy or an adaptation of
the published manifest: its names, bit rates, sample rates, duration and byte ranges are invented, and it describes
no real media.

It has the parts of the published vector that the parser acts on: a static, audio-only AAC-LC presentation with one
period and one adaptation set, a stereo channel configuration, a presentation-wide `BaseURL`, and several
representations that each name one file with their own `BaseURL`, `indexRange` and `Initialization` range. It adds a
main `Role`. The expected model records each initialisation and index range with its resolved URL. The media segment
ranges come from the `sidx` box at the index range, which an MPD does not contain.

## HLS master playlist metadata

`hls_published_master_test.cc` parses every `.m3u8` file. The test finds the fixtures by listing this directory, so
a new fixture needs no change to the test. The manifest validator (`python3 tools/conformance/assets.py validate`)
requires a `.m3u8` and a `.golden` file for every `remote` entry with the `hls` protocol and the `master-playlist`
tag, and rejects a `.m3u8` file that matches no such entry.

These fixtures are not snapshots. Each one is a record, written for Lux, of the stream metadata that the published
master playlist declared when it was observed. The observed responses are not stored here or anywhere else.

| Entry | Observed URL | SHA-256 of the observed response |
|-------|--------------|----------------------------------|
| `apple-bipbop-advanced-hls` | <https://devstreaming-cdn.apple.com/videos/streaming/examples/bipbop_adv_example_hevc/master.m3u8> | `c63bf1eaeb795f4dff660f50ddd9118f7e6a8b613b6b37845d82b658d36f10b4` |
| `apple-bipbop-basic-4x3-hls` | <https://devstreaming-cdn.apple.com/videos/streaming/examples/bipbop_4x3/bipbop_4x3_variant.m3u8> | `ab40971b589f333aa6e04e47322b68759b70201b6e5e77d96b0bfc0deb356808` |
| `apple-bipbop-basic-16x9-hls` | <https://devstreaming-cdn.apple.com/videos/streaming/examples/bipbop_16x9/bipbop_16x9_variant.m3u8> | `abccb34314f7228107ed03077c5150424a3aecff0275767a6b7f64c0fd99ff36` |
| `apple-bipbop-advanced-ts-hls` | <https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_ts/master.m3u8> | `f2177c1350130e087f9d81af82f092ababfcfb34e5b01e52ff146a08b241e849` |
| `apple-bipbop-advanced-fmp4-hls` | <https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_fmp4/master.m3u8> | `0bea46a8a069e3b9de0e34a58b027e3432d58eacc6cd9619a68c17563372b8f9` |

The responses were observed on 27 December 2026 and again, unchanged, on 29 December 2026. The digest lets a
reviewer tell whether the publisher has changed a playlist since the record was written.

### What a record holds

A record keeps the declarations a parser needs to build the same presentation model, in the order the playlist
gave them, and nothing else:

- the `EXT-X-VERSION` and `EXT-X-INDEPENDENT-SEGMENTS` declarations;
- one `EXT-X-MEDIA` line for each rendition, one `EXT-X-STREAM-INF` line for each variant and one
  `EXT-X-I-FRAME-STREAM-INF` line for each I-frame stream, with every attribute value as declared;
- attributes sorted by name within each line;
- a placeholder, `child-<n>.m3u8`, for each media playlist address, numbered by first appearance. Two lines that
  named the same address share a placeholder, so shared playlists stay visible to the parser.

Comments, blank lines, the publisher's attribute order and the real media playlist addresses are left out. No media
playlist, segment, key or subtitle file is described or stored.

### Licence

The entries are `redistributable: false` in the conformance manifest, because Apple grants no licence for its
example streams beyond its website terms, and [ADR-0021](../../../../../docs/adr/0021-testing-strategy.md) does not
let Lux mirror a third-party input without redistribution permission. That is why the playlists themselves are not
stored. The records state technical facts about the streams, such as bit rates, resolutions, codec identifiers,
group names and language tags, in the syntax of [RFC 8216](https://www.rfc-editor.org/rfc/rfc8216). The conformance
manifest already records facts of the same kind for each entry.

### Refreshing a record

1. Request the entry's URL and compare the SHA-256 of the response with the table.
2. If it differs, rewrite the record from the new response by the preceding rules, and update the digest and the
   observation date. Do not commit the response.
3. Run `ctest --preset debug -R PublishedHlsMaster`. Review each difference in the model against the playlist
   before updating the `.golden` file: a difference that the playlist does not explain is a parser defect.
