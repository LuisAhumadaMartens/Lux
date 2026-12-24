import argparse
import dataclasses
import pathlib
import re
import struct
import subprocess
import sys
import xml.etree.ElementTree as ElementTree

REMOTE_DIRECTORY = "/data/local/tmp/lux-native-tests"
PASSED = "passed"
FAILED = "failed"
SKIPPED = "skipped"
AUXV_END = 0
AUXV_PAGE_SIZE = 6

STATUS_CODES = {
    "0": PASSED,
    "-1": FAILED,
    "-2": FAILED,
    "-3": SKIPPED,
    "-4": SKIPPED,
}


@dataclasses.dataclass(frozen=True)
class CaseResult:
    name: str
    outcome: str


class Adb:
    def __init__(self, executable="adb", runner=subprocess.run):
        self.executable = executable
        self.runner = runner

    def run(self, *arguments):
        completed = self.runner(
            [self.executable, *arguments],
            capture_output=True, text=True, errors="replace", check=False)
        return completed.returncode, completed.stdout + completed.stderr

    def read(self, *arguments):
        completed = self.runner(
            [self.executable, *arguments], capture_output=True, check=False)
        if completed.returncode != 0:
            error = completed.stderr.decode(errors="replace").strip()
            raise RuntimeError(
                f"adb {' '.join(arguments)} exited with {completed.returncode}: {error}")
        return completed.stdout

    def require(self, *arguments):
        code, output = self.run(*arguments)
        if code != 0:
            raise RuntimeError(f"adb {' '.join(arguments)} exited with {code}: {output.strip()}")
        return output


def parse_gtest_xml(text):
    results = []
    for case in ElementTree.fromstring(text).iter("testcase"):
        name = f"{case.get('classname', '')}.{case.get('name', '')}"
        if case.find("failure") is not None or case.find("error") is not None:
            outcome = FAILED
        elif case.find("skipped") is not None or case.get("status") == "notrun":
            outcome = SKIPPED
        else:
            outcome = PASSED
        results.append(CaseResult(name, outcome))
    return results


def parse_instrumentation(text):
    results = []
    block = {}
    for line in text.splitlines():
        status = re.match(r"INSTRUMENTATION_STATUS: (\w+)=(.*)$", line)
        if status:
            block[status.group(1)] = status.group(2).strip()
            continue
        code = re.match(r"INSTRUMENTATION_STATUS_CODE: (-?\d+)", line)
        if code:
            outcome = STATUS_CODES.get(code.group(1))
            if outcome and "class" in block and "test" in block:
                results.append(CaseResult(f"{block['class']}.{block['test']}", outcome))
            block = {}
    finished = re.search(r"^INSTRUMENTATION_CODE: -1$", text, re.MULTILINE) is not None
    crashed = (not finished) or "INSTRUMENTATION_RESULT: shortMsg=" in text
    return results, crashed


def parse_page_size(auxv):
    for key, value in struct.iter_unpack("<QQ", auxv[:len(auxv) - len(auxv) % 16]):
        if key == AUXV_PAGE_SIZE:
            return value
        if key == AUXV_END:
            break
    raise RuntimeError("the device reported no page size in its auxiliary vector")


def check_page_size(adb, expected):
    actual = parse_page_size(adb.read("exec-out", "cat", "/proc/self/auxv"))
    print(f"PAGE_SIZE={actual}")
    if actual != expected:
        print(f"expected a page size of {expected}")
        return 1
    return 0


def summarise(label, results):
    failed = [result for result in results if result.outcome == FAILED]
    for result in results:
        print(f"{result.outcome.upper():7} {label} {result.name}")
    passed = sum(result.outcome == PASSED for result in results)
    skipped = sum(result.outcome == SKIPPED for result in results)
    print(f"{label}: {passed} passed, {len(failed)} failed, {skipped} skipped")
    return failed


def run_native(adb, binaries, libraries, report_directory):
    report_directory.mkdir(parents=True, exist_ok=True)
    adb.require("shell", "rm", "-rf", REMOTE_DIRECTORY)
    adb.require("shell", "mkdir", "-p", REMOTE_DIRECTORY)
    for library in libraries:
        adb.require("push", str(library), f"{REMOTE_DIRECTORY}/{library.name}")
    problems = 0
    total = 0
    for binary in binaries:
        name = binary.name
        remote = f"{REMOTE_DIRECTORY}/{name}"
        remote_report = f"{REMOTE_DIRECTORY}/{name}.xml"
        adb.require("push", str(binary), remote)
        adb.require("shell", "chmod", "755", remote)
        command = (f"cd {REMOTE_DIRECTORY} && LD_LIBRARY_PATH={REMOTE_DIRECTORY} "
                   f"./{name} --gtest_output=xml:{remote_report}")
        code, output = adb.run("shell", command)
        (report_directory / f"{name}.log").write_text(output)
        report_path = report_directory / f"{name}.xml"
        pull_code, pull_output = adb.run("pull", remote_report, str(report_path))
        if pull_code != 0 or not report_path.exists():
            print(f"{name}: no test report was written (exit {code}); the binary crashed or did not start")
            print(output[-2000:])
            problems += 1
            continue
        results = parse_gtest_xml(report_path.read_text())
        total += len(results)
        if summarise(name, results) or code != 0:
            problems += 1
    if total == 0:
        print("No native tests ran")
        return 1
    return 1 if problems else 0


def run_instrumented(adb, apk, runner, report_directory):
    report_directory.mkdir(parents=True, exist_ok=True)
    adb.require("install", "-t", "-r", str(apk))
    adb.require("shell", "setprop", "debug.checkjni", "1")
    code, output = adb.run("shell", "am", "instrument", "-w", "-r", runner)
    (report_directory / "instrument.log").write_text(output)
    results, crashed = parse_instrumentation(output)
    failed = summarise("instrumented", results)
    if crashed:
        print("The instrumentation run crashed or did not finish")
        print(output[-2000:])
    if not results:
        print("No instrumented tests ran")
    return 0 if results and not failed and not crashed and code == 0 else 1


def parse_arguments(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--adb", default="adb")
    commands = parser.add_subparsers(dest="command", required=True)
    native = commands.add_parser("native")
    native.add_argument("--binary", type=pathlib.Path, action="append", required=True)
    native.add_argument("--library", type=pathlib.Path, action="append", default=[])
    native.add_argument("--report-directory", type=pathlib.Path, required=True)
    instrumented = commands.add_parser("instrumented")
    instrumented.add_argument("--apk", type=pathlib.Path, required=True)
    instrumented.add_argument("--runner", required=True)
    instrumented.add_argument("--report-directory", type=pathlib.Path, required=True)
    page_size = commands.add_parser("page-size")
    page_size.add_argument("--expected", type=int, required=True)
    return parser.parse_args(argv)


def main(argv=None):
    arguments = parse_arguments(sys.argv[1:] if argv is None else argv)
    adb = Adb(arguments.adb)
    if arguments.command == "page-size":
        return check_page_size(adb, arguments.expected)
    if arguments.command == "native":
        return run_native(adb, arguments.binary, arguments.library, arguments.report_directory)
    return run_instrumented(adb, arguments.apk, arguments.runner, arguments.report_directory)


if __name__ == "__main__":
    sys.exit(main())
