import unittest

from live_acceptance import CheckFailed
from live_convergence import (LL_DASH_EDGE_LEAD_MS, MEDIAMTX_READY_SEGMENTS,
                              MEDIAMTX_SEGMENT_MS, ORIGINS, SCENARIOS, START_SETTINGS,
                              check_convergence, check_join, check_partial_edge,
                              first_variant, published_segments, selected, settings)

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


def joined(latencies_us, first_ms=600):
    return [{"kind": "live", "elapsed_ms": first_ms + 1000 * index, "live_latency_us": latency}
            for index, latency in enumerate(latencies_us)]


def edges(step_us, count=40, repeat=1):
    return [{"kind": "live", "seekable_end_us": step_us * index}
            for index in range(count + 1) for _ in range(repeat)]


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

    def test_a_real_origin_start_stays_off_target_at_every_join_phase(self):
        for name, scenario in SCENARIOS.items():
            if scenario.server != "mediamtx":
                continue
            with self.subTest(name=name):
                errors = [scenario.start_ms + phase - scenario.target_ms
                          for phase in (0, MEDIAMTX_SEGMENT_MS)]
                if not scenario.behind:
                    errors = [-error for error in errors]
                self.assertGreaterEqual(min(errors), 1000)
                self.assertLessEqual(max(errors), 3000)

    def test_a_join_on_the_intended_side_is_read_from_the_first_seconds(self):
        behind = SCENARIOS["ll-hls-behind"]
        self.assertEqual(check_join(behind, joined([2_700_000, 3_900_000])), 3_900_000)
        ahead = SCENARIOS["ll-hls-ahead"]
        self.assertEqual(check_join(ahead, joined([1_600_000, 3_400_000])), 3_400_000)
        late = [3_000_000] * 6 + [4_400_000]
        self.assertEqual(check_join(ahead, joined(late)), 3_000_000)

    def test_a_join_near_the_target_fails(self):
        for name, latency_us in (("ll-hls-behind", 2_700_000), ("ll-hls-ahead", 4_300_000),
                                 ("mediamtx-hls-behind", 3_000_000),
                                 ("mediamtx-hls-ahead", 5_800_000)):
            with self.subTest(name=name):
                with self.assertRaisesRegex(CheckFailed, "joined at a live latency"):
                    check_join(SCENARIOS[name], joined([latency_us] * 3))

    def test_a_join_without_a_latency_fails(self):
        with self.assertRaisesRegex(CheckFailed, "no live latency"):
            check_join(SCENARIOS["ll-hls-ahead"], [])

    def test_a_partial_edge_shows_low_latency_playback(self):
        self.assertEqual(check_partial_edge(edges(1_000_000, repeat=2)), (40, 40))

    def test_an_edge_that_moves_by_whole_segments_fails(self):
        mostly = edges(1_000_000, count=30)
        mostly += [{"kind": "live", "seekable_end_us": 30_000_000 + 2_000_000 * index}
                   for index in range(1, 11)]
        for name, records in (("regular", edges(2_000_000)), ("fallback", mostly),
                              ("short run", edges(1_000_000, count=5)), ("empty", [])):
            with self.subTest(name=name):
                with self.assertRaisesRegex(CheckFailed, "low-latency HLS was not played"):
                    check_partial_edge(records)

    def test_only_the_low_latency_scenarios_need_a_partial_edge(self):
        for name, scenario in SCENARIOS.items():
            if scenario.server != "mediamtx":
                continue
            with self.subTest(name=name):
                target_us = scenario.target_ms * 1000
                latency_us = target_us + (1_000_000 if scenario.behind else -1_000_000)
                records = playback(scenario, 1_030_000 if scenario.behind else 970_000)
                records[2:3] = [{**sample, "target_latency_us": target_us,
                                 "live_latency_us": latency_us, "elapsed_ms": 600,
                                 "t": SECOND}
                                for sample in edges(2_000_000)]
                records = [{**record, "elapsed_ms": 90_000, "live_latency_us": target_us}
                           if record["t"] == 90 * SECOND else record for record in records]
                behind = frames(7 * SECOND, 6 * SECOND)
                ahead = frames(4 * SECOND, 5 * SECOND)
                samples = behind if scenario.behind else ahead
                if scenario.protocol == "ll-hls":
                    with self.assertRaisesRegex(CheckFailed, "low-latency HLS was not played"):
                        check_convergence(scenario, records, samples)
                else:
                    result = check_convergence(scenario, records, samples)
                    self.assertEqual(result["join_live_latency_us"], latency_us)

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


if __name__ == "__main__":
    unittest.main()
