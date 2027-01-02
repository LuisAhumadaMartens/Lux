import argparse
import copy
import pathlib
import re
import sys

import token_model
from check_tokens import CONTEXTS, read_json as load_json
from json_schema import SchemaError, Validator
from token_contract import check_pairs, check_ranges
from theme_rules import rule_errors

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]
CONTRACT_DIRECTORY = pathlib.Path("design/contract")
CASES = pathlib.Path("tools/design/theme_contract_cases.json")
SETTING_NAME = re.compile(r"ui\.[a-z0-9_]+(\.[a-z0-9_]+)*\Z")
LEVELS = ("optional", "required")


def defs(schema):
    return schema["$defs"]


def enum_of(node):
    return node["enum"]


def sets_differ(label, expected, actual):
    expected_list = list(expected)
    actual_list = list(actual)
    found = []
    if len(set(expected_list)) != len(expected_list):
        found.append(f"{label}: the contract repeats a value")
    if len(set(actual_list)) != len(actual_list):
        found.append(f"{label}: the schema repeats a value")
    only_contract = sorted(set(expected_list) - set(actual_list))
    only_schema = sorted(set(actual_list) - set(expected_list))
    if only_contract:
        found.append(f"{label}: only the contract has {', '.join(map(str, only_contract))}")
    if only_schema:
        found.append(f"{label}: only the schema has {', '.join(map(str, only_schema))}")
    return found


def value_differs(label, expected, actual):
    if expected == actual:
        return []
    return [f"{label}: the contract has {expected!r} and the schema has {actual!r}"]


def guarded(function, label, *arguments):
    try:
        return function(*arguments)
    except (KeyError, IndexError, TypeError, AttributeError) as error:
        return [f"{label}: the schema lacks the expected member ({error!r})"]


def identity_errors(contract, schema):
    properties = schema["properties"]
    found = value_differs("format", contract["format"], properties["format"]["const"])
    found += value_differs(
        "requires.contract", contract["contract"],
        properties["requires"]["properties"]["contract"]["maximum"])
    found += sets_differ(
        "schemes", contract["schemes"], enum_of(properties["schemes"]["items"]))
    contexts = defs(schema)["tokenSources"]["properties"]["contexts"]["properties"]
    expected_contexts = contract["tokenContexts"]
    found += sets_differ("token contexts", expected_contexts, contexts)
    for name in sorted(expected_contexts.keys() & contexts.keys()):
        found += sets_differ(
            f"token context {name}", expected_contexts[name], enum_of(contexts[name]["propertyNames"]))
    return found


def icon_errors(contract, schema):
    icons = contract["icons"]
    found = sets_differ("icons", icons["replaceable"], enum_of(defs(schema)["iconName"]))
    found += sets_differ("route identifiers", icons["route"], enum_of(defs(schema)["routeId"]))
    found += sets_differ(
        "route identifiers and routeControls", icons["route"], contract["routeControls"]["ids"])
    routes = schema["properties"]["routeControls"]
    found += value_differs(
        "routeControls identifier definition", "#/$defs/routeId", routes["propertyNames"]["$ref"])
    route_properties = routes["additionalProperties"]["properties"]
    found += sets_differ(
        "routeControls properties", contract["routeControls"]["properties"], route_properties)
    overlap = set(icons["replaceable"]) & set(icons["route"])
    if overlap:
        found.append(f"icons: {', '.join(sorted(overlap))} is both replaceable and a route")
    return found


def control_errors(contract, schema):
    controls = contract["controls"]
    found = sets_differ("controls", controls["placeable"], enum_of(defs(schema)["controlName"]))
    overlap = set(controls["placeable"]) & set(controls["unplaceable"])
    if overlap:
        found.append(f"controls: {', '.join(sorted(overlap))} is both placeable and unplaceable")
    return found


def item_names(schema):
    names = []
    growing = []
    for branch in defs(schema)["item"]["oneOf"]:
        member = branch["properties"]["item"]
        values = [member["const"]] if "const" in member else enum_of(member)
        names.extend(values)
        if "grow" in branch["properties"]:
            growing.extend(values)
    return names, growing


def layout_errors(contract, schema):
    layout = contract["layout"]
    schema_layout = defs(schema)["layout"]
    found = sets_differ(
        "layout classes", layout["classes"], enum_of(schema_layout["properties"]["classes"]["items"]))
    found += sets_differ(
        "layoutDefaults classes", layout["classes"],
        enum_of(schema["properties"]["layoutDefaults"]["propertyNames"]))
    found += sets_differ("slots", layout["slots"], enum_of(defs(schema)["slotName"]))
    found += sets_differ(
        "slot lists", layout["slots"], schema_layout["properties"]["slots"]["properties"])
    found += sets_differ("regions", layout["regions"], schema_layout["properties"]["regions"]["properties"])
    names, growing = item_names(schema)
    found += sets_differ("layout items", layout["items"], names)
    found += sets_differ("growing items", layout["growingItems"], growing)
    limits = layout["limits"]
    region_rows = defs(schema)["region"]["properties"]["rows"]
    found += value_differs(
        "layouts limit", limits["layouts"], schema["properties"]["layouts"]["maxProperties"])
    found += value_differs("rows limit", limits["rows"], region_rows["maxItems"])
    found += value_differs("items per row limit", limits["itemsPerRow"], region_rows["items"]["maxItems"])
    found += value_differs(
        "controls per slot limit", limits["controlsPerSlot"], defs(schema)["controlList"]["maxItems"])
    return found


def animation_kind(reference):
    return reference.rsplit("/", 1)[-1]


def animation_errors(contract, schema):
    animations = contract["animations"]
    slots = animations["slots"]
    schema_slots = schema["properties"]["animations"]["properties"]
    found = sets_differ("animation slots", slots, schema_slots)
    for name, slot in slots.items():
        if name in schema_slots:
            kind = animation_kind(schema_slots[name]["$ref"])
            expected = slot["kind"] if slot.get("reduced", True) else "menuTransition"
            found += value_differs(f"animation slot {name} kind", expected, kind)
        found += [
            f"animation slot {name}: {icon} is not a replaceable icon"
            for icon in slot["icons"] if icon not in contract["icons"]["replaceable"]]
        found += [
            f"animation slot {name}: {target} is not a contract target"
            for target in slot["targets"] if target not in animations["targets"]]
    definitions = defs(schema)
    for kind in ("transition", "loop"):
        tv = "tv" + kind.title()
        found += value_differs(f"{kind} television variant", f"#/$defs/{tv}",
                               definitions[kind]["properties"]["tv"]["$ref"])
        found += value_differs(f"{tv} base", f"#/$defs/{kind}", definitions[tv]["$ref"])
        for variant in ("tv", "reduced"):
            found += value_differs(f"{tv} nested {variant}", False,
                                   definitions[tv]["properties"][variant])
    found += value_differs("television variant contract", contract["contract"], animations["tvContract"])
    menu_transition = definitions["menuTransition"]
    found += value_differs("menu transition base", "#/$defs/transition", menu_transition["$ref"])
    found += value_differs("menu reduced variant", False, menu_transition["properties"]["reduced"])
    found += value_differs("menu television variant", False, menu_transition["properties"]["tv"])
    for name, slot in slots.items():
        found += value_differs(f"animation slot {name} permits television variants",
                               not name.startswith("menu."), slot.get("tv", True))
    track = definitions["track"]["properties"]
    found += sets_differ("animation properties", animations["properties"], enum_of(track["property"]))
    reduced = defs(schema)["reducedTrackList"]["items"]["properties"]["property"]
    found += sets_differ("reduced animation properties", animations["reducedProperties"], enum_of(reduced))
    limits = animations["limits"]
    pairs = (
        ("transition duration", limits["transitionMs"], definitions["transition"]["properties"]["duration_ms"]["maximum"]),
        ("transition delay", limits["delayMs"], definitions["transition"]["properties"]["delay_ms"]["maximum"]),
        ("loop minimum", limits["loopMinMs"], definitions["loop"]["properties"]["duration_ms"]["minimum"]),
        ("loop maximum", limits["loopMaxMs"], definitions["loop"]["properties"]["duration_ms"]["maximum"]),
        ("reduced transition", limits["reducedTransitionMs"], definitions["reducedTransition"]["properties"]["duration_ms"]["maximum"]),
        ("reduced loop minimum", limits["reducedLoopMinMs"], definitions["reducedLoop"]["properties"]["duration_ms"]["minimum"]),
        ("keyframes", limits["keyframes"], track["keyframes"]["maxItems"]),
        ("tracks", limits["tracks"], definitions["trackList"]["maxItems"]),
        ("stagger", limits["staggerMs"], track["stagger_ms"]["maximum"]),
    )
    for label, expected, actual in pairs:
        found += value_differs(f"animation {label} limit", expected, actual)
    return found


def operation_summary(schema):
    summary = {}
    for branch in defs(schema)["builtInOperation"]["oneOf"]:
        member = branch["properties"]["op"]
        names = [member["const"]] if "const" in member else enum_of(member)
        parameters = {}
        for name, node in branch["properties"].items():
            if name == "op":
                continue
            if node.get("type") == "number":
                parameters[name] = {"minimum": node["minimum"], "maximum": node["maximum"]}
            elif node.get("$ref") == "#/$defs/colour":
                parameters[name] = {"type": "colour"}
            else:
                parameters[name] = node
        for name in names:
            summary.setdefault(name, {}).update(parameters)
    return summary


def filter_errors(contract, schema):
    filters = contract["filters"]
    operations = filters["operations"]
    summary = operation_summary(schema)
    found = sets_differ("filter operations", operations, summary)
    for name, operation in operations.items():
        if name in summary:
            found += value_differs(f"filter {name} parameters", operation["parameters"], summary[name])
    stack = defs(schema)["builtInOperationList"]
    first_only = stack["items"]["properties"]["op"]["not"]["const"]
    expected_first = sorted(name for name, value in operations.items() if value["position"] == "first")
    found += value_differs("filter operations limited to the first position", expected_first, [first_only])
    found += value_differs("filter stack limit", filters["limits"]["operations"], stack["maxItems"])
    effect = defs(schema)["registeredEffect"]
    effect_stack = defs(schema)["filterStack"]["oneOf"][1]
    whole_stack = (effect_stack["minItems"] == effect_stack["maxItems"] == 1 and
                   effect_stack["items"]["$ref"] == "#/$defs/registeredEffect")
    found += value_differs("effect occupies the whole stack", filters["effect"]["wholeStack"], whole_stack)
    fallback_requirement = "required" if "fallback" in effect["required"] else "optional"
    found += value_differs("effect fallback requirement", filters["effect"]["fallback"], fallback_requirement)
    fallback = effect["properties"]["fallback"]
    found += value_differs("effect fallback", "#/$defs/builtInOperationList", fallback["$ref"])
    found += value_differs("effect fallback limit", filters["limits"]["effectFallbackOperations"], stack["maxItems"])
    return found


def setting_errors(contract, schema):
    settings = contract["settings"]
    themeable = settings["themeable"]
    members = settings["members"]
    found = []
    for key, level in themeable.items():
        if not SETTING_NAME.match(key):
            found.append(f"settings: {key} is not a ui setting name")
        if level not in LEVELS:
            found.append(f"settings: {key} has the unknown level {level}")
    found += sets_differ("themeable settings", themeable, enum_of(defs(schema)["themeableSetting"]))
    required = [key for key, level in themeable.items() if level == "required"]
    required_settings = schema["properties"]["settings"]["required"]
    legacy_required = defs(schema)["legacyClockSettings"]["properties"]["settings"]["required"]
    found += sets_differ("required settings", required, required_settings + legacy_required)
    found += sets_differ("named member settings", members.values(), enum_of(defs(schema)["memberSetting"]))
    member_references = {
        "fit": "#/properties/fit",
        "sizing": "#/properties/sizing",
        "aspectRatio": "#/$defs/aspectRatio",
        "captionStyle": "#/properties/captionStyle",
    }
    found += sets_differ("named members", members, [
        name for name in member_references if name in schema["properties"]])
    typed_settings = defs(schema)["typedSettings"]["properties"]
    for member, reference in member_references.items():
        if member in members:
            setting = members[member]
            setting_schema = typed_settings.get(setting)
            actual = setting_schema.get("$ref") if isinstance(setting_schema, dict) else None
            found += value_differs(
                f"named member {member} setting {setting} reference", reference, actual)
    overlap = set(settings["neverThemeable"]) & (set(themeable) | set(members.values()))
    if overlap:
        found.append(f"settings: {', '.join(sorted(overlap))} is never themeable and is listed as themeable")
    return found


def settings_menu_errors(contract, schema):
    menu = contract["settingsMenu"]
    schema_menu = schema["properties"]["settingsMenu"]
    found = []
    if menu["default"] not in menu["styles"]:
        found.append("settings menu: the default is not a style")
    return (
        found
        + sets_differ("settings menu styles", menu["styles"], enum_of(schema_menu))
        + value_differs("settings menu default", menu["default"], schema_menu["default"])
        + sets_differ("reconnecting styles", contract["reconnecting"]["styles"],
                      enum_of(schema["properties"]["reconnecting"]))
        + value_differs("reconnecting default", contract["reconnecting"]["default"],
                        schema["properties"]["reconnecting"]["default"])
    )


def card_style_errors(contract, schema):
    properties = schema["properties"]["cardStyles"]["properties"]
    found = sets_differ("playback cards", contract["cardStyles"], properties)
    for card, card_schema in properties.items():
        found += sets_differ(f"{card} card styles", contract["settingsMenu"]["styles"], enum_of(card_schema))
    return found


SCHEMA_CHECKS = (
    ("identity", identity_errors),
    ("icons", icon_errors),
    ("controls", control_errors),
    ("layout", layout_errors),
    ("settings menu", settings_menu_errors),
    ("playback cards", card_style_errors),
    ("animations", animation_errors),
    ("filters", filter_errors),
    ("settings", setting_errors),
)


def agreement_errors(contract, schema):
    found = []
    for label, function in SCHEMA_CHECKS:
        found += guarded(function, label, contract, schema)
    return found


def token_errors(contract, catalogue):
    found = []
    for tier in ("semantic", "component"):
        actual = {token.name: token.kind for token in catalogue.tokens if token.tier == tier}
        expected = contract["tokens"][tier]
        found += sets_differ(f"{tier} tokens", expected, actual)
        for name, kind in expected.items():
            if name in actual and actual[name] != kind:
                found.append(f"{tier} token {name}: the contract has type {kind} and the staged theme has {actual[name]}")
    types = {**contract["tokens"]["semantic"], **contract["tokens"]["component"]}
    metadata = contract.get("tokenMetadata")
    if not isinstance(metadata, dict):
        return found + ["tokenMetadata must be an object"]
    found += sets_differ("token metadata", types, metadata)
    for token in catalogue.public:
        fields = metadata.get(token.name)
        if not isinstance(fields, dict):
            found.append(f"{token.name}: missing token metadata")
            continue
        expected = {"description": token.description, "stability": token.stability}
        if token.tier == "component":
            expected["defaultAlias"] = token.alias
            target = fields.get("defaultAlias")
            if not isinstance(target, str) or contract["tokens"]["semantic"].get(target) != token.kind:
                found.append(f"{token.name}: defaultAlias must name a semantic token of the same type")
        if fields != expected:
            found.append(f"{token.name}: metadata or default alias differs from the staged theme")
        if fields.get("stability") not in ("stable", "experimental"):
            found.append(f"{token.name}: unknown stability")
    try:
        check_pairs(contract.get("contrastPairs"), types)
        check_ranges(contract.get("dimensionRanges"), types, CONTEXTS["density"])
    except ValueError as error:
        found.append(str(error))
    return found


def icon_set_errors(contract, icon_document):
    names = [icon["name"] for icon in icon_document["icons"] if not icon.get("fixed", False)]
    return sets_differ("icon set", contract["icons"]["replaceable"], names)


def unescape(part):
    return part.replace("~1", "/").replace("~0", "~")


def apply_edit(document, edit):
    operation, location, *rest = edit
    parts = [unescape(part) for part in location.split("/")[1:]]
    node = document
    for part in parts[:-1]:
        node = node[int(part)] if isinstance(node, list) else node[part]
    last = parts[-1]
    if operation == "set":
        if isinstance(node, list):
            node[int(last)] = copy.deepcopy(rest[0])
        else:
            node[last] = copy.deepcopy(rest[0])
    elif operation == "remove":
        if isinstance(node, list):
            del node[int(last)]
        else:
            del node[last]
    elif operation == "append":
        target = node[int(last)] if isinstance(node, list) else node[last]
        target.append(copy.deepcopy(rest[0]))
    else:
        raise ValueError(f"unknown edit {operation}")


def manifest_errors(manifest, validator, animations):
    found = validator.messages(manifest)
    if found:
        return found
    found += [f"{location}: {message}" for location, message in rule_errors(manifest, validator, animations)]
    return found


def case_errors(cases, fixtures, validator, animations):
    found = []
    seen = set()
    for case in cases:
        name = case["name"]
        if name in seen:
            found.append(f"case {name}: the name is used twice")
        seen.add(name)
        manifest = copy.deepcopy(fixtures[case["fixture"]])
        for edit in case["edits"]:
            apply_edit(manifest, edit)
        problems = manifest_errors(manifest, validator, animations)
        if case["expect"] == "valid" and problems:
            found.append(f"case {name}: expected valid, got {problems[0]}")
        if case["expect"] == "invalid" and not problems:
            found.append(f"case {name}: expected invalid, got valid")
        if case["expect"] not in ("valid", "invalid"):
            found.append(f"case {name}: expect must be valid or invalid")
    return found


def fixture_errors(fixtures, validator, animations):
    found = []
    for name, manifest in sorted(fixtures.items()):
        found += [f"fixture {name}: {message}" for message in manifest_errors(manifest, validator, animations)]
    return found


def load_fixtures(root):
    directory = root / "tools/design/fixtures"
    return {
        path.name.split(".")[0]: load_json(path)
        for path in sorted(directory.glob("*.theme.json"))
    }


def has_theme_value(node):
    if isinstance(node, list):
        return any(has_theme_value(value) for value in node)
    if isinstance(node, dict):
        if "$value" in node or isinstance(node.get("colorSpace"), str):
            return True
        if "value" in node and node.get("unit") in ("px", "rem"):
            return True
        return any(has_theme_value(value) for value in node.values())
    return False


def design_value_errors(directory):
    found = []
    for path in sorted(directory.rglob("*")):
        if not path.is_file() or path.suffix == ".md":
            continue
        if path.relative_to(directory).parts[:2] == ("contract", "corpus"):
            continue
        if path.suffix != ".json" or path.relative_to(directory).parts[0] not in ("contract", "icons"):
            found.append(f"{path}: design data belongs in the contract or the default icon set")
        elif path.name.endswith((".tokens.json", ".theme.json")) or has_theme_value(load_json(path)):
            found.append(f"{path}: authored theme values belong outside design/")
    return found


def run(root):
    root = pathlib.Path(root)
    contract = load_json(root / CONTRACT_DIRECTORY / "contract.json")
    schema = load_json(root / CONTRACT_DIRECTORY / "theme.schema.json")
    fixtures = load_fixtures(root)
    cases = load_json(root / CASES)
    found = design_value_errors(root / "design")
    found += agreement_errors(contract, schema)
    found += token_errors(contract, token_model.load(root / "tools/design/tokens"))
    found += icon_set_errors(contract, load_json(root / "design" / "icons" / "icons.json"))
    try:
        validator = Validator(schema)
    except SchemaError as error:
        return found + [f"schema: {error}"]
    animations = contract["animations"]
    found += fixture_errors(fixtures, validator, animations)
    found += case_errors(cases, fixtures, validator, animations)
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description="Check the theme contract, schema, fixtures and cases.")
    parser.add_argument("--root", default=str(REPOSITORY), help="repository root")
    options = parser.parse_args(argv)
    try:
        found = run(options.root)
    except ValueError as error:
        found = [str(error)]
    for message in found:
        print(f"theme contract: {message}", file=sys.stderr)
    if found:
        return 1
    print("theme contract: schema, contract, fixtures and cases agree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
