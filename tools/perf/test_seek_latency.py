import json
import stat
import sys
import tempfile
import unittest
from pathlib import Path

import playback_profile
import seek_latency


def stats(count="10", average="30.5", longest="45.0"):
    return {"seek_count": count, "average_seek_latency_ms": average,
            "max_seek_latency_ms": longest}


class ScenarioTest(unittest.TestCase):
    def steps(self, profile="1080p60"):
        return json.loads(seek_latency.scenario_text(profile))["steps"]

    def test_the_scenario_seeks_ten_times_inside_the_clip_and_then_quits(self):
        steps = self.steps()
        seeks = [step for step in steps if step["do"] == "seek"]
        self.assertEqual(len(seeks), seek_latency.SEEK_COUNT)
        self.assertEqual(steps[-1]["do"], "quit")
        limit = (playback_profile.PROFILES["1080p60"]["seconds"] - seek_latency.TAIL_SECONDS) * 10 ** 6
        for step in seeks:
            self.assertLess(step["target_us"], limit)
            self.assertEqual(step["mode"], "accurate")

    def test_the_scenario_is_the_same_on_every_call(self):
        self.assertEqual(seek_latency.scenario_text("2160p30"), seek_latency.scenario_text("2160p30"))

    def test_each_seek_waits_for_the_settle_time(self):
        for step in self.steps()[2:-1]:
            self.assertEqual(step["after"], {"ms": seek_latency.SETTLE_MS})


class SummariseTest(unittest.TestCase):
    def test_both_statistics_are_read(self):
        self.assertEqual(seek_latency.summarise(stats()), {"average": 30.5, "max": 45.0})

    def test_a_missing_statistic_is_an_error(self):
        for name in ("seek_count", "average_seek_latency_ms", "max_seek_latency_ms"):
            missing = stats()
            del missing[name]
            with self.assertRaisesRegex(seek_latency.SeekError, "did not print"):
                seek_latency.summarise(missing)

    def test_fewer_seeks_than_the_scenario_asked_for_is_an_error(self):
        with self.assertRaisesRegex(seek_latency.SeekError, "9 seeks"):
            seek_latency.summarise(stats(count="9"))


class MeasureTest(unittest.TestCase):
    def test_the_median_of_the_runs_is_returned(self):
        averages = iter(("10", "50", "30"))

        def runner(executable, fixture, profile):
            return stats(average=next(averages), longest="99")

        result = seek_latency.measure("lux-cli", "clip.mp4", "1080p60", 3, runner)
        self.assertEqual(result, {"average": 30.0, "max": 99.0})


class RunSeeksTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def script(self, body):
        path = self.root / "lux-cli"
        path.write_text(f"#!{sys.executable}\n{body}", encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return path

    def test_the_scenario_file_is_passed_and_the_statistics_are_parsed(self):
        executable = self.script(
            "import json, sys\n"
            "arguments = sys.argv[1:]\n"
            "scenario = json.load(open(arguments[arguments.index('--scenario') + 1]))\n"
            "assert '--headless' in arguments and '--stats' in arguments\n"
            "print('seek_count=%d' % sum(step['do'] == 'seek' for step in scenario['steps']))\n"
            "print('average_seek_latency_ms=12.5')\n"
            "print('max_seek_latency_ms=20.0')\n")
        result = seek_latency.run_seeks(executable, "clip.mp4", "1080p60")
        self.assertEqual(seek_latency.summarise(result), {"average": 12.5, "max": 20.0})

    def test_a_failing_player_is_an_error(self):
        executable = self.script("import sys\nsys.stderr.write('no such clip')\nsys.exit(3)\n")
        with self.assertRaisesRegex(seek_latency.SeekError, "status 3: no such clip"):
            seek_latency.run_seeks(executable, "clip.mp4", "1080p60")


if __name__ == "__main__":
    unittest.main()
