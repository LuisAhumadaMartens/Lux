import itertools
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path

import playback_profile


class Usage:
    def __init__(self, user=0.0, system=0.0, maxrss=0):
        self.ru_utime = user
        self.ru_stime = system
        self.ru_maxrss = maxrss


def run(stats, samples=None, elapsed=20.0, usage=None):
    return {"elapsed": elapsed, "stats": stats, "usage": usage or Usage(2.0, 1.0, 1000),
            "samples": samples if samples is not None else [(10.0, 4096), (15.0, 8192)]}


class ParseStatsTest(unittest.TestCase):
    def test_key_value_lines_are_read_and_log_lines_ignored(self):
        text = "playback path selected\ndropped_frames=4\nduration_seconds=20.000\nfoo bar=1\n"
        self.assertEqual(playback_profile.parse_stats(text),
                         {"dropped_frames": "4", "duration_seconds": "20.000"})


class SummariseTest(unittest.TestCase):
    stats = {"dropped_frames": "4", "duration_seconds": "20.0"}

    def test_dropped_frames_are_scaled_to_a_minute_and_rounded_up(self):
        self.assertEqual(playback_profile.summarise(run(self.stats))["dropped-frames"], 12)
        stats = {"dropped_frames": "1", "duration_seconds": "40.0"}
        self.assertEqual(playback_profile.summarise(run(stats))["dropped-frames"], 2)
        stats = {"dropped_frames": "0", "duration_seconds": "40.0"}
        self.assertEqual(playback_profile.summarise(run(stats))["dropped-frames"], 0)

    def test_cpu_is_core_seconds_per_second_of_media_in_percent(self):
        self.assertEqual(playback_profile.summarise(run(self.stats))["cpu"], 15)

    def test_steady_state_memory_ignores_the_start_up_samples(self):
        samples = [(1.0, 10 ** 9), (6.0, 100), (10.0, 300), (19.0, 200)]
        self.assertEqual(playback_profile.summarise(run(self.stats, samples))["memory"], 200)

    def test_peak_memory_comes_from_the_resource_usage(self):
        peak = playback_profile.summarise(run(self.stats))["peak-memory"]
        self.assertEqual(peak, playback_profile.peak_resident_bytes(Usage(maxrss=1000)))
        self.assertGreaterEqual(peak, 1000)

    def test_missing_statistics_are_an_error(self):
        for stats in ({"duration_seconds": "20"}, {"dropped_frames": "0"}):
            with self.assertRaisesRegex(playback_profile.ProfileError, "did not print"):
                playback_profile.summarise(run(stats))

    def test_a_zero_duration_is_an_error(self):
        stats = {"dropped_frames": "0", "duration_seconds": "0"}
        with self.assertRaisesRegex(playback_profile.ProfileError, "duration"):
            playback_profile.summarise(run(stats))

    def test_a_run_without_steady_state_samples_is_an_error(self):
        with self.assertRaisesRegex(playback_profile.ProfileError, "steady-state"):
            playback_profile.summarise(run(self.stats, samples=[(1.0, 5)]))


class MeasureTest(unittest.TestCase):
    def test_the_median_of_each_measure_is_returned(self):
        counts = iter((2, 6, 4))

        def runner(executable, fixture):
            drops = next(counts)
            return run({"dropped_frames": str(drops), "duration_seconds": "60"})

        result = playback_profile.measure("lux-cli", "clip.mp4", 3, runner)
        self.assertEqual(result["dropped-frames"], 4)
        self.assertEqual(set(result), set(playback_profile.MEASURES))


class ScriptedTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def script(self, name, body):
        path = self.root / name
        path.write_text(f"#!{sys.executable}\n{body}", encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return path

    def test_the_command_line_names_the_profile_geometry_and_a_seeded_noise(self):
        command = playback_profile.ffmpeg_command("ffmpeg", "2160p30", "out.mp4")
        joined = " ".join(command)
        self.assertIn("size=3840x2160:rate=30", joined)
        self.assertIn(f"all_seed={playback_profile.NOISE_SEED}", joined)
        self.assertEqual(command[-1], "out.mp4")

    @unittest.skipIf(sys.platform == "win32", "fake encoders use a POSIX shebang")
    def test_a_fixture_is_generated_once_and_reused(self):
        counter = self.root / "count"
        ffmpeg = self.script("ffmpeg", (
            "import sys\nfrom pathlib import Path\n"
            f"counter = Path({str(counter)!r})\n"
            "counter.write_text(str(int(counter.read_text() or 0) + 1) if counter.exists() else '1')\n"
            "Path(sys.argv[-1]).write_bytes(b'video')\n"))
        target = self.root / "fixtures"
        first = playback_profile.generate_fixture("1080p60", target, ffmpeg)
        second = playback_profile.generate_fixture("1080p60", target, ffmpeg)
        self.assertEqual(first, second)
        self.assertEqual(first.read_bytes(), b"video")
        self.assertEqual(counter.read_text(), "1")
        self.assertEqual([path.name for path in target.iterdir()], [first.name])

    @unittest.skipIf(sys.platform == "win32", "fake encoders use a POSIX shebang")
    def test_a_failing_encoder_is_an_error_and_leaves_no_fixture(self):
        ffmpeg = self.script("ffmpeg", "import sys\nsys.stderr.write('no libx264')\nsys.exit(1)\n")
        with self.assertRaisesRegex(playback_profile.ProfileError, "no libx264"):
            playback_profile.generate_fixture("1080p60", self.root / "fixtures", ffmpeg)
        self.assertEqual(list((self.root / "fixtures").iterdir()), [])

    def test_a_missing_encoder_is_an_error(self):
        original = playback_profile.shutil.which
        playback_profile.shutil.which = lambda name: None
        self.addCleanup(setattr, playback_profile.shutil, "which", original)
        with self.assertRaisesRegex(playback_profile.ProfileError, "ffmpeg is needed"):
            playback_profile.generate_fixture("1080p60", self.root / "fixtures")

    @unittest.skipIf(sys.platform == "win32", "playback profiling waits with os.wait4, which Windows lacks")
    def test_run_player_reports_statistics_samples_and_resource_usage(self):
        player = self.script("lux-cli", (
            "import time\nbusy = time.process_time()\n"
            "while time.process_time() - busy < 0.05:\n    pass\n"
            "print('dropped_frames=2')\nprint('duration_seconds=20.000')\n"))
        ticks = itertools.count()
        result = playback_profile.run_player(
            player, "clip.mp4", sampler=lambda pid: 4096, clock=lambda: float(next(ticks)),
            pause=lambda seconds: None)
        self.assertEqual(result["stats"], {"dropped_frames": "2", "duration_seconds": "20.000"})
        self.assertGreater(result["usage"].ru_utime + result["usage"].ru_stime, 0.0)
        self.assertGreater(result["usage"].ru_maxrss, 0)
        self.assertTrue(all(sample == 4096 for _, sample in result["samples"]))

    @unittest.skipIf(sys.platform == "win32", "playback profiling waits with os.wait4, which Windows lacks")
    def test_run_player_rejects_a_failing_player(self):
        player = self.script("lux-cli", "import sys\nsys.exit(3)\n")
        with self.assertRaisesRegex(playback_profile.ProfileError, "status 3"):
            playback_profile.run_player(player, "clip.mp4", sampler=lambda pid: 1,
                                        pause=lambda seconds: None)

    @unittest.skipIf(sys.platform == "win32", "the sampler reads resident memory with ps, which Windows lacks")
    def test_the_sampler_reads_this_process(self):
        self.assertGreater(playback_profile.resident_bytes(os.getpid()), 0)


if __name__ == "__main__":
    unittest.main()
