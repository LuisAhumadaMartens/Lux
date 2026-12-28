# Published DASH manifest snapshots

`dash_published_mpd_test.cc` parses each `.mpd` file here and compares the presentation model with the `.golden`
file of the same name. The files are manifest data only; no media is stored.

The snapshots are unmodified responses from the DASH-IF livesim2 service, retrieved on 27 December 2026. Each file
is named after its entry in the [conformance manifest](../../../../conformance/manifest.yaml).

| Entry | Request URL | SHA-256 |
|-------|-------------|---------|
| `dashif-livesim2-testpic-2s-vod` | <https://livesim.dashif.org/vod/testpic_2s/Manifest.mpd> | `d7347dbe4904e80129f436d8b04da1caad202abd4892b13b1f3a57d5dfbdb612` |
| `dashif-livesim2-segtimeline-1-testpic-2s-live` | <https://livesim2.dashif.org/livesim2/segtimeline_1/testpic_2s/Manifest.mpd?nowMS=1700000050000> | `6ce1f852e41d773a7a02a6ddfef4111276e12f3d17dac057beefbcbaf8d25219` |
| `dashif-livesim2-testpic-2s-multi-period-live` | <https://livesim.dashif.org/livesim2/periods_60/testpic_2s/Manifest.mpd?nowMS=1700000050000> | `2c856e2b3b8d2748be60abd9dfb72d99701efe8ea3ee22208a112777a8520628` |

The `nowMS` query parameter fixes the service clock, so the live manifests can be requested again.

## Licence

The manifests describe the `testpic_2s` asset of
[livesim-content](https://github.com/Dash-Industry-Forum/livesim-content/blob/e747a3de00c94f5089fb53f031ea65e689c47a24/README.md)
by the DASH Industry Forum, under the
[Apache License 2.0](https://github.com/Dash-Industry-Forum/livesim-content/blob/e747a3de00c94f5089fb53f031ea65e689c47a24/LICENSE).

The `dashif-testvector-*` entries of the conformance manifest have no snapshot. Their terms are
[CC BY-NC-ND 4.0](https://creativecommons.org/licenses/by-nc-nd/4.0/), which does not give the redistribution
permission that [ADR-0021](../../../../../docs/adr/0021-testing-strategy.md) asks of a stored copy. SegmentBase
addressing therefore has no published snapshot.
