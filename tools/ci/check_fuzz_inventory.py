import argparse
import fnmatch
import json
import pathlib
import re
import subprocess
import sys

import fuzz_batch

SOURCE_SUFFIXES = (".cc", ".mm")
SOURCE_ROOTS = ("umbra/", "penumbra/", "antumbra/")
TARGET_REGISTRATION = re.compile(r"^\s*NAME\s+([a-z][a-z0-9_]*_fuzzer)\s*$",
                                 re.MULTILINE)
README_ROW = re.compile(r"^\|\s*`([a-z][a-z0-9_]*_fuzzer)`", re.MULTILINE)
TARGET_CALL = re.compile(r"lux_add_fuzz_target\((.*?)\)", re.DOTALL)
KEYWORDS = {"NAME", "SOURCES", "CORPUS", "LIBRARIES", "DICT"}
REGRESSIONS = re.compile(r"^test/fuzz/(.+/regressions)/")


def tracked_files(root):
    output = subprocess.run(["git", "ls-files"], cwd=root, check=True,
                            capture_output=True, text=True).stdout
    return sorted(output.splitlines())


def registered_targets(cmake_text):
    return sorted(set(TARGET_REGISTRATION.findall(cmake_text)))


def replayed_corpora(cmake_text):
    corpora = set()
    for call in TARGET_CALL.findall(cmake_text):
        keyword = None
        for token in call.split():
            if token in KEYWORDS:
                keyword = token
            elif keyword == "CORPUS":
                corpora.add(token.rstrip("/"))
    return corpora


def regression_problems(files, corpora):
    problems = []
    for directory in sorted({match.group(1) for match in
                             map(REGRESSIONS.match, files) if match}):
        if directory not in corpora:
            problems.append(
                f"test/fuzz/{directory} is not a CORPUS of any target in "
                "test/fuzz/CMakeLists.txt, so CI never replays it")
    return problems


def documented_targets(readme_text):
    return sorted(set(README_ROW.findall(readme_text)))


def matches(path, patterns):
    return any(fnmatch.fnmatchcase(path, pattern) for pattern in patterns)


def candidate_sources(files, scan):
    excluded = re.compile(scan["excluded_pattern"])
    name = re.compile(scan["name_pattern"])
    roots = tuple(root.rstrip("/") + "/" for root in scan["roots"])
    result = []
    for path in files:
        if not path.startswith(SOURCE_ROOTS) or not path.endswith(
                SOURCE_SUFFIXES):
            continue
        if excluded.search(path):
            continue
        stem = path.rsplit("/", 1)[-1].rsplit(".", 1)[0]
        if path.startswith(roots) or name.search(stem):
            result.append(path)
    return result


def check(inventory, files, targets, documented):
    problems = []
    target_set = set(targets)
    modules = inventory["modules"]
    exemptions = inventory["exemptions"]
    claimed = set()
    for module in modules:
        label = f"module {module['name']!r}"
        if not module["targets"]:
            problems.append(f"{label} lists no fuzz target")
        if "fuzz_build_gap" in module and not str(
                module["fuzz_build_gap"]).strip():
            problems.append(f"{label} has an empty fuzz_build_gap")
        for target in module["targets"]:
            claimed.add(target)
            if target not in target_set:
                problems.append(
                    f"{label} names {target}, which test/fuzz/CMakeLists.txt "
                    "does not register")
        for pattern in module["sources"]:
            if not any(fnmatch.fnmatchcase(path, pattern) for path in files):
                problems.append(f"{label} source {pattern} matches no file")
    for exemption in exemptions:
        if not exemption["reason"].strip():
            problems.append(
                f"exemption {exemption['sources']} needs a reason")
        for pattern in exemption["sources"]:
            if not any(fnmatch.fnmatchcase(path, pattern) for path in files):
                problems.append(f"exemption source {pattern} matches no file")
    covered_patterns = [pattern for module in modules
                        for pattern in module["sources"]]
    covered_patterns += [pattern for exemption in exemptions
                         for pattern in exemption["sources"]]
    for path in candidate_sources(files, inventory["scan"]):
        if not matches(path, covered_patterns):
            problems.append(
                f"{path} looks like a parser of untrusted input but no module "
                "in tools/ci/fuzz_inventory.json lists it; register a fuzz "
                "target and add the module, or add an exemption with a reason")
    for target in sorted(target_set - claimed):
        problems.append(
            f"{target} is registered but no module in "
            "tools/ci/fuzz_inventory.json claims it")
    for target in sorted(target_set - set(documented)):
        problems.append(f"{target} has no row in test/fuzz/README.md")
    for target in sorted(set(documented) - target_set):
        problems.append(
            f"test/fuzz/README.md documents {target}, which is not registered")
    return problems


def build_problems(inventory, built):
    problems = []
    for module in inventory["modules"]:
        missing = [target for target in module["targets"]
                   if target not in built]
        gap = bool(str(module.get("fuzz_build_gap", "")).strip())
        label = f"module {module['name']!r}"
        if missing and not gap:
            problems.append(
                f"{label} has no fuzz_build_gap, but the fuzz build does not "
                f"register {', '.join(missing)}")
        if gap and not missing:
            problems.append(
                f"{label} has a fuzz_build_gap, but the fuzz build registers "
                "all of its targets; remove the gap")
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Fail when a parser of untrusted input has no fuzz target.")
    parser.add_argument("--root", type=pathlib.Path,
                        default=pathlib.Path(__file__).resolve().parents[2])
    parser.add_argument(
        "--build-dir", type=pathlib.Path, default=None,
        help="A configured fuzz build directory: also compare the targets it "
        "registers with the inventory")
    arguments = parser.parse_args(argv)
    root = arguments.root
    inventory = json.loads(
        (root / "tools/ci/fuzz_inventory.json").read_text(encoding="utf-8"))
    cmake_text = (root / "test/fuzz/CMakeLists.txt").read_text(
        encoding="utf-8")
    readme_text = (root / "test/fuzz/README.md").read_text(encoding="utf-8")
    targets = registered_targets(cmake_text)
    files = tracked_files(root)
    problems = check(inventory, files, targets,
                     documented_targets(readme_text))
    problems += regression_problems(files, replayed_corpora(cmake_text))
    if arguments.build_dir is not None:
        built = fuzz_batch.discover_targets(arguments.build_dir)
        problems += build_problems(inventory, built)
    for problem in problems:
        print(problem, file=sys.stderr)
    modules = len(inventory["modules"])
    print(f"{modules} parser modules and {len(targets)} fuzz targets checked, "
          f"{len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
