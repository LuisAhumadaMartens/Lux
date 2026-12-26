import json
import os
import re
import subprocess
import sys

OWNER = "LuisAhumadaMartens"
CANONICAL = OWNER + "/Lux"
STALE = re.compile(re.escape(OWNER) + r"/lux(?![\w-])")
HUNK = re.compile(r"^@@ -\S+ \+(?P<start>\d+)")


def added_lines(diff):
    path = None
    number = 0
    in_header = False
    for line in diff.split("\n"):
        if line.startswith("diff --git "):
            in_header = True
            path = None
        elif hunk := HUNK.match(line):
            in_header = False
            number = int(hunk.group("start"))
        elif in_header:
            if line.startswith("+++ b/"):
                path = line[len("+++ b/"):].rstrip("\t")
        elif line.startswith("+"):
            yield path, number, line[1:]
            number += 1


def violations(diff):
    return [(path, number) for path, number, text in added_lines(diff) if STALE.search(text)]


def read_diff(base, head, cwd=None):
    result = subprocess.run(
        ["git", "-c", "core.quotepath=false", "diff", "--unified=0", "--no-color",
         "--no-ext-diff", "--no-textconv", "--src-prefix=a/", "--dst-prefix=b/",
         f"{base}...{head}"],
        check=True, capture_output=True, cwd=cwd)
    return result.stdout.decode("utf-8", errors="replace")


def main():
    if os.environ.get("GITHUB_EVENT_NAME") != "pull_request":
        print("Not a pull request: nothing to check.")
        return 0
    with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as handle:
        pull = json.load(handle)["pull_request"]
    found = violations(read_diff(pull["base"]["sha"], pull["head"]["sha"]))
    for path, number in found:
        print(f"::error file={path},line={number}::{path}:{number} spells the repository "
              f"with its old casing. Write {CANONICAL}.", file=sys.stderr)
    if found:
        return 1
    print(f"No added line spells {CANONICAL} with its old casing.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
