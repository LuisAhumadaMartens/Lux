import json
import re
import subprocess
import tempfile
from pathlib import Path

VALGRIND = "valgrind"
WARM_UP_ITERATIONS = 1
COUNTED_ITERATIONS = 10
TOTALS = re.compile(r"^totals:[ \t]*([0-9]+)[ \t]*$", re.MULTILINE)


class InstructionError(Exception):
    pass


def total_instructions(profile_text):
    totals = TOTALS.findall(profile_text)
    if len(totals) != 1:
        raise InstructionError(f"the Callgrind output has {len(totals)} totals lines, not one")
    return int(totals[0])


def check_run(report, name, iterations):
    try:
        runs = json.loads(report)["benchmarks"]
        ran = [(run["name"], run["iterations"], bool(run.get("error_occurred"))) for run in runs]
    except (json.JSONDecodeError, KeyError, TypeError) as error:
        raise InstructionError(f"{name}: the benchmark printed no readable report") from error
    if ran != [(name, iterations, False)]:
        raise InstructionError(f"{name}: expected one successful run of {iterations} iterations, got {ran}")


def run_callgrind(executable, name, iterations, valgrind=VALGRIND):
    with tempfile.TemporaryDirectory() as scratch:
        profile = Path(scratch) / "callgrind.out"
        command = [str(valgrind), "--tool=callgrind", "--trace-children=yes",
                   f"--callgrind-out-file={profile}", str(executable),
                   f"--benchmark_filter=^{re.escape(name)}$", f"--benchmark_min_time={iterations}x",
                   "--benchmark_format=json"]
        try:
            result = subprocess.run(command, capture_output=True, text=True, check=False)
        except FileNotFoundError as error:
            raise InstructionError(f"cannot run {valgrind}: {error}") from error
        if result.returncode != 0:
            raise InstructionError(f"{name} failed under Callgrind with status {result.returncode}: "
                                   f"{result.stderr.strip()[-400:]}")
        check_run(result.stdout, name, iterations)
        if not profile.is_file():
            raise InstructionError(f"{name}: Callgrind wrote no output")
        return total_instructions(profile.read_text(encoding="utf-8", errors="replace"))


def per_iteration(executable, name, runner=run_callgrind):
    first = runner(executable, name, WARM_UP_ITERATIONS)
    last = runner(executable, name, WARM_UP_ITERATIONS + COUNTED_ITERATIONS)
    count = round((last - first) / COUNTED_ITERATIONS)
    if count <= 0:
        raise InstructionError(f"{name}: more iterations did not execute more instructions")
    return count
