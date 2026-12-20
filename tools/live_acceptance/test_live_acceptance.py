import json
import pathlib
import stat
import subprocess
import sys
import tempfile
import unittest

import live_acceptance


def sample(elapsed_ms, trigger="timeupdate", current_ms=60000, start_ms=40000, end_ms=70000,
           target_ms=6000, at_live_edge=True, paused=False):
    return {"kind": "live", "trigger": trigger, "elapsed_ms": elapsed_ms,
            "current_time_us": current_ms * 1000, "seekable_start_us": start_ms * 1000,
            "seekable_end_us": end_ms * 1000, "live_latency_us": (end_ms - current_ms) * 1000,
            "target_latency_us": target_ms * 1000, "at_live_edge": at_live_edge,
            "paused": paused}


def warning(elapsed_ms, policy, position_ms, window_start_ms, destination_ms):
    return {"kind": "warning", "elapsed_ms": elapsed_ms, "code": 8004,
            "name": "LiveBehindWindow", "policy": policy, "position_ms": str(position_ms),
            "window_start_ms": str(window_start_ms), "destination_ms": str(destination_ms)}


def fails(check, *arguments):
    try:
        check(*arguments)
    except live_acceptance.CheckFailed as failure:
        return str(failure)
    raise AssertionError("the check passed")


class EvidenceTest(unittest.TestCase):
    def test_reads_lines_and_skips_blank_ones(self):
        records = live_acceptance.read_evidence('{"kind":"header"}\n\n{"kind":"live"}\n')
        self.assertEqual([record["kind"] for record in records], ["header", "live"])

    def test_a_line_that_is_not_json_fails(self):
        message = fails(live_acceptance.read_evidence, '{"kind":"live"}\nnot json\n')
        self.assertIn("line 2", message)

    def test_samples_before_playing_are_ignored(self):
        samples = [sample(0, start_ms=0, end_ms=2000), sample(100, trigger="playing")]
        live_acceptance.check_window(samples)

    def test_evidence_without_playing_fails(self):
        self.assertIn("playing", fails(live_acceptance.check_window, [sample(0)]))


class WindowTest(unittest.TestCase):
    def test_a_window_within_one_segment_passes(self):
        live_acceptance.check_window([sample(0, trigger="playing", start_ms=41900),
                                      sample(1000, start_ms=38000)])

    def test_a_window_more_than_one_segment_short_fails(self):
        message = fails(live_acceptance.check_window,
                        [sample(0, trigger="playing"), sample(1000, start_ms=42100)])
        self.assertIn("27900 ms", message)

    def test_a_run_that_ends_away_from_the_live_edge_fails(self):
        self.assertIn("live edge", fails(live_acceptance.check_window,
                                         [sample(0, trigger="playing", at_live_edge=False)]))

    def test_a_sample_without_a_seekable_range_fails(self):
        bare = sample(0, trigger="playing")
        del bare["seekable_start_us"]
        self.assertIn("no seekable range", fails(live_acceptance.check_window, [bare]))


class SeekToLiveTest(unittest.TestCase):
    def samples(self, live_current_ms):
        return [sample(0, trigger="playing"),
                sample(500, trigger="seeked", current_ms=42000),
                sample(900, trigger="seeked", current_ms=live_current_ms)]

    def test_a_seek_within_the_threshold_passes(self):
        live_acceptance.check_seek_to_live(self.samples(64000 - 4999))

    def test_a_seek_beyond_the_threshold_fails(self):
        message = fails(live_acceptance.check_seek_to_live, self.samples(64000 - 5001))
        self.assertIn("5001 ms", message)

    def test_a_seek_from_the_window_start_that_lands_late_fails(self):
        samples = self.samples(64000)
        samples[1] = sample(500, trigger="seeked", current_ms=44100)
        self.assertIn("4100 ms", fails(live_acceptance.check_seek_to_live, samples))

    def test_a_missing_seek_fails(self):
        self.assertIn("two seeked", fails(live_acceptance.check_seek_to_live,
                                          self.samples(64000)[:2]))


class RecoveryTest(unittest.TestCase):
    def records(self, policy, destination_ms, landed_ms, position_ms=30000):
        return [sample(0, trigger="playing"), sample(100, trigger="pause", paused=True),
                warning(40100, policy, position_ms, 40000, destination_ms),
                sample(40200, trigger="seeked", current_ms=landed_ms)]

    def test_window_start_recovery_lands_one_segment_in(self):
        live_acceptance.check_recovery(self.records("seek_to_window_start", 42000, 42000),
                                       "seek_to_window_start")

    def test_window_start_recovery_allows_the_origin_segment_to_run_a_few_milliseconds_long(self):
        live_acceptance.check_recovery(self.records("seek_to_window_start", 42006, 42006),
                                       "seek_to_window_start")

    def test_window_start_recovery_beyond_one_segment_fails(self):
        records = self.records("seek_to_window_start", 42500, 42500)
        self.assertIn("2500 ms", fails(live_acceptance.check_recovery, records,
                                       "seek_to_window_start"))

    def test_window_start_recovery_allows_a_second_warning_after_the_window_slid_during_the_seek(
            self):
        records = self.records("seek_to_window_start", 42006, 42006)
        records += [warning(42200, "seek_to_window_start", 43998, 44000, 46006),
                    sample(42300, trigger="seeked", current_ms=46006)]
        live_acceptance.check_recovery(records, "seek_to_window_start")

    def test_window_start_recovery_with_three_warnings_fails(self):
        records = self.records("seek_to_window_start", 42006, 42006)
        for index in range(2):
            start = 44000 + 2000 * index
            records += [warning(42200 + 100 * index, "seek_to_window_start", start - 2, start,
                                start + 2006),
                        sample(42250 + 100 * index, trigger="seeked", current_ms=start + 2006)]
        self.assertIn("one to 2", fails(live_acceptance.check_recovery, records,
                                        "seek_to_window_start"))

    def test_a_second_warning_without_a_following_seek_fails(self):
        records = self.records("seek_to_window_start", 42006, 42006)
        records.append(warning(42200, "seek_to_window_start", 43998, 44000, 46006))
        self.assertIn("no seek", fails(live_acceptance.check_recovery, records,
                                       "seek_to_window_start"))

    def test_a_second_warning_that_is_not_behind_the_window_fails(self):
        records = self.records("seek_to_window_start", 42006, 42006)
        records += [warning(42200, "seek_to_window_start", 44500, 44000, 46006),
                    sample(42300, trigger="seeked", current_ms=46006)]
        self.assertIn("not behind", fails(live_acceptance.check_recovery, records,
                                          "seek_to_window_start"))

    def test_live_recovery_allows_only_one_warning(self):
        records = self.records("seek_to_live", 64000, 64100)
        records += [warning(42200, "seek_to_live", 43998, 44000, 64000),
                    sample(42300, trigger="seeked", current_ms=64000)]
        self.assertIn("expected one LiveBehindWindow", fails(live_acceptance.check_recovery,
                                                              records, "seek_to_live"))

    def test_live_recovery_lands_at_the_live_position(self):
        live_acceptance.check_recovery(self.records("seek_to_live", 64000, 64100),
                                       "seek_to_live")

    def test_live_recovery_away_from_the_live_position_fails(self):
        records = self.records("seek_to_live", 60000, 60000)
        self.assertIn("4000 ms", fails(live_acceptance.check_recovery, records, "seek_to_live"))

    def test_a_seek_that_misses_the_destination_fails(self):
        records = self.records("seek_to_window_start", 42000, 45000)
        self.assertIn("3000 ms from its destination",
                      fails(live_acceptance.check_recovery, records, "seek_to_window_start"))

    def test_a_warning_for_another_policy_fails(self):
        records = self.records("seek_to_live", 64000, 64000)
        self.assertIn("policy", fails(live_acceptance.check_recovery, records,
                                      "seek_to_window_start"))

    def test_a_missing_warning_fails(self):
        records = [record for record in self.records("seek_to_live", 64000, 64000)
                   if record["kind"] != "warning"]
        self.assertIn("found 0", fails(live_acceptance.check_recovery, records, "seek_to_live"))

    def test_a_playhead_inside_the_window_fails(self):
        records = self.records("seek_to_live", 64000, 64000, position_ms=41000)
        self.assertIn("not behind", fails(live_acceptance.check_recovery, records,
                                          "seek_to_live"))

    def test_a_recovery_without_a_seek_fails(self):
        records = self.records("seek_to_live", 64000, 64000)[:3]
        self.assertIn("no seek", fails(live_acceptance.check_recovery, records, "seek_to_live"))

    def test_the_error_policy_neither_warns_nor_seeks(self):
        records = [sample(0, trigger="playing"), sample(100, trigger="pause", paused=True)]
        live_acceptance.check_recovery_error(records)
        records.append(sample(40200, trigger="seeked"))
        self.assertIn("seeked", fails(live_acceptance.check_recovery_error, records))
        records[-1] = warning(40100, "error", 30000, 40000, 0)
        self.assertIn("warning", fails(live_acceptance.check_recovery_error, records))


class HoldTest(unittest.TestCase):
    def samples(self, join_latency_ms=6500, count=62, at_live_edge=True):
        samples = [sample(0, trigger="playing", current_ms=70000 - join_latency_ms)]
        samples += [sample(1000 * index, current_ms=63500, at_live_edge=at_live_edge)
                    for index in range(1, count)]
        return samples

    def test_a_join_at_the_hold_back_that_stays_live_passes(self):
        live_acceptance.check_hold(self.samples(), 6000)

    def test_a_join_far_from_the_hold_back_fails(self):
        self.assertIn("join latency", fails(live_acceptance.check_hold,
                                            self.samples(join_latency_ms=8500), 6000))

    def test_a_target_that_is_not_the_hold_back_fails(self):
        self.assertIn("target latency", fails(live_acceptance.check_hold, self.samples(), 9000))

    def test_a_short_run_fails(self):
        self.assertIn("59000 ms", fails(live_acceptance.check_hold, self.samples(count=60), 6000))

    def test_leaving_the_live_edge_fails(self):
        self.assertIn("left the live edge",
                      fails(live_acceptance.check_hold, self.samples(at_live_edge=False), 6000))


def event(name, current_ms=0):
    return {"kind": "media_event", "event": name, "current_time_us": current_ms * 1000}


def rtmp_records(frames=150, stall_after_playing=False, played_ms=9000, audio=True):
    records = [event("loadstart"), event("waiting"), event("playing")]
    if stall_after_playing:
        records.append(event("waiting", 500))
    records += [{"kind": "video_presented"} for _ in range(frames)]
    if audio:
        records.append({"kind": "audio_rendered"})
    records.append(event("timeupdate", played_ms))
    return records


class DashLatencyTest(unittest.TestCase):
    def samples(self, latency_ms=5000, target_ms=5000):
        return [sample(0, trigger="playing")] + [
            sample(elapsed_ms, current_ms=60000 + elapsed_ms,
                   end_ms=60000 + elapsed_ms + latency_ms, target_ms=target_ms)
            for elapsed_ms in range(1000, 20000, 1000)
        ]

    def test_latency_can_converge_during_warmup(self):
        samples = self.samples()
        samples[1]["live_latency_us"] = 12000000
        live_acceptance.check_dash_latency(samples)

    def test_default_target_fails(self):
        self.assertIn("target", fails(live_acceptance.check_dash_latency,
                                      self.samples(target_ms=3500)))

    def test_latency_outside_either_bound_fails(self):
        for latency_ms in (3749, 10001):
            with self.subTest(latency_ms=latency_ms):
                samples = self.samples()
                samples[-2]["live_latency_us"] = latency_ms * 1000
                self.assertIn("outside", fails(live_acceptance.check_dash_latency, samples))

    def test_missing_latency_fails(self):
        samples = self.samples()
        del samples[-1]["live_latency_us"]
        self.assertIn("no latency", fails(live_acceptance.check_dash_latency, samples))

    def test_short_observation_fails(self):
        self.assertIn("observation covers", fails(live_acceptance.check_dash_latency,
                                                  self.samples()[:-2]))

    def test_interrupted_playback_fails(self):
        for trigger in ("pause", "seeked"):
            with self.subTest(trigger=trigger):
                samples = self.samples()
                samples[15]["trigger"] = trigger
                self.assertIn(f"includes {trigger}",
                              fails(live_acceptance.check_dash_latency, samples))

    def test_frozen_playhead_fails(self):
        samples = self.samples()
        for reading in samples:
            reading["current_time_us"] = samples[0]["current_time_us"]
        self.assertIn("playhead advanced", fails(live_acceptance.check_dash_latency, samples))


class RtmpTest(unittest.TestCase):
    def test_a_stream_that_plays_without_stalling_passes(self):
        live_acceptance.check_rtmp_play(rtmp_records())

    def test_the_wait_before_playing_is_not_a_stall(self):
        live_acceptance.check_rtmp_play(rtmp_records(frames=100))

    def test_a_stream_that_never_plays_fails(self):
        self.assertIn("playing", fails(live_acceptance.check_rtmp_play, [event("waiting")]))

    def test_a_stall_after_playing_fails(self):
        self.assertIn("stalled",
                      fails(live_acceptance.check_rtmp_play,
                            rtmp_records(stall_after_playing=True)))

    def test_a_short_playhead_fails(self):
        self.assertIn("4000 ms",
                      fails(live_acceptance.check_rtmp_play, rtmp_records(played_ms=4000)))

    def test_missing_timeupdate_fails(self):
        records = [event("playing")]
        self.assertIn("timeupdate", fails(live_acceptance.check_rtmp_play, records))

    def test_too_few_frames_fails(self):
        self.assertIn("99 frames",
                      fails(live_acceptance.check_rtmp_play, rtmp_records(frames=99)))

    def test_silence_fails(self):
        self.assertIn("audio", fails(live_acceptance.check_rtmp_play,
                                     rtmp_records(audio=False)))


class Result:
    def __init__(self, returncode):
        self.returncode = returncode


class RejectedTest(unittest.TestCase):
    def test_a_tls_failure_before_playing_passes(self):
        live_acceptance.check_rejected(Result(14), [event("waiting")])

    def test_a_clean_exit_fails(self):
        self.assertIn("exited 0", fails(live_acceptance.check_rejected, Result(0), []))

    def test_a_crash_fails(self):
        self.assertIn("exited -11", fails(live_acceptance.check_rejected, Result(-11), []))

    def test_playback_from_the_untrusted_server_fails(self):
        self.assertIn("played", fails(live_acceptance.check_rejected, Result(12),
                                      [event("playing")]))

    def test_a_presented_frame_fails(self):
        self.assertIn("frame", fails(live_acceptance.check_rejected, Result(12),
                                     [{"kind": "video_presented"}]))


class OriginUrlTest(unittest.TestCase):
    def test_the_rtmp_url_names_an_application_and_a_stream(self):
        path = live_acceptance.RTMP_URL.split("://", 1)[1].split("/", 1)[1]
        self.assertEqual(len(path.split("/")), 2)
        self.assertTrue(all(path.split("/")))

    def test_the_hls_and_rtmp_urls_name_the_same_mediamtx_path(self):
        hls = live_acceptance.HLS_URL.split("://", 1)[1].split("/", 1)[1]
        rtmp = live_acceptance.RTMP_URL.split("://", 1)[1].split("/", 1)[1]
        self.assertEqual(hls, rtmp + "/index.m3u8")

    def test_the_mediamtx_configuration_serves_that_path(self):
        directory = pathlib.Path(live_acceptance.__file__).parent
        configuration = (directory / "mediamtx.yml").read_text(encoding="utf-8")
        rtmp = live_acceptance.RTMP_URL.split("/", 3)[3]
        self.assertIn(f"\n  {rtmp}:\n", configuration)
        serve = (directory / "serve.sh").read_text(encoding="utf-8")
        self.assertIn(live_acceptance.HLS_URL, serve)

    def test_the_rtmps_url_plays_the_rtmp_path_on_the_rtmps_listener(self):
        directory = pathlib.Path(live_acceptance.__file__).parent
        configuration = (directory / "mediamtx.yml").read_text(encoding="utf-8")
        address, path = live_acceptance.RTMPS_URL.split("://", 1)[1].split("/", 1)
        self.assertEqual(path, live_acceptance.RTMP_URL.split("/", 3)[3])
        self.assertIn(f"\nrtmpsAddress: {address}\n", configuration)
        self.assertIn("\nrtmpEncryption: optional\n", configuration)
        serve = (directory / "serve.sh").read_text(encoding="utf-8")
        self.assertIn(f"/dev/tcp/{address.replace(':', '/')}", serve)
        for key in ("rtmpServerKey", "rtmpServerCert"):
            name = next(line.split(": ", 1)[1] for line in configuration.splitlines()
                        if line.startswith(f"{key}: "))
            self.assertIn(f'"$logs/{name}"', serve)


class CaseTest(unittest.TestCase):
    def test_cases_cover_the_acceptance_scenarios(self):
        names = [case.name for case in live_acceptance.cases()]
        self.assertEqual(names, [
            "dash-join-auto", "dash-join-manifest", "dash-join-http_date", "dash-join-device",
            "dash-low-latency", "dash-seek", "dash-pause-seek_to_window_start", "dash-pause-seek_to_live",
            "dash-pause-error", "hls-hold", "rtmp-play", "rtmps-play", "rtmps-untrusted"])

    def test_the_dash_latency_case_uses_the_low_latency_origin(self):
        case = next(case for case in live_acceptance.cases() if case.name == "dash-low-latency")
        self.assertIn("/ato_1/chunkdur_0.5/ltgt_5000/", case.url)
        self.assertEqual(case.settings, {"live.low_latency.enabled": "true"})

    def test_the_pause_outlasts_the_window(self):
        case = next(case for case in live_acceptance.cases() if case.name == "dash-pause-error")
        pause = next(step for step in case.steps if step["do"] == "play" and "after" in step)
        self.assertGreater(pause["after"]["ms"], live_acceptance.WINDOW_MS)

    def test_the_command_sets_each_setting(self):
        case = next(case for case in live_acceptance.cases()
                    if case.name == "dash-pause-seek_to_live")
        arguments = live_acceptance.command("lux-cli", case, "s.json", "e.jsonl")
        self.assertEqual(arguments[:6], ["lux-cli", "--headless", "--scenario", "s.json",
                                         "--evidence", "e.jsonl"])
        self.assertEqual(arguments[6:8], ["--set", "live.behind_window.recovery=seek_to_live"])
        self.assertEqual(arguments[-1], live_acceptance.DASH_URL)

    def test_the_rtmp_case_plays_the_rtmp_url(self):
        case = next(case for case in live_acceptance.cases(rtmp_url="rtmp://host/app")
                    if case.name == "rtmp-play")
        arguments = live_acceptance.command("lux-cli", case, "s.json", "e.jsonl")
        self.assertEqual(arguments[-1], "rtmp://host/app")

    def test_the_rtmps_case_trusts_the_given_bundle(self):
        case = next(case for case in live_acceptance.cases(ca_bundle=pathlib.Path("ca.pem"))
                    if case.name == "rtmps-play")
        arguments = live_acceptance.command("lux-cli", case, "s.json", "e.jsonl")
        self.assertEqual(arguments[-3:], ["--ca-bundle", "ca.pem", live_acceptance.RTMPS_URL])

    def test_the_untrusted_case_keeps_the_default_trust(self):
        case = next(case for case in live_acceptance.cases(ca_bundle=pathlib.Path("ca.pem"))
                    if case.name == "rtmps-untrusted")
        arguments = live_acceptance.command("lux-cli", case, "s.json", "e.jsonl")
        self.assertNotIn("--ca-bundle", arguments)
        self.assertEqual(arguments[-1], live_acceptance.RTMPS_URL)

    def test_the_scenario_text_is_schema_one(self):
        case = live_acceptance.cases()[0]
        self.assertEqual(json.loads(live_acceptance.scenario_text(case))["schema"], 1)


class RunTest(unittest.TestCase):
    def fake(self, directory, records, exit_code=0):
        path = pathlib.Path(directory) / "fake-lux-cli"
        lines = "\n".join(json.dumps(record) for record in records)
        path.write_text(
            f"#!{sys.executable}\n"
            "import sys\n"
            "evidence = sys.argv[sys.argv.index('--evidence') + 1]\n"
            f"open(evidence, 'w').write({lines!r} + '\\n')\n"
            f"sys.exit({exit_code})\n", encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return str(path)

    def test_a_run_writes_a_report_and_passes(self):
        with tempfile.TemporaryDirectory() as directory:
            fake = self.fake(directory, [{"kind": "header"}, sample(0, trigger="playing")])
            output = pathlib.Path(directory) / "out"
            status = live_acceptance.main([fake, str(output), "--only", "dash-join-auto"])
            self.assertEqual(status, 0)
            report = json.loads((output / "report.json").read_text(encoding="utf-8"))
            self.assertEqual(report, [{"case": "dash-join-auto", "passed": True, "exit": 0}])
            self.assertTrue((output / "dash-join-auto" / "scenario.json").exists())

    def test_a_wrong_exit_fails_the_run(self):
        with tempfile.TemporaryDirectory() as directory:
            fake = self.fake(directory, [sample(0, trigger="playing")], exit_code=12)
            output = pathlib.Path(directory) / "out"
            status = live_acceptance.main([fake, str(output), "--only", "dash-join-device"])
            self.assertEqual(status, 1)
            report = json.loads((output / "report.json").read_text(encoding="utf-8"))
            self.assertIn("exited 12", report[0]["reason"])

    def test_an_unknown_case_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual(live_acceptance.main(["lux-cli", directory, "--only", "none"]), 2)

    def test_the_tool_runs_as_a_script(self):
        script = pathlib.Path(live_acceptance.__file__)
        result = subprocess.run([sys.executable, str(script), "--help"], capture_output=True,
                                text=True, check=False)
        self.assertEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
