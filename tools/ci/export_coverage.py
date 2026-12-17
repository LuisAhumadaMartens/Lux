import argparse
import json
import pathlib
import re
import subprocess
import sys

EXCLUDED = re.compile(
    r"^(?:(?:test|perf|tools|third_party|vcpkg[^/]*|build[^/]*)/"
    r"|.*/generated/"
    r"|.*/test_support/"
    r"|.*_(?:test|benchmark|fuzzer)\.(?:cc|h|mm)$)")

BINARY_MAGICS = (
    b"\x7fELF",
    b"\xcf\xfa\xed\xfe",
    b"\xce\xfa\xed\xfe",
    b"\xca\xfe\xba\xbe",
)


def run(command):
    return subprocess.run(command, check=True, stdout=subprocess.PIPE,
                          text=True).stdout


def is_native_binary(path):
    try:
        with open(path, "rb") as stream:
            return stream.read(4) in BINARY_MAGICS
    except OSError:
        return False


def executables_from_ctest(listing, build_dir, is_binary=is_native_binary):
    build_dir = pathlib.Path(build_dir).resolve()
    found = set()
    for test in json.loads(listing).get("tests", []):
        command = test.get("command") or []
        if not command:
            continue
        path = pathlib.Path(command[0])
        if not path.is_absolute():
            continue
        path = path.resolve()
        if build_dir in path.parents and is_binary(path):
            found.add(path)
    return sorted(found)


def relative_source(path, root):
    root = pathlib.Path(root).resolve()
    candidate = pathlib.Path(path)
    if not candidate.is_absolute():
        candidate = root / candidate
    try:
        return candidate.resolve().relative_to(root).as_posix()
    except ValueError:
        return None


def filter_lcov(text, root):
    kept = []
    record = []
    keep = False
    for line in text.splitlines():
        if line.startswith("SF:"):
            relative = relative_source(line[3:], root)
            keep = relative is not None and not EXCLUDED.match(relative)
            record = ["SF:" + relative] if keep else []
            continue
        if line == "end_of_record":
            if keep:
                kept.extend(record)
                kept.append(line)
            record = []
            keep = False
            continue
        if keep:
            record.append(line)
    return "".join(line + "\n" for line in kept)


def line_totals(text):
    found = 0
    hit = 0
    for line in text.splitlines():
        if line.startswith("DA:"):
            found += 1
            fields = line[3:].split(",")
            if len(fields) >= 2 and int(fields[1]) > 0:
                hit += 1
    return found, hit


def summary(text):
    files = sum(1 for line in text.splitlines() if line.startswith("SF:"))
    found, hit = line_totals(text)
    percent = 100.0 * hit / found if found else 0.0
    return (f"Lines hit {hit} of {found} ({percent:.1f}%) "
            f"across {files} source files")


def merge_profiles(profiles, output, llvm_profdata):
    listing = output.with_suffix(".inputs")
    listing.write_text("".join(f"{path}\n" for path in profiles),
                       encoding="utf-8")
    run([llvm_profdata, "merge", "-sparse", "--input-files", str(listing),
         "-o", str(output)])
    listing.unlink()


def export_lcov(profile, executables, llvm_cov):
    objects = [str(executables[0])]
    for executable in executables[1:]:
        objects.extend(("-object", str(executable)))
    return run([llvm_cov, "export", "-format=lcov", "-instr-profile",
                str(profile), *objects])


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", required=True, type=pathlib.Path)
    parser.add_argument("--profile-dir", required=True, type=pathlib.Path)
    parser.add_argument("--source-root", default=pathlib.Path("."),
                        type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("--llvm-profdata", required=True)
    parser.add_argument("--llvm-cov", required=True)
    parser.add_argument("--ctest", default="ctest")
    args = parser.parse_args(argv)

    profiles = sorted(args.profile_dir.rglob("*.profraw"))
    if not profiles:
        parser.error(f"no coverage profiles were written under {args.profile_dir}")
    listing = run([args.ctest, "--test-dir", str(args.build_dir),
                   "--show-only=json-v1"])
    executables = executables_from_ctest(listing, args.build_dir)
    if not executables:
        parser.error(f"no instrumented test executables under {args.build_dir}")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    profile = args.output.with_suffix(".profdata")
    merge_profiles(profiles, profile, args.llvm_profdata)
    exported = export_lcov(profile, executables, args.llvm_cov)
    filtered = filter_lcov(exported, args.source_root)
    if not filtered:
        parser.error("the coverage export contains no Lux source files")
    args.output.write_text(filtered, encoding="utf-8")
    print(summary(filtered))
    return 0


if __name__ == "__main__":
    sys.exit(main())
