import argparse
import math
import pathlib
import sys


ROOT = pathlib.Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "test/api_conformance/ad_timelines"
OUTPUT = ROOT / "tools/apple/swiftpm-consumer/Tests/LuxConsumerTests/AdTimelineCases.swift"
BREAK_FIELDS = {
    "stitched": (("start", "duration"), ()),
    "stitched-live": (("start", "duration"), ()),
    "server-guided": (("content_start", "duration"), ("resume_offset",)),
    "client-side": (("content_start",), ()),
}
EXPECTED_FIELDS = ("start", "end", "content_start", "content_resume")


def fail(path, line, message):
    raise SystemExit(f"{path.name}:{line}: {message}")


def parse_record(path, line, value):
    words = value.split()
    if not words:
        fail(path, line, "a break needs an id")
    fields = {}
    for word in words[1:]:
        name, equals, text = word.partition("=")
        try:
            number = float(text)
        except ValueError:
            number = math.nan
        if not equals or not math.isfinite(number):
            fail(path, line, f"'{word}' is not a field=number pair")
        if name in fields:
            fail(path, line, f"'{name}' appears twice")
        fields[name] = number
    return words[0], fields


def take(path, line, fields, required, optional):
    for name in required:
        if name not in fields:
            fail(path, line, f"missing {name}")
    unknown = sorted(set(fields) - set(required) - set(optional))
    if unknown:
        fail(path, line, f"unknown field '{unknown[0]}'")
    return fields


def parse(path):
    fixture = {"name": "", "model": None, "breaks": [], "expected": []}
    for line, raw in enumerate(path.read_text(encoding="utf-8").split("\n"), 1):
        text = raw.strip()
        if not text:
            continue
        key, colon, value = text.partition(":")
        if not colon:
            fail(path, line, "expected 'key: value'")
        key, value = key.strip(), value.strip()
        if key == "scenario":
            fixture["name"] = value
        elif key == "model":
            if value not in BREAK_FIELDS:
                fail(path, line, f"unknown model '{value}'")
            fixture["model"] = value
        elif key == "break":
            if fixture["model"] is None:
                fail(path, line, "a break needs the model first")
            identifier, fields = parse_record(path, line, value)
            required, optional = BREAK_FIELDS[fixture["model"]]
            fixture["breaks"].append((identifier, take(path, line, fields, required, optional)))
        elif key == "expect_break":
            identifier, fields = parse_record(path, line, value)
            fixture["expected"].append((identifier, take(path, line, fields, EXPECTED_FIELDS, ())))
        elif key not in ("provenance", "expect_seek"):
            fail(path, line, f"unknown key '{key}'")
    if fixture["name"] != path.stem or fixture["model"] is None or not fixture["expected"]:
        raise SystemExit(f"{path.name}: needs a scenario named after the file, a model and an expect_break")
    return fixture


def swift_string(text):
    escaped = text.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def number(value):
    return str(int(value)) if value == int(value) else repr(value)


def swift_break(model, identifier, fields):
    if model == "stitched":
        return (f'LuxStitchedAdBreak(id: {swift_string(identifier)}, start: {number(fields["start"])}, '
                f'duration: {number(fields["duration"])})')
    if model == "server-guided":
        resume = ""
        if "resume_offset" in fields:
            resume = f', resumeOffset: {number(fields["resume_offset"])}'
        return (f'LuxServerGuidedAdBreak(id: {swift_string(identifier)}, '
                f'contentStart: {number(fields["content_start"])}, '
                f'duration: {number(fields["duration"])}{resume})')
    return f'LuxClientSideAdBreak(id: {swift_string(identifier)}, contentStart: {number(fields["content_start"])})'


def swift_expected(identifier, fields):
    return (f'LuxAdBreak(id: {swift_string(identifier)}, start: {number(fields["start"])}, '
            f'end: {number(fields["end"])}, contentStart: {number(fields["content_start"])}, '
            f'contentResume: {number(fields["content_resume"])})')


CASE_NAMES = {"stitched": "stitched", "server-guided": "serverGuided", "client-side": "clientSide"}


def render(fixtures):
    lines = [
        "import LuxConsumer",
        "",
        "struct AdTimelineCase: Sendable {",
        "    enum Breaks: Sendable {",
        "        case stitched([LuxStitchedAdBreak])",
        "        case serverGuided([LuxServerGuidedAdBreak])",
        "        case clientSide([LuxClientSideAdBreak])",
        "    }",
        "",
        "    let name: String",
        "    let breaks: Breaks",
        "    let expected: [LuxAdBreak]",
        "}",
        "",
        "enum AdTimelineCases {",
        "    static let all: [AdTimelineCase] = [",
    ]
    for fixture in fixtures:
        model = fixture["model"]
        lines.append("        AdTimelineCase(")
        lines.append(f'            name: {swift_string(fixture["name"])},')
        lines.append(f"            breaks: .{CASE_NAMES[model]}([")
        for identifier, fields in fixture["breaks"]:
            lines.append(f"                {swift_break(model, identifier, fields)},")
        lines.append("            ]),")
        lines.append("            expected: [")
        for identifier, fields in fixture["expected"]:
            lines.append(f"                {swift_expected(identifier, fields)},")
        lines.append("            ]),")
    lines.append("    ]")
    lines.append("}")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    parsed = [parse(path) for path in sorted(FIXTURES.glob("*.timeline"))]
    fixtures = [fixture for fixture in parsed if fixture["model"] != "stitched-live"]
    if not fixtures:
        raise SystemExit("no ad timelines found")
    result = render(fixtures)
    if arguments.check:
        if not OUTPUT.exists() or OUTPUT.read_text(encoding="utf-8") != result:
            raise SystemExit(f"{OUTPUT.relative_to(ROOT)} is stale; run python3 tools/apple/ad_timeline_cases.py")
        return
    OUTPUT.write_text(result, encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
