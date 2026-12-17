import contextlib
import io
import json
import pathlib
import tempfile
import unittest

import parity


def mode(name, isolated, threading, threaded, statuses):
    return {
        "name": name,
        "isolated": isolated,
        "threading": threading,
        "threaded": threaded,
        "fixtures": [{"source": source, "format": source.rsplit(".", 1)[-1], "status": status}
                     for source, status in statuses.items()],
    }


def report(browser, modes):
    return {"schema": 1, "browser": browser, "version": "1.0", "platform": "linux", "modes": modes}


AGREEING = report("chromium", [
    mode("unisolated-auto", False, "auto", False, {"/a.mp4": "passed", "/b.webm": "unsupported"}),
    mode("isolated-auto", True, "auto", True, {"/a.mp4": "passed", "/b.webm": "unsupported"}),
])


class ParityTest(unittest.TestCase):
    def write(self, directory, reports):
        for index, value in enumerate(reports):
            text = value if isinstance(value, str) else json.dumps(value)
            (pathlib.Path(directory) / f"{index}.json").write_text(text, encoding="utf-8")

    def test_reports_the_pass_rate_of_each_build(self):
        text = parity.summary([AGREEING], "Wasm build parity")
        self.assertIn("| chromium 1.0 | Unisolated, `auto` | single-threaded | 1 | 1 | 0 | 0 |", text)
        self.assertIn("| chromium 1.0 | Cross-origin isolated, `auto` | threaded | 1 | 1 | 0 | 0 |", text)
        self.assertIn("- Single-threaded build: 1 of 2 fixture runs passed.", text)
        self.assertIn("- Threaded build: 1 of 2 fixture runs passed.", text)
        self.assertIn("Every fixture has the same outcome on both builds.", text)

    def test_lists_a_fixture_whose_outcome_differs_between_builds(self):
        diverging = report("webkit", [
            mode("unisolated-auto", False, "auto", False, {"/a.mp4": "passed"}),
            mode("isolated-single", True, "single", False, {"/a.mp4": "passed"}),
            mode("isolated-auto", True, "auto", True, {"/a.mp4": "unsupported"}),
        ])
        text = parity.summary([AGREEING, diverging], "Wasm build parity")
        self.assertIn("- webkit 1.0, `/a.mp4`: single-threaded passed; threaded unsupported", text)
        self.assertNotIn("chromium 1.0, `", text)
        self.assertNotIn("Every fixture has the same outcome", text)

    def test_a_difference_within_one_build_is_not_a_divergence(self):
        single_only = report("firefox", [
            mode("unisolated-auto", False, "auto", False, {"/a.mp4": "passed"}),
            mode("unisolated-threaded", False, "threaded", False, {"/a.mp4": "failed"}),
        ])
        self.assertEqual(parity.divergences(single_only), [])

    def test_main_reads_a_directory_and_rejects_bad_reports(self):
        with tempfile.TemporaryDirectory() as directory:
            self.write(directory, [AGREEING])
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                self.assertEqual(parity.main(["--results", directory]), 0)
            self.assertTrue(output.getvalue().startswith("### Wasm build parity\n"))
        for bad in ("{", json.dumps({"schema": 2, "modes": []}),
                    json.dumps(report("chromium", [])),
                    json.dumps(report("chromium", ["not an object"])),
                    json.dumps(report("chromium", [mode("m", False, "auto", False, {"/a.mp4": "odd"})]))):
            with self.subTest(bad=bad), tempfile.TemporaryDirectory() as directory:
                self.write(directory, [bad])
                with contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(parity.main(["--results", directory]), 1)
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(parity.main(["--results", directory]), 1)


if __name__ == "__main__":
    unittest.main()
