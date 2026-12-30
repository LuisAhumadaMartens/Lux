import argparse
import json
import math
import pathlib
import sys


ROOT = pathlib.Path(__file__).resolve().parents[2]
CASES = ROOT / "test/umbra/text/caption_placement_cases.json"
SWIFT = ROOT / "tools/apple/swiftpm-consumer/Tests/LuxConsumerTests/CaptionPlacementCases.swift"
KOTLIN = ROOT / "antumbra/android/compose/src/test/kotlin/cat/lux/compose/CaptionPlacementCases.kt"


def numbers(value, count, where):
    if not isinstance(value, list) or len(value) != count:
        raise SystemExit(f"{where} needs {count} numbers")
    for item in value:
        if isinstance(item, bool) or not isinstance(item, (int, float)) or not math.isfinite(item):
            raise SystemExit(f"{where} needs {count} numbers")
    return value


def parse(text):
    cases = json.loads(text).get("cases")
    if not cases:
        raise SystemExit("no caption placement cases found")
    for case in cases:
        name = case.get("name")
        if not isinstance(name, str) or not name or '"' in name or "\\" in name or "$" in name:
            raise SystemExit("a case needs a plain name")
        numbers(case.get("home"), 4, f"{name}: home")
        numbers(case.get("safe"), 4, f"{name}: safe")
        numbers(case.get("expected"), 2, f"{name}: expected")
        for rect in case.get("occupied", []):
            numbers(rect, 4, f"{name}: occupied")
    return cases


def swift_rect(value):
    x, y, width, height = value
    return f"CGRect(x: {x}, y: {y}, width: {width}, height: {height})"


def render_swift(cases):
    lines = [
        "import CoreGraphics",
        "",
        "struct CaptionPlacementCase {",
        "    let name: String",
        "    let home: CGRect",
        "    let safe: CGRect",
        "    let occupied: [CGRect]",
        "    let expected: CGPoint",
        "}",
        "",
        "enum CaptionPlacementCases {",
        "    static let all: [CaptionPlacementCase] = [",
    ]
    for case in cases:
        lines.append("        CaptionPlacementCase(")
        lines.append(f'            name: "{case["name"]}",')
        lines.append(f"            home: {swift_rect(case['home'])},")
        lines.append(f"            safe: {swift_rect(case['safe'])},")
        lines.append("            occupied: [")
        lines.extend(f"                {swift_rect(rect)}," for rect in case["occupied"])
        lines.append("            ],")
        lines.append(f"            expected: CGPoint(x: {case['expected'][0]}, y: {case['expected'][1]})),")
    lines.append("    ]")
    lines.append("}")
    return "\n".join(lines) + "\n"


def kotlin_rect(value):
    x, y, width, height = value
    return f"Rect({x}f, {y}f, {x + width}f, {y + height}f)"


def render_kotlin(cases):
    lines = [
        "package cat.lux.compose",
        "",
        "import androidx.compose.ui.geometry.Offset",
        "import androidx.compose.ui.geometry.Rect",
        "",
        "internal class CaptionPlacementCase(",
        "    val name: String,",
        "    val home: Rect,",
        "    val safe: Rect,",
        "    val occupied: List<Rect>,",
        "    val expected: Offset,",
        ")",
        "",
        "internal val captionPlacementCases: List<CaptionPlacementCase> = listOf(",
    ]
    for case in cases:
        lines.append("    CaptionPlacementCase(")
        lines.append(f'        name = "{case["name"]}",')
        lines.append(f"        home = {kotlin_rect(case['home'])},")
        lines.append(f"        safe = {kotlin_rect(case['safe'])},")
        lines.append("        occupied = listOf(")
        lines.extend(f"            {kotlin_rect(rect)}," for rect in case["occupied"])
        lines.append("        ),")
        lines.append(f"        expected = Offset({case['expected'][0]}f, {case['expected'][1]}f),")
        lines.append("    ),")
    lines.append(")")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    cases = parse(CASES.read_text(encoding="utf-8"))
    for output, result in ((SWIFT, render_swift(cases)), (KOTLIN, render_kotlin(cases))):
        if not arguments.check:
            output.write_text(result, encoding="utf-8")
        elif not output.exists() or output.read_text(encoding="utf-8") != result:
            raise SystemExit(f"{output.relative_to(ROOT)} is stale; run python3 tools/captions/placement_cases.py")


if __name__ == "__main__":
    sys.exit(main())
