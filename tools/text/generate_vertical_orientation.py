import argparse
import re
import subprocess
import sys
from pathlib import Path

VALUES = {"R": "kRotated", "U": "kUpright", "Tu": "kTransformedUpright",
          "Tr": "kTransformedRotated"}
LINE = re.compile(
    r"^([0-9A-F]{4,6})(?:\.\.([0-9A-F]{4,6}))?\s*;\s*(R|U|Tu|Tr)\s*(?:#|$)")


def read_ranges(path):
    ranges = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        match = LINE.match(line)
        if not match:
            continue
        first = int(match.group(1), 16)
        last = int(match.group(2) or match.group(1), 16)
        if match.group(3) != "R":
            ranges.append((first, last, match.group(3)))
    ranges.sort()
    merged = []
    for first, last, value in ranges:
        if merged and merged[-1][1] + 1 == first and merged[-1][2] == value:
            merged[-1] = (merged[-1][0], last, value)
        else:
            merged.append((first, last, value))
    for before, after in zip(merged, merged[1:]):
        if before[1] >= after[0]:
            raise ValueError("overlapping ranges at U+%04X" % after[0])
    return merged


def render(ranges):
    lines = [
        '#include "umbra/text/vertical_orientation.h"',
        "",
        "#include <array>",
        "#include <span>",
        "",
        "namespace umbra::text::internal {",
        "namespace {",
        "",
        "constexpr std::array<VerticalOrientationRange, %d> kRanges = {{"
        % len(ranges),
    ]
    for first, last, value in ranges:
        lines.append("    {.first = 0x%04x, .last = 0x%04x, .value = "
                     "VerticalOrientation::%s}," % (first, last, VALUES[value]))
    lines += [
        "}};",
        "",
        "}",
        "",
        "std::span<const VerticalOrientationRange> VerticalOrientationRanges() {",
        "  return kRanges;",
        "}",
        "",
        "}",
        "",
    ]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--clang-format", default="clang-format")
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    formatted = subprocess.run(
        [arguments.clang_format, "--assume-filename=table.cc"],
        input=render(read_ranges(arguments.input)),
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    output = Path(arguments.output)
    if arguments.check:
        if not output.is_file() or output.read_text() != formatted:
            sys.stderr.write("%s is out of date\n" % output)
            return 1
        return 0
    output.write_text(formatted)
    return 0


if __name__ == "__main__":
    sys.exit(main())
