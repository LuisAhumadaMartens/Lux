import argparse
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
CONTRACT = "design/contract/contract.json"
TS_PATH = "antumbra/generated/ThemeIds.ts"
SWIFT_PATH = "antumbra/generated/ThemeIds.swift"
KOTLIN_PATH = "antumbra/generated/ThemeIds.kt"
CPP_PATH = "antumbra/design_tokens/include/lux/design_tokens/theme_ids.h"
REFERENCE_PATH = "docs/api/cpp/lux/design_tokens/theme_ids.md"
WEB_WIDTHS_PATH = "web/generated/player_widths.mjs"
DESKTOP_WIDTHS_PATH = (
    "antumbra/desktop_ui/internal_include/lux/desktop_ui/player_widths.h")
PLAYER_WIDTHS = {
    "compact": 620,
    "touchPanelMenuMax": 800,
    "small": 480,
    "narrow": 340,
    "minimal": 240,
}
PLAYER_WIDTH_METRICS = {
    "minimalPlaySize": 40,
    "minimalPlayIconSize": 36,
    "minimalPlayCentreRatio": 0.46,
    "minimalTrackHeight": 3,
    "minimalBarInset": 8,
    "minimalBarBottom": 10,
    "smallMenuCloseSize": 26,
    "smallMenuCloseIconSize": 22,
    "smallMenuCloseTop": 8,
    "smallMenuCloseEnd": 10,
    "smallTouchPanelCorner": 12,
    "narrowTouchPanelCorner": 10,
    "compactMenuInset": 10,
    "compactMenuWidth": 286,
    "compactMenuEndInset": 16,
    "compactMenuCloseTop": 14,
    "compactMenuCloseEnd": 14,
    "menuFadeHeight": 36,
    "menuFadeMinimum": 0.2,
    "compactSeekFeedbackSize": 62,
    "smallSeekFeedbackSize": 56,
    "narrowSeekFeedbackSize": 40,
    "smallSeekFeedbackCentreRatio": 0.41,
    "seekFeedbackSideCentreRatio": 0.2,
    "minimalSeekFeedbackSideCentreRatio": 0.17,
    "compactAdBadgeBlockPadding": 3,
    "compactAdBadgeInlinePadding": 7,
    "compactAdBadgeRadius": 7,
    "compactAdBadgeFontSize": 10.5,
    "compactAdActionBlockPadding": 6,
    "compactAdActionInlinePadding": 8,
    "smallAdGap": 9,
    "smallAdTrailingGap": 10,
    "smallAdInset": 10,
    "smallAdPadding": 5,
    "smallAdFontSize": 12,
    "smallAdStatusHeight": 24,
    "minimalAdPadding": 2,
    "minimalAdEmptyStatusHeight": 4,
}
COMMAND = "python3 tools/design/generate_theme_ids.py"
TOKEN_TYPES = (
    "color", "dimension", "duration", "number", "fontWeight", "fontFamily",
    "cubicBezier", "shadow")
NAMESPACE = "lux::design_tokens"


def pascal(name):
    parts = []
    for segment in name.split("."):
        if not segment or not (segment[0].isalpha() and segment[0].islower()):
            raise ValueError(f"identifier segment {segment!r} of {name!r} must start with a lower-case letter")
        if segment.endswith("_") or "__" in segment:
            raise ValueError(f"identifier segment {segment!r} of {name!r} has an empty word")
        parts.append(segment[0].upper() + segment[1:])
    return "".join(parts)


def camel(name):
    text = pascal(name)
    return text[0].lower() + text[1:]


def load(root):
    contract = json.loads((root / CONTRACT).read_text(encoding="utf-8"))
    tokens = {**contract["tokens"]["semantic"], **contract["tokens"]["component"]}
    unknown = sorted(set(tokens.values()) - set(TOKEN_TYPES))
    if unknown:
        raise ValueError(f"token types without a generated identifier type: {', '.join(unknown)}")
    icon_contract = contract["icons"]
    introduced = icon_contract.get("introduced", {})
    icons = sorted(
        set(icon_contract["replaceable"]) | set(icon_contract["route"]),
        key=lambda name: (introduced.get(name, 1), name),
    )
    controls = sorted(set(contract["controls"]["placeable"]) | set(contract["controls"]["unplaceable"]))
    families = {
        "token": {
            "names": sorted(tokens),
            "types": tokens,
            "docs": {name: contract["tokenMetadata"][name]["description"] for name in tokens},
        },
        "icon": {
            "names": icons, "types": None,
            "docs": {name: f"The {name.replace('_', ' ')} icon." for name in icons},
        },
        "control": {
            "names": controls, "types": None,
            "docs": {name: f"The {name.replace('_', ' ')} control." for name in controls},
        },
    }
    for kind, family in families.items():
        seen = {}
        for name in family["names"]:
            key = pascal(name)
            if key in seen:
                raise ValueError(f"{kind} identifiers {seen[key]!r} and {name!r} map to the same name {key}")
            seen[key] = name
    return families


def quoted(text):
    return json.dumps(text)


def render_ts(families):
    lines = [
        "export const tokenTypes = [",
        *[f"  {quoted(kind)}," for kind in TOKEN_TYPES],
        "] as const;",
        "export type TokenType = (typeof tokenTypes)[number];",
        "",
    ]
    for kind, label in (("token", "Token"), ("icon", "Icon"), ("control", "Control")):
        family = families[kind]
        lines += [f"export const {kind}Ids = ["]
        lines += [f"  {quoted(name)}," for name in family["names"]]
        lines += ["] as const;", f"export type {label}Id = (typeof {kind}Ids)[number];", ""]
        if family["types"] is not None:
            lines += [f"export const {kind}TypeById: Readonly<Record<{label}Id, TokenType>> = {{"]
            lines += [f"  {quoted(name)}: {quoted(family['types'][name])}," for name in family["names"]]
            lines += ["};", ""]
    return "\n".join(lines).rstrip("\n") + "\n"


def render_swift(families):
    lines = [
        "public enum ThemeTokenType: String, CaseIterable, Sendable {",
        *[f"  case {kind}" for kind in TOKEN_TYPES],
        "}",
    ]
    for kind, label in (("token", "Token"), ("icon", "Icon"), ("control", "Control")):
        family = families[kind]
        lines += ["", f"public enum Theme{label}Id: String, CaseIterable, Sendable {{"]
        lines += [f"  case {camel(name)} = {quoted(name)}" for name in family["names"]]
        if family["types"] is not None:
            lines += ["", "  public var type: ThemeTokenType {", "    switch self {"]
            lines += [f"    case .{camel(name)}: .{family['types'][name]}" for name in family["names"]]
            lines += ["    }", "  }"]
        lines.append("}")
    return "\n".join(lines) + "\n"


def render_kotlin(families):
    lines = [
        "package cat.lux.designtokens",
        "",
        "enum class ThemeTokenType(val id: String) {",
        *[f"    {pascal(kind)}({quoted(kind)})," for kind in TOKEN_TYPES],
        "}",
    ]
    for kind, label in (("token", "Token"), ("icon", "Icon"), ("control", "Control")):
        family = families[kind]
        signature = "val id: String, val type: ThemeTokenType" if family["types"] is not None else "val id: String"
        lines += ["", f"enum class Theme{label}Id({signature}) {{"]
        for name in family["names"]:
            argument = quoted(name)
            if family["types"] is not None:
                argument += f", ThemeTokenType.{pascal(family['types'][name])}"
            lines.append(f"    {pascal(name)}({argument}),")
        lines.append("}")
    return "\n".join(lines) + "\n"


def cpp_enumerators(names):
    return [f"k{pascal(name)}" for name in names]


def cpp_find_signature(label):
    line = f"[[nodiscard]] constexpr std::optional<{label}Id> Find{label}(std::string_view name) {{"
    if len(line) <= 80:
        return [line]
    return [
        f"[[nodiscard]] constexpr std::optional<{label}Id> Find{label}(",
        "    std::string_view name) {",
    ]


def render_cpp(families):
    lines = [
        "#ifndef LUX_DESIGN_TOKENS_THEME_IDS_H_",
        "#define LUX_DESIGN_TOKENS_THEME_IDS_H_",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <cstdint>",
        "#include <optional>",
        "#include <string_view>",
        "",
        f"namespace {NAMESPACE} {{",
        "",
        "enum class TokenType : std::uint8_t {",
        *[f"  k{pascal(kind)}," for kind in TOKEN_TYPES],
        "};",
    ]
    for kind, label in (("token", "Token"), ("icon", "Icon"), ("control", "Control")):
        family = families[kind]
        names = family["names"]
        enumerators = cpp_enumerators(names)
        lines += ["", f"enum class {label}Id : std::uint16_t {{"]
        lines += [f"  {item}," for item in enumerators]
        lines += [
            "};",
            "",
            f"inline constexpr std::array<{label}Id, {len(names)}> k{label}Ids = {{{{",
            *[f"    {label}Id::{item}," for item in enumerators],
            "}};",
            "",
            f"[[nodiscard]] constexpr std::string_view {label}Name({label}Id id) {{",
            "  switch (id) {",
        ]
        for name, item in zip(names, enumerators):
            lines += [f"    case {label}Id::{item}:", f"      return {quoted(name)};"]
        lines += ["  }", "  return {};", "}"]
        if family["types"] is not None:
            lines += [
                "",
                f"[[nodiscard]] constexpr TokenType {label}TypeOf({label}Id id) {{",
                "  switch (id) {",
            ]
            previous = None
            for name, item in zip(names, enumerators):
                kind = family["types"][name]
                if previous is not None and previous != kind:
                    lines.append(f"      return TokenType::k{pascal(previous)};")
                lines.append(f"    case {label}Id::{item}:")
                previous = kind
            lines.append(f"      return TokenType::k{pascal(previous)};")
            lines += ["  }", "  return TokenType::kColor;", "}"]
        lines += [
            "",
            *cpp_find_signature(label),
            f"  for (const {label}Id id : k{label}Ids) {{",
            f"    if ({label}Name(id) == name) {{",
            "      return id;",
            "    }",
            "  }",
            "  return std::nullopt;",
            "}",
        ]
    lines += ["", "}", "", "#endif"]
    return "\n".join(lines) + "\n"


def render_reference(families):
    lines = [
        "\\file lux/design_tokens/theme_ids.h",
        "Typed identifiers for the tokens, icons and controls of the theme contract.",
        "",
        f"Generated from design/contract/contract.json by `{COMMAND}`; do not edit it by hand.",
        "The identifiers carry names and types and no values. A renderer reads the value of an identifier",
        "from the resolved theme that the engine publishes beside the view model.",
        "",
        f"\\enum {NAMESPACE}::TokenType",
        "The type of a token value.",
    ]
    for kind in TOKEN_TYPES:
        lines += ["", f"\\var {NAMESPACE}::TokenType::k{pascal(kind)}", f"Tokens of the {kind} type."]
    for kind, label in (("token", "Token"), ("icon", "Icon"), ("control", "Control")):
        family = families[kind]
        names = family["names"]
        lines += ["", f"\\enum {NAMESPACE}::{label}Id", f"Identifier of a {kind} in the theme contract."]
        for name, item in zip(names, cpp_enumerators(names)):
            lines += ["", f"\\var {NAMESPACE}::{label}Id::{item}", family["docs"][name]]
        lines += [
            "",
            f"\\var {NAMESPACE}::k{label}Ids",
            f"Every {label}Id, in declaration order.",
            "",
            f"\\fn std::string_view {NAMESPACE}::{label}Name({label}Id id)",
            f"Returns the name of a {kind} as the contract and the theme files write it.",
        ]
        if family["types"] is not None:
            lines += [
                "",
                f"\\fn TokenType {NAMESPACE}::{label}TypeOf({label}Id id)",
                "Returns the type of the token's value.",
            ]
        lines += [
            "",
            f"\\fn std::optional<{label}Id> {NAMESPACE}::Find{label}(std::string_view name)",
            f"Returns the identifier of the {kind} with the given name, or no value when the contract has none.",
        ]
    return "\n".join(lines) + "\n"


def render_web_widths():
    lines = []
    for group, values in (("playerWidthThresholds", PLAYER_WIDTHS),
                          ("playerWidthMetrics", PLAYER_WIDTH_METRICS)):
        lines.append(f"export const {group} = Object.freeze({{")
        lines.extend(f"  {name}: {value}," for name, value in values.items())
        lines.extend(["});", ""])
    return "\n".join(lines)


def render_desktop_widths():
    guard = "LUX_DESKTOP_UI_GENERATED_PLAYER_WIDTHS_H_"
    lines = [f"#ifndef {guard}", f"#define {guard}", "", "namespace lux::desktop_ui {", ""]
    lines.extend(f"inline constexpr int k{pascal(name)}PlayerWidth = {width};"
                 for name, width in PLAYER_WIDTHS.items())
    lines.append("")
    for name, value in PLAYER_WIDTH_METRICS.items():
        if isinstance(value, int):
            lines.append(f"inline constexpr int k{pascal(name)} = {value};")
        else:
            lines.append(f"inline constexpr float k{pascal(name)} = {value}F;")
    return "\n".join([*lines, "", "}", "", "#endif", ""])


def render(root):
    families = load(root)
    return {
        TS_PATH: render_ts(families),
        SWIFT_PATH: render_swift(families),
        KOTLIN_PATH: render_kotlin(families),
        CPP_PATH: render_cpp(families),
        REFERENCE_PATH: render_reference(families),
        WEB_WIDTHS_PATH: render_web_widths(),
        DESKTOP_WIDTHS_PATH: render_desktop_widths(),
    }


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Generate theme identifiers and shared player widths")
    parser.add_argument("--check", action="store_true",
                        help="fail when a committed output differs from the generated one")
    parser.add_argument("--root", type=pathlib.Path, default=ROOT)
    args = parser.parse_args(argv)
    root = args.root.resolve()
    try:
        outputs = render(root)
        stale = []
        for relative, content in outputs.items():
            path = root / relative
            if args.check:
                if not path.is_file() or path.read_bytes() != content.encode("utf-8"):
                    stale.append(relative)
                continue
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content.encode("utf-8"))
        if stale:
            raise ValueError(
                "stale generated theme outputs: " + ", ".join(stale) + f"; run {COMMAND}")
    except (ValueError, KeyError, OSError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
