import argparse
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
EXAMPLES = "test/themes/guide"
GUIDES = ("docs/guides/theme-fonts.md", "docs/guides/theme-icons.md")
STARTING_THEME = "themes/daylight"
PATCH = "theme.patch.json"
FACE = "test/antumbra/desktop_ui/captions/noto_sans_hebrew_subset.ttf"
FACE_LICENCE = "test/antumbra/desktop_ui/captions/noto_sans_hebrew_OFL.txt"
SUPPLIED = {"fonts": {"fonts/hebrew.ttf": FACE, "fonts/ofl.txt": FACE_LICENCE}}
SOURCE_ROOTS = ("umbra/theme", "antumbra/apps/lux-theme")
FENCE = re.compile(r"^```(json|xml)\b([^\n]*)\n(.*?)^```", re.MULTILINE | re.DOTALL)
TITLE = re.compile(r"title=\"([^\"]+)\"")
RULE = re.compile(r"`(theme\.[a-z_]+\.[a-z_.]+)`")


def merge(target, patch):
    for key, value in patch.items():
        if isinstance(value, dict) and isinstance(target.get(key), dict):
            merge(target[key], value)
        else:
            target[key] = value


def example_names(root):
    return sorted(path.name for path in (root / EXAMPLES).iterdir() if path.is_dir())


def example_files(root):
    return sorted(
        path.relative_to(root).as_posix()
        for path in (root / EXAMPLES).rglob("*") if path.is_file())


def compose(root, name, destination):
    source = root / EXAMPLES / name
    shutil.copytree(root / STARTING_THEME, destination)
    shutil.copytree(source, destination, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns(PATCH))
    for path, supplied in SUPPLIED.get(name, {}).items():
        (destination / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / supplied, destination / path)
    manifest_path = destination / "theme.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    merge(manifest, json.loads((source / PATCH).read_text(encoding="utf-8")))
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def check_guides(root):
    problems = []
    shown = set()
    sources = "".join(
        path.read_text(encoding="utf-8")
        for source in SOURCE_ROOTS
        for path in sorted((root / source).rglob("*.cc")))
    for guide in GUIDES:
        text = (root / guide).read_text(encoding="utf-8")
        for match in FENCE.finditer(text):
            title = TITLE.search(match.group(2))
            line = text.count("\n", 0, match.start()) + 1
            if not title or not title.group(1).startswith(EXAMPLES + "/"):
                problems.append(
                    f"{guide}:{line}: a {match.group(1)} block needs a title under {EXAMPLES}/")
                continue
            shown.add(title.group(1))
            example = root / title.group(1)
            if not example.is_file() or example.read_text(encoding="utf-8") != match.group(3):
                problems.append(f"{guide}:{line}: the block differs from {title.group(1)}")
        for rule in sorted(set(RULE.findall(text))):
            if f"\"{rule}\"" not in sources:
                problems.append(f"{guide}: no check reports {rule}")
    problems.extend(
        f"{path}: no theme guide shows this example"
        for path in example_files(root) if path not in shown)
    return problems


def run_tool(tool, arguments, name):
    result = subprocess.run([tool, *arguments], capture_output=True, text=True, check=False)
    if result.returncode == 0:
        return []
    errors = [line for line in result.stderr.splitlines() if line.startswith("error ")]
    return [f"lux-theme {arguments[0]} of the {name} example exited with {result.returncode}",
            *(f"  {line}" for line in errors[:20])]


def check_with_tool(root, tool):
    problems = []
    for name in example_names(root):
        with tempfile.TemporaryDirectory() as directory:
            theme = pathlib.Path(directory) / name
            bundle = str(pathlib.Path(directory) / f"{name}.luxtheme")
            compose(root, name, theme)
            failed = run_tool(tool, ["check", "--strict", str(theme)], name)
            failed = failed or run_tool(tool, ["pack", "--strict", "-o", bundle, str(theme)], name)
            failed = failed or run_tool(tool, ["check", "--strict", bundle], name)
            problems.extend(failed)
    return problems


def run(root, tool=None):
    problems = check_guides(root)
    if tool is not None:
        problems.extend(check_with_tool(root, tool))
    return problems


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--tool", help="path to the lux-theme binary; checks every guide example")
    arguments = parser.parse_args(argv)
    problems = run(ROOT, arguments.tool)
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
