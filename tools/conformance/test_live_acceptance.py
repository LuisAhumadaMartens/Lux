import contextlib
import io
import json
import pathlib
import tempfile
import unittest
from unittest import mock

import live_acceptance as live
import evidence

HEADER = json.dumps({"kind": "header", "schema": 1, "producer": "test"})


def media_event(time, name, current_us=0):
    return json.dumps({"t": time, "kind": "media_event", "event": name,
                       "current_time_us": current_us})


def live_record(time, current_us, start_us=0, length_us=20_000_000, latency_us=6_000_000,
                target_us=6_000_000, at_edge=1):
    fields = {"t": time, "kind": "live", "current_time_us": current_us,
              "window_start_us": start_us, "window_length_us": length_us,
              "target_latency_us": target_us, "at_live_edge": at_edge}
    if latency_us is not None:
        fields["latency_us"] = latency_us
    return json.dumps(fields)


def read(*lines):
    return evidence.read_log("\n".join([HEADER, *lines]) + "\n")


def joined(length_us=20_000_000, latency_us=6_000_000, at_edge=1, count=3):
    lines = [media_event(1, "loadedmetadata"), media_event(2, "playing", 14_000_000)]
    for index in range(count):
        lines.append(live_record(10 + index, 14_000_000 + index * 1_000_000,
                                 length_us=length_us, latency_us=latency_us, at_edge=at_edge))
    return read(*lines)


class SamplesTest(unittest.TestCase):
    def test_a_live_record_becomes_a_sample_with_its_window_end(self):
        log = read(live_record(5, 9_000_000, start_us=2_000_000, length_us=18_000_000,
                               latency_us=None, at_edge=0))
        (sample,) = live.samples_of(log)
        self.assertEqual(sample.end_us, 20_000_000)
        self.assertIsNone(sample.latency_us)
        self.assertFalse(sample.at_edge)

    def test_only_samples_after_the_first_playing_event_count(self):
        log = read(live_record(1, 0, length_us=1), media_event(2, "playing"),
                   live_record(3, 0, length_us=2))
        self.assertEqual([sample.length_us for sample in live.playing_samples(log)], [2])
        self.assertEqual(live.playing_samples(read(live_record(1, 0))), ())


class WindowTest(unittest.TestCase):
    def test_a_window_within_one_segment_passes(self):
        self.assertTrue(live.check_window(joined(length_us=21_900_000), 20_000_000).passed)
        self.assertTrue(live.check_window(joined(length_us=18_100_000), 20_000_000).passed)

    def test_a_window_more_than_one_segment_off_fails(self):
        check = live.check_window(joined(length_us=17_900_000), 20_000_000)
        self.assertFalse(check.passed)
        self.assertIn("2.100 s", check.detail)

    def test_a_log_without_samples_fails(self):
        self.assertFalse(live.check_window(read(media_event(1, "playing")), 20_000_000).passed)


class JoinTest(unittest.TestCase):
    def test_a_join_at_the_edge_passes(self):
        self.assertTrue(live.check_join_at_edge(joined()).passed)

    def test_a_join_off_the_edge_or_too_far_behind_fails(self):
        self.assertFalse(live.check_join_at_edge(joined(at_edge=0)).passed)
        self.assertFalse(live.check_join_at_edge(joined(latency_us=8_000_000)).passed)
        self.assertFalse(live.check_join_at_edge(joined(latency_us=None)).passed)

    def test_the_hold_back_join_compares_latency_with_the_target(self):
        self.assertTrue(live.check_hold_back_join(joined(latency_us=7_900_000)).passed)
        self.assertFalse(live.check_hold_back_join(joined(latency_us=8_100_000)).passed)
        self.assertFalse(live.check_hold_back_join(joined(latency_us=None)).passed)


class StaysLiveTest(unittest.TestCase):
    def long_log(self, seconds, at_edge_after=None, latency_us=6_000_000):
        lines = [media_event(1, "playing", 0)]
        for second in range(seconds + 1):
            edge = 1 if at_edge_after is None or second < at_edge_after else 0
            lines.append(live_record(10 + second, second * 1_000_000, latency_us=latency_us,
                                     at_edge=edge))
        return read(*lines)

    def test_sixty_seconds_at_the_edge_pass(self):
        self.assertTrue(live.check_stays_live(self.long_log(60)).passed)
        self.assertTrue(live.check_stays_live(self.long_log(59)).passed)

    def test_a_short_run_fails(self):
        self.assertFalse(live.check_stays_live(self.long_log(58)).passed)

    def test_losing_the_edge_or_falling_behind_fails(self):
        self.assertFalse(live.check_stays_live(self.long_log(60, at_edge_after=30)).passed)
        self.assertFalse(live.check_stays_live(self.long_log(60, latency_us=14_000_000)).passed)


class SeekTest(unittest.TestCase):
    def seek_log(self, landing_us, start_us=4_000_000):
        return read(media_event(1, "playing"),
                    media_event(5, "seeked", landing_us),
                    live_record(6, landing_us, start_us=start_us))

    def test_a_seek_to_the_window_start_lands_within_two_segments(self):
        self.assertTrue(live.check_seek_to_window_start(self.seek_log(4_000_000)).passed)
        self.assertTrue(live.check_seek_to_window_start(self.seek_log(8_000_000)).passed)
        self.assertFalse(live.check_seek_to_window_start(self.seek_log(8_100_000)).passed)
        self.assertFalse(live.check_seek_to_window_start(self.seek_log(3_900_000)).passed)

    def test_a_seek_without_an_event_or_a_sample_fails(self):
        self.assertFalse(live.check_seek_to_window_start(read(media_event(1, "playing"))).passed)
        self.assertFalse(live.check_seek_to_window_start(
            read(media_event(1, "seeked"))).passed)

    def test_a_seek_to_live_looks_at_the_last_seek(self):
        log = read(media_event(1, "seeked", 4_000_000),
                   live_record(2, 4_000_000, latency_us=16_000_000, at_edge=0),
                   media_event(5, "seeked", 14_000_000),
                   live_record(6, 14_000_000, latency_us=6_000_000))
        self.assertTrue(live.check_seek_to_live(log).passed)

    def test_a_seek_to_live_that_stays_behind_fails(self):
        log = read(media_event(1, "seeked", 4_000_000),
                   media_event(5, "seeked", 14_000_000),
                   live_record(6, 14_000_000, latency_us=9_000_000, at_edge=0))
        self.assertFalse(live.check_seek_to_live(log).passed)
        self.assertFalse(live.check_seek_to_live(read(media_event(1, "seeked"))).passed)


class RecoveryTest(unittest.TestCase):
    def run_of(self, *lines, exit_code=0, stderr=""):
        return live.Run(exit_code, read(*lines), stderr)

    def test_the_warning_must_appear_at_least_once(self):
        warning = live.WARNING_LINE + "\n"
        self.assertTrue(live.check_warning(self.run_of(stderr=warning)).passed)
        self.assertTrue(live.check_warning(self.run_of(stderr=warning * 2)).passed)
        self.assertFalse(live.check_warning(self.run_of(stderr="")).passed)
        self.assertFalse(live.check_warning(self.run_of(stderr="warning: Other (1)\n")).passed)

    def test_window_start_recovery_lands_inside_the_window(self):
        run = self.run_of(media_event(1, "pause"), media_event(5, "seeked", 12_000_000),
                          live_record(6, 12_000_000, start_us=10_000_000))
        self.assertTrue(live.check_recovery(run, "seek_to_window_start").passed)
        far = self.run_of(media_event(1, "pause"), media_event(5, "seeked"),
                          live_record(6, 17_000_000, start_us=10_000_000))
        self.assertFalse(live.check_recovery(far, "seek_to_window_start").passed)

    def test_live_recovery_must_land_at_the_edge(self):
        run = self.run_of(media_event(1, "pause"), media_event(5, "seeked"),
                          live_record(6, 30_000_000, latency_us=6_000_000))
        self.assertTrue(live.check_recovery(run, "seek_to_live").passed)
        behind = self.run_of(media_event(1, "pause"), media_event(5, "seeked"),
                             live_record(6, 20_000_000, latency_us=16_000_000, at_edge=0))
        self.assertFalse(live.check_recovery(behind, "seek_to_live").passed)

    def test_recovery_needs_a_seek_after_the_pause(self):
        before = self.run_of(media_event(1, "seeked"), media_event(2, "pause"))
        self.assertFalse(live.check_recovery(before, "seek_to_live").passed)
        self.assertFalse(live.check_recovery(before, "seek_to_window_start").passed)
        unpaused = self.run_of(media_event(1, "seeked"), live_record(2, 0))
        self.assertFalse(live.check_recovery(unpaused, "seek_to_live").passed)

    def test_the_error_policy_fails_playback_without_a_recovery_seek(self):
        fatal = live.FATAL_LINE + ": Playback fell behind the live window\n"
        run = self.run_of(media_event(1, "pause"), exit_code=12, stderr=fatal)
        self.assertTrue(live.check_recovery(run, "error").passed)
        self.assertFalse(live.check_recovery(
            self.run_of(media_event(1, "pause"), exit_code=0, stderr=fatal), "error").passed)
        self.assertFalse(live.check_recovery(
            self.run_of(media_event(1, "pause"), exit_code=12, stderr="other\n"), "error").passed)
        self.assertFalse(live.check_recovery(
            self.run_of(media_event(1, "pause"), media_event(6, "seeked"), exit_code=12,
                        stderr=fatal), "error").passed)
        self.assertFalse(live.check_recovery(
            self.run_of(media_event(1, "playing"), exit_code=12, stderr=fatal), "error").passed)


class ScenarioTest(unittest.TestCase):
    def test_every_step_list_is_a_scenario_that_the_player_reads(self):
        for steps in (live.join_steps(15000), live.window_start_steps(), live.seek_to_live_steps(),
                      live.pause_steps(), live.hold_steps()):
            document = live.steps_document(steps)
            self.assertEqual(document["schema"], 1)
            self.assertEqual(steps[-1]["do"], "quit")
            self.assertEqual(steps[0], {"do": "play"})
            self.assertEqual(sum(step["do"] == "quit" for step in steps), 1)

    def test_the_pause_outlasts_the_window(self):
        pause = [step for step in live.pause_steps() if step["do"] == "play" and "ms" in step.get("after", {})]
        self.assertGreater(pause[0]["after"]["ms"], live.WINDOW_SECONDS * 1000)

    def test_the_hold_run_lasts_longer_than_the_required_span(self):
        quit_step = live.hold_steps()[-1]
        self.assertGreater(quit_step["after"]["ms"] * 1000, live.HOLD_SPAN_US)

    def test_dash_cases_cover_every_clock_source_and_recovery_policy(self):
        cases = {case.name: case for case in live.dash_cases("http://127.0.0.1:8888")}
        for source in live.CLOCK_SOURCES:
            case = cases[f"dash-join-clock-{source}"]
            self.assertIn(("live.clock_sync.source", source), case.settings)
        for policy in live.RECOVERY_POLICIES:
            case = cases[f"dash-pause-past-window-{policy}"]
            self.assertIn(("live.behind_window.recovery", policy), case.settings)
            self.assertEqual(case.expects_failure, policy == "error")
            self.assertEqual(any(scope == "run" for scope, _, _ in case.checks), policy != "error")
        self.assertIn("tsbd_20/testpic_2s/Manifest.mpd", cases["dash-seek-to-live"].url)
        self.assertIn(("live.seek_to_live_threshold_ms", "5000"),
                      cases["dash-seek-to-live"].settings)

    def test_the_hls_case_uses_the_given_playlist(self):
        (case,) = live.hls_cases("http://127.0.0.1:8888/live/index.m3u8")
        self.assertEqual(case.url, "http://127.0.0.1:8888/live/index.m3u8")


class EvaluateTest(unittest.TestCase):
    def test_a_failing_exit_status_is_reported_unless_the_case_expects_it(self):
        case = live.Case(name="x", steps=[], url="u", settings=())
        run = live.Run(3, read(media_event(1, "playing")), "")
        self.assertFalse(live.evaluate(case, run)[0].passed)
        expecting = live.Case(name="x", steps=[], url="u", settings=(), expects_failure=True)
        self.assertTrue(live.evaluate(expecting, run)[0].passed)

    def test_every_scope_of_check_is_evaluated(self):
        (case,) = [case for case in live.dash_cases("http://h")
                   if case.name == "dash-pause-past-window-seek_to_live"]
        run = live.Run(0, read(media_event(1, "pause"), media_event(5, "seeked"),
                               live_record(6, 30_000_000)), live.WARNING_LINE + "\n")
        results = live.evaluate(case, run)
        self.assertEqual([result.passed for result in results], [True, True, True])


class DriverTest(unittest.TestCase):
    def setUp(self):
        silence = contextlib.redirect_stdout(io.StringIO())
        silence.__enter__()
        self.addCleanup(silence.__exit__, None, None, None)

    def fake_run(self, command, **_):
        evidence_path = pathlib.Path(command[command.index("--evidence") + 1])
        scenario = pathlib.Path(command[command.index("--scenario") + 1])
        self.assertEqual(json.loads(scenario.read_text())["schema"], 1)
        evidence_path.write_text("\n".join([HEADER, media_event(1, "playing"),
                                            live_record(2, 14_000_000)]) + "\n", encoding="utf-8")
        self.commands.append(command)
        return mock.Mock(returncode=0, stderr="", stdout="")

    def test_a_case_runs_the_player_headless_with_its_settings_and_writes_a_report(self):
        self.commands = []
        with tempfile.TemporaryDirectory() as directory, \
                mock.patch.object(live.subprocess, "run", self.fake_run):
            output = pathlib.Path(directory)
            ok = live.main(["dash", "--lux-cli", "lux-cli", "--url", "http://h",
                            "--output-dir", str(output), "--case", "dash-join-clock-device"])
            report = json.loads((output / "report.json").read_text())
            self.assertTrue((output / "dash-join-clock-device" / "evidence.jsonl").exists())
        self.assertTrue(ok == 0)
        command = self.commands[0]
        self.assertEqual(command[:2], ["lux-cli", "--headless"])
        self.assertIn("live.clock_sync.source=device", command)
        self.assertEqual(command[-1], "http://h/livesim2/tsbd_20/testpic_2s/Manifest.mpd")
        self.assertEqual([entry["case"] for entry in report], ["dash-join-clock-device"])

    def test_a_failed_check_gives_a_non_zero_status(self):
        def bad_run(command, **_):
            pathlib.Path(command[command.index("--evidence") + 1]).write_text(
                HEADER + "\n", encoding="utf-8")
            return mock.Mock(returncode=0, stderr="", stdout="")
        with tempfile.TemporaryDirectory() as directory, \
                mock.patch.object(live.subprocess, "run", bad_run):
            status = live.main(["hls", "--lux-cli", "lux-cli", "--url", "http://h/i.m3u8",
                                "--output-dir", directory])
        self.assertEqual(status, 1)

    def test_a_missing_log_is_a_failure_and_not_a_crash(self):
        def silent_run(command, **_):
            return mock.Mock(returncode=1, stderr="", stdout="")
        with tempfile.TemporaryDirectory() as directory, \
                mock.patch.object(live.subprocess, "run", silent_run):
            status = live.main(["hls", "--lux-cli", "lux-cli", "--url", "http://h/i.m3u8",
                                "--output-dir", directory])
        self.assertEqual(status, 1)

    def test_an_unknown_case_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual(live.main(["dash", "--lux-cli", "x", "--url", "http://h",
                                        "--output-dir", directory, "--case", "nope"]), 2)


if __name__ == "__main__":
    unittest.main()
