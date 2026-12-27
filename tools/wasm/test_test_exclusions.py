import contextlib
import io
import pathlib
import tempfile
import unittest

import test_exclusions

ROOT = pathlib.Path(__file__).resolve().parents[2]
LIST = ROOT / "test/wasm/excluded_tests.toml"

ENTRY = """
[[excluded]]
file = "test/umbra/base/one_test.cc"
reason = "Needs a desktop library."
"""

CASES = """
[[excluded]]
file = "test/umbra/base/one_test.cc"
builds = "single-threaded"
reason = "Starts a thread."
cases = ["One.Threads"]
"""


class ExclusionTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name).resolve()
        self.file = self.root / "test/umbra/base/one_test.cc"
        self.file.parent.mkdir(parents=True)
        self.file.write_text("TEST(One, Threads) {}\nTEST_F(One, Plain) {}\n")

    def run_check(self, text, built, threaded=False):
        listing = self.root / "excluded.toml"
        listing.write_text(text)
        sources = self.root / "built.txt"
        sources.write_text("".join(f"{self.root / name}\n" for name in built))
        errors = io.StringIO()
        arguments = ["check", "--list", str(listing), "--root", str(self.root),
                     "--built", str(sources)]
        if threaded:
            arguments.append("--threaded")
        with contextlib.redirect_stderr(errors):
            status = test_exclusions.main(arguments)
        return status, errors.getvalue()

    def test_passes_when_the_file_is_built(self):
        self.assertEqual(
            self.run_check("", ["test/umbra/base/one_test.cc"]), (0, ""))

    def test_fails_when_a_file_is_neither_built_nor_listed(self):
        status, errors = self.run_check("", [])
        self.assertEqual(status, 1)
        self.assertIn("neither built for WebAssembly nor listed", errors)

    def test_passes_when_an_unbuilt_file_is_listed(self):
        self.assertEqual(self.run_check(ENTRY, []), (0, ""))

    def test_fails_when_a_listed_file_is_built(self):
        status, errors = self.run_check(ENTRY, ["test/umbra/base/one_test.cc"])
        self.assertEqual(status, 1)
        self.assertIn("is listed as excluded but is built", errors)

    def test_fails_when_a_listed_file_is_gone(self):
        self.file.unlink()
        status, errors = self.run_check(ENTRY, [])
        self.assertEqual(status, 1)
        self.assertIn("does not exist", errors)

    def test_fails_when_a_listed_case_is_gone(self):
        self.file.write_text("TEST(One, Plain) {}\n")
        status, errors = self.run_check(CASES, ["test/umbra/base/one_test.cc"])
        self.assertEqual(status, 1)
        self.assertIn("has no test case One.Threads", errors)

    def test_case_entry_does_not_cover_an_unbuilt_file(self):
        status, errors = self.run_check(CASES, [])
        self.assertEqual(status, 1)
        self.assertIn("neither built for WebAssembly nor listed", errors)
        self.assertIn("has excluded cases but is not built", errors)

    def test_fails_when_a_listed_parameter_is_unknown(self):
        listing = CASES.replace("One.Threads", "One.Threads/Real")
        built = ["test/umbra/base/one_test.cc"]
        status, errors = self.run_check(listing, built)
        self.assertEqual(status, 1)
        self.assertIn("has no parameter for One.Threads/Real", errors)
        (self.file.parent / "names.cc").write_text('return "Real";\n')
        self.assertEqual(self.run_check(listing, built), (0, ""))

    def test_fails_when_another_file_declares_the_excluded_case(self):
        other = self.file.parent / "two_test.cc"
        other.write_text("TEST(One, Threads) {}\n")
        status, errors = self.run_check(
            CASES, ["test/umbra/base/one_test.cc",
                    "test/umbra/base/two_test.cc"])
        self.assertEqual(status, 1)
        self.assertIn("is also declared in test/umbra/base/two_test.cc", errors)

    def test_single_threaded_entries_leave_threaded_builds_alone(self):
        entries = test_exclusions.parse(CASES)
        self.assertEqual(test_exclusions.case_filter(entries, True), "")
        self.assertEqual(
            test_exclusions.case_filter(entries, False),
            "-One.Threads:*/One.Threads/*:One/*.Threads")

    def test_a_case_entry_can_name_one_parameter(self):
        entries = test_exclusions.parse(
            CASES.replace("One.Threads", "One.Threads/Real"))
        self.assertEqual(
            test_exclusions.case_filter(entries, False),
            "-One.Threads/Real:*/One.Threads/Real")

    def test_emits_the_cmake_fragment(self):
        listing = self.root / "excluded.toml"
        listing.write_text(ENTRY)
        output = self.root / "excluded.cmake"
        self.assertEqual(test_exclusions.main(
            ["emit", "--list", str(listing), "--output", str(output)]), 0)
        self.assertEqual(
            output.read_text(),
            'set(LUX_WASM_EXCLUDED_FILES "test/umbra/base/one_test.cc")\n'
            'set(LUX_TEST_FILTER "")\n')

    def test_rejects_entries_without_a_reason_or_with_unknown_keys(self):
        for text in (
                '[[excluded]]\nfile = "a"\n',
                '[[excluded]]\nfile = "a"\nreason = "r"\nwhy = "r"\n',
                '[[excluded]]\nfile = "a"\nreason = "r"\nbuilds = "debug"\n',
                '[[excluded]]\nfile = "a"\nreason = "r"\ncases = []\n',
                '[[excluded]]\nreason = "r"\n'):
            with self.subTest(text=text), self.assertRaises(ValueError):
                test_exclusions.parse(text)

    def test_checked_in_list_names_real_files_and_cases(self):
        entries = test_exclusions.parse(LIST.read_text(encoding="utf-8"))
        for entry in entries:
            path = ROOT / entry.file
            self.assertTrue(path.is_file(), entry.file)
            self.assertLessEqual(
                {case.partition("/")[0] for case in entry.cases},
                test_exclusions.declared_cases(
                    path.read_text(encoding="utf-8")), entry.file)


if __name__ == "__main__":
    unittest.main()
