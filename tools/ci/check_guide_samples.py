import argparse
import pathlib
import re
import sys

FENCE_OPEN = re.compile(r"^```[A-Za-z0-9+_-]*\s+title=\"([^\"]+)\"\s*$")
FENCE_CLOSE = "```"


def samples(text):
    found = []
    lines = text.splitlines(keepends=True)
    index = 0
    while index < len(lines):
        match = FENCE_OPEN.match(lines[index].rstrip("\n"))
        index += 1
        if not match:
            continue
        start = index
        while index < len(lines) and lines[index].rstrip("\n") != FENCE_CLOSE:
            index += 1
        found.append((match.group(1), "".join(lines[start:index]), start))
        index += 1
    return found


def check(root, guides):
    problems = []
    for guide in guides:
        relative = guide.relative_to(root).as_posix()
        for path, body, line in samples(guide.read_text(encoding="utf-8")):
            source = root / path
            if not source.is_file():
                problems.append(
                    f"{relative}:{line}: sample {path} does not exist")
            elif source.read_text(encoding="utf-8") != body:
                problems.append(
                    f"{relative}:{line}: sample differs from {path}")
    return problems


def main(argv):
    parser = argparse.ArgumentParser(
        description="Check that guide code samples match the compiled files.")
    parser.add_argument("--root", type=pathlib.Path,
                        default=pathlib.Path(__file__).resolve().parents[2])
    arguments = parser.parse_args(argv)
    root = arguments.root.resolve()
    problems = check(root, sorted((root / "docs").rglob("*.md")))
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
