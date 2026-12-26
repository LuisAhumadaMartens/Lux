import json
import pathlib
import re
import sys
import tempfile
import unittest

import vast_window_playback as suite

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/compatibility"))

import generate


def cases(status="passed", **changed):
    names = {name for names in suite.SCENARIO_CASES.values() for name in names}
    return {name: changed.get(name, status) for name in sorted(names)}


def statuses(report):
    return {result["scenario"]: result["status"] for result in report["results"]}


class VastWindowResultsTest(unittest.TestCase):
    def test_scenarios_are_the_ones_the_matrix_asks_of_the_window(self):
        self.assertEqual(set(suite.SCENARIO_CASES),
                         set(generate.ad_scenarios(suite.PROFILE, generate.AD_SCENARIOS)))

    def test_every_mapped_case_is_in_the_suite(self):
        source = (ROOT / "test/antumbra/desktop_ui/vast_window_test.cc").read_text(encoding="utf-8")
        declared = set(re.findall(r"TEST_F\(VastWindowConformance,\s+(\w+)\)", source))
        self.assertLessEqual(set(cases()) | set(suite.CASE_BEACONS), declared)

    def test_every_scenario_passes_when_every_case_passes(self):
        result = statuses(suite.result_report(cases(), "linux", {}, "passed"))
        self.assertEqual(set(result.values()), {"passed"})

    def test_a_failed_schedule_case_fails_the_breaks_scenario_alone(self):
        result = statuses(suite.result_report(
            cases(VmapPreRollWaitsForPlay="failed"), "linux", {}, "not-run"))
        self.assertEqual(result.pop("breaks"), "failed")
        self.assertEqual(set(result.values()), {"not-run"})

    def test_a_failed_case_fails_each_scenario_that_uses_it(self):
        result = statuses(suite.result_report(
            cases(MuteKeyAndControlLeaveTheCreativePlaying="failed"), "linux", {}, "not-run"))
        self.assertEqual((result["shortcut"], result["controls"], result["skip"]), ("failed", "failed", "not-run"))

    def test_a_skipped_case_leaves_its_scenarios_not_run(self):
        result = statuses(suite.result_report(
            cases(FullscreenDuringABreakResizesTheAdAndItsControls="not-run"), "linux", {}, "not-run"))
        self.assertEqual((result["fullscreen"], result["resize"], result["pod"]), ("not-run",) * 3)

    def test_a_wrong_fetch_log_fails_every_scenario_with_a_case(self):
        result = statuses(suite.result_report(cases(), "linux", {}, "failed"))
        self.assertEqual(set(result.values()), {"failed"})

    def test_nothing_passes_while_the_fetch_log_is_unchecked(self):
        result = statuses(suite.result_report(cases(), "linux", {}, "not-run"))
        self.assertEqual(set(result.values()), {"not-run"})

    def test_a_missing_case_is_an_error(self):
        results = cases()
        del results["CanaryOverlayOverTheAdIsDetected"]
        with self.assertRaisesRegex(SystemExit, "CanaryOverlayOverTheAdIsDetected"):
            suite.result_report(results, "linux", {}, "passed")

    def test_a_hosted_report_is_accepted_by_the_compatibility_generator(self):
        environment = {"GITHUB_SHA": "a" * 40, "GITHUB_RUN_ID": "12", "GITHUB_RUN_ATTEMPT": "2"}
        with tempfile.TemporaryDirectory() as temporary:
            suite.write_report(temporary, suite.result_report(cases(), "linux", environment, "passed"))
            written = pathlib.Path(temporary) / "desktop-window-linux.json"
            self.assertEqual(json.loads(written.read_text(encoding="utf-8"))["runId"], "12")
            links = generate.load_ad_evidence(pathlib.Path(temporary), "Desktop")
        self.assertEqual(list(links), ["Client-side VAST 4 / VMAP", "Styled fullscreen during ads"])


if __name__ == "__main__":
    unittest.main()
