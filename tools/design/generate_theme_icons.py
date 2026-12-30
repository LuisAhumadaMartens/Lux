import argparse
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
CATALOGUE = "design/icons/icons.json"
THEME = "themes/classic"
COMMAND = "python3 tools/design/generate_theme_icons.py"


def file_name(name):
    return name.replace("_", "-") + ".svg"


def render(catalogue):
    outputs = {}
    for icon in catalogue["icons"]:
        if "path" not in icon or icon.get("fixed", False):
            continue
        outputs[f"icons/{file_name(icon['name'])}"] = (
            f"<svg viewBox=\"0 0 24 24\"><path d=\"{icon['path']}\"/></svg>\n"
        )
    return outputs


def load(root):
    return json.loads((root / CATALOGUE).read_text(encoding="utf-8"))


def stale(root, theme=THEME):
    folder = root / theme
    expected = render(load(root))
    problems = []
    for relative, text in sorted(expected.items()):
        path = folder / relative
        if not path.is_file() or path.read_text(encoding="utf-8") != text:
            problems.append(f"{theme}/{relative} differs from {CATALOGUE}")
    icons = folder / "icons"
    if icons.is_dir():
        for path in sorted(icons.iterdir()):
            if f"icons/{path.name}" not in expected:
                problems.append(f"{theme}/icons/{path.name} has no entry in {CATALOGUE}")
    return problems


def write(root, theme=THEME):
    folder = root / theme
    for relative, text in render(load(root)).items():
        path = folder / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args(argv)
    if arguments.check:
        problems = stale(ROOT)
        for problem in problems:
            print(problem, file=sys.stderr)
        if problems:
            print(f"run {COMMAND}", file=sys.stderr)
            return 1
        return 0
    write(ROOT)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
