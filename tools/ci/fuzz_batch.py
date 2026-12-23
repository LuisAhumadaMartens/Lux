import argparse
import concurrent.futures
import fnmatch
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time

import run_fuzz_target

ALL_TARGET_INPUTS = (
    "test/fuzz/CMakeLists.txt",
    "test/fuzz/fuzz_target.h",
    "test/fuzz/demux_fuzz_support.h",
    "test/fuzz/replay_main.cc",
    "cmake/LuxFuzz.cmake",
    "tools/ci/run_fuzz_target.py",
    "tools/ci/fuzz_batch.py",
)
FUZZ_TARGET_DIR = re.compile(r"^test/fuzz/([a-z][a-z0-9_]*_fuzzer)/")
CACHE_VALUE = re.compile(r"^(LUX_FUZZ_[A-Z_]+):[A-Z]+=(.*)$", re.MULTILINE)
IGNORED_COVERAGE = r"(/vcpkg|/build/|/test/fuzz/|_test\.|/usr/|/Applications/)"


def parse_arguments(argv):
    parser = argparse.ArgumentParser(
        description="Run every libFuzzer target against a persistent corpus.")
    parser.add_argument("--build-dir", required=True, type=pathlib.Path)
    parser.add_argument("--root", type=pathlib.Path,
                        default=pathlib.Path(__file__).resolve().parents[2])
    parser.add_argument("--store", required=True, type=pathlib.Path)
    parser.add_argument("--report-dir", required=True, type=pathlib.Path)
    parser.add_argument("--seconds", required=True,
                        type=run_fuzz_target.positive)
    parser.add_argument("--parallel", default=1, type=run_fuzz_target.positive)
    parser.add_argument("--target", action="append", default=[])
    parser.add_argument("--changed-files", type=pathlib.Path)
    parser.add_argument("--prune", action="store_true")
    parser.add_argument("--llvm-profdata")
    parser.add_argument("--llvm-cov")
    parser.add_argument("--require-module-coverage", action="store_true")
    return parser.parse_args(argv)


def fuzz_budget(build_dir):
    cache = (build_dir / "CMakeCache.txt").read_text(encoding="utf-8")
    values = dict(CACHE_VALUE.findall(cache))
    return int(values["LUX_FUZZ_RSS_LIMIT_MB"]), int(values["LUX_FUZZ_TIMEOUT"])


def option_values(command, option):
    return [command[index + 1] for index, value in enumerate(command)
            if value == option and index + 1 < len(command)]


def smoke_targets(ctest_json):
    targets = {}
    for test in ctest_json["tests"]:
        if not test["name"].startswith("fuzz_smoke."):
            continue
        command = test["command"]
        name = option_values(command, "--name")[0]
        dictionary = option_values(command, "--dict")
        targets[name] = {
            "executable": option_values(command, "--executable")[0],
            "corpus": option_values(command, "--corpus"),
            "dict": dictionary[0] if dictionary else None,
        }
    return targets


def discover_targets(build_dir):
    output = subprocess.run(
        ["ctest", "--test-dir", str(build_dir), "-R", "^fuzz_smoke\\.",
         "--show-only=json-v1"],
        check=True, capture_output=True, text=True).stdout
    return smoke_targets(json.loads(output))


def is_parser_header(path):
    return path.endswith((".h", ".hh", ".hpp")) and path.startswith(
        ("umbra/", "penumbra/"))


def selected_for_path(inventory, path, directory):
    for module in inventory["modules"]:
        for pattern in module["sources"]:
            if (pattern.rsplit("/", 1)[0] == directory
                    or fnmatch.fnmatchcase(path, pattern)):
                return True
    return False


def select_targets(inventory, targets, changed):
    if changed is None:
        return sorted(targets)
    if any(path in ALL_TARGET_INPUTS for path in changed):
        return sorted(targets)
    selected = set()
    for path in changed:
        match = FUZZ_TARGET_DIR.match(path)
        if match:
            selected.add(match.group(1))
        directory = path.rsplit("/", 1)[0] if "/" in path else ""
        for module in inventory["modules"]:
            for pattern in module["sources"]:
                same_directory = pattern.rsplit("/", 1)[0] == directory
                if same_directory or fnmatch.fnmatchcase(path, pattern):
                    selected.update(module["targets"])
        if is_parser_header(path) and not selected_for_path(
                inventory, path, directory):
            return sorted(targets)
    return sorted(selected & set(targets))


def libfuzzer_command(spec, store, seeds, reports, budget):
    rss_limit_mb, timeout, seconds = budget
    command = [
        str(pathlib.Path(spec["executable"]).resolve()),
        f"-max_total_time={seconds}",
        f"-rss_limit_mb={rss_limit_mb}",
        f"-malloc_limit_mb={rss_limit_mb}",
        f"-timeout={timeout}",
        "-print_final_stats=1",
        f"-artifact_prefix={reports.resolve()}{os.sep}",
    ]
    if spec["dict"]:
        command.append(f"-dict={pathlib.Path(spec['dict']).resolve()}")
    command.append(str(store.resolve()))
    command.extend(str(path.resolve()) for path in seeds)
    return command


def fresh(path):
    shutil.rmtree(path, ignore_errors=True)
    path.mkdir(parents=True)
    return path


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


MERGE_LOG = "merge.log"


def prune(spec, store, seeds, work):
    pruned = fresh(work / "pruned")
    existing = {path.name for path in work.iterdir()}
    log_path = work / MERGE_LOG
    command = [str(pathlib.Path(spec["executable"]).resolve()), "-merge=1",
               f"-artifact_prefix={work.resolve()}{os.sep}",
               str(pruned.resolve()), str(store.resolve())]
    command.extend(str(path.resolve()) for path in seeds)
    with log_path.open("wb") as log:
        completed = subprocess.run(command, stdout=log,
                                   stderr=subprocess.STDOUT, check=False)
    scan = run_fuzz_target.scan_log(log_path)
    artifacts = sorted(path for path in work.iterdir()
                       if path.name not in existing
                       and path.name != MERGE_LOG)
    kind = run_fuzz_target.classify(scan["signatures"], artifacts)
    if kind is None and completed.returncode != 0:
        kind = "crash"
    if kind is not None:
        return {"pruned": False, "finding": kind,
                "reproducers": [
                    {"file": path.name, "sha256": sha256(path)}
                    for path in artifacts if path.name.startswith(f"{kind}-")]}
    if not any(pruned.iterdir()):
        return {"pruned": False, "finding": None, "reproducers": []}
    shutil.rmtree(store)
    shutil.move(str(pruned), str(store))
    return {"pruned": True, "finding": None, "reproducers": []}


def run_target(name, spec, arguments, budget):
    reports = fresh(arguments.report_dir / "targets" / name)
    store = arguments.store / name
    store.mkdir(parents=True, exist_ok=True)
    seeds = [pathlib.Path(path) for path in spec["corpus"]]
    command = libfuzzer_command(spec, store, seeds, reports,
                                (budget[0], budget[1], arguments.seconds))
    environment = os.environ.copy()
    profiles = arguments.report_dir / "profraw" / name
    profiles.mkdir(parents=True, exist_ok=True)
    environment["LLVM_PROFILE_FILE"] = str(
        profiles.resolve() / "%p-%m.profraw")
    log_path = reports / run_fuzz_target.LOG
    start = time.monotonic()
    with log_path.open("wb") as log:
        completed = subprocess.run(command, stdout=log,
                                   stderr=subprocess.STDOUT, check=False,
                                   env=environment, cwd=reports)
    seconds = round(time.monotonic() - start, 1)
    scan = run_fuzz_target.scan_log(log_path)
    artifacts = sorted(path for path in reports.iterdir()
                       if path.name != run_fuzz_target.LOG)
    kind = run_fuzz_target.classify(scan["signatures"], artifacts)
    result = {
        "target": name,
        "seconds": seconds,
        "exit_code": completed.returncode,
        "finding": kind,
        "stage": "fuzz",
        "stats": scan["stats"],
        "reproducers": [
            {"file": path.name, "sha256": sha256(path)} for path in artifacts
            if kind and path.name.startswith(f"{kind}-")],
        "corpus_files": sum(1 for path in store.rglob("*") if path.is_file()),
        "pruned": False,
    }
    if kind is None and completed.returncode != 0:
        result["finding"] = "crash"
    if arguments.prune and result["finding"] is None:
        outcome = prune(spec, store, seeds, reports)
        result["pruned"] = outcome["pruned"]
        if outcome["finding"] is not None:
            result["finding"] = outcome["finding"]
            result["stage"] = "prune"
            result["reproducers"] = outcome["reproducers"]
        result["corpus_files"] = sum(
            1 for path in store.rglob("*") if path.is_file())
    return result


def module_coverage(export, inventory, root):
    files = {}
    for entry in export["data"][0]["files"]:
        path = pathlib.PurePath(os.path.normpath(entry["filename"]))
        try:
            relative = path.relative_to(root).as_posix()
        except ValueError:
            relative = path.as_posix()
        lines = entry["summary"]["lines"]
        files[relative] = (lines["covered"], lines["count"])
    rows = []
    for module in inventory["modules"]:
        covered = count = reached = 0
        matched = []
        for relative, (hit, total) in sorted(files.items()):
            if any(fnmatch.fnmatchcase(relative, pattern)
                   for pattern in module["sources"]):
                matched.append(relative)
                covered += hit
                count += total
                reached += 1 if hit else 0
        rows.append({
            "module": module["name"],
            "targets": len(module["targets"]),
            "files": len(matched),
            "reached": reached,
            "covered": covered,
            "lines": count,
        })
    return rows


def coverage_table(rows):
    lines = ["| Parser module | Targets | Files reached | Lines covered |",
             "|---|---|---|---|"]
    for row in rows:
        percent = (f"{100 * row['covered'] / row['lines']:.1f}%"
                   if row["lines"] else "not linked")
        lines.append(f"| {row['module']} | {row['targets']} | "
                     f"{row['reached']} of {row['files']} | {percent} |")
    return "\n".join(lines) + "\n"


def unfuzzed_modules(rows, inventory, built):
    problems = []
    gaps = []
    for row, module in zip(rows, inventory["modules"]):
        if not any(target in built for target in module["targets"]):
            reason = "none of its fuzz targets is in this build"
        elif not row["lines"]:
            reason = "no fuzz target links its sources"
        elif not row["reached"]:
            reason = "no run reached its sources"
        else:
            continue
        gap = module.get("fuzz_build_gap")
        if gap:
            gaps.append(f"- {module['name']}: {reason}. {gap}")
        else:
            problems.append(f"- {module['name']}: {reason}.")
    return problems, gaps


def module_report(problems, gaps):
    text = ""
    if problems:
        text += ("\n### Parser modules that this run did not fuzz\n\n"
                 + "\n".join(problems) + "\n")
    if gaps:
        text += ("\n### Known gaps in the fuzz build\n\n"
                 + "\n".join(gaps) + "\n")
    return text


def write_coverage(arguments, targets, inventory):
    profiles = sorted((arguments.report_dir / "profraw").rglob("*.profraw"))
    if not profiles or not arguments.llvm_profdata or not arguments.llvm_cov:
        return None
    merged = arguments.report_dir / "merged.profdata"
    subprocess.run([arguments.llvm_profdata, "merge", "-sparse", "-o",
                    str(merged)] + [str(path) for path in profiles],
                   check=True)
    executables = [str(pathlib.Path(targets[name]["executable"]).resolve())
                   for name in sorted(targets)]
    command = [arguments.llvm_cov, "export", "-summary-only",
               f"-instr-profile={merged}",
               f"-ignore-filename-regex={IGNORED_COVERAGE}", executables[0]]
    for executable in executables[1:]:
        command.extend(["-object", executable])
    export = json.loads(subprocess.run(
        command, check=True, capture_output=True, text=True).stdout)
    rows = module_coverage(export, inventory, arguments.root.resolve())
    table = coverage_table(rows)
    (arguments.report_dir / "coverage.md").write_text(table, encoding="utf-8")
    return table, rows


def summary_table(results):
    lines = ["| Target | Seconds | Executions | Corpus files | Finding |",
             "|---|---|---|---|---|"]
    for result in results:
        executed = result["stats"].get("number_of_executed_units", 0)
        lines.append(f"| `{result['target']}` | {result['seconds']} | "
                     f"{executed} | {result['corpus_files']} | "
                     f"{result['finding'] or 'none'} |")
    return "\n".join(lines) + "\n"


def collect_findings(results, report_dir):
    findings = []
    for result in results:
        if not result["finding"]:
            continue
        kept = report_dir / "findings" / result["target"]
        kept.mkdir(parents=True, exist_ok=True)
        for reproducer in result["reproducers"]:
            shutil.copy2(report_dir / "targets" / result["target"]
                         / reproducer["file"], kept / reproducer["file"])
        findings.append({"target": result["target"],
                         "kind": result["finding"],
                         "stage": result["stage"],
                         "reproducers": result["reproducers"]})
    return findings


def main(argv=None):
    arguments = parse_arguments(argv)
    inventory = json.loads((arguments.root / "tools/ci/fuzz_inventory.json")
                           .read_text(encoding="utf-8"))
    targets = discover_targets(arguments.build_dir)
    changed = None
    if arguments.changed_files:
        changed = arguments.changed_files.read_text(
            encoding="utf-8").split()
    names = arguments.target or select_targets(inventory, targets, changed)
    names = list(dict.fromkeys(names))
    unknown = sorted(set(names) - set(targets))
    if unknown:
        print(f"unknown fuzz targets: {', '.join(unknown)}", file=sys.stderr)
        return 2
    arguments.report_dir.mkdir(parents=True, exist_ok=True)
    if not names:
        (arguments.report_dir / "findings.json").write_text("[]\n")
        print("no fuzz target is affected by the change")
        return 0
    budget = fuzz_budget(arguments.build_dir)
    with concurrent.futures.ThreadPoolExecutor(arguments.parallel) as pool:
        results = list(pool.map(
            lambda name: run_target(name, targets[name], arguments, budget),
            names))
    findings = collect_findings(results, arguments.report_dir)
    (arguments.report_dir / "findings.json").write_text(
        json.dumps(findings, indent=2) + "\n", encoding="utf-8")
    table = summary_table(results)
    written = write_coverage(arguments, targets, inventory)
    coverage = "\n" + written[0] if written else ""
    problems = []
    if arguments.require_module_coverage:
        if written:
            problems, gaps = unfuzzed_modules(written[1], inventory,
                                              set(targets))
            coverage += module_report(problems, gaps)
        else:
            problems = ["- no coverage profile was written, so module "
                        "coverage cannot be checked."]
            coverage += module_report(problems, [])
    (arguments.report_dir / "summary.md").write_text(
        table + coverage, encoding="utf-8")
    sys.stdout.write(table + coverage)
    for finding in findings:
        print(f"{finding['target']}: {finding['kind']} "
              f"({finding['stage']} stage)", file=sys.stderr)
    for problem in problems:
        print(f"parser module not fuzzed {problem[2:]}", file=sys.stderr)
    return 1 if findings or problems else 0


if __name__ == "__main__":
    sys.exit(main())
