import copy
import json
import tempfile
import unittest
from pathlib import Path

import dashboard
import generate
import results

COMMIT_A = "a" * 40
COMMIT_B = "b" * 40
JUNIT = """<testsuite>
<testcase name="conformance.asset.hls-ts" status="run" />
<testcase name="conformance.desktop_playback.mp4.file" status="fail"><failure message="frame 12 late" /></testcase>
<testcase name="conformance.asset.remote" status="notrun"><skipped message="network" /></testcase>
<testcase name="penumbra_conformance.Playback.Starts" status="run" />
<testcase name="umbra_api_conformance_tests.Wpt.Play" status="run" />
<testcase name="umbra_unit.Other" status="run" />
</testsuite>"""


def run_record(run_id="100", attempt="1"):
    return results.run_record(run_id, attempt)


def make_result(platform="macOS", suite="stream", commit=COMMIT_A, created="2026-12-13T10:00:00Z",
                statuses=(("case.one", "passed"),), environment=None):
    return {
        "schema": 1, "suite": suite, "commit": commit, "created": created, "run": run_record(),
        "versions": {"interface": 19}, "platform": platform,
        "environment": environment or {"os": "macOS 26", "toolchain": "Xcode 26.6"},
        "cases": [{"id": name, "status": status, "evidence": run_record()["url"]} for name, status in statuses],
    }


class ResultFormatTest(unittest.TestCase):
    def setUp(self):
        self.matrix = generate.load()
        self.platforms = results.platform_names(self.matrix)

    def test_valid_result_passes(self):
        results.validate(make_result(), self.platforms)

    def test_unknown_platform_is_rejected(self):
        with self.assertRaisesRegex(results.ResultError, "unknown platform"):
            results.validate(make_result(platform="Plan 9"), self.platforms)

    def test_commit_and_timestamp_are_checked(self):
        bad = make_result()
        bad["commit"] = "abc"
        with self.assertRaisesRegex(results.ResultError, "commit"):
            results.validate(bad, self.platforms)
        bad = make_result(created="yesterday")
        with self.assertRaisesRegex(results.ResultError, "created"):
            results.validate(bad, self.platforms)

    def test_cases_need_unique_ids_valid_statuses_and_https_evidence(self):
        for mutate, message in (
            (lambda r: r["cases"].append(copy.deepcopy(r["cases"][0])), "duplicated"),
            (lambda r: r["cases"][0].update(status="green"), "invalid status"),
            (lambda r: r["cases"][0].update(evidence="http://example.com"), "https URL"),
            (lambda r: r["cases"][0].update(reason=""), "empty reason"),
            (lambda r: r["cases"].clear(), "non-empty"),
        ):
            with self.subTest(message=message):
                bad = make_result()
                mutate(bad)
                with self.assertRaisesRegex(results.ResultError, message):
                    results.validate(bad, self.platforms)

    def test_run_url_must_match_the_run(self):
        bad = make_result()
        bad["run"]["url"] = "https://example.com/run"
        with self.assertRaisesRegex(results.ResultError, "run must carry"):
            results.validate(bad, self.platforms)

    def test_environment_and_versions_reject_unknown_keys(self):
        bad = make_result()
        bad["environment"]["colour"] = "blue"
        with self.assertRaisesRegex(results.ResultError, "environment"):
            results.validate(bad, self.platforms)
        bad = make_result()
        bad["versions"]["port"] = 3
        with self.assertRaisesRegex(results.ResultError, "versions"):
            results.validate(bad, self.platforms)

    def test_duplicate_results_in_a_directory_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in ("one.json", "two.json"):
                Path(directory, name).write_text(json.dumps([make_result()]), encoding="utf-8")
            with self.assertRaisesRegex(results.ResultError, "duplicate"):
                results.load_results(directory, self.platforms)


class ConverterTest(unittest.TestCase):
    def junit(self):
        directory = self.enterContext(tempfile.TemporaryDirectory())
        path = Path(directory, "debug.xml")
        path.write_text(JUNIT, encoding="utf-8")
        return path

    def test_junit_cases_are_split_by_suite_and_status(self):
        converted = results.from_junit(
            self.junit(), commit=COMMIT_A, created="2026-12-13T10:00:00Z", run=run_record(), platform="Linux",
            environment={"os": "ubuntu-26.04"}, versions={"interface": 19})
        self.assertEqual([r["suite"] for r in converted], ["api", "port", "stream"])
        stream = converted[2]["cases"]
        self.assertEqual({c["id"]: c["status"] for c in stream}, {
            "conformance.asset.hls-ts": "passed",
            "conformance.asset.remote": "skipped",
            "conformance.desktop_playback.mp4.file": "failed",
        })
        failed = [c for c in stream if c["status"] == "failed"][0]
        self.assertEqual(failed["reason"], "frame 12 late")
        for result in converted:
            results.validate(result, results.platform_names(generate.load()))

    def test_unrelated_tests_are_ignored(self):
        converted = results.from_junit(
            self.junit(), commit=COMMIT_A, created="2026-12-13T10:00:00Z", run=run_record(), platform="Linux",
            environment={}, versions={})
        ids = {c["id"] for r in converted for c in r["cases"]}
        self.assertNotIn("umbra_unit.Other", ids)

    def web_report(self, status="passed"):
        return {
            "schema": 1, "browser": "chromium", "platform": "darwin", "version": "131.0", "commit": COMMIT_A,
            "runId": "200", "runAttempt": "2",
            "fixtures": [{"source": source, "format": label, "status": status}
                         for source, (label, _) in generate.WEB_FIXTURES.items()],
        }

    def test_web_reports_convert_to_stream_results(self):
        result = results.from_web_report(self.web_report(), "2026-12-13T10:00:00Z")
        results.validate(result, results.platform_names(generate.load()))
        self.assertEqual(result["platform"], "Web, desktop")
        self.assertEqual(result["environment"]["browser"], "chromium")
        self.assertEqual(len(result["cases"]), len(generate.WEB_FIXTURES))
        self.assertTrue(all(c["status"] == "passed" for c in result["cases"]))
        self.assertTrue(result["run"]["url"].endswith("/runs/200/attempts/2"))

    def test_web_not_run_is_unavailable_and_failures_stay_failed(self):
        report = self.web_report("not-run")
        report["version"] = None
        result = results.from_web_report(report, "2026-12-13T10:00:00Z")
        self.assertTrue(all(c["status"] == "unavailable" for c in result["cases"]))
        failed = results.from_web_report(self.web_report("failed"), "2026-12-13T10:00:00Z")
        self.assertTrue(all(c["status"] == "failed" for c in failed["cases"]))

    def test_unknown_web_browser_is_rejected(self):
        report = self.web_report()
        report["browser"] = "netscape"
        with self.assertRaises(results.ResultError):
            results.from_web_report(report, "2026-12-13T10:00:00Z")

    def test_interface_version_and_manifest_digest(self):
        root = Path(__file__).resolve().parents[2]
        header = root / "penumbra/interface/include/penumbra/interface/interface.h"
        self.assertGreaterEqual(results.interface_version(header), 1)
        self.assertEqual(len(results.manifest_digest(root / "test/conformance/manifest.yaml")), 64)


class DashboardTest(unittest.TestCase):
    def setUp(self):
        self.matrix = generate.load()

    def fixtures(self):
        return [
            make_result("macOS", statuses=(("case.one", "passed"), ("case.two", "passed"))),
            make_result("Linux", statuses=(("case.one", "passed"), ("case.two", "failed")),
                        environment={"os": "ubuntu", "toolchain": "GCC 15"}),
            make_result("macOS", commit=COMMIT_B, created="2026-12-12T10:00:00Z",
                        statuses=(("case.one", "passed"),)),
        ]

    def test_model_shows_latest_commit_and_history(self):
        model = dashboard.build_model(self.fixtures(), self.matrix)
        self.assertEqual(model["latest"], COMMIT_A)
        self.assertEqual(model["totals"]["Linux"]["stream"]["status"], "failed")
        self.assertEqual(model["totals"]["macOS"]["stream"]["status"], "passed")
        self.assertEqual([row["commit"] for row in model["history"]], [COMMIT_A, COMMIT_B])
        self.assertEqual(model["columns"], ["macOS (Xcode 26.6)", "Linux (GCC 15)"])

    def test_a_cell_is_green_only_when_every_case_passed(self):
        model = dashboard.build_model(self.fixtures(), self.matrix)
        page = dashboard.render_html(model)
        self.assertIn('<td class="failed">FAIL: 1 passed, 1 failed, 0 not run</td>', page)
        self.assertIn('<td class="passed">pass: 2 passed, 0 failed, 0 not run</td>', page)

    def test_a_skipped_case_keeps_the_cell_from_being_green(self):
        model = dashboard.build_model(
            [make_result(statuses=(("case.one", "passed"), ("case.two", "skipped")))], self.matrix)
        self.assertEqual(model["totals"]["macOS"]["stream"]["status"], "skipped")

    def test_html_escapes_case_text_and_links_evidence(self):
        result = make_result(statuses=(("<script>alert(1)</script>", "failed"),))
        result["cases"][0]["reason"] = "<b>bad</b>"
        page = dashboard.render_html(dashboard.build_model([result], self.matrix))
        self.assertNotIn("<script>", page)
        self.assertNotIn("<b>bad</b>", page)
        self.assertIn(f'<a href="{run_record()["url"]}">FAIL</a>', page)

    def test_rendering_is_deterministic(self):
        model = dashboard.build_model(self.fixtures(), self.matrix)
        self.assertEqual(dashboard.render_html(model), dashboard.render_html(model))

    def test_no_results_is_an_error(self):
        with self.assertRaises(results.ResultError):
            dashboard.build_model([], self.matrix)

    def test_seeded_failure_on_a_supported_platform_blocks_the_gate(self):
        self.assertEqual(dashboard.gate([make_result("Linux")], self.matrix), [])
        failing = make_result("Linux", statuses=(("case.one", "failed"),))
        self.assertEqual(dashboard.gate([failing], self.matrix), ["Linux stream: case.one failed"])

    def test_failures_on_unsupported_platforms_do_not_block(self):
        failing = make_result("Windows", statuses=(("case.one", "failed"),))
        self.assertEqual(dashboard.gate([failing], self.matrix), [])

    def test_gate_covers_only_the_chosen_commit(self):
        old = make_result("Linux", commit=COMMIT_B, created="2026-12-12T10:00:00Z",
                          statuses=(("case.one", "failed"),))
        new = make_result("Linux")
        self.assertEqual(dashboard.gate([old, new], self.matrix), [])
        self.assertEqual(len(dashboard.gate([old, new], self.matrix, COMMIT_B)), 1)
        self.assertEqual(dashboard.gate([new], self.matrix, COMMIT_B), [f"no results for commit {COMMIT_B}"])

    def test_required_platforms_must_report(self):
        errors = dashboard.gate([make_result("Linux")], self.matrix, require=["macOS", "Nowhere"])
        self.assertEqual(errors, [f"macOS: no results for commit {COMMIT_A}", "unknown required platform 'Nowhere'"])


class CommandLineTest(unittest.TestCase):
    def test_collect_build_and_gate_end_to_end(self):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        junit = directory / "debug.xml"
        junit.write_text(JUNIT, encoding="utf-8")
        root = Path(__file__).resolve().parents[2]
        collected = directory / "in" / "linux.json"
        status = dashboard.main([
            "collect", "--junit", str(junit), "--commit", COMMIT_A, "--created", "2026-12-13T10:00:00Z",
            "--run-id", "300", "--run-attempt", "1", "--platform", "Linux", "--env", "os=ubuntu-26.04",
            "--env", "toolchain=GCC 15",
            "--interface-header", str(root / "penumbra/interface/include/penumbra/interface/interface.h"),
            "--manifest", str(root / "test/conformance/manifest.yaml"), "--output", str(collected)])
        self.assertEqual(status, 0)
        output = directory / "site"
        self.assertEqual(dashboard.main(["build", "--results", str(directory / "in"), "--output", str(output)]), 0)
        self.assertIn("conformance.desktop_playback.mp4.file", (output / "index.html").read_text(encoding="utf-8"))
        self.assertTrue((output / "dashboard.json").is_file())
        self.assertEqual(dashboard.main(["gate", "--results", str(directory / "in")]), 1)

    def test_bad_inputs_report_an_error(self):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        broken = directory / "broken.xml"
        broken.write_text("<testsuite>", encoding="utf-8")
        status = dashboard.main([
            "collect", "--junit", str(broken), "--commit", COMMIT_A, "--created", "2026-12-13T10:00:00Z",
            "--run-id", "1", "--run-attempt", "1", "--platform", "Linux", "--output", str(directory / "x.json")])
        self.assertEqual(status, 1)
        status = dashboard.main([
            "collect", "--junit", str(broken), "--commit", COMMIT_A, "--created", "2026-12-13T10:00:00Z",
            "--run-id", "1", "--run-attempt", "1", "--platform", "Linux", "--env", "bogus",
            "--output", str(directory / "x.json")])
        self.assertEqual(status, 1)


if __name__ == "__main__":
    unittest.main()
