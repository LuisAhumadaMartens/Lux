import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest import mock

import export_coverage


LCOV = """TN:
SF:{root}/umbra/player/player.cc
FN:10,Play
FNDA:3,Play
DA:10,3
DA:11,0
end_of_record
TN:
SF:{root}/test/umbra/player/player_test.cc
DA:1,5
end_of_record
TN:
SF:/usr/include/c++/15/vector
DA:1,5
end_of_record
TN:
SF:{root}/build/debug/generated.cc
DA:1,5
end_of_record
TN:
SF:{root}/penumbra/desktop/video/shaders/generated/blob.cc
DA:1,5
end_of_record
TN:
SF:{root}/penumbra/desktop/stub_test.cc
DA:1,5
end_of_record
TN:
SF:{root}/umbra/base/test_support/fake_tick_clock.cc
DA:1,5
end_of_record
TN:
SF:{root}/antumbra/desktop_ui/compose.cc
DA:4,0
DA:5,2
end_of_record
"""


class FilterLcovTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory())).resolve()

    def filtered(self):
        return export_coverage.filter_lcov(
            LCOV.format(root=self.root), self.root)

    def test_keeps_only_repository_sources_with_relative_paths(self):
        sources = [line for line in self.filtered().splitlines()
                   if line.startswith("SF:")]
        self.assertEqual(
            sources,
            ["SF:umbra/player/player.cc", "SF:antumbra/desktop_ui/compose.cc"])

    def test_drops_tests_third_party_generated_and_build_output(self):
        text = self.filtered()
        for excluded in ("player_test", "/usr/", "build/", "generated", "stub_test",
                         "test_support"):
            self.assertNotIn(excluded, text)

    def test_every_kept_record_is_terminated(self):
        text = self.filtered()
        self.assertEqual(text.count("end_of_record"), 2)
        self.assertTrue(text.endswith("end_of_record\n"))

    def test_keeps_function_and_line_data_of_kept_records(self):
        text = self.filtered()
        self.assertIn("FN:10,Play\nFNDA:3,Play\nDA:10,3\nDA:11,0\n", text)

    def test_empty_export_stays_empty(self):
        self.assertEqual(export_coverage.filter_lcov("", self.root), "")

    def test_summary_counts_hit_lines_and_files(self):
        self.assertEqual(
            export_coverage.summary(self.filtered()),
            "Lines hit 2 of 4 (50.0%) across 2 source files")

    def test_summary_of_nothing_is_zero(self):
        self.assertEqual(
            export_coverage.summary(""),
            "Lines hit 0 of 0 (0.0%) across 0 source files")


class ExecutablesTest(unittest.TestCase):
    def setUp(self):
        self.build = Path(self.enterContext(TemporaryDirectory())).resolve()

    def listing(self, *commands):
        return json.dumps({"tests": [{"command": list(command)}
                                     for command in commands]})

    def test_collects_binaries_inside_the_build_directory_once(self):
        first = self.build / "test" / "a_test"
        second = self.build / "test" / "b_test"
        text = self.listing(
            [str(second), "--gtest_filter=A"], [str(first)], [str(first), "x"])
        found = export_coverage.executables_from_ctest(
            text, self.build, is_binary=lambda path: True)
        self.assertEqual(found, [first, second])

    def test_skips_interpreters_scripts_and_empty_commands(self):
        script = self.build / "check.py"
        text = self.listing(
            ["/usr/bin/python3", str(script)], [], ["relative_test"],
            [str(script)])
        found = export_coverage.executables_from_ctest(
            text, self.build, is_binary=lambda path: path.suffix != ".py")
        self.assertEqual(found, [])

    def test_recognises_native_binary_magic(self):
        binary = self.build / "tool"
        binary.write_bytes(b"\x7fELF" + b"\0" * 8)
        script = self.build / "tool.sh"
        script.write_text("#!/bin/sh\n", encoding="utf-8")
        self.assertTrue(export_coverage.is_native_binary(binary))
        self.assertFalse(export_coverage.is_native_binary(script))
        self.assertFalse(export_coverage.is_native_binary(self.build / "missing"))


class MainTest(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(TemporaryDirectory())).resolve()
        self.build = self.directory / "build"
        self.profiles = self.directory / "profiles"
        self.build.mkdir()
        self.profiles.mkdir()
        self.output = self.directory / "out" / "cpp.lcov"
        self.arguments = [
            "--build-dir", str(self.build), "--profile-dir", str(self.profiles),
            "--source-root", str(self.directory), "--output", str(self.output),
            "--llvm-profdata", "profdata", "--llvm-cov", "cov"]

    def test_requires_profiles(self):
        with self.assertRaises(SystemExit):
            export_coverage.main(self.arguments)

    def test_merges_exports_and_filters(self):
        (self.profiles / "a.profraw").write_bytes(b"x")
        executable = self.build / "a_test"
        executable.write_bytes(b"\x7fELF")
        lcov = ("SF:" + str(self.directory / "umbra" / "x.cc")
                + "\nDA:1,1\nend_of_record\n")
        calls = []

        def fake_run(command):
            calls.append(command)
            if command[0] == "ctest":
                return json.dumps({"tests": [{"command": [str(executable)]}]})
            if command[0] == "cov":
                return lcov
            return ""

        with mock.patch.object(export_coverage, "run", fake_run):
            self.assertEqual(export_coverage.main(self.arguments), 0)
        self.assertEqual(
            self.output.read_text(encoding="utf-8"),
            "SF:umbra/x.cc\nDA:1,1\nend_of_record\n")
        self.assertEqual([call[0] for call in calls],
                         ["ctest", "profdata", "cov"])
        self.assertIn("-format=lcov", calls[2])
        self.assertIn(str(executable), calls[2])

    def test_fails_when_nothing_of_lux_was_exported(self):
        (self.profiles / "a.profraw").write_bytes(b"x")
        executable = self.build / "a_test"
        executable.write_bytes(b"\x7fELF")

        def fake_run(command):
            if command[0] == "ctest":
                return json.dumps({"tests": [{"command": [str(executable)]}]})
            if command[0] == "cov":
                return "SF:/usr/include/vector\nDA:1,1\nend_of_record\n"
            return ""

        with mock.patch.object(export_coverage, "run", fake_run):
            with self.assertRaises(SystemExit):
                export_coverage.main(self.arguments)


if __name__ == "__main__":
    unittest.main()
