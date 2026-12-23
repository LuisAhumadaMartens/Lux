import contextlib
import io
import pathlib
import unittest
from unittest import mock

import check_fuzz_inventory

ROOT = pathlib.Path(__file__).resolve().parents[2]

SCAN = {
    "roots": ["umbra/demux"],
    "name_pattern": "parser|reader",
    "excluded_pattern": "_test\\.cc$",
}

FILES = [
    "umbra/manifest/hls_parser.cc",
    "umbra/manifest/hls_parser_test.cc",
    "umbra/demux/mp4_box.cc",
    "umbra/base/lock.cc",
]

EXEMPT_BOX = {"sources": ["umbra/demux/mp4_box.cc"], "reason": "Not a parser."}


def inventory(modules=None, exemptions=None):
    return {
        "scan": SCAN,
        "modules": modules if modules is not None else [{
            "name": "HLS",
            "sources": ["umbra/manifest/hls_parser.cc"],
            "targets": ["hls_playlist_fuzzer"],
        }],
        "exemptions": exemptions or [],
    }


class CheckFuzzInventoryTest(unittest.TestCase):
    def run_check(self, inv, files=FILES, targets=("hls_playlist_fuzzer",),
                  documented=("hls_playlist_fuzzer",)):
        return check_fuzz_inventory.check(inv, files, list(targets),
                                          list(documented))

    def test_registration_names_are_collected_once(self):
        text = ("lux_add_fuzz_target(\n  NAME a_fuzzer\n  SOURCES a.cc)\n"
                "lux_add_fuzz_target(\n  NAME b_fuzzer\n  SOURCES b.cc)\n"
                "  NAME a_fuzzer\n  NAME not_a_target\n")
        self.assertEqual(check_fuzz_inventory.registered_targets(text),
                         ["a_fuzzer", "b_fuzzer"])

    def test_readme_rows_are_collected(self):
        text = ("| Target | x |\n|---|---|\n| `a_fuzzer` | y |\n"
                "| `b_fuzzer` | z |\n")
        self.assertEqual(check_fuzz_inventory.documented_targets(text),
                         ["a_fuzzer", "b_fuzzer"])

    def test_unlisted_directory_source_is_reported(self):
        problems = self.run_check(inventory())
        self.assertEqual(len(problems), 1)
        self.assertIn("umbra/demux/mp4_box.cc", problems[0])

    def test_unlisted_source_with_a_parser_name_is_reported(self):
        files = FILES + ["umbra/ads/scte35_parser.cc"]
        problems = self.run_check(inventory(exemptions=[EXEMPT_BOX]), files)
        self.assertEqual(len(problems), 1)
        self.assertIn("scte35_parser.cc", problems[0])

    def test_tests_and_other_files_are_not_candidates(self):
        files = FILES + ["umbra/demux/mp4_reader_test.cc", "docs/a_parser.cc",
                         "umbra/demux/notes.md"]
        problems = self.run_check(inventory(exemptions=[EXEMPT_BOX]), files)
        self.assertEqual(problems, [])

    def test_globs_cover_several_sources(self):
        inv = inventory(modules=[
            {"name": "HLS", "sources": ["umbra/manifest/hls_*.cc"],
             "targets": ["hls_playlist_fuzzer"]},
            {"name": "MP4", "sources": ["umbra/demux/*.cc"],
             "targets": ["hls_playlist_fuzzer"]},
        ])
        self.assertEqual(self.run_check(inv), [])

    def test_unregistered_target_is_reported(self):
        inv = inventory(modules=[
            {"name": "HLS", "sources": ["umbra/manifest/hls_parser.cc",
                                        "umbra/demux/mp4_box.cc"],
             "targets": ["hls_playlist_fuzzer", "missing_fuzzer"]}])
        problems = self.run_check(inv)
        self.assertEqual(len(problems), 1)
        self.assertIn("missing_fuzzer", problems[0])

    def test_module_without_targets_is_reported(self):
        inv = inventory(modules=[
            {"name": "HLS", "sources": ["umbra/manifest/hls_parser.cc",
                                        "umbra/demux/mp4_box.cc"],
             "targets": []}])
        problems = self.run_check(inv, targets=(), documented=())
        self.assertEqual(len(problems), 1)
        self.assertIn("lists no fuzz target", problems[0])

    def test_stale_source_pattern_is_reported(self):
        inv = inventory(modules=[
            {"name": "HLS", "sources": ["umbra/manifest/hls_parser.cc",
                                        "umbra/demux/mp4_box.cc",
                                        "umbra/manifest/gone.cc"],
             "targets": ["hls_playlist_fuzzer"]}])
        problems = self.run_check(inv)
        self.assertEqual(len(problems), 1)
        self.assertIn("gone.cc", problems[0])

    def test_exemption_needs_a_reason_and_a_file(self):
        inv = inventory(exemptions=[
            {"sources": ["umbra/demux/mp4_box.cc"], "reason": "  "},
            {"sources": ["umbra/demux/gone.cc"], "reason": "Stale."}])
        problems = self.run_check(inv)
        self.assertEqual(len(problems), 2)
        self.assertTrue(any("needs a reason" in p for p in problems))
        self.assertTrue(any("gone.cc" in p for p in problems))

    def test_orphan_and_undocumented_targets_are_reported(self):
        problems = self.run_check(
            inventory(exemptions=[EXEMPT_BOX]),
            targets=("hls_playlist_fuzzer", "orphan_fuzzer"),
            documented=("hls_playlist_fuzzer", "stale_fuzzer"))
        self.assertEqual(len(problems), 3)
        self.assertTrue(any("orphan_fuzzer is registered" in p
                            for p in problems))
        self.assertTrue(any("orphan_fuzzer has no row" in p
                            for p in problems))
        self.assertTrue(any("stale_fuzzer, which is not registered" in p
                            for p in problems))

    def test_an_empty_fuzz_build_gap_is_reported(self):
        inv = inventory()
        inv["modules"][0]["fuzz_build_gap"] = " "
        problems = self.run_check(inv, files=["umbra/manifest/hls_parser.cc"])
        self.assertEqual(problems, ["module 'HLS' has an empty fuzz_build_gap"])

    def test_corpus_directories_are_collected_from_each_call(self):
        text = ("lux_add_fuzz_target(\n  NAME a_fuzzer\n  SOURCES a.cc\n"
                "  CORPUS a_fuzzer/corpus a_fuzzer/regressions/\n"
                "  LIBRARIES x)\n"
                "lux_add_fuzz_target(\n  NAME b_fuzzer\n"
                "  CORPUS b_fuzzer/corpus\n  DICT b.dict)\n")
        self.assertEqual(check_fuzz_inventory.replayed_corpora(text),
                         {"a_fuzzer/corpus", "a_fuzzer/regressions",
                          "b_fuzzer/corpus"})

    def test_a_regressions_directory_outside_every_corpus_is_reported(self):
        files = ["test/fuzz/a_fuzzer/regressions/one",
                 "test/fuzz/a_fuzzer/regressions/two",
                 "test/fuzz/b_fuzzer/regressions/nested/three",
                 "test/fuzz/c_fuzzer/corpus/seed"]
        problems = check_fuzz_inventory.regression_problems(
            files, {"a_fuzzer/regressions", "c_fuzzer/corpus"})
        self.assertEqual(len(problems), 1)
        self.assertIn("test/fuzz/b_fuzzer/regressions is not a CORPUS",
                      problems[0])

    def test_a_target_the_build_lacks_is_reported(self):
        problems = check_fuzz_inventory.build_problems(inventory(), {})
        self.assertEqual(problems, [
            "module 'HLS' has no fuzz_build_gap, but the fuzz build does not "
            "register hls_playlist_fuzzer"])

    def test_a_registered_target_passes(self):
        built = {"hls_playlist_fuzzer": {}}
        self.assertEqual(
            check_fuzz_inventory.build_problems(inventory(), built), [])

    def test_a_declared_gap_allows_a_missing_target(self):
        inv = inventory()
        inv["modules"][0]["fuzz_build_gap"] = "Needs libsrt."
        self.assertEqual(check_fuzz_inventory.build_problems(inv, {}), [])

    def test_a_stale_gap_is_reported(self):
        inv = inventory()
        inv["modules"][0]["fuzz_build_gap"] = "Needs libsrt."
        built = {"hls_playlist_fuzzer": {}}
        self.assertEqual(
            check_fuzz_inventory.build_problems(inv, built),
            ["module 'HLS' has a fuzz_build_gap, but the fuzz build registers "
             "all of its targets; remove the gap"])

    def test_the_build_directory_is_compared_with_the_inventory(self):
        err = io.StringIO()
        out = io.StringIO()
        with mock.patch.object(check_fuzz_inventory.fuzz_batch,
                               "discover_targets", return_value={}):
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(
                    err):
                result = check_fuzz_inventory.main(
                    ["--root", str(ROOT), "--build-dir", "unused"])
        self.assertEqual(result, 1)
        self.assertIn("crypto_signature_fuzzer", err.getvalue())

    def test_repository_inventory_is_complete(self):
        err = io.StringIO()
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            result = check_fuzz_inventory.main(["--root", str(ROOT)])
        self.assertEqual(result, 0, err.getvalue())
        self.assertIn("0 problems", out.getvalue())


if __name__ == "__main__":
    unittest.main()
