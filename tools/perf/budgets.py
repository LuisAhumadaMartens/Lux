import argparse
import json
import re
import stat
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "conformance"))

import instruction_count
import live_start
import playback_profile
import rebuffer
import seek_latency
import yaml_subset

DEFAULT_BUDGETS = ROOT / "perf" / "budgets.yaml"
CODEOWNERS = ROOT / ".github" / "CODEOWNERS"
WASM_SIZE_BUDGETS = ROOT / "tools" / "wasm" / "size-budgets.json"
WASM_STARTUP_BUDGETS = ROOT / "tools" / "site" / "scripts" / "wasm-startup-report-budgets.json"

SCHEMA = 1
GATES = ("ci", "device", "report")
STATUSES = ("measured", "pending")
PLATFORMS = ("desktop", "web", "android", "google-tv", "ios", "tvos", "windows")
UNITS = ("bytes", "ns", "ms", "count", "permille", "percent")
METRICS = (
    "ttff", "seek-latency", "rebuffer-ratio", "dropped-frames", "cpu", "gpu",
    "memory", "peak-memory", "package-size", "startup", "microbenchmark", "parser-instructions")
REQUIRED_METRICS = frozenset(METRICS)
TOP_FIELDS = {"schema", "device_classes", "budgets"}
COMMON_FIELDS = {
    "id", "title", "platform", "device_class", "metric", "unit", "status", "owner",
    "gate"}
MEASURED_FIELDS = COMMON_FIELDS | {"source", "baseline", "baselined", "limit", "enforced_by"}
PENDING_FIELDS = COMMON_FIELDS | {"reason"}
ID = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*")
OWNER = re.compile(r"[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?")
DATE = re.compile(r"20[0-9]{2}-(?:0[1-9]|1[0-2])-(?:0[1-9]|[12][0-9]|3[01])")
SOURCE_KINDS = {
    "artifact-size": 1,
    "benchmark": 2,
    "callgrind": 2,
    "file-size": 1,
    "install-size": 1,
    "wasm-size": 3,
    "wasm-memory": 1,
    "js-heap": 1,
    "report": 1,
    "first-frame": 2,
    "live-first-frame": 1,
    "playback-profile": 2,
    "seek-latency": 2,
    "rebuffer": 2,
    "gpu-time": 2,
    "gpu-use": 2,
}
GPU_COUNTERS = {"gpu-time": ("added_gpu_ns", "ns"), "gpu-use": ("gpu_busy_permille", "permille")}
START_MODES = ("cold", "warm")
CLI_EXECUTABLE = "antumbra/apps/lux-cli/lux-cli"
WARM_RUNS = 5
FIRST_FRAME_TIMEOUT_S = 60
PROFILE_RUNS = 3
ARTIFACTS = ("wasm", "mjs")
ENCODINGS = ("raw", "gzip", "brotli")
NS_PER_UNIT = {"ns": 1.0, "us": 1e3, "ms": 1e6, "s": 1e9}
DEFAULT_REPETITIONS = 5
DEFAULT_MIN_TIME = "0.1s"


class BudgetError(Exception):
    pass


def load_budgets(path):
    try:
        return yaml_subset.load(Path(path).read_text(encoding="utf-8"))
    except (OSError, yaml_subset.YamlSubsetError) as error:
        raise BudgetError(f"{path}: {error}") from error


def is_count(value):
    return isinstance(value, int) and not isinstance(value, bool)


def split_source(source):
    kind, _, rest = source.partition(":")
    if kind not in SOURCE_KINDS:
        return kind, None
    parts = rest.split(":", SOURCE_KINDS[kind] - 1) if rest else []
    if len(parts) != SOURCE_KINDS[kind] or not all(parts):
        return kind, None
    return kind, parts


def json_value(path, keys):
    node = json.loads(Path(path).read_text(encoding="utf-8"))
    for key in keys:
        if not isinstance(node, dict) or key not in node:
            return None
        node = node[key]
    return node


def linked_limit(kind, parts, root):
    if kind == "wasm-size":
        variant, artifact, encoding = parts
        return json_value(root / WASM_SIZE_BUDGETS.relative_to(ROOT), [variant, artifact, encoding])
    section = "wasmHeapBudgets" if kind == "wasm-memory" else "jsHeapBudgets"
    return json_value(root / WASM_STARTUP_BUDGETS.relative_to(ROOT), [section, parts[0]])


def check_fields(entry, label, problems):
    if entry["status"] == "measured":
        required = COMMON_FIELDS | {"source", "baseline", "baselined"}
        allowed = MEASURED_FIELDS
    else:
        required = allowed = PENDING_FIELDS
    for field in sorted(required - set(entry)):
        problems.append(f"{label}: missing field {field!r}")
    for field in sorted(set(entry) - allowed):
        problems.append(f"{label}: unexpected field {field!r} for status {entry['status']!r}")


def check_measured(entry, label, root, problems):
    source = entry.get("source")
    kind, parts = split_source(source) if isinstance(source, str) else (None, None)
    if parts is None:
        problems.append(f"{label}: source {source!r} is not one of "
                        f"{', '.join(sorted(SOURCE_KINDS))} with the right arguments")
    baseline = entry.get("baseline")
    lowest = 0 if entry.get("metric") == "dropped-frames" else 1
    if not is_count(baseline) or baseline < lowest:
        problems.append(f"{label}: baseline must be an integer of at least {lowest}")
    if not isinstance(entry.get("baselined"), str) or not DATE.fullmatch(entry["baselined"]):
        problems.append(f"{label}: baselined must be a quoted YYYY-MM-DD date")
    gate = entry.get("gate")
    limit = entry.get("limit")
    if gate in ("ci", "device"):
        if not is_count(limit) or limit <= 0:
            problems.append(f"{label}: gate {gate} needs a positive integer limit")
        elif is_count(baseline) and limit < baseline:
            problems.append(f"{label}: limit {limit} is below the baseline {baseline}")
    elif "limit" in entry:
        problems.append(f"{label}: a report gate has no limit")
    if gate == "ci":
        enforced_by = entry.get("enforced_by")
        if not isinstance(enforced_by, str) or not (root / enforced_by).is_file():
            problems.append(f"{label}: enforced_by must name an existing file")
    elif "enforced_by" in entry:
        problems.append(f"{label}: only a ci gate names enforced_by")
    if kind in ("artifact-size", "install-size") and (
            gate, entry.get("metric"), entry.get("unit")) != ("ci", "package-size", "bytes"):
        problems.append(f"{label}: {kind} needs a ci package-size budget in bytes")
    if kind in GPU_COUNTERS and (gate, entry.get("metric"), entry.get("unit")) != (
            "device", "gpu", GPU_COUNTERS[kind][1]):
        problems.append(f"{label}: {kind} budgets are device gpu budgets "
                        f"in {GPU_COUNTERS[kind][1]}")
    if kind == "callgrind" and (gate, entry.get("metric"), entry.get("unit")) != (
            "ci", "parser-instructions", "count"):
        problems.append(f"{label}: callgrind budgets are ci parser-instructions budgets in count")
    if kind == "first-frame" and parts is not None:
        if parts[0] not in START_MODES:
            problems.append(f"{label}: first-frame takes cold or warm and a fixture path")
        elif not (root / parts[1]).is_file():
            problems.append(f"{label}: first-frame fixture {parts[1]!r} does not exist")
        if gate != "device" or entry.get("unit") != "ms" or entry.get("metric") != "ttff":
            problems.append(f"{label}: first-frame budgets are ttff budgets in ms on the device gate")
    if kind == "live-first-frame" and parts is not None:
        if parts[0] not in START_MODES:
            problems.append(f"{label}: live-first-frame takes cold or warm")
        if gate != "device" or entry.get("unit") != "ms" or entry.get("metric") != "ttff":
            problems.append(f"{label}: live-first-frame budgets are ttff budgets in ms on the "
                            f"device gate")
    if kind == "playback-profile" and parts is not None:
        profile, measure = parts
        if profile not in playback_profile.PROFILES or measure not in playback_profile.MEASURES:
            problems.append(f"{label}: playback-profile takes one of "
                            f"{', '.join(playback_profile.PROFILES)} and one of "
                            f"{', '.join(playback_profile.MEASURES)}")
        elif (entry.get("metric") != measure or gate != "device"
              or entry.get("unit") != playback_profile.MEASURES[measure]):
            problems.append(f"{label}: a {measure} playback-profile budget is a {measure} budget "
                            f"in {playback_profile.MEASURES[measure]} on the device gate")
    if kind == "seek-latency" and parts is not None:
        if parts[0] not in playback_profile.PROFILES or parts[1] not in seek_latency.STATISTICS:
            problems.append(f"{label}: seek-latency takes one of "
                            f"{', '.join(playback_profile.PROFILES)} and one of "
                            f"{', '.join(seek_latency.STATISTICS)}")
        if gate != "device" or entry.get("unit") != "ms" or entry.get("metric") != "seek-latency":
            problems.append(f"{label}: seek-latency budgets are seek-latency budgets in ms on "
                            f"the device gate")
    if kind == "rebuffer" and parts is not None:
        profile, percent = parts
        if (profile not in playback_profile.PROFILES or not re.fullmatch("[0-9]+", percent)
                or not rebuffer.MIN_LINK_PERCENT <= int(percent) <= rebuffer.MAX_LINK_PERCENT):
            problems.append(f"{label}: rebuffer takes one of {', '.join(playback_profile.PROFILES)} "
                            f"and a link rate of {rebuffer.MIN_LINK_PERCENT} to "
                            f"{rebuffer.MAX_LINK_PERCENT} percent of the clip bitrate")
        if gate != "device" or entry.get("unit") != "permille" or entry.get("metric") != "rebuffer-ratio":
            problems.append(f"{label}: rebuffer budgets are rebuffer-ratio budgets in permille on "
                            f"the device gate")
    if kind in ("wasm-size", "wasm-memory", "js-heap") and parts is not None:
        if kind == "wasm-size" and (parts[1] not in ARTIFACTS or parts[2] not in ENCODINGS):
            problems.append(f"{label}: wasm-size takes a variant, wasm or mjs, and raw, gzip or brotli")
        elif gate != "ci":
            problems.append(f"{label}: {kind} budgets are enforced by CI")
        else:
            linked = linked_limit(kind, parts, root)
            if linked != limit:
                problems.append(f"{label}: limit {limit} differs from the checked-in budget {linked}")


def check_pending(entry, label, problems):
    reason = entry.get("reason")
    if not isinstance(reason, str) or len(reason.strip()) < 20:
        problems.append(f"{label}: a pending budget needs a reason of at least 20 characters")


def validate(document, root=ROOT):
    problems = []
    if not isinstance(document, dict):
        return ["the document must be a mapping"]
    if document.get("schema") != SCHEMA:
        problems.append(f"schema must be {SCHEMA}")
    for field in sorted(set(document) - TOP_FIELDS):
        problems.append(f"unexpected top-level field {field!r}")
    classes = document.get("device_classes")
    if not isinstance(classes, dict) or not classes:
        problems.append("device_classes must be a non-empty mapping")
        classes = {}
    for name, description in classes.items():
        if not ID.fullmatch(name) or not isinstance(description, str) or len(description) < 20:
            problems.append(f"device class {name!r} needs a lowercase id and a description")
    budgets = document.get("budgets")
    if not isinstance(budgets, list) or not budgets:
        problems.append("budgets must be a non-empty list")
        return problems
    owners = set(re.findall(r"@([A-Za-z0-9-]+)", (root / CODEOWNERS.relative_to(ROOT)).read_text(
        encoding="utf-8"))) if (root / CODEOWNERS.relative_to(ROOT)).is_file() else None
    seen = set()
    used_classes = set()
    metrics = set()
    for index, entry in enumerate(budgets):
        label = f"budgets[{index}]"
        if not isinstance(entry, dict):
            problems.append(f"{label}: must be a mapping")
            continue
        identifier = entry.get("id")
        if isinstance(identifier, str) and ID.fullmatch(identifier):
            label = identifier
            if identifier in seen:
                problems.append(f"{label}: duplicate id")
            seen.add(identifier)
        else:
            problems.append(f"{label}: id must be lowercase words joined by hyphens")
        if entry.get("status") not in STATUSES:
            problems.append(f"{label}: status must be one of {', '.join(STATUSES)}")
            continue
        check_fields(entry, label, problems)
        if not isinstance(entry.get("title"), str) or len(entry["title"]) < 10:
            problems.append(f"{label}: title is missing or too short")
        for field, allowed in (("platform", PLATFORMS), ("unit", UNITS), ("metric", METRICS),
                               ("gate", GATES)):
            if entry.get(field) not in allowed:
                problems.append(f"{label}: {field} must be one of {', '.join(allowed)}")
        if entry.get("device_class") not in classes:
            problems.append(f"{label}: device_class {entry.get('device_class')!r} is not defined")
        else:
            used_classes.add(entry["device_class"])
        owner = entry.get("owner")
        if not isinstance(owner, str) or not OWNER.fullmatch(owner):
            problems.append(f"{label}: owner must be a GitHub login")
        elif owners is not None and owner not in owners:
            problems.append(f"{label}: owner {owner!r} is not in .github/CODEOWNERS")
        metrics.add(entry.get("metric"))
        if entry["status"] == "measured":
            check_measured(entry, label, root, problems)
        else:
            check_pending(entry, label, problems)
    for name in sorted(set(classes) - used_classes):
        problems.append(f"device class {name!r} is used by no budget")
    for metric in sorted(REQUIRED_METRICS - metrics):
        problems.append(f"no budget covers the metric {metric!r}")
    return problems


def gated(document, gates):
    return [entry for entry in document["budgets"]
            if entry["status"] == "measured" and entry["gate"] in gates and "limit" in entry]


def compare(document, values, gates=("ci", "device"), allow_missing=False):
    failures = []
    for entry in gated(document, gates):
        value = values.get(entry["id"])
        if value is None:
            if not allow_missing:
                failures.append(f"{entry['id']}: no measurement")
            continue
        if isinstance(value, bool) or not isinstance(value, (int, float)) or value < 0:
            failures.append(f"{entry['id']}: invalid measurement {value!r}")
        elif value > entry["limit"]:
            failures.append(
                f"{entry['id']}: {value} {entry['unit']} exceeds the limit {entry['limit']}"
                f" (baseline {entry['baseline']})")
    return failures


def benchmark_requests(document, source_kind="benchmark"):
    requests = {}
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == source_kind:
            requests.setdefault(parts[0], {})[parts[1]] = entry
    return requests


def find_executable(build_dir, name):
    matches = sorted(path for path in Path(build_dir).rglob(name)
                     if path.is_file() and path.stat().st_mode & 0o111)
    if not matches:
        raise BudgetError(f"no executable {name!r} under {build_dir}")
    return matches[0]


def median_cpu_ns(document_json):
    samples = {}
    for run in document_json.get("benchmarks", []):
        if run.get("run_type") != "iteration":
            continue
        unit = run.get("time_unit")
        if unit not in NS_PER_UNIT:
            raise BudgetError(f"{run.get('name')!r} reports in unknown unit {unit!r}")
        samples.setdefault(run["name"], []).append(float(run["cpu_time"]) * NS_PER_UNIT[unit])
    return {name: statistics.median(values) for name, values in samples.items()}


def run_benchmark(build_dir, executable, names, options=()):
    pattern = "^(" + "|".join(re.escape(name) for name in sorted(names)) + ")$"
    with tempfile.TemporaryDirectory() as scratch:
        output = Path(scratch) / "result.json"
        result = subprocess.run(
            [str(find_executable(build_dir, executable)),
             f"--benchmark_filter={pattern}", *options,
             f"--benchmark_out={output}", "--benchmark_out_format=json"],
            capture_output=True, text=True, check=False)
        if result.returncode != 0:
            raise BudgetError(f"{executable} failed: {result.stderr.strip()[-400:]}")
        return json.loads(output.read_text(encoding="utf-8"))


def collect_benchmarks(document, build_dir, repetitions=DEFAULT_REPETITIONS,
                       min_time=DEFAULT_MIN_TIME):
    values = {}
    for executable, wanted in sorted(benchmark_requests(document).items()):
        medians = median_cpu_ns(run_benchmark(
            build_dir, executable, wanted,
            (f"--benchmark_repetitions={repetitions}", f"--benchmark_min_time={min_time}")))
        for name, entry in wanted.items():
            if name not in medians:
                raise BudgetError(f"{executable} did not report {name!r}")
            values[entry["id"]] = round(medians[name])
    return values


def collect_gpu_time(document, build_dir):
    values = {}
    for kind, (counter, _) in GPU_COUNTERS.items():
        for executable, wanted in sorted(benchmark_requests(document, kind).items()):
            runs = {}
            for run in run_benchmark(build_dir, executable, wanted).get("benchmarks", []):
                if run.get("error_occurred"):
                    raise BudgetError(
                        f"{executable}: {run.get('name')}: {run.get('error_message')}")
                runs[run.get("name")] = run
            for name, entry in wanted.items():
                measured = runs.get(name, {}).get(counter)
                if measured is None:
                    raise BudgetError(f"{executable} did not report {counter} for {name!r}")
                values[entry["id"]] = max(1, round(measured))
    return values


def collect_instructions(document, build_dir, runner=instruction_count.run_callgrind):
    values = {}
    for executable, wanted in sorted(benchmark_requests(document, "callgrind").items()):
        path = find_executable(build_dir, executable)
        for name, entry in sorted(wanted.items()):
            try:
                values[entry["id"]] = instruction_count.per_iteration(path, name, runner)
            except instruction_count.InstructionError as error:
                raise BudgetError(str(error)) from error
    return values


def collect_file_sizes(document, build_dir):
    values = {}
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == "file-size":
            path = Path(build_dir) / parts[0]
            if not path.is_file():
                raise BudgetError(f"{path} does not exist")
            values[entry["id"]] = path.stat().st_size
    return values


def first_frame_requests(document):
    requests = {}
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == "first-frame":
            requests.setdefault(parts[1], {})[parts[0]] = entry
    return requests


def time_to_first_frame_ns(evidence_path):
    loadstart = None
    for line in Path(evidence_path).read_text(encoding="utf-8").splitlines():
        record = json.loads(line)
        if loadstart is None:
            if record.get("kind") == "media_event" and record.get("event") == "loadstart":
                loadstart = record["t"]
        elif record.get("kind") == "video_presented":
            return record["t"] - loadstart
    raise BudgetError(f"{evidence_path}: no video_presented record after loadstart")


def run_first_frame(executable, source, options=()):
    with tempfile.TemporaryDirectory() as scratch:
        evidence = Path(scratch) / "evidence.jsonl"
        try:
            result = subprocess.run(
                [str(executable), "--headless", "--evidence", str(evidence), *options, str(source)],
                capture_output=True, text=True, check=False, timeout=FIRST_FRAME_TIMEOUT_S)
        except subprocess.TimeoutExpired as error:
            raise BudgetError(f"lux-cli did not finish {source} within "
                              f"{FIRST_FRAME_TIMEOUT_S} s") from error
        if result.returncode != 0:
            raise BudgetError(f"lux-cli failed on {source}: {result.stderr.strip()[-400:]}")
        return time_to_first_frame_ns(evidence)


def to_milliseconds(nanoseconds):
    return max(1, round(nanoseconds / 1e6))


def start_values(wanted, samples):
    values = {}
    if "cold" in wanted:
        values[wanted["cold"]["id"]] = to_milliseconds(samples[0])
    if "warm" in wanted:
        values[wanted["warm"]["id"]] = to_milliseconds(statistics.median(samples[1:]))
    return values


def cli_executable(build_dir):
    executable = Path(build_dir) / CLI_EXECUTABLE
    if not executable.is_file():
        raise BudgetError(f"{executable} does not exist")
    return executable


def collect_first_frame(document, build_dir, root=ROOT, warm_runs=WARM_RUNS):
    values = {}
    requests = first_frame_requests(document)
    if not requests:
        return values
    executable = cli_executable(build_dir)
    for fixture, wanted in sorted(requests.items()):
        samples = [run_first_frame(executable, root / fixture) for _ in range(1 + warm_runs)]
        values.update(start_values(wanted, samples))
    return values


def live_first_frame_requests(document):
    requests = {}
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == "live-first-frame":
            requests[parts[0]] = entry
    return requests


def collect_live_first_frame(document, build_dir, warm_runs=WARM_RUNS, origin=live_start.origin):
    wanted = live_first_frame_requests(document)
    if not wanted:
        return {}
    executable = cli_executable(build_dir)
    try:
        with tempfile.TemporaryDirectory() as scratch, origin() as url:
            options = ("--scenario", str(live_start.write_scenario(scratch)))
            samples = [run_first_frame(executable, url, options) for _ in range(1 + warm_runs)]
    except live_start.LiveStartError as error:
        raise BudgetError(str(error)) from error
    return start_values(wanted, samples)


def profile_requests(document):
    requests = {}
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == "playback-profile":
            requests.setdefault(parts[0], {})[parts[1]] = entry
    return requests


def collect_playback_profiles(document, build_dir, fixture_dir=None, runs=PROFILE_RUNS,
                              ffmpeg=None, runner=playback_profile.run_player):
    values = {}
    requests = profile_requests(document)
    if not requests:
        return values
    executable = Path(build_dir) / CLI_EXECUTABLE
    if not executable.is_file():
        raise BudgetError(f"{executable} does not exist")
    directory = Path(fixture_dir) if fixture_dir else Path(build_dir) / "perf-fixtures"
    try:
        for profile, wanted in sorted(requests.items()):
            fixture = playback_profile.generate_fixture(profile, directory, ffmpeg)
            medians = playback_profile.measure(executable, fixture, runs, runner)
            for measure, entry in wanted.items():
                values[entry["id"]] = round(medians[measure])
    except playback_profile.ProfileError as error:
        raise BudgetError(str(error)) from error
    return values


def seek_requests(document):
    requests = {}
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == "seek-latency":
            requests.setdefault(parts[0], {})[parts[1]] = entry
    return requests


def collect_seek_latency(document, build_dir, fixture_dir=None, runs=PROFILE_RUNS,
                         ffmpeg=None, runner=seek_latency.run_seeks):
    values = {}
    requests = seek_requests(document)
    if not requests:
        return values
    executable = Path(build_dir) / CLI_EXECUTABLE
    if not executable.is_file():
        raise BudgetError(f"{executable} does not exist")
    directory = Path(fixture_dir) if fixture_dir else Path(build_dir) / "perf-fixtures"
    try:
        for profile, wanted in sorted(requests.items()):
            fixture = playback_profile.generate_fixture(profile, directory, ffmpeg)
            medians = seek_latency.measure(executable, fixture, profile, runs, runner)
            for statistic, entry in wanted.items():
                values[entry["id"]] = max(1, round(medians[statistic]))
    except (playback_profile.ProfileError, seek_latency.SeekError) as error:
        raise BudgetError(str(error)) from error
    return values


def rebuffer_requests(document):
    requests = []
    for entry in document["budgets"]:
        if entry["status"] != "measured":
            continue
        kind, parts = split_source(entry["source"])
        if kind == "rebuffer":
            requests.append((parts[0], int(parts[1]), entry))
    return requests


def collect_rebuffer(document, build_dir, fixture_dir=None, runs=PROFILE_RUNS,
                     ffmpeg=None, runner=rebuffer.run_shaped):
    values = {}
    requests = rebuffer_requests(document)
    if not requests:
        return values
    executable = Path(build_dir) / CLI_EXECUTABLE
    if not executable.is_file():
        raise BudgetError(f"{executable} does not exist")
    directory = Path(fixture_dir) if fixture_dir else Path(build_dir) / "perf-fixtures"
    try:
        for profile, percent, entry in sorted(requests, key=lambda request: request[:2]):
            fixture = playback_profile.generate_fixture(profile, directory, ffmpeg)
            ratio = rebuffer.measure(executable, fixture, profile, percent, runs, runner)
            values[entry["id"]] = max(1, round(ratio))
    except (playback_profile.ProfileError, rebuffer.RebufferError) as error:
        raise BudgetError(str(error)) from error
    return values


def read_values(path):
    document = json.loads(Path(path).read_text(encoding="utf-8"))
    values = document.get("values") if isinstance(document, dict) else None
    if not isinstance(values, dict):
        raise BudgetError(f"{path}: expected an object with a 'values' mapping")
    return values


def write_values(path, values):
    Path(path).write_text(json.dumps({"values": values}, indent=2, sort_keys=True) + "\n",
                          encoding="utf-8")


def summary(document):
    counts = {}
    for entry in document["budgets"]:
        key = (entry["platform"], entry["status"])
        counts[key] = counts.get(key, 0) + 1
    lines = ["| Platform | Measured | Pending |", "|---|---:|---:|"]
    for platform in PLATFORMS:
        measured = counts.get((platform, "measured"), 0)
        pending = counts.get((platform, "pending"), 0)
        if measured or pending:
            lines.append(f"| {platform} | {measured} | {pending} |")
    return "\n".join(lines)


def command_validate(arguments):
    document = load_budgets(arguments.budgets)
    problems = validate(document)
    for problem in problems:
        print(f"error: {problem}", file=sys.stderr)
    if problems:
        return 1
    print(summary(document))
    return 0


def command_collect(arguments):
    document = load_budgets(arguments.budgets)
    problems = validate(document)
    if problems:
        raise BudgetError("; ".join(problems))
    values = {}
    if arguments.kind == "instructions":
        values.update(collect_instructions(document, arguments.build_dir))
    if arguments.kind in ("benchmarks", "all"):
        values.update(collect_benchmarks(document, arguments.build_dir, arguments.repetitions,
                                         arguments.min_time))
    if arguments.kind in ("gpu-time", "all"):
        values.update(collect_gpu_time(document, arguments.build_dir))
    if arguments.kind in ("sizes", "all"):
        values.update(collect_file_sizes(document, arguments.build_dir))
    if arguments.kind in ("first-frame", "all"):
        values.update(collect_first_frame(document, arguments.build_dir))
    if arguments.kind in ("live-first-frame", "all"):
        values.update(collect_live_first_frame(document, arguments.build_dir))
    if arguments.kind in ("playback-profile", "all"):
        values.update(collect_playback_profiles(document, arguments.build_dir,
                                                arguments.fixture_dir, arguments.profile_runs))
    if arguments.kind in ("seek-latency", "all"):
        values.update(collect_seek_latency(document, arguments.build_dir,
                                           arguments.fixture_dir, arguments.profile_runs))
    if arguments.kind in ("rebuffer", "all"):
        values.update(collect_rebuffer(document, arguments.build_dir,
                                       arguments.fixture_dir, arguments.profile_runs))
    write_values(arguments.output, values)
    print(f"wrote {len(values)} measurements to {arguments.output}")
    return 0


def command_check(arguments):
    document = load_budgets(arguments.budgets)
    problems = validate(document)
    if problems:
        raise BudgetError("; ".join(problems))
    gates = ("ci", "device") if arguments.gate == "all" else (arguments.gate,)
    values = read_values(arguments.results)
    if arguments.source:
        selected = [entry for entry in gated(document, gates)
                    if split_source(entry["source"])[0] == arguments.source]
        if not selected:
            raise BudgetError(f"no {arguments.gate} budget has a {arguments.source} source")
        document = {**document, "budgets": selected}
        for entry in selected:
            print(f"{entry['id']}: {values.get(entry['id'], 'not measured')} {entry['unit']}"
                  f" (baseline {entry['baseline']}, limit {entry['limit']})")
        sys.stdout.flush()
    failures = compare(document, values, gates, arguments.allow_missing)
    for failure in failures:
        print(f"over budget: {failure}", file=sys.stderr)
    if failures:
        return 1
    print(f"{len(gated(document, gates))} budgets within their limits")
    return 0


def command_check_benchmark(arguments):
    document = load_budgets(arguments.budgets)
    problems = validate(document)
    if problems:
        raise BudgetError("; ".join(problems))
    gates = ("ci", "device")
    matches = [entry for entry in gated(document, gates)
               if entry["id"] == arguments.budget_id
               and split_source(entry["source"])[0] == "benchmark"]
    if not matches:
        raise BudgetError(f"{arguments.budget_id}: no measured benchmark budget with a limit")
    selected = {"budgets": matches}
    values = collect_benchmarks(selected, arguments.build_dir)
    write_values(arguments.output, values)
    failures = compare(selected, values, gates)
    if failures:
        print(f"over budget: {failures[0]}", file=sys.stderr)
        return 1
    value = values[arguments.budget_id]
    print(f"{arguments.budget_id}: {value} ns (limit {matches[0]['limit']})")
    return 0


def command_check_artifact_size(arguments):
    document = load_budgets(arguments.budgets)
    problems = validate(document)
    if problems:
        raise BudgetError("; ".join(problems))
    matches = [entry for entry in gated(document, ("ci",))
               if entry["id"] == arguments.budget_id
               and split_source(entry["source"])[0] == "artifact-size"]
    if not matches:
        raise BudgetError(f"{arguments.budget_id}: no measured CI artifact-size budget")
    path = Path(arguments.path)
    if not path.is_file():
        raise BudgetError(f"{path}: expected an artifact file")
    size = path.stat().st_size
    if size == 0:
        raise BudgetError(f"{path}: artifact is empty")
    failures = compare({"budgets": matches}, {arguments.budget_id: size}, ("ci",))
    if failures:
        print(f"over budget: {failures[0]}", file=sys.stderr)
        return 1
    print(f"{arguments.budget_id}: {size} bytes (limit {matches[0]['limit']})")
    return 0


def install_tree_size(directory):
    size = 0
    for path in directory.iterdir():
        info = path.lstat()
        if stat.S_ISDIR(info.st_mode):
            size += install_tree_size(path)
        elif stat.S_ISREG(info.st_mode):
            size += info.st_size
    return size


def command_measure_install_size(arguments):
    size = install_tree_size(Path(arguments.prefix))
    if size == 0:
        raise BudgetError(f"{arguments.prefix}: install tree has no file content")
    budget_id = "size-desktop-install-linux"
    write_values(arguments.output, {budget_id: size})
    print(f"{budget_id}: {size} bytes")
    return 0


def build_parser():
    parser = argparse.ArgumentParser(description="Validate, collect and check perf/budgets.yaml.")
    parser.add_argument("--budgets", default=str(DEFAULT_BUDGETS))
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("validate").set_defaults(handler=command_validate)
    collect = commands.add_parser("collect")
    collect.add_argument("kind", choices=("benchmarks", "instructions", "sizes", "first-frame",
                                         "live-first-frame", "playback-profile", "seek-latency",
                                         "rebuffer", "gpu-time", "all"))
    collect.add_argument("--build-dir", required=True)
    collect.add_argument("--output", required=True)
    collect.add_argument("--repetitions", type=int, default=DEFAULT_REPETITIONS)
    collect.add_argument("--min-time", default=DEFAULT_MIN_TIME)
    collect.add_argument("--fixture-dir")
    collect.add_argument("--profile-runs", type=int, default=PROFILE_RUNS)
    collect.set_defaults(handler=command_collect)
    check = commands.add_parser("check")
    check.add_argument("--results", required=True)
    check.add_argument("--gate", choices=("ci", "device", "all"), default="all")
    check.add_argument("--allow-missing", action="store_true")
    check.add_argument("--source", choices=sorted(SOURCE_KINDS))
    check.set_defaults(handler=command_check)
    benchmark = commands.add_parser("check-benchmark")
    benchmark.add_argument("budget_id")
    benchmark.add_argument("--build-dir", required=True)
    benchmark.add_argument("--output", required=True)
    benchmark.set_defaults(handler=command_check_benchmark)
    artifact = commands.add_parser("check-artifact-size")
    artifact.add_argument("budget_id")
    artifact.add_argument("path")
    artifact.set_defaults(handler=command_check_artifact_size)
    install = commands.add_parser("measure-install-size")
    install.add_argument("prefix")
    install.add_argument("--output", required=True)
    install.set_defaults(handler=command_measure_install_size)
    return parser


def main(argv=None):
    arguments = build_parser().parse_args(argv)
    try:
        return arguments.handler(arguments)
    except (BudgetError, OSError, json.JSONDecodeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
