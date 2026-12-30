import copy
import json
import re
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import generate
import results


class CompatibilityMatrixTest(unittest.TestCase):
    def setUp(self):
        self.data = generate.load()

    def test_committed_outputs_are_current(self):
        self.assertEqual(generate.main(["--check"]), 0)

    def test_rendering_is_deterministic(self):
        self.assertEqual(generate.render_document(self.data), generate.render_document(self.data))
        self.assertEqual(generate.render_release(self.data), generate.render_release(self.data))

    def test_every_supported_cell_links_to_evidence(self):
        page = generate.render_document(self.data)
        for table in self.data["tables"]:
            url = self.data["evidence"][table["evidence"]]["url"]
            for row in table["rows"]:
                for cell in row[1:]:
                    if generate.SUPPORTED.search(cell):
                        self.assertIn(f"]({url})", page)

    def test_supported_cell_without_row_evidence_fails(self):
        changed = copy.deepcopy(self.data)
        changed["tables"][0]["evidence"] = None
        with self.assertRaisesRegex(generate.MatrixError, "evidence is required"):
            generate.validate(changed)

    def test_unknown_evidence_fails(self):
        changed = copy.deepcopy(self.data)
        changed["tables"][0]["evidence"] = "missing"
        with self.assertRaisesRegex(generate.MatrixError, "unknown evidence"):
            generate.validate(changed)

    def test_tier_rules_cannot_drift_from_adr(self):
        changed = copy.deepcopy(self.data)
        changed["tiers"]["2"] = "Best effort"
        with self.assertRaisesRegex(generate.MatrixError, "match ADR-0039"):
            generate.validate(changed)

    def test_release_input_includes_only_release_tiers(self):
        release = json.loads(generate.render_release(self.data))
        self.assertTrue(all(platform["tier"] in (1, 2) for platform in release["platforms"]))
        self.assertTrue(release["release_tests"])
        self.assertTrue(all(item["evidence"]["url"].startswith("https://")
                            for item in release["release_tests"]))

    def test_column_count_must_match(self):
        changed = copy.deepcopy(self.data)
        changed["tables"][0]["rows"][0].pop()
        with self.assertRaisesRegex(generate.MatrixError, "cell count"):
            generate.validate(changed)


class AndroidEvidenceTest(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        raw = {"schema": 1, "outcome": "passed", "cases": [
            {"name": name, "outcome": "passed"} for name in results.ANDROID_STREAM_CASES
        ]}
        self.report = [results.from_android_report(
            raw, commit="a" * 40, created="2026-12-30T05:11:10Z", run=results.run_record("123", "1"),
            job_id="456", emulator="phone-api28")]

    def load_evidence(self):
        (self.directory / "report.json").write_text(json.dumps(self.report), encoding="utf-8")
        return generate.load_android_evidence(self.directory)

    def test_emulator_evidence_is_attached_only_to_matching_android_cells(self):
        links = self.load_evidence()
        self.assertEqual(set(links), {"Progressive MP4 / fMP4", "HLS (TS, fMP4/CMAF)"})
        document = generate.render_document(generate.load(), android_evidence=links)
        for feature, (link,) in links.items():
            row = next(line for line in document.splitlines() if line.startswith(f"| {feature} |"))
            self.assertIn(link, row.split("|")[4])
            self.assertEqual(document.count(link), 1)
        self.assertIn("reference-device checks for hardware decoding, tunnelling", document)

    def test_skipped_case_provides_no_evidence_for_its_feature(self):
        case = self.report[0]["cases"][0]
        case["status"] = "skipped"
        self.assertNotIn(case["feature"], self.load_evidence())

    def test_incorrect_api_level_job_or_feature_is_rejected(self):
        cases = self.report[0]["cases"]
        environment = self.report[0]["environment"]
        for target, key, value, message in (
            (environment, "os", "API 36", "expected an Android emulator stream report"),
            (cases[0], "evidence", f"{generate.WEB_RUNS}/100/job/200", "expected one emulator test job"),
            (cases[0], "feature", "DASH", "invalid Android playback case"),
        ):
            with self.subTest(key=key), patch.dict(target, {key: value}):
                with self.assertRaisesRegex(generate.MatrixError, message):
                    self.load_evidence()


class WebEvidenceTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)

    def report(self):
        return {
            "schema": 1, "browser": "webkit", "version": "26.0", "platform": "darwin",
            "commit": "abcde" * 8, "runId": "12345", "runAttempt": "2",
            "fixtures": [
                {"source": "/progressive.mp4", "format": "H.264/AAC progressive MP4", "status": "passed"},
                {"source": "/mse/hls-ts.m3u8", "format": "H.264/AAC HLS TS", "status": "passed"},
                {"source": "/mse/hls-fmp4.m3u8", "format": "H.264/AAC HLS fMP4", "status": "failed"},
                {"source": "/mse/dash.mpd", "format": "H.264/AAC DASH", "status": "not-run"},
                {"source": "/mse/matroska.mkv", "format": "H.264/AAC Matroska remuxed to fMP4", "status": "passed"},
            ],
        }

    def write(self, report, filename="webkit.json"):
        (self.directory / filename).write_text(json.dumps(report), encoding="utf-8")

    def test_regenerates_only_matching_web_cells(self):
        self.write(self.report())
        android = self.report()
        android.update(browser="android-chrome", platform="android", version="133.0.6943.141")
        self.write(android, "android-chrome.json")
        with patch.object(generate, "WEB_RESULTS", self.directory), patch.object(
            generate, "AD_RESULTS", self.directory / "ads"
        ), patch.object(
            generate, "APPLE_RESULTS", self.directory / "apple"
        ), patch.object(
            generate, "ANDROID_RESULTS", self.directory / "android"
        ):
            outputs = generate.render()
        original = generate.render_document(generate.load())
        self.assertEqual(outputs[generate.RELEASE], generate.render_release(generate.load()))
        for before, after in zip(original.splitlines(), outputs[generate.DOC].splitlines(), strict=True):
            if before == after:
                continue
            fields = after.split("|")
            prior_fields = before.split("|")
            self.assertIn(fields[1].strip(), ("Progressive MP4 / fMP4", "HLS (TS, fMP4/CMAF)", "Progressive WebM / MKV"))
            self.assertEqual(fields[:3] + fields[4:], prior_fields[:3] + prior_fields[4:])
            self.assertIn("Playwright WebKit on macOS 26.0", fields[3])
            self.assertIn("Chrome on the Android emulator 133.0.6943.141", fields[3])
            self.assertIn("/actions/runs/12345/attempts/2", fields[3])
        page = outputs[generate.DOC]
        self.assertIn("[H.264/AAC progressive MP4,", page)
        self.assertIn("[H.264/AAC HLS TS,", page)
        self.assertIn("[H.264/AAC Matroska remuxed to fMP4,", page)
        self.assertNotIn("[H.264/AAC HLS fMP4,", page)
        self.assertNotIn("[H.264/AAC DASH,", page)

    def test_links_safari_reports_to_the_safari_label(self):
        report = self.report()
        report.update(browser="safari", version="26.1")
        self.write(report, "safari.json")
        links = generate.load_web_evidence(self.directory)
        self.assertEqual(len(links["Progressive MP4 / fMP4"]), 1)
        self.assertIn("Safari on macOS 26.1", links["Progressive MP4 / fMP4"][0])
        self.assertNotIn("Playwright", links["Progressive MP4 / fMP4"][0])

    def test_release_browser_links_only_passed_stamped_fixtures(self):
        report = self.report()
        report.update(browser="firefox-esr", platform="linux", version="153.9.0")
        report["fixtures"].extend(
            {"source": source, "format": format_name, "status": "passed" if source.endswith(".webm") else "unsupported"}
            for source, (format_name, _) in generate.RELEASE_WEB_FIXTURES.items() if source not in generate.WEB_FIXTURES
        )
        self.write(report, "firefox-esr.json")
        links = generate.load_web_evidence(self.directory)
        stamped = [link for link in links["Progressive WebM / MKV"] if "WebCodecs" in link]
        self.assertEqual(len(stamped), 2)
        for link in stamped:
            self.assertIn("via WebCodecs, Firefox ESR on Linux 153.9.0", link)
        converted = results.from_web_report(report, "2026-12-28T00:00:00Z")
        self.assertEqual(converted["platform"], "Web, desktop")
        self.assertNotIn("output_mode", converted["environment"])
        self.assertEqual(sum(case["id"].startswith("web.webcodecs") for case in converted["cases"]), 5)

        av1_mp4 = next(fixture for fixture in report["fixtures"] if fixture["source"] == "/stamped.mp4")
        av1_mp4["unsupportedCodecs"] = ["av01.0.00M.08"]
        self.write(report, "firefox-esr.json")
        links = generate.load_web_evidence(self.directory)
        self.assertTrue(any("unsupported (av01.0.00M.08)" in link for link in links["Progressive MP4 / fMP4"]))
        converted = results.from_web_report(report, "2026-12-28T00:00:00Z")
        skipped = next(case for case in converted["cases"] if case["id"] == "web.webcodecs.stamped.mp4")
        self.assertEqual((skipped["status"], skipped["reason"]), ("skipped", "unsupported (av01.0.00M.08)"))

        for invalid in ([], ["opus"], ["av01.0.00M.08", "av01.0.00M.08"]):
            with self.subTest(invalid=invalid):
                av1_mp4["unsupportedCodecs"] = invalid
                self.write(report, "firefox-esr.json")
                with self.assertRaisesRegex(generate.MatrixError, "invalid unsupported codecs"):
                    generate.load_web_evidence(self.directory)
        av1_mp4.pop("unsupportedCodecs")

        report["fixtures"].pop()
        self.write(report, "firefox-esr.json")
        with self.assertRaisesRegex(generate.MatrixError, "missing fixtures"):
            generate.load_web_evidence(self.directory)

    def test_rejects_safari_on_another_platform(self):
        report = self.report()
        report.update(browser="safari", platform="ios")
        self.write(report, "safari.json")
        with self.assertRaisesRegex(generate.MatrixError, "browser and platform"):
            generate.load_web_evidence(self.directory)

    def test_distinguishes_safari_simulators_and_skips_unsupported_fixtures(self):
        for device in ("iphone", "ipad"):
            report = self.report()
            report.update(browser=f"safari-{device}-simulator", platform="ios-simulator", version="26.4")
            if device == "ipad":
                report["fixtures"][0]["status"] = "unsupported"
            self.write(report, f"{device}.json")
        links = generate.load_web_evidence(self.directory)
        progressive, = links["Progressive MP4 / fMP4"]
        self.assertIn("Safari on the iPhone simulator 26.4", progressive)
        self.assertTrue(any("Safari on the iPad simulator 26.4" in link for link in links["HLS (TS, fMP4/CMAF)"]))

    def test_replacing_a_report_removes_a_previous_pass(self):
        report = self.report()
        self.write(report)
        self.assertTrue(generate.load_web_evidence(self.directory))
        report["version"] = None
        for fixture in report["fixtures"]:
            fixture["status"] = "not-run"
        self.write(report)
        self.assertEqual(generate.load_web_evidence(self.directory), {})

    def test_links_stamped_results_with_observed_paths_and_unsupported_codecs(self):
        report = self.report()
        report.update(browser="safari-iphone-simulator", platform="ios-simulator", version="26.4")
        outcomes = [
            ("passed", "webcodecs", []),
            ("unsupported", None, ["av01.0.00M.08"]),
            ("failed", "webcodecs", []),
            ("passed", "mse", []),
        ]
        for (source, (label, _)), (status, output, codecs) in zip(
                generate.STAMPED_WEB_FIXTURES.items(), outcomes, strict=True):
            report["fixtures"].append({"source": source, "format": label, "status": status,
                                       "outputPath": output, "unsupportedCodecs": codecs})
        self.write(report)
        links = generate.load_web_evidence(self.directory)["Progressive WebM / MKV"]
        self.assertEqual(len(links), 5)
        for outcome in ("WebCodecs", "unsupported (av01.0.00M.08)", "WebCodecs failed", "MSE"):
            with self.subTest(outcome=outcome):
                self.assertTrue(any(f"Safari on the iPhone simulator 26.4, {outcome}]" in link for link in links))

    def test_rejects_stamped_results_without_matching_capability_details(self):
        source, (label, _) = next(iter(generate.STAMPED_WEB_FIXTURES.items()))
        for status, output, codecs in (
                ("passed", None, []),
                ("passed", "unknown", []),
                ("unsupported", None, []),
                ("unsupported", None, ["av01.0.00M.08"]),
                ("unsupported", "mse", ["opus"]),
                ("passed", "mse", ["opus"])):
            with self.subTest(status=status, output=output, codecs=codecs):
                report = self.report()
                report["fixtures"].append({"source": source, "format": label, "status": status,
                                           "outputPath": output, "unsupportedCodecs": codecs})
                self.write(report)
                with self.assertRaisesRegex(generate.MatrixError, "invalid output path or unsupported codecs"):
                    generate.load_web_evidence(self.directory)

    def test_rejects_multiple_reports_for_one_configuration(self):
        self.write(self.report())
        self.write(self.report(), "old-webkit.json")
        with self.assertRaisesRegex(generate.MatrixError, "duplicate result"):
            generate.load_web_evidence(self.directory)

    def test_rejects_malformed_evidence(self):
        fixtures = self.report()["fixtures"]
        cases = [({"schema": True}, "schema 1"),
                 ({"browser": "opera"}, "browser and platform"),
                 ({"platform": "android"}, "browser and platform"),
                 ({"runId": None}, "hosted run"),
                 ({"runAttempt": "2/extra"}, "hosted run"),
                 ({"commit": "abcde"}, "tested commit"),
                 ({"version": None}, "browser version"),
                 ({"version": "26.0|"}, "browser version"),
                 ({"fixtures": fixtures[:1]}, "missing fixtures"),
                 ({"fixtures": fixtures * 2}, "duplicate fixture"),
                 ({"fixtures": [fixtures[0] | {"format": "AV1 progressive MP4"}, *fixtures[1:]]}, "invalid format"),
                 ({"fixtures": [fixtures[0] | {"status": "skipped"}, *fixtures[1:]]}, "invalid format or status")]
        for changes, message in cases:
            with self.subTest(changes=changes):
                self.write(self.report() | changes)
                with self.assertRaisesRegex(generate.MatrixError, message):
                    generate.load_web_evidence(self.directory)


class AppleEvidenceTest(unittest.TestCase):
    def test_links_only_passed_streams_in_the_apple_source_column(self):
        run = results.run_record("12345", "2")
        report = {
            "schema": 1, "suite": "stream", "commit": "abcde" * 8,
            "created": "2026-12-27T07:00:00Z", "run": run, "versions": {},
            "platform": generate.APPLE_PLATFORM,
            "environment": {"device": "iPad mini (A17 Pro)", "os": "26.5"},
            "cases": [
                {"id": "conformance.apple_playback.mp4", "status": "passed",
                 "feature": "Progressive MP4 / fMP4", "evidence": run["url"]},
                {"id": "conformance.apple_playback.hls", "status": "failed",
                 "feature": "HLS (TS, fMP4/CMAF)", "evidence": run["url"]},
                {"id": "conformance.apple_playback.dash", "status": "unavailable",
                 "feature": "DASH", "evidence": run["url"]},
            ],
        }
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            (directory / "ipad.json").write_text(json.dumps(report), encoding="utf-8")
            report["environment"]["device"] = "Apple TV 4K (3rd generation)"
            (directory / "apple-tv.json").write_text(json.dumps(report), encoding="utf-8")
            apple_evidence = generate.load_apple_evidence(directory)
        self.assertEqual(apple_evidence, {
            "Progressive MP4 / fMP4": [
                f"[Apple TV 4K (3rd generation) simulator 26.5, 1 passed]({run['url']})",
                f"[iPad mini (A17 Pro) simulator 26.5, 1 passed]({run['url']})",
            ],
        })
        data = generate.load()
        original = generate.render_document(data).splitlines()
        rendered = generate.render_document(data, apple_evidence=apple_evidence).splitlines()
        changes = [(before, after) for before, after in zip(original, rendered, strict=True) if before != after]
        self.assertEqual(len(changes), 1)
        before, after = changes[0]
        self.assertEqual(before.split("|")[:-2], after.split("|")[:-2])
        for link in apple_evidence["Progressive MP4 / fMP4"]:
            self.assertIn(link, after.split("|")[-2])

    def test_apple_codec_links_require_passing_fixture_tests_from_one_simulator(self):
        run = results.run_record("12345", "2")
        url = f"{generate.WEB_RUNS}/12345/job/6789"
        report = {
            "schema": 1, "suite": "port", "commit": "a" * 40, "created": "2026-12-27T07:00:00Z",
            "platform": generate.APPLE_PLATFORM, "versions": {}, "run": run,
            "environment": {"os": "26.5", "device": "Apple TV 4K", "output_mode": "simulator"},
            "cases": [],
        }
        for _, cases in results.APPLE_CODEC_CASES.values():
            for name in sorted(cases):
                self.assertEqual(results.suite_for(name), "port")
                status = "skipped" if "main10" in name else "passed"
                report["cases"].append({"id": name, "status": status, "evidence": url})
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        path = directory / "port.json"
        path.write_text(json.dumps(report), encoding="utf-8")
        links = generate.load_apple_evidence(directory)
        self.assertEqual(set(links), {"H.264 / AVC", "AAC", "AC-3 / E-AC-3", "FLAC, MP3"})
        document = generate.render_document(generate.load(), apple_evidence=links)
        matching = [line.split("|") for line in document.splitlines() if url in line]
        self.assertEqual({row[1].strip() for row in matching}, set(links))
        for row in matching:
            self.assertNotIn(url, "|".join(row[:-2]))
            self.assertIn("Apple TV 4K simulator 26.5", row[-2])
        self.assertIn("MP3 (MPEG-1, 2, and 2.5)", links["FLAC, MP3"][0])
        self.assertIn("AC-3 and E-AC-3 stereo", links["AC-3 / E-AC-3"][0])
        surround_case = next(case for case in report["cases"] if ".Eac3Samples" in case["id"])
        surround_case["status"] = "failed"
        path.write_text(json.dumps(report), encoding="utf-8")
        self.assertNotIn("AC-3 / E-AC-3", generate.load_apple_evidence(directory))
        report["cases"][0]["evidence"] = f"{generate.WEB_RUNS}/12345/job/6790"
        path.write_text(json.dumps(report), encoding="utf-8")
        with self.assertRaisesRegex(generate.MatrixError, "one port test job"):
            generate.load_apple_evidence(directory)
        report["environment"].pop("output_mode")
        path.write_text(json.dumps(report), encoding="utf-8")
        with self.assertRaisesRegex(generate.MatrixError, "simulator port report"):
            generate.load_apple_evidence(directory)


class AdEvidenceTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)

    def report(self, browser="webkit", profiles=("desktop", "iphone")):
        return {"schema": 1, "browser": browser, "version": "26.5", "platform": "linux", "commit": "a" * 40,
                "runId": "12", "runAttempt": "2",
                "results": [{"profile": profile, "scenario": scenario, "status": "passed"}
                            for profile in profiles
                            for scenario in generate.ad_scenarios(profile, sorted(generate.AD_SCENARIOS))]}

    def write(self, report, name="webkit.json"):
        (self.directory / name).write_text(json.dumps(report), encoding="utf-8")

    def fail(self, report, profile, scenario):
        for result in report["results"]:
            if (result["profile"], result["scenario"]) == (profile, scenario):
                result["status"] = "failed"

    def test_passing_profiles_become_web_evidence_for_both_ad_rows(self):
        self.write(self.report())
        links = generate.load_ad_evidence(self.directory)
        url = f"{generate.WEB_RUNS}/12/attempts/2"
        expected = [f"[Playwright WebKit 26.5 on Linux, {profile}]({url})"
                    for profile in ("desktop viewport", "iPhone emulation")]
        self.assertEqual(links, {row: sorted(expected) for row in generate.AD_ROWS})

    def test_a_failed_scenario_withholds_only_its_own_row_and_profile(self):
        report = self.report()
        self.fail(report, "iphone", "fullscreen")
        self.write(report)
        links = generate.load_ad_evidence(self.directory)
        self.assertEqual(len(links["Client-side VAST 4 / VMAP"]), 2)
        self.assertEqual(len(links["Styled fullscreen during ads"]), 1)
        self.assertIn("desktop viewport", links["Styled fullscreen during ads"][0])

    def test_a_failed_canary_withholds_every_row_of_its_profile(self):
        report = self.report(profiles=("desktop",))
        self.fail(report, "desktop", "canary")
        self.write(report)
        self.assertEqual(generate.load_ad_evidence(self.directory), {})

    def window_report(self, platform="linux"):
        return self.report("desktop-window", ("window",)) | {"version": None, "platform": platform}

    def test_desktop_window_reports_link_the_desktop_cells_only(self):
        self.write(self.window_report(), "desktop-window-linux.json")
        self.write(self.window_report("darwin"), "desktop-window-darwin.json")
        links = generate.load_ad_evidence(self.directory, "Desktop")
        url = f"{generate.WEB_RUNS}/12/attempts/2"
        expected = [f"[Lux desktop window on {platform}]({url})" for platform in ("Linux", "macOS")]
        self.assertEqual(links, {row: expected for row in generate.AD_ROWS})
        self.assertEqual(generate.load_ad_evidence(self.directory), {})
        page = generate.render_document(generate.load(), None, None, links)
        row = next(line for line in page.splitlines() if line.startswith("| Styled fullscreen during ads"))
        self.assertIn("Lux desktop window on macOS", row.split(" | ")[1])
        self.assertNotIn("Lux desktop window", row.split(" | ")[2])

    def test_a_desktop_window_without_vmap_breaks_claims_only_fullscreen(self):
        report = self.window_report()
        for result in report["results"]:
            if result["scenario"] == "breaks":
                result["status"] = "not-run"
        self.write(report, "desktop-window-linux.json")
        self.assertEqual(list(generate.load_ad_evidence(self.directory, "Desktop")),
                         ["Styled fullscreen during ads"])

    def test_rejects_browser_profiles_and_versions_on_a_desktop_window_report(self):
        cases = [
            (self.report("desktop-window", ("desktop",)) | {"version": None}, "invalid or duplicate result"),
            (self.report("webkit", ("window",)), "invalid or duplicate result"),
            (self.window_report() | {"version": "1.0"}, "no browser version"),
        ]
        for report, message in cases:
            with self.subTest(message=message):
                self.write(report)
                with self.assertRaisesRegex(generate.MatrixError, message):
                    generate.load_ad_evidence(self.directory)

    def test_a_missing_directory_adds_no_evidence(self):
        self.assertEqual(generate.load_ad_evidence(self.directory / "absent"), {})

    def test_the_web_ads_cells_carry_the_links(self):
        self.write(self.report())
        page = generate.render_document(generate.load(), None, generate.load_ad_evidence(self.directory))
        row = next(line for line in page.splitlines() if line.startswith("| Client-side VAST 4 / VMAP"))
        self.assertIn("iPhone emulation", row.split(" | ")[2])
        self.assertNotIn("iPhone emulation", row.split(" | ")[1])

    def test_the_scenarios_match_the_browser_matrix(self):
        source = (generate.ROOT / "tools/site/scripts/ad-matrix.mjs").read_text(encoding="utf-8")
        self.assertEqual(set(re.findall(r'\{ id: "([a-z-]+)"', source)), generate.AD_SCENARIOS)

    def test_rejects_multiple_reports_for_one_browser(self):
        self.write(self.report())
        self.write(self.report(), "old-webkit.json")
        with self.assertRaisesRegex(generate.MatrixError, "duplicate result"):
            generate.load_ad_evidence(self.directory)

    def test_rejects_malformed_evidence(self):
        results = self.report()["results"]
        cases = [({"schema": True}, "schema 1"),
                 ({"browser": "safari"}, "browser and platform"),
                 ({"platform": "android"}, "browser and platform"),
                 ({"commit": None}, "tested commit"),
                 ({"runId": None}, "hosted run"),
                 ({"version": None}, "browser version"),
                 ({"results": []}, "results array"),
                 ({"results": results[1:]}, "is missing"),
                 ({"results": results * 2}, "duplicate result"),
                 ({"results": [results[0] | {"status": "skipped"}]}, "invalid or duplicate"),
                 ({"results": [results[0] | {"profile": "television"}]}, "invalid or duplicate")]
        for changes, message in cases:
            with self.subTest(changes=list(changes)):
                self.write(self.report() | changes)
                with self.assertRaisesRegex(generate.MatrixError, message):
                    generate.load_ad_evidence(self.directory)


if __name__ == "__main__":
    unittest.main()
