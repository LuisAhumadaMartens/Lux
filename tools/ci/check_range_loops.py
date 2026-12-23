import pathlib
import re
import sys

from quality import ROOT, source_files

_TYPE = r"(?!auto\b)[\w:]+(?:\s*<[^;{}()]*>)?"
LOOP = re.compile(
    rf"\bfor\s*\(\s*(?:const\s+{_TYPE}|\b{_TYPE}\s+const)\s*&\s*"
    r"(?:\w+|\[[^\]]*\])\s*:\s*\{\s*"
    r'(?:u8|[uUL])?(?:R"|"(?:[^"\\\n]|\\.)*"(?!\w))')
MESSAGE = (
    "the loop variable is a reference to a temporary built from each string "
    "literal, which GCC rejects (-Wrange-loop-construct); declare it by value, "
    "for example std::string_view")


def lines(text):
    return [text.count("\n", 0, match.start()) + 1
            for match in LOOP.finditer(text)]


def violations(root, names):
    found = []
    for name in names:
        path = pathlib.Path(root) / name
        text = path.read_text(encoding="utf-8", errors="replace")
        found += [f"{name}:{line}: error: {MESSAGE}" for line in lines(text)]
    return found


def main():
    found = violations(ROOT, source_files())
    for violation in found:
        print(violation, file=sys.stderr)
    return int(bool(found))


if __name__ == "__main__":
    sys.exit(main())
