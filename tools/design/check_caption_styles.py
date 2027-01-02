import argparse
import json
import pathlib
import sys

from json_schema import SchemaError, Validator

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]
SCHEMA = pathlib.Path("captions/caption-style.schema.json")
CASES = pathlib.Path("captions/cases.json")
BUNDLED = (pathlib.Path("captions/default.json"), pathlib.Path("captions/soft.json"))
GROUPS = ("text", "outline", "background")


def load_json(path):
    with open(path, encoding="utf-8") as stream:
        return json.load(stream)


def bundled_errors(name, style, validator):
    found = [f"{name}: {error}" for error in validator.errors(style)]
    found += [f"{name}: a bundled caption style needs {group}" for group in GROUPS if group not in style]
    background = style.get("background", {})
    found += [f"{name}: a bundled caption style needs background {member}"
              for member in ("padding", "radius") if member not in background]
    return found


def case_errors(cases, validator):
    found = []
    seen = set()
    for kind in ("valid", "invalid"):
        for case in cases.get(kind, []):
            name = case.get("name", "")
            if not name or name in seen:
                found.append(f"cases: every case needs its own name, found {name!r} again")
            seen.add(name)
            errors = validator.errors(case.get("style"))
            if kind == "valid" and errors:
                found += [f"valid case {name!r}: {error}" for error in errors]
            if kind == "invalid" and not errors:
                found.append(f"invalid case {name!r}: the schema accepts it")
            if kind == "invalid" and not (case.get("rule") and "member" in case):
                found.append(f"invalid case {name!r}: name the rule and the member the player reports")
    return found


def run(root):
    root = pathlib.Path(root)
    try:
        validator = Validator(load_json(root / SCHEMA))
    except SchemaError as error:
        return [f"schema: {error}"]
    found = []
    for path in BUNDLED:
        found += bundled_errors(path.as_posix(), load_json(root / path), validator)
    return found + case_errors(load_json(root / CASES), validator)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Check the caption style schema, the bundled style and the cases.")
    parser.add_argument("--root", default=str(REPOSITORY), help="repository root")
    options = parser.parse_args(argv)
    try:
        found = run(options.root)
    except (OSError, ValueError) as error:
        print(f"caption styles: {error}", file=sys.stderr)
        return 1
    for error in found:
        print(error, file=sys.stderr)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
