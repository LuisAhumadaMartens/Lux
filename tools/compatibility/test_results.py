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
<testcase name="conformance.desktop_playback.frame-numbered-h264-mp4.file" status="run" />
<testcase name="conformance.dash_playback.dashif-testvector-segmentbase" status="run" />
</testsuite>"""


def run_record(run_id="100", attempt="1"):
    return results.run_record(run_id, attempt)


def make_result(platform="macOS", suite="stream", commit=COMMIT_A, created="2026-12-13T10:00:00Z",
                statuses=(("case.one", "passed"),), environment=None, features=None):
    result = {
        "schema": 1, "suite": suite, "commit": commit, "created": created, "run": run_record(),
        "versions": {"interface": 19}, "platform": platform,
        "environment": environment or {"os": "macOS 26", "toolchain": "Xcode 26.6"},
        "cases": [{"id": name, "status": status, "evidence": run_record()["url"]} for name, status in statuses],
    }
    for case in result["cases"]:
        if features and case["id"] in features:
            case["feature"] = features[case["id"]]
    return result


def playback_result(platform, status, feature="DASH", commit=COMMIT_A):
    return make_result(platform, commit=commit, statuses=(("conformance.dash_playback.x", status),),
                       features={"conformance.dash_playback.x": feature})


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

    def test_history_written_under_another_repository_casing_is_accepted(self):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        old = make_result()
        old["run"]["url"] = old["run"]["url"].replace("/Lux/", "/lux/")
        self.assertNotEqual(old["run"]["url"], run_record()["url"])
        dashboard.write_json(directory / "old.json", [old])
        loaded = results.load_results(directory, self.platforms)
        self.assertEqual(loaded[0]["run"], run_record())

    def test_duplicate_results_in_a_directory_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in ("one.json", "two.json"):
                Path(directory, name).write_text(json.dumps([make_result()]), encoding="utf-8")
            with self.assertRaisesRegex(results.ResultError, "duplicate"):
                results.load_results(directory, self.platforms)


class ConverterTest(unittest.TestCase):
    def convert_android(self, report):
        return results.from_android_report(
            report, commit=COMMIT_A, created="2026-12-13T10:00:00Z", run=run_record(), job_id="200",
            emulator="google-tv-api36")

    def test_android_conversion_keeps_only_mapped_stream_cases_and_their_outcomes(self):
        name = next(iter(results.ANDROID_STREAM_CASES))
        report = {"schema": 1, "outcome": "passed", "cases": [
            {"name": "cat.lux.core.UnrelatedTest.hostCanOpen", "outcome": "passed"},
            {"name": name, "outcome": "skipped"},
        ]}
        converted = self.convert_android(report)
        results.validate(converted, {results.ANDROID_PLATFORM})
        self.assertEqual(converted["cases"], [
            {"id": name, "status": "skipped", "feature": "Progressive MP4 / fMP4",
             "evidence": f"{results.RUN_URL}/100/job/200"},
        ])

    def test_android_conversion_rejects_duplicate_cases_and_failed_reports(self):
        case = {"name": next(iter(results.ANDROID_STREAM_CASES)), "outcome": "passed"}
        for outcome, cases, message in (
            ("passed", [case, case], "duplicate Android instrumentation case"),
            ("failed", [case], "expected a successful Android core instrumentation report"),
            ("passed", [], "no recognised Android stream cases"),
        ):
            with self.subTest(outcome=outcome, cases=cases):
                with self.assertRaisesRegex(results.ResultError, message):
                    self.convert_android({"schema": 1, "outcome": outcome, "cases": cases})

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
            "conformance.desktop_playback.frame-numbered-h264-mp4.file": "passed",
            "conformance.dash_playback.dashif-testvector-segmentbase": "passed",
        })
        self.assertFalse(any("feature" in case for case in stream))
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

    def test_collects_apple_codec_results_with_the_hosted_job_link(self):
        name = "penumbra_apple_core_media_test.CoreMediaAudioTest.AacSamplesDecodeThroughTheFormatDescription"
        path = self.junit()
        path.write_text(f'<testsuite><testcase name="{name}"><skipped/></testcase></testsuite>', encoding="utf-8")
        arguments = dict(commit=COMMIT_A, created="2026-12-13T10:00:00Z", run=run_record(),
                         platform=generate.APPLE_PLATFORM, environment={}, versions={})
        report, = results.from_junit(path, **arguments, job_id="6789")
        self.assertEqual(report["suite"], "port")
        self.assertEqual(report["cases"], [
            {"id": name, "status": "skipped", "evidence": f"{generate.WEB_RUNS}/100/job/6789"},
        ])
        with self.assertRaisesRegex(results.ResultError, "job id"):
            results.from_junit(path, **arguments, job_id="0")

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

    def test_stamped_web_report_keeps_the_output_and_unsupported_reason_per_case(self):
        report = self.web_report()
        report["fixtures"].extend([
            {"source": "/progressive/stamped_vp9_opus.webm", "status": "passed",
             "outputPath": "webcodecs", "unsupportedCodecs": []},
            {"source": "/progressive/stamped_av1_opus.webm", "status": "unsupported",
             "outputPath": None, "unsupportedCodecs": ["av01.0.00M.08"]},
        ])
        result = results.from_web_report(report, "2026-12-13T10:00:00Z")
        results.validate(result, results.platform_names(generate.load()))
        self.assertNotIn("output_mode", result["environment"])
        cases = {case["id"]: (case["status"], case["reason"]) for case in result["cases"] if "reason" in case}
        self.assertEqual(cases, {
            "web.auto.progressive.stamped_vp9_opus.webm": ("passed", "WebCodecs"),
            "web.auto.progressive.stamped_av1_opus.webm": ("skipped", "unsupported (av01.0.00M.08)"),
        })

    def test_safari_simulator_reports_convert_to_mobile_stream_results(self):
        for device in ("iphone", "ipad"):
            with self.subTest(device=device):
                report = self.web_report("unsupported")
                report.update(browser=f"safari-{device}-simulator", platform="ios-simulator")
                result = results.from_web_report(report, "2026-12-13T10:00:00Z")
                results.validate(result, results.platform_names(generate.load()))
                self.assertEqual(result["platform"], "Web, iPhone and iPad")
                self.assertEqual(result["environment"]["browser"], report["browser"])
                self.assertTrue(all(c["status"] == "skipped" for c in result["cases"]))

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


class FeatureTest(unittest.TestCase):
    def setUp(self):
        self.matrix = generate.load()

    def test_manifest_entries_map_to_matrix_sources(self):
        entries = [
            {"id": "a", "protocol": "progressive", "container": "mp4"},
            {"id": "b", "protocol": "progressive", "container": "mpegts"},
            {"id": "c", "protocol": "progressive", "container": "webm"},
            {"id": "d", "protocol": "progressive", "container": "flac"},
            {"id": "e", "protocol": "hls", "container": "mpegts"},
            {"id": "f", "protocol": "dash", "container": "dash"},
        ]
        self.assertEqual(results.manifest_features(entries), {
            "a": "Progressive MP4 / fMP4", "b": "Progressive MPEG-TS", "c": "Progressive WebM / MKV",
            "e": "HLS (TS, fMP4/CMAF)", "f": "DASH"})

    def test_only_playback_cases_carry_a_feature(self):
        features = {"clip": "DASH"}
        self.assertEqual(results.case_feature("conformance.dash_playback.clip", features), "DASH")
        self.assertEqual(results.case_feature("conformance.desktop_playback.clip.http", features), "DASH")
        self.assertIsNone(results.case_feature("conformance.asset.clip", features))
        self.assertIsNone(results.case_feature("conformance.dash_playback.other", features))
        self.assertIsNone(results.case_feature("penumbra_conformance.clip", features))

    def test_every_manifest_source_is_a_matrix_row(self):
        root = Path(__file__).resolve().parents[2]
        entries = dashboard.load_manifest(root / "test/conformance/manifest.yaml")["entries"]
        rows = {row[0] for row in dashboard.sources_table(self.matrix)["rows"]}
        features = set(results.manifest_features(entries).values())
        self.assertTrue(features)
        self.assertLessEqual(features, rows)

    def test_the_platform_map_covers_every_sources_column(self):
        self.assertEqual(set(dashboard.sources_table(self.matrix)["columns"][1:]), set(dashboard.COLUMN_PLATFORMS))
        names = results.platform_names(self.matrix)
        for platforms in dashboard.COLUMN_PLATFORMS.values():
            self.assertLessEqual(set(platforms), names)

    def test_green_results_for_a_claimed_cell_do_not_drift(self):
        errors, notes = dashboard.drift([playback_result("Linux", "passed")], self.matrix)
        self.assertEqual(errors, [])
        self.assertIn(f"DASH / Web: claimed but not measured at {COMMIT_A[:12]}", notes)

    def test_a_seeded_failure_under_a_claimed_cell_is_drift(self):
        errors, _ = dashboard.drift([playback_result("Linux", "failed")], self.matrix)
        self.assertEqual(errors, ["DASH / Desktop: the matrix claims support but Linux failed"])

    def test_a_failure_on_a_best_effort_platform_is_not_drift(self):
        errors, _ = dashboard.drift([playback_result("Windows", "failed")], self.matrix)
        self.assertEqual(errors, [])

    def test_a_skipped_case_is_neither_support_nor_drift(self):
        errors, _ = dashboard.drift([playback_result("Linux", "skipped")], self.matrix)
        self.assertEqual(errors, [])

    def test_passing_cases_under_an_unclaimed_cell_are_drift(self):
        feature = "rtmp://, rtsp://, srt://, udp://"
        errors, _ = dashboard.drift([playback_result("Web, desktop", "passed", feature)], self.matrix)
        self.assertEqual(errors, [f"{feature} / Web: every measured case passed but the matrix claims no support"])

    def test_unknown_features_are_drift(self):
        errors, _ = dashboard.drift([playback_result("Linux", "passed", "Carrier pigeon")], self.matrix)
        self.assertEqual(errors, ["results name the unknown feature 'Carrier pigeon'"])

    def test_drift_reads_only_the_latest_commit(self):
        old = playback_result("Linux", "failed", commit=COMMIT_B)
        old["created"] = "2026-12-12T10:00:00Z"
        self.assertEqual(dashboard.drift([old, playback_result("Linux", "passed")], self.matrix)[0], [])
        self.assertEqual(dashboard.drift([], self.matrix)[0], ["no results to compare with the matrix"])

    def test_the_dashboard_shows_sources_by_platform(self):
        model = dashboard.build_model(
            [playback_result("Linux", "failed"), playback_result("macOS", "passed")], self.matrix)
        self.assertEqual(model["features"], {"DASH": {"Linux": "failed", "macOS": "passed"}})
        page = dashboard.render_html(model)
        self.assertIn("<h2>Sources by platform</h2>", page)
        self.assertIn('<tr><td>DASH</td><td class="passed">pass</td><td class="failed">FAIL</td></tr>', page)

    def test_an_empty_feature_is_rejected(self):
        result = playback_result("Linux", "passed")
        result["cases"][0]["feature"] = ""
        with self.assertRaises(results.ResultError):
            results.validate(result, results.platform_names(self.matrix))


class ArchiveTest(unittest.TestCase):
    def test_current_results_replace_a_rerun_of_the_same_commit(self):
        old = make_result("Linux", statuses=(("case.one", "failed"),),
                          environment={"os": "ubuntu", "toolchain": "GCC 15"})
        new = make_result("Linux", statuses=(("case.one", "passed"),),
                          environment={"os": "ubuntu", "toolchain": "GCC 15"})
        kept = dashboard.archive([old], [new], 50)
        self.assertEqual(kept[COMMIT_A][0]["cases"][0]["status"], "passed")

    def test_only_the_newest_commits_are_kept(self):
        commits = [f"{index:x}" * 40 for index in range(1, 5)]
        previous = [make_result(commit=commit, created=f"2026-12-1{index}T10:00:00Z")
                    for index, commit in enumerate(commits[:3])]
        current = [make_result(commit=commits[3], created="2026-12-13T10:00:00Z")]
        kept = dashboard.archive(previous, current, 2)
        self.assertEqual(list(kept), [commits[3], commits[2]])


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
        cases = {case["id"]: case for result in json.loads(collected.read_text(encoding="utf-8"))
                 for case in result["cases"]}
        self.assertEqual(cases["conformance.desktop_playback.frame-numbered-h264-mp4.file"]["feature"],
                         "Progressive MP4 / fMP4")
        self.assertEqual(cases["conformance.dash_playback.dashif-testvector-segmentbase"]["feature"], "DASH")
        self.assertNotIn("feature", cases["conformance.asset.hls-ts"])
        self.assertEqual(dashboard.main(["drift", "--results", str(directory / "in")]), 0)
        failing = json.loads(collected.read_text(encoding="utf-8"))
        for result in failing:
            for case in result["cases"]:
                if case["id"] == "conformance.dash_playback.dashif-testvector-segmentbase":
                    case["status"] = "failed"
        collected.write_text(json.dumps(failing), encoding="utf-8")
        self.assertEqual(dashboard.main(["drift", "--results", str(directory / "in")]), 1)

    def test_archive_carries_history_into_the_dashboard(self):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        dashboard.write_json(directory / "previous" / f"{COMMIT_B}.json",
                             [make_result(commit=COMMIT_B, created="2026-12-12T10:00:00Z")])
        dashboard.write_json(directory / "current" / "macos.json", [make_result()])
        history = directory / "history"
        dashboard.write_json(history / f"{'c' * 40}.json", [make_result(commit="c" * 40)])
        self.assertEqual(dashboard.main([
            "archive", "--results", str(directory / "current"), "--previous", str(directory / "previous"),
            "--output", str(history)]), 0)
        self.assertEqual(sorted(path.name for path in history.iterdir()),
                         [f"{COMMIT_A}.json", f"{COMMIT_B}.json"])
        self.assertEqual(dashboard.main(["build", "--results", str(history), "--output", str(directory / "site")]), 0)
        model = json.loads((directory / "site" / "dashboard.json").read_text(encoding="utf-8"))
        self.assertEqual([row["commit"] for row in model["history"]], [COMMIT_A, COMMIT_B])

    def test_archive_without_previous_history_keeps_the_current_run(self):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        dashboard.write_json(directory / "current" / "macos.json", [make_result()])
        self.assertEqual(dashboard.main([
            "archive", "--results", str(directory / "current"), "--previous", str(directory / "missing"),
            "--output", str(directory / "history")]), 0)
        self.assertTrue((directory / "history" / f"{COMMIT_A}.json").is_file())
        self.assertEqual(dashboard.main([
            "archive", "--results", str(directory / "empty"), "--output", str(directory / "other")]), 1)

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
