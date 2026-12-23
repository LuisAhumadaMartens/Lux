import contextlib
import io
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import emulator_tests as runner

GTEST_REPORT = """<?xml version="1.0" encoding="UTF-8"?>
<testsuites tests="4" failures="1" disabled="1" name="AllTests">
  <testsuite name="Suite" tests="4">
    <testcase name="Passes" classname="Suite" status="run" result="completed"/>
    <testcase name="Fails" classname="Suite" status="run" result="completed">
      <failure message="boom" type=""/>
    </testcase>
    <testcase name="Skips" classname="Suite" status="run" result="skipped">
      <skipped message="later"/>
    </testcase>
    <testcase name="Disabled" classname="Suite" status="notrun" result="suppressed"/>
  </testsuite>
</testsuites>
"""

PASSING_REPORT = """<testsuites tests="2"><testsuite name="Suite">
<testcase name="A" classname="Suite" status="run" result="completed"/>
<testcase name="B" classname="Suite" status="run" result="completed"/>
</testsuite></testsuites>"""

INSTRUMENTATION_OK = """INSTRUMENTATION_STATUS: class=cat.lux.core.LuxLibraryTest
INSTRUMENTATION_STATUS: test=loadsLibrary
INSTRUMENTATION_STATUS_CODE: 1
INSTRUMENTATION_STATUS: class=cat.lux.core.LuxLibraryTest
INSTRUMENTATION_STATUS: test=loadsLibrary
INSTRUMENTATION_STATUS_CODE: 0
INSTRUMENTATION_RESULT: stream=

OK (1 test)
INSTRUMENTATION_CODE: -1
"""

INSTRUMENTATION_FAILED = INSTRUMENTATION_OK.replace(
    "INSTRUMENTATION_STATUS_CODE: 0\nINSTRUMENTATION_RESULT",
    "INSTRUMENTATION_STATUS_CODE: -2\nINSTRUMENTATION_RESULT")

INSTRUMENTATION_CRASHED = (
    "INSTRUMENTATION_STATUS: class=cat.lux.core.LuxLibraryTest\n"
    "INSTRUMENTATION_STATUS: test=loadsLibrary\n"
    "INSTRUMENTATION_STATUS_CODE: 1\n"
    "INSTRUMENTATION_RESULT: shortMsg=Process crashed.\n"
    "INSTRUMENTATION_CODE: 0\n")


class FakeAdb:
    def __init__(self, reports=None, shell_code=0, shell_output="", instrument_output="",
                 instrument_code=0):
        self.reports = reports or {}
        self.shell_code = shell_code
        self.shell_output = shell_output
        self.instrument_output = instrument_output
        self.instrument_code = instrument_code
        self.calls = []

    def run(self, *arguments):
        self.calls.append(arguments)
        if arguments[:2] == ("shell", "am"):
            return self.instrument_code, self.instrument_output
        if arguments[0] == "shell" and len(arguments) == 2:
            return self.shell_code, self.shell_output
        if arguments[0] == "pull":
            name = pathlib.PurePosixPath(arguments[1]).name
            if name in self.reports:
                pathlib.Path(arguments[2]).write_text(self.reports[name])
                return 0, ""
            return 1, "remote object does not exist"
        return 0, ""

    def require(self, *arguments):
        code, output = self.run(*arguments)
        if code != 0:
            raise RuntimeError(output)
        return output


def quiet(function, *arguments):
    with contextlib.redirect_stdout(io.StringIO()) as captured:
        value = function(*arguments)
    return value, captured.getvalue()


class ParseTest(unittest.TestCase):
    def test_gtest_report_outcomes(self):
        results = runner.parse_gtest_xml(GTEST_REPORT)
        self.assertEqual(
            [(result.name, result.outcome) for result in results],
            [("Suite.Passes", "passed"), ("Suite.Fails", "failed"),
             ("Suite.Skips", "skipped"), ("Suite.Disabled", "skipped")])

    def test_instrumentation_outcomes(self):
        results, crashed = runner.parse_instrumentation(INSTRUMENTATION_OK)
        self.assertEqual([(r.name, r.outcome) for r in results],
                         [("cat.lux.core.LuxLibraryTest.loadsLibrary", "passed")])
        self.assertFalse(crashed)
        results, crashed = runner.parse_instrumentation(INSTRUMENTATION_FAILED)
        self.assertEqual([r.outcome for r in results], ["failed"])
        self.assertFalse(crashed)

    def test_crashed_and_truncated_runs_are_detected(self):
        self.assertTrue(runner.parse_instrumentation(INSTRUMENTATION_CRASHED)[1])
        self.assertTrue(runner.parse_instrumentation("")[1])
        self.assertTrue(runner.parse_instrumentation(
            INSTRUMENTATION_OK.replace("INSTRUMENTATION_CODE: -1\n", ""))[1])


class NativeRunTest(unittest.TestCase):
    def run_native(self, adb, names=("base_tests",)):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            binaries = [root / name for name in names]
            library = root / "libc++_shared.so"
            return quiet(runner.run_native, adb, binaries, [library], root / "reports")

    def test_passing_binary_succeeds_and_runs_from_the_device_directory(self):
        adb = FakeAdb(reports={"base_tests.xml": PASSING_REPORT})
        code, output = self.run_native(adb)
        self.assertEqual(code, 0)
        self.assertIn("PASSED  base_tests Suite.A", output)
        shell = [call[1] for call in adb.calls if call[0] == "shell" and len(call) == 2]
        self.assertIn(f"cd {runner.REMOTE_DIRECTORY} && LD_LIBRARY_PATH={runner.REMOTE_DIRECTORY} "
                      f"./base_tests --gtest_output=xml:{runner.REMOTE_DIRECTORY}/base_tests.xml",
                      shell)
        pushed = [call[2] for call in adb.calls if call[0] == "push"]
        self.assertIn(f"{runner.REMOTE_DIRECTORY}/libc++_shared.so", pushed)

    def test_failing_test_fails_the_run(self):
        adb = FakeAdb(reports={"base_tests.xml": GTEST_REPORT}, shell_code=1)
        code, output = self.run_native(adb)
        self.assertEqual(code, 1)
        self.assertIn("FAILED  base_tests Suite.Fails", output)

    def test_missing_report_means_the_binary_crashed(self):
        code, output = self.run_native(FakeAdb(shell_code=139, shell_output="Segmentation fault"))
        self.assertEqual(code, 1)
        self.assertIn("no test report was written", output)

    def test_nonzero_exit_with_clean_report_still_fails(self):
        adb = FakeAdb(reports={"base_tests.xml": PASSING_REPORT}, shell_code=1)
        self.assertEqual(self.run_native(adb)[0], 1)

    def test_a_run_without_tests_fails(self):
        adb = FakeAdb(reports={"base_tests.xml": "<testsuites tests='0'/>"})
        code, output = self.run_native(adb)
        self.assertEqual(code, 1)
        self.assertIn("No native tests ran", output)

    def test_every_binary_runs_even_after_a_failure(self):
        adb = FakeAdb(reports={"a.xml": GTEST_REPORT, "b.xml": PASSING_REPORT})
        code, output = self.run_native(adb, ("a", "b"))
        self.assertEqual(code, 1)
        self.assertIn("PASSED  b Suite.A", output)


class InstrumentedRunTest(unittest.TestCase):
    def run_instrumented(self, adb):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            code, output = quiet(runner.run_instrumented, adb, root / "tests.apk",
                                 "cat.lux.core.test/androidx.test.runner.AndroidJUnitRunner",
                                 root / "reports")
            self.assertEqual((root / "reports" / "instrument.log").read_text(),
                             adb.instrument_output)
            return code, output

    def test_passing_run_installs_the_test_package_first(self):
        adb = FakeAdb(instrument_output=INSTRUMENTATION_OK)
        self.assertEqual(self.run_instrumented(adb)[0], 0)
        self.assertEqual(adb.calls[0][:3], ("install", "-t", "-r"))

    def test_check_jni_is_enabled_before_the_tests_start(self):
        adb = FakeAdb(instrument_output=INSTRUMENTATION_OK)
        self.run_instrumented(adb)
        enable = adb.calls.index(("shell", "setprop", "debug.checkjni", "1"))
        start = next(index for index, call in enumerate(adb.calls) if call[:2] == ("shell", "am"))
        self.assertLess(enable, start)

    def test_failing_crashed_and_empty_runs_fail(self):
        for output in (INSTRUMENTATION_FAILED, INSTRUMENTATION_CRASHED, ""):
            with self.subTest(output=output[:40]):
                adb = FakeAdb(instrument_output=output)
                self.assertEqual(self.run_instrumented(adb)[0], 1)

    def test_nonzero_adb_exit_fails_an_otherwise_clean_run(self):
        adb = FakeAdb(instrument_output=INSTRUMENTATION_OK, instrument_code=1)
        self.assertEqual(self.run_instrumented(adb)[0], 1)


class AdbTest(unittest.TestCase):
    def test_require_raises_on_failure(self):
        def failing(command, **options):
            return subprocess.CompletedProcess(command, 7, stdout="out", stderr="err")

        adb = runner.Adb("adb", failing)
        self.assertEqual(adb.run("devices"), (7, "outerr"))
        with self.assertRaises(RuntimeError):
            adb.require("devices")


def auxiliary_vector(*entries):
    return b"".join(struct.pack("<QQ", key, value) for key, value in entries)


class PageSizeTest(unittest.TestCase):
    def check(self, auxv, expected, code=0):
        calls = []

        def device(command, **options):
            calls.append((command, options))
            return subprocess.CompletedProcess(command, code, stdout=auxv, stderr=b"offline")

        result, output = quiet(runner.check_page_size, runner.Adb("adb", device), expected)
        self.assertEqual(calls[0][0], ["adb", "exec-out", "cat", "/proc/self/auxv"])
        self.assertNotIn("text", calls[0][1])
        return result, output

    def test_reads_the_page_size_from_the_auxiliary_vector(self):
        auxv = auxiliary_vector((33, 1), (6, 16384), (0, 0))
        self.assertEqual(self.check(auxv, 16384), (0, "PAGE_SIZE=16384\n"))

    def test_another_page_size_fails(self):
        result, output = self.check(auxiliary_vector((6, 4096), (0, 0)), 16384)
        self.assertEqual(result, 1)
        self.assertIn("expected a page size of 16384", output)

    def test_a_vector_without_a_page_size_is_an_error(self):
        for auxv in (b"", auxiliary_vector((0, 0), (6, 4096)), b"/system/bin/sh: not found"):
            with self.subTest(auxv=auxv):
                with self.assertRaises(RuntimeError):
                    self.check(auxv, 4096)

    def test_an_adb_failure_is_an_error(self):
        with self.assertRaisesRegex(RuntimeError, "offline"):
            self.check(b"", 4096, code=1)


class ArgumentTest(unittest.TestCase):
    def test_native_arguments(self):
        arguments = runner.parse_arguments(
            ["native", "--binary", "a", "--binary", "b", "--library", "l",
             "--report-directory", "r"])
        self.assertEqual([str(path) for path in arguments.binary], ["a", "b"])
        self.assertEqual(arguments.command, "native")


if __name__ == "__main__":
    unittest.main()
