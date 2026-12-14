import argparse
import json
import pathlib
import subprocess
import sys
import tempfile

import swift_package

BASELINE = pathlib.Path(__file__).resolve().parent / "swift-api" / "LuxConsumer.api.json"
ALLOWLIST = pathlib.Path(__file__).resolve().parent / "swift-api" / "breakage-allowlist.txt"
BREAKING_MARKER = "[#api-digester-breaking-change]"
SLICE = "ios-simulator-arm64"


def digester(consumer, slice_name, *extra):
    return subprocess.run(
        [
            swift_package.tool("swift-api-digester"),
            *swift_package.compiler_arguments(consumer, slice_name, "-module"),
            "-swift-only",
            *extra,
        ],
        capture_output=True,
        text=True,
    )


def normalise(document):
    document["ABIRoot"].pop("tool_arguments", None)
    return json.dumps(document, indent=2, ensure_ascii=False) + "\n"


def dump(consumer, slice_name, output):
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as directory:
        raw = pathlib.Path(directory) / "api.json"
        result = digester(consumer, slice_name, "-dump-sdk", "-o", str(raw))
        if result.returncode != 0:
            raise SystemExit(result.stdout + result.stderr)
        document = json.loads(raw.read_text(encoding="utf-8"))
    output.write_text(normalise(document), encoding="utf-8")


def breaking_changes(diagnostics):
    return [line for line in diagnostics.splitlines() if BREAKING_MARKER in line or "error:" in line]


def check(consumer, slice_name, baseline, allowlist):
    result = digester(
        consumer,
        slice_name,
        "-diagnose-sdk",
        "-baseline-path", str(baseline),
        "-breakage-allowlist-path", str(allowlist),
        "-compiler-style-diags",
    )
    if result.returncode != 0:
        raise SystemExit(result.stdout + result.stderr)
    changes = breaking_changes(result.stdout + result.stderr)
    if changes:
        raise SystemExit(
            "Unreviewed API changes against " + str(baseline) + ":\n" + "\n".join(changes)
            + "\nRegenerate the baseline with tools/apple/swift_api_digester.py dump after review."
        )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=["dump", "check"])
    parser.add_argument("--consumer", type=pathlib.Path, required=True)
    parser.add_argument("--slice", default=SLICE, choices=sorted(swift_package.SLICES))
    parser.add_argument("--baseline", type=pathlib.Path, default=BASELINE)
    parser.add_argument("--allowlist", type=pathlib.Path, default=ALLOWLIST)
    arguments = parser.parse_args()
    if arguments.command == "dump":
        dump(arguments.consumer, arguments.slice, arguments.baseline)
    else:
        check(arguments.consumer, arguments.slice, arguments.baseline, arguments.allowlist)


if __name__ == "__main__":
    sys.exit(main())
