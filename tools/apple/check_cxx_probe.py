import argparse
import json
import pathlib
import sys

FLOORS = {"iOS": 17, "tvOS": 17, "Darwin": 14}
REQUIRED = ("print", "format_floating_point")
LABELS = {"iOS": "iOS", "tvOS": "tvOS", "Darwin": "macOS"}


def major(version):
    return int(version.split(".")[0])


def check(data):
    system = data.get("target_system")
    if system not in FLOORS:
        return [f"Unknown target system {system!r}."]
    errors = []
    if major(data["deployment_target"]) != FLOORS[system]:
        errors.append(
            f"{LABELS[system]} was probed at {data['deployment_target']}, "
            f"not at the floor {FLOORS[system]}.")
    results = {feature["probe"]: feature["result"] for feature in data["features"]}
    for probe in REQUIRED:
        if results.get(probe) != "supported":
            errors.append(
                f"{probe} is {results.get(probe, 'missing')} for "
                f"{LABELS[system]} {data['deployment_target']}.")
    return errors


def summary(documents):
    lines = ["| Target | Toolchain | Mode | " + " | ".join(REQUIRED) + " |",
             "|--------|-----------|------|" + "|".join("---" for _ in REQUIRED) + "|"]
    for data in documents:
        results = {feature["probe"]: feature["result"] for feature in data["features"]}
        lines.append(
            f"| {LABELS.get(data['target_system'], data['target_system'])} "
            f"{data['deployment_target']} | {data['apple_toolchain']} "
            f"{data['apple_toolchain_version']}, {data['standard_library']} "
            f"{data['standard_library_version']} | {data['mode']} | "
            + " | ".join(results.get(probe, "missing") for probe in REQUIRED) + " |")
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("results", nargs="+", type=pathlib.Path)
    args = parser.parse_args(argv)
    documents = [json.loads(path.read_text(encoding="utf-8")) for path in args.results]
    print(summary(documents))
    errors = [error for data in documents for error in check(data)]
    seen = {data["target_system"] for data in documents}
    errors += [f"No result for {LABELS[system]}." for system in sorted(FLOORS.keys() - seen)]
    for error in errors:
        print(error, file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
