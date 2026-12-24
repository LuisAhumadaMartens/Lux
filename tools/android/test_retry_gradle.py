import io
import pathlib
import sys
import tempfile
import unittest
from unittest import mock


sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import retry_gradle


REFUSAL = "> Received status code {} from server: Too Many Requests"

SCRIPTED_BUILD = """
import pathlib
import sys

counter = pathlib.Path(sys.argv[1])
attempt = int(counter.read_text()) if counter.exists() else 0
counter.write_text(str(attempt + 1))
steps = sys.argv[2:]
status, message = steps[min(attempt, len(steps) - 1)].split(":", 1)
print(f"attempt {attempt + 1}")
print(message, file=sys.stderr)
sys.exit(int(status))
"""


class RetryGradleTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.counter = pathlib.Path(directory.name) / "attempts"
        self.output = io.BytesIO()
        self.waits = []

    def run_build(self, *steps, delays=(1, 2, 3)):
        command = [sys.executable, "-c", SCRIPTED_BUILD, str(self.counter), *steps]
        return retry_gradle.run(command, self.output, delays, self.waits.append)

    def attempts(self):
        return int(self.counter.read_text())

    def test_a_successful_build_runs_once(self):
        self.assertEqual(self.run_build("0:BUILD SUCCESSFUL"), 0)
        self.assertEqual(self.attempts(), 1)
        self.assertEqual(self.waits, [])
        self.assertIn(b"BUILD SUCCESSFUL", self.output.getvalue())

    def test_a_refused_download_is_retried_until_the_build_passes(self):
        for code in (429, 500, 502, 503, 504):
            with self.subTest(code=code):
                self.counter.unlink(missing_ok=True)
                self.waits.clear()
                refusal = "1:" + REFUSAL.format(code)
                self.assertEqual(self.run_build(refusal, refusal, "0:BUILD SUCCESSFUL"), 0)
                self.assertEqual(self.attempts(), 3)
                self.assertEqual(self.waits, [1, 2])

    def test_a_build_failure_is_not_retried(self):
        self.assertEqual(self.run_build("7:e: Unresolved reference: player"), 7)
        self.assertEqual(self.attempts(), 1)
        self.assertEqual(self.waits, [])

    def test_a_missing_artefact_is_not_retried(self):
        self.assertEqual(self.run_build("1:" + REFUSAL.format(404)), 1)
        self.assertEqual(self.attempts(), 1)

    def test_retries_stop_after_the_last_delay_and_keep_the_status(self):
        self.assertEqual(self.run_build("3:" + REFUSAL.format(429)), 3)
        self.assertEqual(self.attempts(), 4)
        self.assertEqual(self.waits, [1, 2, 3])

    def test_a_compile_error_after_a_retry_ends_the_retries(self):
        status = self.run_build("1:" + REFUSAL.format(429), "7:e: Unresolved reference")
        self.assertEqual(status, 7)
        self.assertEqual(self.attempts(), 2)
        self.assertEqual(self.waits, [1])

    def test_every_attempt_is_written_to_the_log(self):
        self.run_build("1:" + REFUSAL.format(429), "0:BUILD SUCCESSFUL")
        log = self.output.getvalue()
        for fragment in (b"attempt 1", b"::warning::", b"retrying in 1 s", b"attempt 2"):
            self.assertIn(fragment, log)

    def test_a_missing_command_is_rejected(self):
        with mock.patch("sys.stderr", new_callable=io.StringIO) as errors:
            self.assertEqual(retry_gradle.main([]), 2)
        self.assertIn("usage:", errors.getvalue())


if __name__ == "__main__":
    unittest.main()
