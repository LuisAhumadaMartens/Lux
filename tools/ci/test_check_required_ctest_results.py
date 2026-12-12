from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from check_required_ctest_results import result_errors


class RequiredCTestResultsTest(unittest.TestCase):
    def report(self, cases: str) -> Path:
        directory = self.enterContext(TemporaryDirectory())
        path = Path(directory) / "evidence.xml"
        path.write_text(f"<testsuite>{cases}</testsuite>", encoding="utf-8")
        return path

    def test_required_case_passed(self):
        report = self.report('<testcase name="audio" status="run" />')
        self.assertEqual(result_errors(report, ["audio"]), [])

    def test_unrelated_passes_do_not_cover_a_missing_case(self):
        report = self.report('<testcase name="video" status="run" />')
        self.assertEqual(result_errors(report, ["video", "audio"]),
                         [f"audio: missing from {report}"])

    def test_failures_and_skips_do_not_count_as_passes(self):
        for status, details in (
            ("fail", '<failure message="Failed" />'),
            ("run", '<error message="Error" />'),
            ("notrun", '<skipped message="SKIP_RETURN_CODE=77" />'),
            ("disabled", ""),
        ):
            with self.subTest(status=status, details=details):
                report = self.report(
                    f'<testcase name="audio" status="{status}">{details}</testcase>')
                self.assertEqual(result_errors(report, ["audio"]),
                                 [f"audio: did not pass in {report}"])
