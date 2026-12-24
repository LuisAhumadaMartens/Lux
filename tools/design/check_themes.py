import argparse
import json
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
THEMES = "themes"
FOLDER = re.compile(r"^[a-z0-9][a-z0-9-]*$")
IDENTIFIER = re.compile(r"^[a-z][a-z0-9]*(\.[a-z][a-z0-9]*)+$")


def read_json(path, problems):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        problems.append(f"{path.name}: {error}")
        return None


def read_index(root):
    problems = []
    index = root / THEMES / "index.json"
    document = read_json(index, problems)
    if problems:
        return [], problems
    if not isinstance(document, dict) or set(document) != {"format", "themes"}:
        return [], [f"{THEMES}/index.json must hold exactly format and themes"]
    if document["format"] != 1:
        problems.append(f"{THEMES}/index.json: format must be 1")
    entries = document["themes"]
    if not isinstance(entries, list) or not entries:
        problems.append(f"{THEMES}/index.json: themes must list at least one theme")
        return [], problems
    ids = set()
    paths = set()
    checked = []
    for position, entry in enumerate(entries):
        where = f"{THEMES}/index.json themes[{position}]"
        if not isinstance(entry, dict) or set(entry) != {"id", "path"}:
            problems.append(f"{where} must hold exactly id and path")
            continue
        identifier, folder = entry["id"], entry["path"]
        if not isinstance(identifier, str) or not IDENTIFIER.match(identifier):
            problems.append(f"{where}: id must be a reverse-DNS identifier")
            continue
        if not isinstance(folder, str) or not FOLDER.match(folder):
            problems.append(f"{where}: path must be a folder name in lower case")
            continue
        if identifier in ids:
            problems.append(f"{where}: id {identifier} is listed twice")
        if folder in paths:
            problems.append(f"{where}: path {folder} is listed twice")
        ids.add(identifier)
        paths.add(folder)
        checked.append((identifier, folder))
    return checked, problems


def check_entries(root, entries):
    problems = []
    for identifier, folder in entries:
        directory = root / THEMES / folder
        if not directory.is_dir():
            problems.append(f"{THEMES}/index.json lists {folder}, which is not a folder under {THEMES}/")
            continue
        manifest = directory / "theme.json"
        if not manifest.is_file():
            problems.append(f"{THEMES}/{folder}/theme.json is missing")
            continue
        found = []
        document = read_json(manifest, found)
        problems.extend(f"{THEMES}/{folder}/{message}" for message in found)
        if isinstance(document, dict) and document.get("id") != identifier:
            problems.append(f"{THEMES}/{folder}/theme.json has id {document.get('id')!r}, "
                            f"but {THEMES}/index.json lists {identifier!r}")
    return problems


def check_unlisted(root, entries):
    listed = {folder for _, folder in entries}
    base = root / THEMES
    return [
        f"{THEMES}/{path.name} is not listed in {THEMES}/index.json"
        for path in sorted(base.iterdir())
        if path.is_dir() and path.name not in listed
    ]


OUTPUTS = (("pack", ".lux"), ("compile", ".luxc"))


def output_path(root, folder, suffix):
    return root / THEMES / f"{folder}{suffix}"


def check_outputs(root, entries):
    problems = []
    listed = {folder for _, folder in entries}
    base = root / THEMES
    for _, suffix in OUTPUTS:
        for _, folder in entries:
            if (base / folder).is_dir() and not output_path(root, folder, suffix).is_file():
                problems.append(f"{THEMES}/{folder}{suffix} is missing; run check_themes.py --tool <lux-theme> --update")
        for path in sorted(base.glob(f"*{suffix}")):
            if path.stem not in listed:
                problems.append(f"{THEMES}/{path.name} has no listed theme folder")
    return problems


def build(tool, command, directory, output):
    return subprocess.run(
        [tool, command, "--strict", "-o", str(output), str(directory)],
        capture_output=True, text=True, check=False)


def check_drift(root, entries, tool):
    problems = []
    with tempfile.TemporaryDirectory() as scratch:
        for _, folder in entries:
            directory = root / THEMES / folder
            for command, suffix in OUTPUTS:
                committed = output_path(root, folder, suffix)
                if not directory.is_dir() or not committed.is_file():
                    continue
                output = pathlib.Path(scratch) / f"{folder}{suffix}"
                result = build(tool, command, directory, output)
                if result.returncode != 0 or not output.is_file():
                    problems.append(f"lux-theme {command} {THEMES}/{folder} exited with {result.returncode}")
                elif output.read_bytes() != committed.read_bytes():
                    problems.append(f"{THEMES}/{folder}{suffix} is out of date; run check_themes.py --tool <lux-theme> --update")
    return problems


def update_outputs(root, entries, tool):
    problems = []
    for _, folder in entries:
        directory = root / THEMES / folder
        if not directory.is_dir():
            continue
        for command, suffix in OUTPUTS:
            result = build(tool, command, directory, output_path(root, folder, suffix))
            if result.returncode != 0:
                problems.append(f"lux-theme {command} {THEMES}/{folder} exited with {result.returncode}")
    return problems


def check_with_tool(root, entries, tool):
    problems = []
    for _, folder in entries:
        directory = root / THEMES / folder
        if not directory.is_dir():
            continue
        result = subprocess.run(
            [tool, "check", "--strict", str(directory)],
            capture_output=True, text=True, check=False)
        errors = [line for line in result.stderr.splitlines() if line.startswith("error ")]
        if result.returncode != 0:
            problems.append(f"lux-theme check --strict {THEMES}/{folder} exited with {result.returncode}")
            problems.extend(f"  {line}" for line in errors[:20])
    return problems


def run(root, tool=None, update=False):
    entries, problems = read_index(root)
    problems.extend(check_entries(root, entries))
    if (root / THEMES).is_dir():
        problems.extend(check_unlisted(root, entries))
    if problems:
        return problems
    if tool is not None:
        problems.extend(check_with_tool(root, entries, tool))
        if problems:
            return problems
        if update:
            return update_outputs(root, entries, tool) + check_outputs(root, entries)
    problems.extend(check_outputs(root, entries))
    if tool is not None and not problems:
        problems.extend(check_drift(root, entries, tool))
    return problems


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--tool", help="path to the lux-theme binary; checks every theme strictly and its committed bundle and compiled data for drift")
    parser.add_argument("--update", action="store_true", help="with --tool, rewrite the committed bundles and compiled data instead of checking them")
    arguments = parser.parse_args(argv)
    if arguments.update and arguments.tool is None:
        parser.error("--update needs --tool")
    problems = run(ROOT, arguments.tool, arguments.update)
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
