import argparse
import pathlib
import re
import sys
import tomllib
from dataclasses import dataclass

BUILDS = ("all", "single-threaded")
KEYS = frozenset({"file", "builds", "reason", "cases", "issue"})
TEST_PATTERN = re.compile(
    r"\b(?:TEST|TEST_F|TEST_P|TYPED_TEST)\s*\(\s*(\w+)\s*,\s*(\w+)\s*\)")


@dataclass(frozen=True)
class Exclusion:
    file: str
    builds: str
    reason: str
    cases: tuple[str, ...]
    issue: int | None

    def applies(self, threaded):
        return self.builds == "all" or not threaded


def parse(text):
    document = tomllib.loads(text)
    unknown = set(document) - {"excluded"}
    if unknown:
        raise ValueError(f"unknown tables: {', '.join(sorted(unknown))}")
    entries = []
    for table in document.get("excluded", []):
        unknown = set(table) - KEYS
        if unknown:
            raise ValueError(f"unknown keys: {', '.join(sorted(unknown))}")
        file = table.get("file", "")
        if not file:
            raise ValueError("an entry has no file")
        reason = table.get("reason", "").strip()
        if not reason:
            raise ValueError(f"{file}: an entry has no reason")
        builds = table.get("builds", "all")
        if builds not in BUILDS:
            raise ValueError(f"{file}: builds must be one of {', '.join(BUILDS)}")
        cases = tuple(table.get("cases", ()))
        if "cases" in table and not cases:
            raise ValueError(f"{file}: cases is empty")
        entries.append(
            Exclusion(file, builds, reason, cases, table.get("issue")))
    return entries


def declared_cases(text):
    return {f"{suite}.{name}" for suite, name in TEST_PATTERN.findall(text)}


def excluded_files(entries, threaded):
    return sorted({entry.file for entry in entries
                   if not entry.cases and entry.applies(threaded)})


def case_filter(entries, threaded):
    patterns = []
    for entry in entries:
        if not entry.applies(threaded):
            continue
        for case in entry.cases:
            if "/" in case:
                patterns += [case, f"*/{case}"]
                continue
            suite, _, name = case.partition(".")
            patterns += [case, f"*/{case}/*", f"{suite}/*.{name}"]
    return "-" + ":".join(patterns) if patterns else ""


def umbra_test_files(root):
    return sorted(path.relative_to(root).as_posix()
                  for path in (root / "test/umbra").rglob("*_test.cc"))


def parameter_names(directory):
    return "".join(path.read_text(encoding="utf-8")
                   for path in sorted(directory.glob("*.cc")))


def check(root, entries, built, threaded):
    present = set(umbra_test_files(root))
    whole = set(excluded_files(entries, threaded))
    owners = {}
    for file in present:
        for case in declared_cases((root / file).read_text(encoding="utf-8")):
            owners.setdefault(case, set()).add(file)
    problems = []
    for file in sorted(present - built - whole):
        problems.append(
            f"{file} is neither built for WebAssembly nor listed as excluded")
    for entry in entries:
        path = root / entry.file
        if not path.is_file():
            problems.append(f"{entry.file} is listed but does not exist")
            continue
        declared = declared_cases(path.read_text(encoding="utf-8"))
        for case in sorted(entry.cases):
            name, _, parameter = case.partition("/")
            if name not in declared:
                problems.append(f"{entry.file} has no test case {case}")
                continue
            if parameter and f'"{parameter}"' not in parameter_names(path.parent):
                problems.append(f"{entry.file} has no parameter for {case}")
            others = owners.get(name, set()) - {entry.file}
            if others:
                problems.append(
                    f"{name} is also declared in {', '.join(sorted(others))}, "
                    "and the filter would leave it out there too")
        if not entry.applies(threaded):
            continue
        if not entry.cases and entry.file in built:
            problems.append(
                f"{entry.file} is listed as excluded but is built")
        if entry.cases and entry.file not in built:
            problems.append(
                f"{entry.file} has excluded cases but is not built")
    return problems


def main(arguments=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=("emit", "check"))
    parser.add_argument("--list", required=True, type=pathlib.Path)
    parser.add_argument("--threaded", action="store_true")
    parser.add_argument("--root", type=pathlib.Path)
    parser.add_argument("--built", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    options = parser.parse_args(arguments)
    try:
        entries = parse(options.list.read_text(encoding="utf-8"))
    except ValueError as error:
        print(f"{options.list}: {error}", file=sys.stderr)
        return 1
    if options.command == "emit":
        files = ";".join(excluded_files(entries, options.threaded))
        options.output.write_text(
            f'set(LUX_WASM_EXCLUDED_FILES "{files}")\n'
            f'set(LUX_TEST_FILTER "{case_filter(entries, options.threaded)}")\n',
            encoding="utf-8")
        return 0
    root = options.root.resolve()
    built = set()
    for line in options.built.read_text(encoding="utf-8").splitlines():
        path = pathlib.Path(line).resolve()
        if path.is_relative_to(root):
            built.add(path.relative_to(root).as_posix())
    problems = check(root, entries, built, options.threaded)
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
