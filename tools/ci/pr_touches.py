import fnmatch
import sys

from classify_changes import changed_files


def touches(paths, patterns):
    if not paths:
        return True
    return any(fnmatch.fnmatchcase(path, pattern) for path in paths for pattern in patterns)


def main(argv):
    if len(argv) < 2:
        print("usage: pr_touches.py PATTERN...", file=sys.stderr)
        return 2
    print(f"run={'true' if touches(changed_files(), argv[1:]) else 'false'}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
