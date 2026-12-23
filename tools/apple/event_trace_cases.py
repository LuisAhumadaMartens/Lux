import argparse
import math
import pathlib
import sys


ROOT = pathlib.Path(__file__).resolve().parents[2]
TRACES = ROOT / "test/api_conformance/traces"
OUTPUT = ROOT / "tools/apple/swiftpm-consumer/Tests/LuxConsumerTests/EventTraceCases.swift"
ACTIONS = {
    "set_src": True,
    "set_src_empty": False,
    "open": False,
    "fail_open": False,
    "preroll": False,
    "presenting": False,
    "play": False,
    "pause": False,
    "seek": True,
    "complete_seek": False,
    "finish_playback": False,
    "load": False,
    "set_rate": True,
    "set_volume": True,
    "set_muted": True,
    "set_loop": True,
    "set_autoplay": True,
    "advance": True,
    "observe": False,
}


def fail(path, line, message):
    raise SystemExit(f"{path.name}:{line}: {message}")


def parse_step(path, line, value):
    words = value.split()
    if not words:
        fail(path, line, "empty step")
    action = words[0]
    if action not in ACTIONS:
        fail(path, line, f"unknown action '{action}'")
    if len(words) != (2 if ACTIONS[action] else 1):
        fail(path, line, f"'{action}' takes {'one argument' if ACTIONS[action] else 'no argument'}")
    argument = None
    if ACTIONS[action]:
        try:
            argument = float(words[1])
        except ValueError:
            argument = math.nan
        if not math.isfinite(argument):
            fail(path, line, f"'{words[1]}' is not a number")
    return {"action": action, "argument": argument, "expected": None}


def parse(path):
    trace = {"name": "", "provenance": "", "ignored": [], "steps": []}
    for line, raw in enumerate(path.read_text(encoding="utf-8").split("\n"), 1):
        text = raw.strip()
        if not text:
            continue
        key, colon, value = text.partition(":")
        if not colon:
            fail(path, line, "expected 'key: value'")
        key, value = key.strip(), value.strip()
        awaiting = bool(trace["steps"]) and trace["steps"][-1]["expected"] is None
        if key == "scenario":
            trace["name"] = value
        elif key == "provenance":
            trace["provenance"] = value
        elif key == "ignore":
            trace["ignored"] = value.split()
        elif key == "step":
            if awaiting:
                fail(path, line, "a step needs an expect line before the next")
            trace["steps"].append(parse_step(path, line, value))
        elif key == "expect":
            if not awaiting:
                fail(path, line, "expect without a preceding step")
            trace["steps"][-1]["expected"] = value.split()
        else:
            fail(path, line, f"unknown key '{key}'")
    if trace["steps"] and trace["steps"][-1]["expected"] is None:
        raise SystemExit(f"{path.name}: the last step has no expect line")
    if trace["name"] != path.stem or not trace["provenance"] or not trace["steps"]:
        raise SystemExit(f"{path.name}: needs a scenario named after the file, a provenance and a step")
    return trace


def swift_string(text):
    escaped = text.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def number(value):
    return str(int(value)) if value == int(value) else repr(value)


def swift_list(words):
    return "[" + ", ".join(swift_string(word) for word in words) + "]"


def render(traces):
    lines = [
        "struct EventTraceStep: Sendable {",
        "    let action: String",
        "    let argument: Double",
        "    let expected: [String]",
        "}",
        "",
        "struct EventTraceCase: Sendable {",
        "    let name: String",
        "    let ignored: [String]",
        "    let steps: [EventTraceStep]",
        "}",
        "",
        "enum EventTraceCases {",
        "    static let all: [EventTraceCase] = [",
    ]
    for trace in traces:
        lines.append("        EventTraceCase(")
        lines.append(f'            name: {swift_string(trace["name"])},')
        lines.append(f'            ignored: {swift_list(trace["ignored"])},')
        lines.append("            steps: [")
        for step in trace["steps"]:
            argument = 0 if step["argument"] is None else step["argument"]
            lines.append(
                f'                EventTraceStep(action: {swift_string(step["action"])}, '
                f'argument: {number(argument)}, expected: {swift_list(step["expected"])}),')
        lines.append("            ]),")
    lines.append("    ]")
    lines.append("}")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    traces = [parse(path) for path in sorted(TRACES.glob("*.trace"))]
    if not traces:
        raise SystemExit("no event traces found")
    result = render(traces)
    if arguments.check:
        if not OUTPUT.exists() or OUTPUT.read_text(encoding="utf-8") != result:
            raise SystemExit(f"{OUTPUT.relative_to(ROOT)} is stale; run python3 tools/apple/event_trace_cases.py")
        return
    OUTPUT.write_text(result, encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
