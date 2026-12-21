import json
import os
import pathlib
import stat
import tempfile
import tracemalloc
import unittest

import fuzz_batch
import fuzz_issues

INVENTORY = {
    "modules": [
        {"name": "HLS", "sources": ["umbra/manifest/hls_parser.cc",
                                    "umbra/manifest/hls_live.cc"],
         "targets": ["hls_playlist_fuzzer", "hls_attribute_list_fuzzer"]},
        {"name": "MP4", "sources": ["umbra/demux/mp4_*.cc"],
         "targets": ["mp4_demuxer_fuzzer"]},
    ]
}
TARGETS = {name: {} for name in ("hls_playlist_fuzzer",
                                 "hls_attribute_list_fuzzer",
                                 "mp4_demuxer_fuzzer", "scenario_fuzzer")}


class SelectTargetsTest(unittest.TestCase):
    def test_batch_runs_every_target(self):
        self.assertEqual(fuzz_batch.select_targets(INVENTORY, TARGETS, None),
                         sorted(TARGETS))

    def test_a_source_change_selects_its_module_targets(self):
        selected = fuzz_batch.select_targets(
            INVENTORY, TARGETS, ["umbra/demux/mp4_box.cc"])
        self.assertEqual(selected, ["mp4_demuxer_fuzzer"])

    def test_a_header_beside_a_module_source_selects_the_module(self):
        selected = fuzz_batch.select_targets(
            INVENTORY, TARGETS, ["umbra/manifest/hls_parser.h"])
        self.assertEqual(selected, ["hls_attribute_list_fuzzer",
                                    "hls_playlist_fuzzer"])

    def test_a_target_directory_change_selects_that_target(self):
        selected = fuzz_batch.select_targets(
            INVENTORY, TARGETS,
            ["test/fuzz/scenario_fuzzer/corpus/seed", "README.md"])
        self.assertEqual(selected, ["scenario_fuzzer"])

    def test_harness_changes_select_everything(self):
        for path in ("cmake/LuxFuzz.cmake", "test/fuzz/CMakeLists.txt"):
            with self.subTest(path=path):
                self.assertEqual(
                    fuzz_batch.select_targets(INVENTORY, TARGETS, [path]),
                    sorted(TARGETS))

    def test_the_shared_demux_harness_selects_everything(self):
        self.assertEqual(
            fuzz_batch.select_targets(
                INVENTORY, TARGETS, ["test/fuzz/demux_fuzz_support.h"]),
            sorted(TARGETS))

    def test_a_header_in_an_include_directory_selects_everything(self):
        selected = fuzz_batch.select_targets(
            INVENTORY, TARGETS,
            ["umbra/base/internal_include/umbra/base/byte_reader.h"])
        self.assertEqual(selected, sorted(TARGETS))

    def test_unrelated_changes_select_nothing(self):
        self.assertEqual(
            fuzz_batch.select_targets(INVENTORY, TARGETS, ["docs/index.md"]),
            [])

    def test_targets_missing_from_the_build_are_dropped(self):
        selected = fuzz_batch.select_targets(
            INVENTORY, {"mp4_demuxer_fuzzer": {}},
            ["umbra/manifest/hls_parser.cc", "umbra/demux/mp4_box.cc"])
        self.assertEqual(selected, ["mp4_demuxer_fuzzer"])


class DiscoveryTest(unittest.TestCase):
    def test_smoke_tests_give_executables_corpora_and_dictionaries(self):
        ctest = {"tests": [
            {"name": "fuzz_smoke.a_fuzzer", "command": [
                "python3", "run.py", "--name", "a_fuzzer", "--executable",
                "/b/a_fuzzer", "--corpus", "/s/one", "--corpus", "/s/two",
                "--dict", "/s/a.dict", "--runs", "5"]},
            {"name": "fuzz_smoke.b_fuzzer", "command": [
                "python3", "run.py", "--name", "b_fuzzer", "--executable",
                "/b/b_fuzzer", "--corpus", "/s/three"]},
            {"name": "fuzz_replay.c_fuzzer", "command": ["/b/c_replay"]},
        ]}
        self.assertEqual(fuzz_batch.smoke_targets(ctest), {
            "a_fuzzer": {"executable": "/b/a_fuzzer",
                         "corpus": ["/s/one", "/s/two"],
                         "dict": "/s/a.dict"},
            "b_fuzzer": {"executable": "/b/b_fuzzer",
                         "corpus": ["/s/three"], "dict": None},
        })

    def test_budget_comes_from_the_cmake_cache(self):
        with tempfile.TemporaryDirectory() as temp:
            build = pathlib.Path(temp)
            (build / "CMakeCache.txt").write_text(
                "LUX_FUZZ_RSS_LIMIT_MB:STRING=2048\n"
                "LUX_FUZZ_TIMEOUT:STRING=25\n"
                "LUX_FUZZ_RUNS:STRING=1000\n", encoding="utf-8")
            self.assertEqual(fuzz_batch.fuzz_budget(build), (2048, 25))


class CommandTest(unittest.TestCase):
    def test_the_store_comes_first_and_seeds_follow(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            command = fuzz_batch.libfuzzer_command(
                {"executable": str(root / "fuzzer"),
                 "dict": str(root / "a.dict"), "corpus": []},
                root / "store", [root / "seed"], root / "reports",
                (2048, 25, 600))
        self.assertIn("-max_total_time=600", command)
        self.assertIn("-rss_limit_mb=2048", command)
        self.assertIn("-timeout=25", command)
        self.assertTrue(any(item.startswith("-dict=") for item in command))
        self.assertTrue(command[-2].endswith("store"))
        self.assertTrue(command[-1].endswith("seed"))

    def test_no_dictionary_adds_no_flag(self):
        command = fuzz_batch.libfuzzer_command(
            {"executable": "f", "dict": None, "corpus": []},
            pathlib.Path("store"), [], pathlib.Path("reports"),
            (1024, 10, 5))
        self.assertFalse(any(item.startswith("-dict=") for item in command))


class FakeFuzzerTest(unittest.TestCase):
    def fuzzer(self, root, body):
        path = root / "fuzzer"
        path.write_text("#!/bin/sh\n" + body, encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IEXEC)
        return path

    def arguments(self, root, prune=False):
        return fuzz_batch.parse_arguments(
            ["--build-dir", str(root), "--store", str(root / "store"),
             "--report-dir", str(root / "reports"), "--seconds", "3"]
            + (["--prune"] if prune else []))

    def test_a_crash_artifact_becomes_a_finding_with_a_checksum(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            executable = self.fuzzer(root, (
                'for argument in "$@"; do\n'
                '  case "$argument" in -artifact_prefix=*)\n'
                '    prefix="${argument#-artifact_prefix=}";;\n'
                '  esac\n'
                'done\n'
                'printf boom > "${prefix}crash-1234"\n'
                'echo "ERROR: AddressSanitizer: heap-use-after-free"\n'
                'exit 77\n'))
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            result = fuzz_batch.run_target(
                "demo_fuzzer", spec, self.arguments(root), (1024, 10))
            self.assertEqual(result["finding"], "crash")
            self.assertEqual(len(result["reproducers"]), 1)
            self.assertEqual(result["reproducers"][0]["file"], "crash-1234")
            self.assertEqual(len(result["reproducers"][0]["sha256"]), 64)
            findings = fuzz_batch.collect_findings(
                [result], root / "reports")
            self.assertEqual(findings[0]["target"], "demo_fuzzer")
            self.assertTrue((root / "reports/findings/demo_fuzzer/crash-1234")
                            .is_file())

    def test_a_silent_nonzero_exit_is_still_a_finding(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            executable = self.fuzzer(root, "exit 3\n")
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            result = fuzz_batch.run_target(
                "demo_fuzzer", spec, self.arguments(root), (1024, 10))
            self.assertEqual(result["finding"], "crash")
            self.assertEqual(result["reproducers"], [])

    def test_a_clean_run_keeps_the_grown_corpus(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            executable = self.fuzzer(root, (
                'for argument in "$@"; do last="$argument"; done\n'
                'for argument in "$@"; do\n'
                '  case "$argument" in -*) ;; *) store="$argument"; break;;\n'
                '  esac\n'
                'done\n'
                'echo grown > "$store/new-input"\n'
                'echo "stat::number_of_executed_units: 42"\n'
                'exit 0\n'))
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            result = fuzz_batch.run_target(
                "demo_fuzzer", spec, self.arguments(root), (1024, 10))
            self.assertIsNone(result["finding"])
            self.assertEqual(result["stats"]["number_of_executed_units"], 42)
            self.assertEqual(result["corpus_files"], 1)
            self.assertEqual(fuzz_batch.collect_findings(
                [result], root / "reports"), [])

    def test_a_crash_while_pruning_is_a_finding_and_keeps_the_corpus(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            executable = self.fuzzer(root, (
                'for argument in "$@"; do\n'
                '  case "$argument" in\n'
                '    -artifact_prefix=*) prefix="${argument#-artifact_prefix=}";;\n'
                '    -merge=1) merging=1;;\n'
                '  esac\n'
                'done\n'
                'if [ -n "$merging" ]; then\n'
                '  printf boom > "${prefix}crash-merge"\n'
                '  echo "ERROR: AddressSanitizer: heap-use-after-free"\n'
                '  exit 0\n'
                'fi\n'
                'for argument in "$@"; do\n'
                '  case "$argument" in -*) ;; *) store="$argument"; break;;\n'
                '  esac\n'
                'done\n'
                'echo grown > "$store/new-input"\n'
                'exit 0\n'))
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            result = fuzz_batch.run_target(
                "demo_fuzzer", spec, self.arguments(root, prune=True),
                (1024, 10))
            self.assertEqual(result["finding"], "crash")
            self.assertEqual(result["stage"], "prune")
            self.assertFalse(result["pruned"])
            self.assertEqual(
                [item["file"] for item in result["reproducers"]],
                ["crash-merge"])
            self.assertTrue(
                (root / "store" / "demo_fuzzer" / "new-input").is_file())
            findings = fuzz_batch.collect_findings(
                [result], root / "reports")
            self.assertEqual(findings[0]["stage"], "prune")

    def test_a_long_log_is_not_held_in_memory_when_pruning_starts(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            marker = root / "merge-started"
            executable = self.fuzzer(root, (
                'for argument in "$@"; do\n'
                '  case "$argument" in -merge=1) merging=1;; esac\n'
                'done\n'
                f'if [ -n "$merging" ]; then : > "{marker}"; exit 0; fi\n'
                'line="[h264 @ 0x7f] concealing 99 DC, 99 AC, 99 MV errors\\n"\n'
                'block=""\n'
                'for index in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do\n'
                '  block="$block$line$line$line$line"\n'
                'done\n'
                'for index in 1 2 3 4 5 6 7 8; do\n'
                '  block="$block$block"\n'
                'done\n'
                'for index in 1 2 3 4 5 6 7 8 9 10; do\n'
                '  printf "$block"\n'
                'done\n'
                'echo "stat::number_of_executed_units: 9"\n'
                'exit 0\n'))
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            tracemalloc.start()
            try:
                result = fuzz_batch.run_target(
                    "demo_fuzzer", spec, self.arguments(root, prune=True),
                    (1024, 10))
                peak = tracemalloc.get_traced_memory()[1]
            finally:
                tracemalloc.stop()
            log = root / "reports/targets/demo_fuzzer/libfuzzer.log"
            self.assertTrue(marker.is_file())
            self.assertIsNone(result["finding"])
            self.assertEqual(result["stage"], "fuzz")
            self.assertEqual(result["stats"]["number_of_executed_units"], 9)
            self.assertGreater(log.stat().st_size, 8_000_000)
            self.assertLess(peak, 1_000_000)

    def test_a_clean_prune_replaces_the_corpus(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            executable = self.fuzzer(root, (
                'for argument in "$@"; do\n'
                '  case "$argument" in -merge=1) merging=1;; esac\n'
                'done\n'
                'for argument in "$@"; do\n'
                '  case "$argument" in -*) ;; *) first="$argument"; break;;\n'
                '  esac\n'
                'done\n'
                'if [ -n "$merging" ]; then echo kept > "$first/kept"; '
                'else echo grown > "$first/new-input"; fi\n'
                'exit 0\n'))
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            result = fuzz_batch.run_target(
                "demo_fuzzer", spec, self.arguments(root, prune=True),
                (1024, 10))
            self.assertIsNone(result["finding"])
            self.assertTrue(result["pruned"])
            self.assertEqual(
                sorted(path.name for path in
                       (root / "store" / "demo_fuzzer").iterdir()), ["kept"])

    def test_a_relative_report_directory_gives_an_absolute_profile_path(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp).resolve()
            executable = self.fuzzer(root, (
                'for argument in "$@"; do\n'
                '  case "$argument" in -*) ;; *) store="$argument"; break;;\n'
                '  esac\n'
                'done\n'
                'echo "$LLVM_PROFILE_FILE" > "$store/profile"\n'
                'exit 0\n'))
            spec = {"executable": str(executable), "corpus": [], "dict": None}
            arguments = fuzz_batch.parse_arguments(
                ["--build-dir", str(root), "--store", str(root / "store"),
                 "--report-dir", "reports", "--seconds", "3"])
            previous = pathlib.Path.cwd()
            os.chdir(root)
            try:
                fuzz_batch.run_target(
                    "demo_fuzzer", spec, arguments, (1024, 10))
            finally:
                os.chdir(previous)
            recorded = (root / "store" / "demo_fuzzer" / "profile").read_text(
                encoding="utf-8").strip()
            self.assertTrue(pathlib.Path(recorded).is_absolute(), recorded)
            self.assertTrue(recorded.startswith(str(root / "reports")))


class CoverageTest(unittest.TestCase):
    def test_modules_aggregate_their_files(self):
        export = {"data": [{"files": [
            {"filename": "/repo/umbra/manifest/hls_parser.cc",
             "summary": {"lines": {"count": 100, "covered": 80}}},
            {"filename": "/repo/umbra/manifest/hls_live.cc",
             "summary": {"lines": {"count": 50, "covered": 0}}},
            {"filename": "/repo/umbra/demux/mp4_box.cc",
             "summary": {"lines": {"count": 10, "covered": 10}}},
        ]}]}
        rows = fuzz_batch.module_coverage(
            export, INVENTORY, pathlib.PurePath("/repo"))
        self.assertEqual(rows[0], {"module": "HLS", "targets": 2, "files": 2,
                                   "reached": 1, "covered": 80, "lines": 150})
        self.assertEqual(rows[1]["reached"], 1)
        table = fuzz_batch.coverage_table(rows)
        self.assertIn("| HLS | 2 | 1 of 2 | 53.3% |", table)
        self.assertIn("| MP4 | 1 | 1 of 1 | 100.0% |", table)

    def test_relative_segments_in_coverage_paths_are_normalised(self):
        export = {"data": [{"files": [
            {"filename": "/repo/umbra/demux/fuzz/../mp4_box.cc",
             "summary": {"lines": {"count": 10, "covered": 4}}},
        ]}]}
        rows = fuzz_batch.module_coverage(
            export, INVENTORY, pathlib.PurePath("/repo"))
        self.assertEqual(rows[1]["files"], 1)

    def test_unfuzzed_modules_fail_unless_they_are_known_gaps(self):
        inventory = {"modules": [
            dict(INVENTORY["modules"][0]),
            dict(INVENTORY["modules"][1]),
            {"name": "Fonts", "sources": ["antumbra/font.cc"],
             "targets": ["font_fuzzer"],
             "fuzz_build_gap": "Needs FreeType."},
            {"name": "Scenario", "sources": ["antumbra/scenario.cc"],
             "targets": ["scenario_fuzzer"]},
        ]}
        rows = [
            {"module": "HLS", "lines": 150, "reached": 1},
            {"module": "MP4", "lines": 10, "reached": 0},
            {"module": "Fonts", "lines": 0, "reached": 0},
            {"module": "Scenario", "lines": 0, "reached": 0},
        ]
        problems, gaps = fuzz_batch.unfuzzed_modules(
            rows, inventory, set(TARGETS))
        self.assertEqual(problems, [
            "- MP4: no run reached its sources.",
            "- Scenario: no fuzz target links its sources.",
        ])
        self.assertEqual(gaps, [
            "- Fonts: none of its fuzz targets is in this build. "
            "Needs FreeType."])
        report = fuzz_batch.module_report(problems, gaps)
        self.assertIn("### Parser modules that this run did not fuzz", report)
        self.assertIn("### Known gaps in the fuzz build", report)

    def test_a_module_whose_targets_are_missing_is_not_fuzzed(self):
        problems, gaps = fuzz_batch.unfuzzed_modules(
            [{"module": "HLS", "lines": 0, "reached": 0}],
            {"modules": [INVENTORY["modules"][0]]}, {"mp4_demuxer_fuzzer"})
        self.assertEqual(problems,
                         ["- HLS: none of its fuzz targets is in this build."])
        self.assertEqual(gaps, [])

    def test_a_module_with_no_linked_file_is_reported(self):
        rows = fuzz_batch.module_coverage(
            {"data": [{"files": []}]}, INVENTORY, pathlib.PurePath("/repo"))
        self.assertIn("not linked", fuzz_batch.coverage_table(rows))


class IssueTest(unittest.TestCase):
    FINDING = {"target": "ts_psi_fuzzer", "kind": "crash",
               "reproducers": [{"file": "crash-abc", "sha256": "f" * 64}]}

    def runner(self, existing):
        calls = []

        class Done:
            def __init__(self, stdout=""):
                self.stdout = stdout

        def run(arguments, check=True):
            calls.append(arguments)
            if arguments[:2] == ["issue", "list"]:
                return Done(json.dumps([
                    {"number": index + 1, "title": title, "body": body}
                    for index, (title, body) in enumerate(existing)]))
            return Done()

        return run, calls

    def test_the_body_names_the_target_and_checksum_only(self):
        body = fuzz_issues.issue_body(self.FINDING, "https://example/run/1")
        self.assertIn("`ts_psi_fuzzer`", body)
        self.assertIn("f" * 64, body)
        self.assertIn("https://example/run/1", body)
        self.assertIn("SECURITY.md", body)
        self.assertNotIn("AddressSanitizer", body)

    def test_a_new_finding_opens_a_labelled_issue(self):
        run, calls = self.runner([])
        created = fuzz_issues.file_issues(
            [self.FINDING], "owner/repo", "https://example/run/1", run)
        self.assertEqual(created, ["Fuzz finding: crash in ts_psi_fuzzer"])
        create = [call for call in calls if call[:2] == ["issue", "create"]]
        self.assertEqual(len(create), 1)
        self.assertIn("fuzz-crash", create[0])

    def test_a_finding_with_an_open_issue_is_not_repeated(self):
        body = fuzz_issues.issue_body(self.FINDING, "https://example/run/0")
        run, calls = self.runner(
            [("Fuzz finding: crash in ts_psi_fuzzer", body)])
        created = fuzz_issues.file_issues(
            [self.FINDING], "owner/repo", "https://example/run/1", run)
        self.assertEqual(created, [])
        self.assertFalse([call for call in calls
                          if call[:2] in (["issue", "create"],
                                          ["issue", "comment"])])

    def test_an_unseen_checksum_is_added_to_the_open_issue(self):
        body = fuzz_issues.issue_body(self.FINDING, "https://example/run/0")
        run, calls = self.runner(
            [("Fuzz finding: crash in ts_psi_fuzzer", body)])
        second = {**self.FINDING, "reproducers": [
            {"file": "crash-2", "sha256": "a" * 64}]}
        created = fuzz_issues.file_issues(
            [second], "owner/repo", "https://example/run/1", run)
        self.assertEqual(created, [])
        comment = [call for call in calls if call[:2] == ["issue", "comment"]]
        self.assertEqual(len(comment), 1)
        self.assertEqual(comment[0][2], "1")
        self.assertIn("a" * 64, comment[0][-1])
        self.assertIn("https://example/run/1", comment[0][-1])
        self.assertFalse([call for call in calls
                          if call[:2] == ["issue", "create"]])


if __name__ == "__main__":
    unittest.main()
