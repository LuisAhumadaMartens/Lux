import contextlib
import io
import json
import pathlib
import tempfile
import unittest

import dash_latency_report
import live_acceptance


def readings(latencies_ms):
    lines = [{"kind": "live", "trigger": "playing", "elapsed_ms": 0, "paused": False,
              "current_time_us": 60000000}]
    for second in range(1, 20):
        lines.append({"kind": "live", "trigger": "timeupdate", "elapsed_ms": second * 1000,
                      "paused": False, "current_time_us": (60 + second) * 1000000,
                      "target_latency_us": 5000000,
                      "live_latency_us": int(latencies_ms.get(second, 5000) * 1000)})
    return "".join(json.dumps(line) + "\n" for line in lines)


def run(*arguments):
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        status = dash_latency_report.main(list(arguments))
    return status, out.getvalue(), err.getvalue()


class DashLatencyReportTest(unittest.TestCase):
    def judge(self, latencies_ms):
        with tempfile.TemporaryDirectory() as directory:
            evidence = pathlib.Path(directory) / "evidence.jsonl"
            evidence.write_text(readings(latencies_ms), encoding="utf-8")
            return run(str(evidence))

    def test_readings_inside_the_bounds_pass(self):
        status, _, error = self.judge({12: 3750, 13: 10000})
        self.assertEqual((status, error), (0, ""))

    def test_the_first_reading_below_the_bounds_fails(self):
        status, _, error = self.judge({12: 3000, 14: 2000})
        self.assertEqual(status, 1)
        self.assertIn("at 12000 ms is 3000.0 ms", error)

    def test_the_first_reading_above_the_bounds_fails(self):
        status, _, error = self.judge({15: 11000, 16: 12000})
        self.assertEqual(status, 1)
        self.assertIn("at 15000 ms is 11000.0 ms", error)

    def test_missing_evidence_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            status, _, error = run(str(pathlib.Path(directory) / "absent.jsonl"))
        self.assertEqual(status, 1)
        self.assertIn("absent.jsonl", error)

    def test_the_printed_url_is_the_desktop_fixture(self):
        status, out, _ = run("--print-url")
        self.assertEqual(status, 0)
        self.assertEqual(out.strip(), live_acceptance.DASH_LOW_LATENCY_URL)


if __name__ == "__main__":
    unittest.main()
