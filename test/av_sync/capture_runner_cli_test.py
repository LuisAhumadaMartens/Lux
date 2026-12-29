import pathlib
import subprocess
import sys
import tempfile
import unittest


RUNNER = sys.argv.pop()


class CaptureRunnerCliTest(unittest.TestCase):
    def test_invalid_rate_change_schedules_are_rejected(self):
        for schedule in (
            ["--rate-change", "0", "1.05"],
            ["--rate-change", "6.5", "nan"],
            ["--rate-change", "6.5", "1.05", "--rate-change", "6", "0.95"],
        ):
            with self.subTest(schedule=schedule):
                result = subprocess.run(
                    [RUNNER, *schedule, "a", "b"], capture_output=True, text=True,
                    check=False,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("rate changes require", result.stderr)

    def test_valid_rates_reach_argument_validation(self):
        for rate in ("0.5", "2", ".5", "2.", "5e-1", "2E+0"):
            with self.subTest(rate=rate):
                result = subprocess.run(
                    [RUNNER, "--rate", rate], capture_output=True, text=True,
                    check=False,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("usage:", result.stderr)

    def test_invalid_rates_are_rejected(self):
        for rate in ("", "0", "-1", "+1", "nan", "inf", "1e9999", "1e-9999",
                     " 0.5", "0.5 ", "0.5x", "1e", "0x1p0", "."):
            with self.subTest(rate=rate):
                result = subprocess.run(
                    [RUNNER, "--rate", rate], capture_output=True, text=True,
                    check=False,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("invalid playback rate", result.stderr)

    def test_valid_timeouts_reach_argument_validation(self):
        for timeout in ("1", "30", "720", "7200"):
            with self.subTest(timeout=timeout):
                result = subprocess.run(
                    [RUNNER, "--timeout", timeout, "--rate", "2"],
                    capture_output=True, text=True, check=False,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("usage:", result.stderr)

    def test_invalid_timeouts_are_rejected(self):
        for timeout in ("", "0", "-1", "+1", "7201", "1.5", " 5", "5 ", "1e3",
                        "99999999999"):
            with self.subTest(timeout=timeout):
                result = subprocess.run(
                    [RUNNER, "--timeout", timeout], capture_output=True,
                    text=True, check=False,
                )
                self.assertEqual(result.returncode, 2)
                self.assertIn("invalid timeout", result.stderr)

    def test_repeated_timeouts_are_rejected(self):
        result = subprocess.run(
            [RUNNER, "--timeout", "5", "--timeout", "6", "a", "b"],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 2)
        self.assertIn("usage:", result.stderr)

    def test_repeated_captions_are_rejected(self):
        result = subprocess.run(
            [RUNNER, "--captions", "a.vtt", "--captions", "b.vtt", "a", "b"],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 2)
        self.assertIn("usage:", result.stderr)

    def test_captions_need_a_file_argument(self):
        result = subprocess.run(
            [RUNNER, "--captions"], capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 2)
        self.assertIn("usage:", result.stderr)

    def test_unreadable_and_empty_caption_files_fail_before_playback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "empty.vtt").write_text("WEBVTT\n", encoding="utf-8")
            (root / "clip.mp4").write_bytes(b"")
            for name, message in (("missing.vtt", "capture runner failed"),
                                  ("empty.vtt", "no cues")):
                with self.subTest(name=name):
                    result = subprocess.run(
                        [RUNNER, "--captions", name, "clip.mp4", "capture.json"],
                        capture_output=True, text=True, check=False, cwd=root,
                    )
                    self.assertEqual(result.returncode, 1)
                    self.assertIn(message, result.stderr)


if __name__ == "__main__":
    unittest.main()
