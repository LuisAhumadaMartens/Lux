import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCES = pathlib.Path("antumbra/android/compose/src/main/kotlin")
STRINGS = pathlib.Path("antumbra/generated/ui_strings/android/res/values/strings.xml")

LITERALS = (
    ("size", re.compile(r"(?<![\w.])\d+(?:\.\d+)?[fL]?\s*\.\s*(?:dp|sp|em)\b")),
    ("size", re.compile(r"\b(?:Dp|TextUnit)\s*\(\s*\d")),
    ("colour", re.compile(r"\bColor\s*\(\s*(?:0[xX]|\d)")),
    (
        "colour",
        re.compile(r"\bColor\s*\.\s*(?:Black|DarkGray|Gray|LightGray|White|Red|Green|Blue|Yellow|Cyan|Magenta)\b"),
    ),
)


def literal_violations(source):
    violations = []
    for number, line in enumerate(source.splitlines(), start=1):
        for kind, pattern in LITERALS:
            if pattern.search(line):
                violations.append((number, kind))
                break
    return violations


def string_names(resources):
    return set(re.findall(r'<string name="([^"]+)"', resources))


def mapped_names(sources):
    return set(re.findall(r"\bR\.string\.(\w+)", sources))


def check(root):
    problems = []
    combined = []
    for path in sorted((root / SOURCES).rglob("*.kt")):
        source = path.read_text(encoding="utf-8")
        combined.append(source)
        for number, kind in literal_violations(source):
            relative = path.relative_to(root).as_posix()
            problems.append(f"{relative}:{number}: hard-coded {kind}; take it from a design token")
    if not combined:
        problems.append(f"{SOURCES.as_posix()}: no Kotlin sources found")
    names = string_names((root / STRINGS).read_text(encoding="utf-8"))
    mapped = mapped_names("\n".join(combined))
    for name in sorted(names - mapped):
        problems.append(f"{STRINGS.as_posix()}: {name} has no entry in the Compose string table")
    return problems


def main():
    problems = check(ROOT)
    for problem in problems:
        print(problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
