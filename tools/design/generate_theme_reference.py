import argparse
import json
import re
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SCHEMA = Path("design/contract/theme.schema.json")
CONTRACT = Path("design/contract/contract.json")
REFERENCE = Path("docs/reference/theme-format.md")
COMMAND = "python3 tools/design/generate_theme_reference.py"

SCHEMA_MAPS = ("properties", "patternProperties", "dependentSchemas")
SCHEMA_LISTS = ("allOf", "anyOf", "oneOf", "prefixItems")
SCHEMA_CHILDREN = (
    "additionalProperties", "unevaluatedProperties", "propertyNames", "items",
    "contains", "not", "if", "then", "else",
)

DIAGNOSTICS = """## Validation and diagnostics

The schema reports structural errors at the failing member. The contract also checks relationships
across members and assets. The list below describes the rules. See the
[resolver and validation stages](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md#one-resolver)
for when each rule applies.

| Area | Rule |
|---|---|
| Format and identity | An unknown format, an unsupported contract version or an invalid identity rejects the theme. A replacement must meet the publisher and version rules. |
| Tokens and settings | Supply every semantic token and required setting. Token references must resolve to values of the required type and range. Settings must be themeable. Option defaults and overlays must use declared values. |
| Layouts | Place each declared slot and the rest slot exactly once. Place progress at most once, use at most one growing item per row and leave reserved controls to the player. |
| Layout defaults | Give each served class a default. Each default must name an existing layout that serves its class. A class with no layout cannot have a default. |
| Filters and surfaces | References must name existing stacks. The ambient stack selected by settings or an option overlay, including an effect fallback, must follow the ambient grammar. Blur must come first and use one unit. A registered effect occupies the whole stack and needs a built-in fallback. |
| Icons and decorations | Use the allowed SVG subset and valid geometry references. A `data-token` paint must name a colour token of the contract. Platform route glyphs cannot be replaced or used as decoration or geometry. Route tint and size tokens must resolve to suitable values. |
| Missing icons | An omitted replaceable icon uses the embedded glyph. It reports a warning if the icon was part of the declared contract version. Official themes must supply the replaceable icons in their declared version. |
| Contrast | Check the resolved pairs in every output palette. A ratio below AA rejects the selection. A ratio between AA and AAA produces a warning where the role defines an AAA threshold. The diagnostic names the token pair, backdrop, ratios, palette, options, and contexts. |
| Settings menus | Use a supported style, or omit the style for the panel. The menu transition slots accept role targets and play no reduced-motion variant. |
| Animation | Contract 3 adds optional television variants to playback slots. Reduced motion takes precedence. Targets must belong to their slots. Morphs require matching topology, keyframes must rise from zero to one, transitions must finish at rest where required, and timing, flashing, contrast and reduced-motion rules apply. |
| Fonts | Bundled faces must meet the count, asset, and sanitiser limits. Font family tokens must end with `system`. |

The design checker checks the schema, layout defaults, and ambient filter settings. The runtime
contract requires diagnostics to name the applicable member, asset, or token pair. Strict
validation treats warnings as errors except for contrast warnings.
"""


def code(text):
    text = str(text).replace("|", r"\|")
    fence = "`" * (1 + max((len(run) for run in re.findall(r"`+", text)), default=0))
    padding = " " if "`" in text else ""
    return f"{fence}{padding}{text}{padding}{fence}"


def literal(value):
    return code(json.dumps(value, ensure_ascii=False, sort_keys=True))


def pointer_part(value):
    return value.replace("~", "~0").replace("/", "~1")


def property_rows(schema, location, required=False):
    if isinstance(schema, bool):
        yield code(location), "", literal(schema)
        return
    rules = []
    if required:
        rules.append("Required")
    for name, value in schema.items():
        if name in ("description", "$defs") or name in SCHEMA_MAPS + SCHEMA_LISTS:
            continue
        if name in SCHEMA_CHILDREN and isinstance(value, dict):
            continue
        if name == "$ref" and value.startswith("#/$defs/"):
            target = value.removeprefix("#/$defs/")
            rules.append(f"[{code(target)}](#definition-{target.lower()})")
        else:
            rules.append(f"{code(name)} {literal(value)}")
    description = schema.get("description", "").replace("|", r"\|").replace("\n", " ")
    yield code(location), description, "<br>".join(rules)
    for name, value in schema.items():
        if name in SCHEMA_MAPS:
            for key, child in value.items():
                child_location = f"{location}/{name}/{pointer_part(key)}"
                child_required = name == "properties" and key in schema.get("required", ())
                yield from property_rows(child, child_location, child_required)
        elif name in SCHEMA_LISTS:
            for index, child in enumerate(value):
                yield from property_rows(child, f"{location}/{name}/{index}")
        elif name in SCHEMA_CHILDREN and isinstance(value, dict):
            yield from property_rows(value, f"{location}/{name}")


def contract_rows(value, location):
    if isinstance(value, dict) and value:
        for name, child in value.items():
            yield from contract_rows(child, f"{location}/{pointer_part(name)}")
    else:
        values = ", ".join(literal(item) for item in value) if isinstance(value, list) and value else literal(value)
        yield code(location), values


def table(columns, rows):
    yield "| " + " | ".join(columns) + " |"
    yield "| " + " | ".join("---" for _ in columns) + " |"
    for row in rows:
        yield "| " + " | ".join(row) + " |"
    yield ""


def render(schema, contract):
    lines = [
        "# Theme format",
        "",
        f"Regenerate this reference with `{COMMAND}`.",
        "",
        "A theme folder has a `theme.json` manifest and the assets it references. This page lists the",
        "manifest rules and the contract vocabulary. The [theme folder decision](../adr/0069-load-every-look-from-a-theme-folder-through-one-resolver-in-umbra.md)",
        "defines how Lux resolves a theme. The [sizing and filters decision](../adr/0070-size-the-player-from-a-preferred-aspect-ratio-and-fill-the-frame-through-bounded-filter-stacks.md)",
        "defines how fit, fill, and filter stacks affect rendering.",
        "",
        "The generator reads the [theme schema](../../design/contract/theme.schema.json) and the",
        "[theme contract](../../design/contract/contract.json).",
        "",
        "## Manifest members",
        "",
        "Locations use JSON Schema paths. `properties` names actual object members and `items`",
        "describes array entries. Numbered locations under `allOf`, `anyOf`, `oneOf` and",
        "`prefixItems` identify the corresponding schema branches or tuple entries. Limits apply",
        "at the location where they appear.",
        "",
    ]
    columns = ("Location", "Description", "Constraints")
    lines.extend(table(columns, property_rows(schema, "#")))
    lines.extend(("## Reusable schema definitions", ""))
    for name, definition in schema["$defs"].items():
        lines.extend((f"### Definition {code(name)}", ""))
        lines.extend(table(columns, property_rows(definition, "#")))
    lines.extend((
        "## Contract vocabulary",
        "",
        "Each group lists the identifiers, values and limits declared in `contract.json`.",
        "",
    ))
    for name, value in contract.items():
        lines.extend((f"### Contract entry {code(name)}", ""))
        lines.extend(table(("Entry", "Value"), contract_rows(value, f"/{pointer_part(name)}")))
    lines.append(DIAGNOSTICS)
    return "\n".join(lines)


def main(argv=None, root=ROOT):
    parser = argparse.ArgumentParser(description="Generate the Lux theme format reference.")
    parser.add_argument("--check", action="store_true", help="Check the committed reference for drift.")
    args = parser.parse_args(argv)
    schema = json.loads((root / SCHEMA).read_text(encoding="utf-8"))
    contract = json.loads((root / CONTRACT).read_text(encoding="utf-8"))
    expected = render(schema, contract).encode("utf-8")
    reference = root / REFERENCE
    if args.check:
        if reference.is_file() and reference.read_bytes() == expected:
            return 0
        print(f"{REFERENCE} differs from the theme schema or contract. Run '{COMMAND}'.", file=sys.stderr)
        return 1
    reference.write_bytes(expected)
    return 0


if __name__ == "__main__":
    sys.exit(main())
