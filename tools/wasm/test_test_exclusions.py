import contextlib
import io
import pathlib
import subprocess
import sys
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

    def test_fails_when_a_listed_case_survives_only_in_a_comment(self):
        for text in (
                "// TEST(One, Threads) {}\n",
                "/* TEST(One, Threads) {}\n */\n",
                "// gone \\\nTEST(One, Threads) {}\n",
                'const char* k = "TEST(One, Threads)";\n',
                'const char* k = R"x(\nTEST(One, Threads)\n)x";\n'):
            with self.subTest(text=text):
                self.file.write_text(text + "TEST(One, Plain) {}\n")
                status, errors = self.run_check(
                    CASES, ["test/umbra/base/one_test.cc"])
                self.assertEqual(status, 1)
                self.assertIn("has no test case One.Threads", errors)

    def test_finds_cases_after_literals_that_look_like_comments(self):
        text = ("const char* a = \"http://host/*\";\n"
                "const char b = '\"';\n"
                "const wchar_t c = L'\"';\n"
                "const int d = 1'000'000;  // it's\n"
                "const char* e = R\"(\" // /*)\";\n"
                "TEST(One, Threads) {}\n"
                "/* closing */\n")
        self.assertEqual(test_exclusions.declared_cases(text), {"One.Threads"})

    def run_names(self, listing, output, threaded=False):
        entries = self.root / "excluded.toml"
        entries.write_text(listing)
        program = self.root / "program.py"
        program.write_text(f"print({output!r}, end='')\n")
        errors = io.StringIO()
        arguments = ["names", "--list", str(entries),
                     "--emulator", sys.executable,
                     "--programs", str(program)]
        if threaded:
            arguments.append("--threaded")
        with contextlib.redirect_stderr(errors):
            status = test_exclusions.main(arguments)
        return status, errors.getvalue()

    def test_parameter_must_be_an_instance_not_a_string_in_a_source(self):
        (self.file.parent / "names.cc").write_text('return "Real";\n')
        listing = CASES.replace("One.Threads", "One.Threads/Real")
        status, errors = self.run_names(
            listing, "One.\n  Threads\n  Plain\n")
        self.assertEqual(status, 1)
        self.assertIn("has no test instance One.Threads/Real", errors)

    def test_accepts_an_instantiated_parameter(self):
        listing = CASES.replace("One.Threads", "One.Threads/Real")
        output = ("Running main() from gtest_main.cc\n"
                  "Kinds/One.\n  Threads/Real  # GetParam() = 4-byte object\n")
        self.assertEqual(self.run_names(listing, output), (0, ""))

    def test_threaded_builds_skip_single_threaded_instances(self):
        listing = CASES.replace("One.Threads", "One.Threads/Real")
        self.assertEqual(
            self.run_names(listing, "One.\n  Plain\n", threaded=True), (0, ""))

    def test_a_program_that_cannot_list_its_tests_is_an_error(self):
        program = self.root / "program.py"
        program.write_text("raise SystemExit(1)\n")
        with self.assertRaises(subprocess.CalledProcessError):
            test_exclusions.program_tests([sys.executable], [str(program)])

    def test_reads_typed_and_parameterised_listings(self):
        self.assertEqual(
            test_exclusions.listed_tests(
                "Running main() from a/gtest_main.cc\n"
                "Typed/0.  # TypeParam = int\n  Works\n"
                "Kinds/One.\n  Threads/0  # GetParam() = 1\n"),
            {"Typed/0.Works", "Kinds/One.Threads/0"})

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
