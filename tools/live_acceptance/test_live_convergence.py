import unittest

from live_acceptance import CheckFailed
from live_convergence import (LL_DASH_EDGE_LEAD_MS, MEDIAMTX_READY_SEGMENTS, MIN_ENTRY_OFFSET_MS,
                              ORIGINS, SCENARIOS, START_SETTINGS, check_convergence,
                              check_entry, check_low_latency_requests, first_variant,
                              ll_hls_request, published_segments, selected, settings)

SECOND = 1_000_000_000


def media(time, name):
    return {"kind": "media_event", "event": name, "t": time}


def clock(time, rate):
    return {"kind": "clock", "rate_millionths": rate, "t": time}


def live(time, target_us):
    return {"kind": "live", "target_latency_us": target_us, "t": time}


def playback(scenario, rate):
    target_us = scenario.target_ms * 1000
    return [media(0, "waiting"), media(SECOND, "playing"), live(SECOND, target_us),
            clock(SECOND, 1_000_000), clock(2 * SECOND, rate),
            clock(60 * SECOND, 1_000_000), live(90 * SECOND, target_us),
            clock(100 * SECOND, 0)]


def frames(join_ns, final_ns, drift_ns=0):
    samples = []
    for second in range(1, 100):
        latency = join_ns if second < 30 else final_ns
        if second >= 95:
            latency += drift_ns
        samples.append({"presentation_ns": second * SECOND, "latency_ns": latency})
    return samples


class ConvergenceTest(unittest.TestCase):
    def setUp(self):
        self.behind = SCENARIOS["hls-behind"]
        self.records = playback(self.behind, 1_030_000)
        self.samples = frames(7 * SECOND, 6 * SECOND)

    def fails(self, records=None, samples=None, scenario=None):
        with self.assertRaises(CheckFailed) as raised:
            check_convergence(scenario or self.behind, records or self.records,
                              samples or self.samples)
        return str(raised.exception)

    def test_a_latency_that_converges_passes(self):
        result = check_convergence(self.behind, self.records, self.samples)
        self.assertEqual(result, {"join_ns": 7 * SECOND, "final_ns": 6 * SECOND,
                                  "converged_after_ns": 59 * SECOND})

    def test_a_start_too_close_to_the_edge_slows_down(self):
        ahead = SCENARIOS["hls-ahead"]
        result = check_convergence(ahead, playback(ahead, 970_000),
                                   frames(4 * SECOND, 5 * SECOND))
        self.assertEqual(result["final_ns"], 5 * SECOND)

    def test_a_stall_or_a_seek_fails(self):
        for name in ("waiting", "seeking"):
            with self.subTest(name=name):
                records = self.records + [media(30 * SECOND, name)]
                self.assertIn(name, self.fails(records=records))

    def test_playback_that_never_starts_fails(self):
        self.assertIn("playing", self.fails(records=[media(0, "waiting")]))

    def test_a_grown_target_fails(self):
        records = self.records + [live(50 * SECOND, 4_500_000)]
        self.assertIn("target", self.fails(records=records))

    def test_a_rate_outside_the_band_fails(self):
        records = playback(self.behind, 1_050_000)
        self.assertIn("band", self.fails(records=records))

    def test_a_correction_in_the_wrong_direction_fails(self):
        records = self.records[:]
        records.insert(-3, clock(30 * SECOND, 990_000))
        self.assertIn("faster", self.fails(records=records))

    def test_no_correction_fails(self):
        records = playback(self.behind, 1_000_000)
        self.assertIn("faster", self.fails(records=records))

    def test_a_rate_that_never_returns_to_normal_fails(self):
        records = [record for record in self.records if record["t"] != 60 * SECOND]
        self.assertIn("still", self.fails(records=records))

    def test_a_rate_that_returns_to_normal_too_late_fails(self):
        records = self.records[:]
        records[5] = clock(95 * SECOND, 1_000_000)
        self.assertIn("lasted only", self.fails(records=records))

    def test_a_latency_that_does_not_move_fails(self):
        samples = frames(7 * SECOND, 7 * SECOND)
        self.assertIn("towards the target", self.fails(samples=samples))

    def test_a_latency_that_moves_away_from_the_target_fails(self):
        samples = frames(6 * SECOND, 7 * SECOND)
        self.assertIn("towards the target", self.fails(samples=samples))

    def test_a_latency_that_drifts_at_normal_speed_fails(self):
        samples = frames(7 * SECOND, 6 * SECOND, drift_ns=SECOND // 2)
        self.assertIn("drifts", self.fails(samples=samples))

    def test_a_clock_measured_latency_must_settle_at_the_target(self):
        behind = SCENARIOS["ll-dash-behind"]
        records = playback(behind, 1_030_000)
        result = check_convergence(behind, records, frames(5 * SECOND, 3 * SECOND + SECOND // 5))
        self.assertEqual(result["final_ns"], 3 * SECOND + SECOND // 5)
        short = frames(3 * SECOND, SECOND + SECOND // 2)
        self.assertIn("within 500 ms of the 3000 ms target",
                      self.fails(records=records, samples=short, scenario=behind))
        late = frames(5 * SECOND, 3 * SECOND + (3 * SECOND) // 5)
        self.assertIn("within 500 ms of the 3000 ms target",
                      self.fails(records=records, samples=late, scenario=behind))

    def test_an_edge_measured_latency_has_no_absolute_check(self):
        for name in ("hls-behind", "hls-ahead", "mediamtx-hls-behind", "mediamtx-hls-ahead",
                     "ll-hls-behind", "ll-hls-ahead"):
            with self.subTest(name=name):
                self.assertIsNone(SCENARIOS[name].tolerance_ms)
                self.assertEqual(SCENARIOS[name].edge_lead_ms, 0)

    def test_a_start_behind_an_early_edge_is_off_target_wherever_the_edge_is(self):
        segment_ms = 2000
        self.assertEqual(LL_DASH_EDGE_LEAD_MS, 1800)
        for name in ("ll-dash-behind", "ll-dash-ahead"):
            with self.subTest(name=name):
                scenario = SCENARIOS[name]
                nearest = scenario.start_ms - scenario.edge_lead_ms
                farthest = nearest + segment_ms
                if scenario.behind:
                    self.assertGreaterEqual(nearest - scenario.target_ms, 500)
                else:
                    self.assertGreaterEqual(scenario.target_ms - farthest, 500)

    def test_each_scenario_starts_off_target_with_its_own_start_setting(self):
        for name, scenario in SCENARIOS.items():
            with self.subTest(name=name):
                values = settings(scenario)
                start = values[START_SETTINGS[scenario.protocol]]
                self.assertEqual(start, str(scenario.start_ms))
                self.assertNotEqual(start, values["live.target_latency_ms"])
                self.assertEqual(scenario.behind, name.endswith("-behind"))

    def test_a_segment_of_the_real_hls_origin_does_not_bring_the_start_to_the_target(self):
        segment_ms = {"mediamtx-hls": 2000, "ll-hls": 2000}
        for name, scenario in SCENARIOS.items():
            if scenario.server != "mediamtx":
                continue
            with self.subTest(name=name):
                gap = abs(scenario.start_ms - scenario.target_ms)
                self.assertGreaterEqual(gap, segment_ms[scenario.protocol])

    def test_low_latency_follows_the_protocol(self):
        for name, scenario in SCENARIOS.items():
            with self.subTest(name=name):
                self.assertEqual(settings(scenario)["live.low_latency.enabled"],
                                 "true" if scenario.protocol.startswith("ll-") else "false")

    def test_every_protocol_has_an_origin_and_a_start_setting(self):
        protocols = {scenario.protocol for scenario in SCENARIOS.values()}
        self.assertEqual(protocols, set(ORIGINS))
        self.assertEqual(protocols, set(START_SETTINGS))

    def test_the_server_picks_the_scenarios_unless_they_are_named(self):
        self.assertEqual(selected(None, "loopback"),
                         ["hls-behind", "hls-ahead", "ll-dash-behind", "ll-dash-ahead"])
        self.assertEqual(selected(None, "mediamtx"),
                         ["mediamtx-hls-behind", "mediamtx-hls-ahead", "ll-hls-behind",
                          "ll-hls-ahead"])
        self.assertEqual(selected(["ll-hls-ahead"], "loopback"), ["ll-hls-ahead"])

    def test_gap_segments_do_not_count_as_published(self):
        playlist = "\n".join([
            "#EXTM3U", "#EXT-X-TARGETDURATION:2", "#EXT-X-GAP", "#EXTINF:2.00000,", "gap.mp4",
            "#EXTINF:2.00000,", "seg7.mp4", "#EXTINF:2.00000,", "seg8.mp4",
            "#EXTINF:2.00000,", "#EXT-X-GAP", "gap2.mp4",
            "#EXT-X-PART:DURATION=0.20000,URI=\"part40.mp4\"", "#EXTINF:2.00000,"])
        self.assertEqual(published_segments(playlist), 2)

    def test_each_start_has_the_history_it_reaches_back_to(self):
        for name, scenario in SCENARIOS.items():
            if scenario.server != "mediamtx":
                continue
            with self.subTest(name=name):
                self.assertGreater(MEDIAMTX_READY_SEGMENTS * 2000, scenario.start_ms)

    def test_the_first_variant_of_a_multivariant_playlist_is_found(self):
        playlist = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nmain_stream.m3u8?session=a\n"
        self.assertEqual(first_variant(playlist), "main_stream.m3u8?session=a")
        self.assertIsNone(first_variant("#EXTM3U\n"))

    def test_the_join_stays_off_target_wherever_the_partial_edge_is(self):
        for name, scenario in SCENARIOS.items():
            if scenario.server != "mediamtx":
                continue
            with self.subTest(name=name):
                nearest = scenario.start_ms
                farthest = scenario.start_ms + scenario.entry_lead_ms
                if scenario.behind:
                    self.assertGreaterEqual(nearest - scenario.target_ms, MIN_ENTRY_OFFSET_MS)
                else:
                    self.assertGreaterEqual(scenario.target_ms - farthest, MIN_ENTRY_OFFSET_MS)

    def test_the_observed_entry_must_be_on_the_intended_side(self):
        ahead = SCENARIOS["ll-hls-ahead"]
        def joined(latency_ms):
            return [media(0, "waiting"), {"kind": "live", "t": 0, "live_latency_us": 1},
                    media(SECOND, "playing"),
                    {"kind": "live", "t": SECOND, "live_latency_us": latency_ms * 1000}]
        self.assertEqual(check_entry(ahead, joined(3000)), 3000)
        with self.assertRaises(CheckFailed) as raised:
            check_entry(ahead, joined(4200))
        self.assertIn("ahead of the 4500 ms target", str(raised.exception))
        behind = SCENARIOS["ll-hls-behind"]
        self.assertEqual(check_entry(behind, joined(4600)), 4600)
        with self.assertRaises(CheckFailed) as raised:
            check_entry(behind, joined(2700))
        self.assertIn("behind the 2500 ms target", str(raised.exception))

    def test_ll_hls_needs_parts_and_blocking_reloads_from_the_same_session(self):
        parts = [{"path": f"/live/frame-latency/a_video1_part{n}.mp4", "status": 200}
                 for n in range(30)]
        reloads = [{"path": f"/live/frame-latency/video1_stream.m3u8?_HLS_msn={n}&_HLS_part=0",
                    "status": 200} for n in range(10)]
        self.assertEqual(check_low_latency_requests(parts + reloads),
                         {"part_fetches": 30, "blocking_reloads": 10})
        regular = [{"path": f"/live/frame-latency/a_video1_seg{n}.mp4", "status": 200}
                   for n in range(60)]
        with self.assertRaises(CheckFailed) as raised:
            check_low_latency_requests(regular + reloads)
        self.assertIn("0 LL-HLS parts", str(raised.exception))
        with self.assertRaises(CheckFailed) as raised:
            check_low_latency_requests(parts)
        self.assertIn("0 blocking playlist reloads", str(raised.exception))
        failed = [dict(request, status=404) for request in parts]
        with self.assertRaises(CheckFailed):
            check_low_latency_requests(failed + reloads)

    def test_the_proxy_forwards_only_origin_paths_and_playlist_parameters(self):
        self.assertEqual(ll_hls_request("/live/frame-latency/index.m3u8?cookieCheck=1"),
                         "/live/frame-latency/index.m3u8?cookieCheck=1")
        self.assertEqual(
            ll_hls_request("/live/frame-latency/video1_stream.m3u8?_HLS_msn=11&_HLS_part=0"),
            "/live/frame-latency/video1_stream.m3u8?_HLS_msn=11&_HLS_part=0")
        for target in ("/live/frame-latency/../secret.m3u8", "/other/index.m3u8",
                       "/live/frame-latency/index.m3u8?url=http://elsewhere",
                       "/live/frame-latency/index.m3u8?_HLS_msn=1%0d%0a",
                       "http://127.0.0.1:8890/live/frame-latency/index.m3u8",
                       "/live/frame-latency/a.ts"):
            with self.subTest(target=target):
                self.assertIsNone(ll_hls_request(target))


if __name__ == "__main__":
    unittest.main()
