import argparse
import dataclasses
import json
import pathlib
import re
import struct
import subprocess
import sys
import time
import xml.etree.ElementTree as ElementTree

REMOTE_DIRECTORY = "/data/local/tmp/lux-native-tests"
PASSED = "passed"
FAILED = "failed"
SKIPPED = "skipped"
AUXV_END = 0
AUXV_PAGE_SIZE = 6
ANIMATION_CPU_MASK = "1"
ANIMATION_POLICY = "SCHED_FIFO"
ANIMATION_PRIORITY = "1"
ANIMATION_THREADS = ("android.anim", "android.display")
DEVICE_LOST_STATUS = 3
GTEST_FAILURE = re.compile(r"^\[  FAILED  \] ", re.MULTILINE)
PROBE_TIMEOUT_SECONDS = 30
READY_PROBE = "getprop sys.boot_completed; pidof adbd"
RECOVERY_TIMEOUT_SECONDS = 300
SETTLE_SECONDS = 10
TRANSPORT_ERROR = re.compile(
    r"(?:^|: )(?:adb|error): (?:device offline|closed|no devices/emulators found"
    r"|device (?:'[^']*' )?not found)\s*$",
    re.MULTILINE)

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


class DeviceLost(RuntimeError):
    pass


class Adb:
    def __init__(self, executable="adb", runner=subprocess.run):
        self.executable = executable
        self.runner = runner

    def run(self, *arguments, timeout=None):
        try:
            completed = self.runner(
                [self.executable, *arguments],
                capture_output=True, text=True, errors="replace", check=False, timeout=timeout)
        except subprocess.TimeoutExpired:
            return 124, f"adb {' '.join(arguments)} did not answer within {timeout} s"
        return completed.returncode, completed.stdout + completed.stderr

    def session(self):
        code, output = self.run("shell", READY_PROBE, timeout=PROBE_TIMEOUT_SECONDS)
        fields = output.split()
        if code != 0 or len(fields) != 2 or fields[0] != "1":
            return None
        return fields[1]

    def lost(self, before, output):
        if TRANSPORT_ERROR.search(output):
            return True
        return before is not None and self.session() != before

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


def wait_until_ready(adb, timeout, settle, clock=time.monotonic, sleep=time.sleep):
    deadline = clock() + timeout
    seen = None
    since = clock()
    while True:
        current = adb.session()
        now = clock()
        if current != seen:
            seen, since = current, now
        elif current is not None and now - since >= settle:
            return
        if now >= deadline:
            raise DeviceLost(
                f"the device did not stay booted and reachable for {settle} s "
                f"within {timeout} s")
        sleep(1)


def guarded(adb, operation):
    before = adb.session()
    try:
        return operation(before)
    except DeviceLost:
        raise
    except RuntimeError as error:
        if adb.lost(before, str(error)):
            raise DeviceLost(str(error)) from error
        raise


def with_recovery(label, operation, recover):
    try:
        return operation()
    except DeviceLost as error:
        print(f"::warning title=Emulator lost::{label}: {error}. Waiting for the device "
              "and running the step again.", flush=True)
        recover()
        return operation()


def check_page_size(adb, expected):
    actual = parse_page_size(adb.read("exec-out", "cat", "/proc/self/auxv"))
    print(f"PAGE_SIZE={actual}")
    if actual != expected:
        print(f"expected a page size of {expected}")
        return 1
    return 0


def thread_ids(listing, names):
    found = {}
    for line in listing.splitlines():
        identifier, _, name = line.strip().partition(" ")
        if name in names:
            found[name] = identifier
    missing = [name for name in names if name not in found]
    if missing:
        raise RuntimeError(f"system_server has no thread named {', '.join(missing)}")
    return found


def serialise_animation_threads(adb, recover):
    adb.require("root")
    recover()
    try:
        server = adb.require("shell", "pidof", "system_server").strip()
        listing = adb.require(
            "shell", f'for t in /proc/{server}/task/*; do echo "${{t##*/}} $(cat $t/comm)"; done')
        for name, identifier in thread_ids(listing, ANIMATION_THREADS).items():
            take_turns(adb, name, identifier)
    finally:
        adb.require("unroot")
        recover()
    return 0


def take_turns(adb, name, identifier):
    adb.require("shell", "taskset", "-p", ANIMATION_CPU_MASK, identifier)
    adb.require("shell", "chrt", "-f", "-p", identifier, ANIMATION_PRIORITY)
    affinity = adb.require("shell", "taskset", "-p", identifier).strip()
    policy = adb.require("shell", "chrt", "-p", identifier).strip()
    print(f"{name}: {affinity}; {policy}")
    if affinity.split()[-1:] != [ANIMATION_CPU_MASK] or ANIMATION_POLICY not in policy:
        raise RuntimeError(f"{name} can still run alongside the other animation thread")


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
    problems = []
    try:
        total = guarded(
            adb, lambda before: run_binaries(
                adb, before, binaries, libraries, report_directory, problems))
    except DeviceLost as error:
        if not problems:
            raise
        print(f"the device was lost after {', '.join(problems)} had already failed: {error}")
        return 1
    if total == 0:
        print("No native tests ran")
        return 1
    return 1 if problems else 0


def run_binaries(adb, before, binaries, libraries, report_directory, problems):
    adb.require("shell", "rm", "-rf", REMOTE_DIRECTORY)
    adb.require("shell", "mkdir", "-p", REMOTE_DIRECTORY)
    for library in libraries:
        adb.require("push", str(library), f"{REMOTE_DIRECTORY}/{library.name}")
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
        report_path.unlink(missing_ok=True)
        pull_code, pull_output = adb.run("pull", remote_report, str(report_path))
        if pull_code != 0 or not report_path.exists():
            if adb.lost(before, output + pull_output):
                if GTEST_FAILURE.search(output):
                    problems.append(name)
                raise DeviceLost(f"the device was lost while {name} ran (exit {code})")
            print(f"{name}: no test report was written (exit {code}); "
                  "the binary crashed or did not start")
            print(output[-2000:])
            problems.append(name)
            continue
        results = parse_gtest_xml(report_path.read_text())
        total += len(results)
        if summarise(name, results) or code != 0:
            problems.append(name)
    return total


def run_instrumented(adb, apk, runner, report_directory):
    report_directory.mkdir(parents=True, exist_ok=True)
    return guarded(
        adb, lambda before: instrument(adb, before, apk, runner, report_directory))


def instrument(adb, before, apk, runner, report_directory):
    adb.require("install", "-t", "-r", str(apk))
    adb.require("shell", "setprop", "debug.checkjni", "1")
    code, output = adb.run("shell", "am", "instrument", "-w", "-r", runner)
    (report_directory / "instrument.log").write_text(output)
    results, crashed = parse_instrumentation(output)
    failed = summarise("instrumented", results)
    passed = bool(results) and not failed and not crashed and code == 0
    report = {
        "schema": 1,
        "outcome": PASSED if passed else FAILED,
        "cases": [dataclasses.asdict(result) for result in results],
    }
    (report_directory / "instrument.json").write_text(json.dumps(report, indent=2) + "\n")
    if passed:
        return 0
    if not failed and adb.lost(before, output):
        raise DeviceLost(f"the device was lost during the instrumented tests (exit {code})")
    if crashed:
        print("The instrumentation run crashed or did not finish")
        print(output[-2000:])
    if not results:
        print("No instrumented tests ran")
    return 1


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
    commands.add_parser("serialise-animation-threads")
    ready = commands.add_parser("wait-ready")
    ready.add_argument("--timeout", type=int, default=RECOVERY_TIMEOUT_SECONDS)
    ready.add_argument("--settle", type=int, default=SETTLE_SECONDS)
    return parser.parse_args(argv)


def run_command(adb, arguments):
    if arguments.command == "page-size":
        return guarded(adb, lambda _: check_page_size(adb, arguments.expected))
    if arguments.command == "native":
        return run_native(adb, arguments.binary, arguments.library, arguments.report_directory)
    return run_instrumented(adb, arguments.apk, arguments.runner, arguments.report_directory)


def main(argv=None, adb=None, clock=time.monotonic, sleep=time.sleep):
    arguments = parse_arguments(sys.argv[1:] if argv is None else argv)
    adb = adb or Adb(arguments.adb)

    def recover():
        wait_until_ready(adb, RECOVERY_TIMEOUT_SECONDS, SETTLE_SECONDS, clock, sleep)

    try:
        if arguments.command == "wait-ready":
            wait_until_ready(adb, arguments.timeout, arguments.settle, clock, sleep)
            return 0
        if arguments.command == "serialise-animation-threads":
            return serialise_animation_threads(adb, recover)
        return with_recovery(
            arguments.command, lambda: run_command(adb, arguments), recover)
    except DeviceLost as error:
        print(f"::error title=Emulator lost::{error}. This is not a test failure.")
        return DEVICE_LOST_STATUS


if __name__ == "__main__":
    sys.exit(main())
