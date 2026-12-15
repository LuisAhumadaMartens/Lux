import stat
import sys
import tempfile
import unittest
from pathlib import Path

import playback_profile
import rebuffer


def stats(percentage="65.5", stalls="3.000", duration="20.000", last="20.000"):
    return {"average_stalled_time_percentage": percentage, "average_playback_stalled_count": stalls,
            "duration_seconds": duration, "timeupdate_last_seconds": last}


class LinkRateTest(unittest.TestCase):
    def test_the_rate_is_a_share_of_the_average_bitrate_of_the_clip(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / "clip.mp4"
            fixture.write_bytes(bytes(20_000_000))
            seconds = playback_profile.PROFILES["1080p60"]["seconds"]
            expected = 20_000_000 / seconds * 0.8
            self.assertAlmostEqual(rebuffer.link_bytes_per_second(fixture, "1080p60", 80), expected)


class SummariseTest(unittest.TestCase):
    def test_the_stalled_time_percentage_becomes_permille(self):
        self.assertAlmostEqual(rebuffer.summarise(stats()), 655.0)

    def test_a_missing_statistic_is_an_error(self):
        for name in stats():
            missing = stats()
            del missing[name]
            with self.assertRaisesRegex(rebuffer.RebufferError, "did not print"):
                rebuffer.summarise(missing)

    def test_a_run_that_stops_early_is_an_error(self):
        with self.assertRaisesRegex(rebuffer.RebufferError, "before the end"):
            rebuffer.summarise(stats(last="12.000"))

    def test_a_run_without_a_stall_is_an_error(self):
        with self.assertRaisesRegex(rebuffer.RebufferError, "never stalled"):
            rebuffer.summarise(stats(percentage="0.000", stalls="0.000"))


class MeasureTest(unittest.TestCase):
    def test_the_median_of_the_runs_is_returned(self):
        percentages = iter(("10.0", "90.0", "40.0"))

        def runner(executable, fixture, profile, link_percent):
            return stats(percentage=next(percentages))

        self.assertEqual(rebuffer.measure("lux-cli", "clip.mp4", "1080p60", 80, 3, runner), 400.0)


class RunShapedTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.fixture = self.root / "clip.mp4"
        self.fixture.write_bytes(bytes(4096))

    def script(self, body):
        path = self.root / "lux-cli"
        path.write_text(f"#!{sys.executable}\n{body}", encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return path

    def test_the_player_reads_the_clip_over_http_and_its_statistics_are_parsed(self):
        executable = self.script(
            "import sys, urllib.request\n"
            "arguments = sys.argv[1:]\n"
            "assert '--headless' in arguments and '--stats' in arguments\n"
            "url = arguments[-1]\n"
            "assert url.startswith('http://127.0.0.1:') and url.endswith('/clip.mp4'), url\n"
            "size = len(urllib.request.urlopen(url).read())\n"
            "print('average_stalled_time_percentage=%d' % (size // 1000))\n"
            "print('average_playback_stalled_count=1')\n"
            "print('duration_seconds=20.000')\n"
            "print('timeupdate_last_seconds=20.000')\n")
        result = rebuffer.run_shaped(executable, self.fixture, "1080p60", 80, pause=lambda seconds: None)
        self.assertEqual(rebuffer.summarise(result), 40.0)

    def test_a_failing_player_is_an_error(self):
        executable = self.script("import sys\nsys.stderr.write('no such clip')\nsys.exit(3)\n")
        with self.assertRaisesRegex(rebuffer.RebufferError, "status 3: no such clip"):
            rebuffer.run_shaped(executable, self.fixture, "1080p60", 80, pause=lambda seconds: None)


if __name__ == "__main__":
    unittest.main()
