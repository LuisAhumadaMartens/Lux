AMBIENT_STACK = "#/$defs/ambientFilterStack"
FILL_FILTER = "ui.video.fill.filter"


def layout_default_errors(manifest):
    layouts = manifest.get("layouts", {})
    defaults = manifest.get("layoutDefaults", {})
    served = set()
    for layout in layouts.values():
        served.update(layout.get("classes", []))
    found = []
    for name in sorted(served - defaults.keys()):
        found.append(("/layoutDefaults", f"class {name} is served by a layout and has no default"))
    for name in sorted(defaults.keys() - served):
        found.append((f"/layoutDefaults/{name}", f"class {name} is served by no layout"))
    for name, layout_name in sorted(defaults.items()):
        if layout_name not in layouts:
            found.append((f"/layoutDefaults/{name}", f"layout {layout_name} does not exist"))
        elif name not in layouts[layout_name].get("classes", []):
            found.append((
                f"/layoutDefaults/{name}",
                f"layout {layout_name} does not serve class {name}"))
    return found


def fill_filter_sources(manifest):
    yield "/settings", manifest.get("settings", {})
    for option, declaration in sorted(manifest.get("options", {}).items()):
        for value, overlay in sorted(declaration.get("settings", {}).items()):
            yield f"/options/{option}/settings/{value}", overlay


def ambient_filter_errors(manifest, validator):
    filters = manifest.get("filters", {})
    found = []
    for location, settings in fill_filter_sources(manifest):
        name = settings.get(FILL_FILTER)
        if not name:
            continue
        pointer = f"{location}/{FILL_FILTER}"
        if name not in filters:
            found.append((pointer, f"filter stack {name} does not exist"))
            continue
        for path, message in validator.check_reference(filters[name], AMBIENT_STACK):
            found.append((pointer, f"stack {name}{path}: {message}"))
    return found


def menu_animation_errors(slot, track, path):
    property_name = track["property"]
    resting_values = {"opacity": 1, "translate": [0, 0], "scale": [1, 1], "rotate": 0}
    if property_name not in resting_values:
        return [(f"{path}/property", f"{property_name} cannot animate a menu")]
    keyframes = track["keyframes"]
    index = 0 if slot == "menu.close" else len(keyframes) - 1
    value = keyframes[index]["value"]
    at_rest = value % 360 == 0 if property_name == "rotate" else value == resting_values[property_name]
    if not at_rest:
        return [(f"{path}/keyframes/{index}/value", f"{slot} must meet the resting {property_name} value")]
    return []


def animation_target_errors(manifest, animations):
    targets = set(animations["targets"])
    slots = animations["slots"]
    found = []
    for slot, animation in sorted(manifest.get("animations", {}).items()):
        location = f"/animations/{slot}"
        variants = [(location, animation)]
        for name in ("reduced", "tv"):
            if name in animation:
                variants.append((f"{location}/{name}", animation[name]))
        contract = manifest["requires"]["contract"]
        if "tv" in animation and contract < animations["tvContract"]:
            found.append((f"{location}/tv", "a television variant needs contract 3"))
        for path, variant in variants:
            for index, track in enumerate(variant["tracks"]):
                target = track["target"]
                if "bottom_height" in track and (
                        contract < animations["tvContract"] or track["property"] != "translate"
                        or target not in ("region.bottom", "region.edge")):
                    found.append((f"{path}/tracks/{index}/bottom_height",
                                  "a bottom height needs contract 3 and a bottom or edge translate track"))
                base = target.partition(".")[0]
                if base == "menu":
                    base = target
                if base not in targets:
                    found.append((
                        f"{path}/tracks/{index}/target",
                        f"animation target {target!r} has unknown contract target {base!r}"))
                elif ((path.endswith("/tv") or slot.startswith("menu.") or base.partition(".")[0] == "menu")
                      and base not in slots[slot]["targets"]):
                    found.append((
                        f"{path}/tracks/{index}/target",
                        f"{slot} cannot animate {target!r}"))
                elif slot.startswith("menu."):
                    found.extend(menu_animation_errors(slot, track, f"{path}/tracks/{index}"))
    return found


def rule_errors(manifest, validator, animations):
    return (layout_default_errors(manifest) + ambient_filter_errors(manifest, validator)
            + animation_target_errors(manifest, animations))
