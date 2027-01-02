import argparse
import copy
import json
import pathlib
import sys

from color_gamut import rounded_oklch, to_xyz
from json_schema import Validator

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCES = "tools/design/official_themes"
BASE = f"{SOURCES}/base"
RECIPES = f"{SOURCES}/recipes"
SCHEMA = f"{SOURCES}/recipe.schema.json"
THEMES = "themes"
COMMAND = "python3 tools/design/generate_themes.py"
IDENTIFIER = "cat.lux.theme."
TOKEN_FILE = "tokens/theme.tokens.json"
COPIED = ("tokens", "icons", "decorations")
TV_SCALE = 1.5
BUTTON_BOX = 24
ICON_SIDE = 22
TARGETS = {"side": (44, 1), "side_touch": (48, 1), "side_tv": (72, TV_SCALE)}

SEPARATORS = {"/": "slash", "|": "bar", "·": "dot"}

PENDING = {
    "ad_accent": 2941,
}

PARTLY_DRAWN = {
    "settings": 2875,
    "details": 2744,
}


class RecipeError(Exception):
    pass


def read_json(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise RecipeError(f"{path.name}: {error}") from error


def is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def written(value, indent=""):
    if isinstance(value, dict):
        opening, closing = "{", "}"
        parts = [f"{json.dumps(key, ensure_ascii=False)}: {written(item, indent + '  ')}" for key, item in value.items()]
    elif isinstance(value, list) and not all(is_number(item) for item in value):
        opening, closing = "[", "]"
        parts = [written(item, indent + "  ") for item in value]
    else:
        return json.dumps(value, ensure_ascii=False)
    inner = f",\n{indent}  ".join(parts)
    return f"{opening}\n{indent}  {inner}\n{indent}{closing}" if parts else opening + closing


def text_of(document):
    return written(document) + "\n"


def merged(base, changes):
    result = copy.deepcopy(base)
    for key, value in changes.items():
        if isinstance(value, dict) and isinstance(result.get(key), dict):
            result[key] = merged(result[key], value)
        else:
            result[key] = copy.deepcopy(value)
    return result


def traits_of(document, prefix=""):
    found = {}
    for key, value in document.items():
        if isinstance(value, dict):
            found.update(traits_of(value, f"{prefix}{key}."))
        else:
            found[prefix + key] = value
    return found


def plain(number):
    return int(number) if float(number).is_integer() else number


def pixels(number):
    return {"value": plain(round(number, 2)), "unit": "px"}


def colour(value, alpha=None):
    channels = [int(value[index:index + 2], 16) / 255 for index in (1, 3, 5)]
    components = [plain(part) for part in rounded_oklch(to_xyz("srgb", channels))]
    document = {"colorSpace": "oklch", "components": components, "hex": value}
    if alpha is not None:
        document["alpha"] = alpha
    return document


def token(kind, value, description):
    return {"$type": kind, "$value": value, "$description": description}


def dimensions(name, value, description):
    return {
        name: token("dimension", pixels(value), f"{description}."),
        f"{name}_tv": token("dimension", pixels(value * TV_SCALE), f"{description}, across a room."),
    }


def side_margin(side, target, scale):
    icon_edge = (side + (BUTTON_BOX - ICON_SIDE) / 2) * scale
    return max(0, icon_edge - (target - ICON_SIDE * scale) / 2)


def theme_tokens(recipe):
    bar = recipe["bar"]
    return {
        "$schema": "https://www.designtokens.org/schemas/2025.10/format.json",
        "color": {"theme": {
            "accent": token("color", colour(recipe["accent"]), "Played part of the bar and the knob."),
            "track": token("color", colour("#ffffff", bar["near_opacity"]), "Unplayed part of the bar."),
        }},
        "typography": {"theme": dimensions(
            "text", recipe["time"]["text_px"], "Text of the times and the menus")},
        "space": {"theme": {
            **dimensions("bar_rest", bar["rest_px"], "Height of the bar at rest"),
            **dimensions("bar_awake", bar["awake_px"], "Height of the bar under the pointer"),
            **{name: token(
                "dimension", pixels(side_margin(recipe["spacing"]["side_px"], *sizes)),
                "From a control's target to the edge, which puts its icon at the theme's side margin.")
               for name, sizes in TARGETS.items()},
        }},
    }


def progress_settings(bar):
    return {
        "ui.progress.rest": "buffered" if bar["loaded"] else "line",
        "ui.progress.wake": "hover",
        "ui.progress.rest_height_px": bar["rest_px"],
        "ui.progress.awake_height_px": bar["awake_px"],
        "ui.progress.rest_opacity": bar["rest_opacity"],
        "ui.progress.near_opacity": bar["near_opacity"],
        "ui.progress.show_buffered": bar["loaded"],
        "ui.progress.knob": bar["knob"],
        "ui.progress.segments": "chapters" if bar["chapters"] else "none",
    }


def shade_settings(shade):
    return {
        "ui.surface.bottom_shade.height": shade["height"],
        "ui.surface.bottom_shade.smallest_height": shade["smallest_height"],
        "ui.surface.bottom_shade.rest_strength": shade["rest_opacity"],
        "ui.surface.bottom_shade.near_strength": 1,
    }


def spacing_settings(spacing):
    return {
        "ui.controls.spacing.gap_px": spacing["gap_px"],
        "ui.controls.spacing.button_gap_px": spacing["buttons_px"],
        "ui.controls.spacing.row_gap_px": spacing["rows_px"],
        "ui.controls.spacing.side_px": spacing["side_px"],
        "ui.controls.spacing.bottom_px": spacing["bottom_px"],
        "ui.controls.spacing.captions_px": spacing["captions_px"],
        "ui.controls.shadows": True,
    }


def clock_of(mode):
    if mode == "split":
        return {"mode": "split_remaining", "cycle": ["split_remaining", "split_total"]}
    return {"mode": "elapsed_total", "cycle": ["elapsed_total", "elapsed_remaining"]}


def bar_surface(glass):
    if glass == "never":
        return {"surfaces": {"bar": {"kind": "scrim", "color": "{color.surface.scrim}"}}}
    return {
        "filters": {"bar_glass": [
            {"op": "blur", "radius_px": 20}, {"op": "saturate", "amount": 1.65}]},
        "surfaces": {"bar": {
            "kind": "glass", "filter": "bar_glass", "tint": "{color.ink}",
            "fallback": "{color.surface.elevated}"}},
        "settings": {
            "ui.surface.glass.enabled": True,
            "ui.controls.glass": "awake" if glass == "awake" else "inset"},
    }


def statistics_of(recipe):
    if recipe["glass"] != "never":
        surface = "glass"
    elif recipe["layout"] == "edge":
        surface = "corner"
    else:
        surface = "box" if recipe["details"] else "bare"
    return {"surface": surface, "inSettings": recipe["details"]}


def quality_settings(quality):
    return {} if quality == "list" else {"ui.controls.quality_menu": quality}


CSS_EASE = [0.25, 0.1, 0.25, 1]


def desktop_bottom_height(recipe):
    rows = recipe["layout"]
    spacing = recipe["spacing"]
    height = BUTTON_BOX + (spacing["bottom_px"] if recipe["glass"] == "never" else 24)
    if rows in ("two_rows", "split"):
        height += recipe["bar"]["rest_px"] + spacing["rows_px"]
    if rows == "split":
        height += recipe["time"]["text_px"] * 1.35 + spacing["rows_px"]
    return height


def controls_animations(recipe, layout):
    regions = [f"region.{name}" for name in ("bottom", "edge") if name in layout["regions"]]
    desktop_height = desktop_bottom_height(recipe)
    web_height = round(desktop_height + (12 if recipe["glass"] == "never" else 2))
    share = 4 / web_height
    geometry = {"desktop_scale": web_height / desktop_height}

    def track(target, prop, start, end, easing, finish=1):
        keys = [{"at": 0, "value": start, "easing": easing}, {"at": finish, "value": end}]
        if finish < 1:
            keys.append({"at": 1, "value": end})
        return {"target": target, "property": prop, "keyframes": keys}

    def transition(show, ms, amount, basis, easing, opacity_ms):
        def ends(hidden, shown):
            return (hidden, shown) if show else (shown, hidden)

        return {"duration_ms": ms, "tracks": [
            motion for target in regions for motion in (
                track(target, "opacity", *ends(0, 1), CSS_EASE, opacity_ms / ms),
                {**track(target, "translate", *ends([0, amount], [0, 0]), easing),
                 "bottom_height": basis},
            )
        ]}

    animations = {}
    for name, show, ms, tv_ms, tv_opacity, tv_ease in (
        ("show", True, 250, 360, 200, [0.16, 0.84, 0.3, 1]),
        ("hide", False, 110, 240, 240, [0.5, 0, 0.8, 0.4]),
    ):
        animation = transition(show, ms, share, geometry, CSS_EASE, ms)
        animation["reduced"] = {"duration_ms": 1, "tracks": [
            track(target, "opacity", 0 if show else 1, 1 if show else 0, CSS_EASE)
            for target in regions
        ]}
        animation["tv"] = transition(show, tv_ms, 1, {"extra_px": 30 * TV_SCALE}, tv_ease, tv_opacity)
        animations[f"controls.{name}"] = animation
    return animations


def menu_animations(style):
    def track(target, prop, start, end, easing="{motion.easing.standard}"):
        return {"target": target, "property": prop, "keyframes": [
            {"at": 0, "value": start, "easing": easing}, {"at": 1, "value": end},
        ]}

    open_ms = {"panel": 180, "sheet": 180, "list": 130, "drawer": 220}[style]
    closed = (track("menu", "translate", [0, 0], [1, 0]) if style == "drawer"
              else track("menu", "opacity", 1, 0, [0.4, 0, 0.9, 0.6]))
    opening = (track("menu", "translate", [1, 0], [0, 0]) if style == "drawer"
               else track("menu", "opacity", 0, 1))
    return {
        "menu.open": {"duration_ms": open_ms, "tracks": [opening]},
        "menu.page": {"duration_ms": 200, "tracks": [track("menu.page", "opacity", 0, 1)]},
        "menu.choice": {"duration_ms": 170, "tracks": [track("menu.selection", "scale", [0.4, 0.4], [1, 1])]},
        "menu.close": {"duration_ms": 110, "tracks": [closed]},
    }


def manifest_of(template, recipe, layout):
    name = recipe["layout"]
    document = {
        "$schema": template["$schema"],
        "format": template["format"],
        "id": IDENTIFIER + recipe["name"].lower(),
        "name": recipe["name"],
        "version": recipe["version"],
        "description": recipe["description"],
    }
    document.update({key: copy.deepcopy(value) for key, value in template.items() if key != "settings"})
    surface = bar_surface(recipe["glass"])
    if "filters" in surface:
        document["filters"] = surface["filters"]
    document["surfaces"] = surface["surfaces"]
    document["settingsMenu"] = recipe["settings"]
    document["cardStyles"] = {
        "error": recipe["settings"],
        "notice": recipe["settings"],
        **recipe.get("card_styles", {}),
    }
    document["animations"] = {
        **controls_animations(recipe, layout),
        **document["animations"],
        **menu_animations(recipe["settings"]),
    }
    if recipe["details"]:
        document["detailed"] = True
    document["statistics"] = statistics_of(recipe)
    document["layoutDefaults"] = {kind: name for kind in layout["classes"]}
    document["layouts"] = {name: layout}
    document["clock"] = clock_of(recipe["time"]["mode"])
    document["settings"] = {
        **progress_settings(recipe["bar"]),
        **shade_settings(recipe["shade"]),
        **spacing_settings(recipe["spacing"]),
        "ui.time.separator": SEPARATORS[recipe["time"]["separator"]],
        "ui.touch.picture_tap": "controls",
        "ui.touch.play_button": "centre",
        "ui.controls.touch_menu_cover_below_px": recipe["touch_menu"]["cover_below_px"],
        "ui.controls.touch_menu_inset_px": recipe["touch_menu"]["inset_px"],
        "ui.controls.main_action": "end",
        "ui.focus.style": "fill",
        "ui.compact.replay": True,
        "ui.compact.statistics": True,
        "ui.compact.settings_menu": True,
        "ui.compact.messages": True,
        "ui.compact.reconnect_in_bar": name == "two_rows" and recipe["play_button"] in ("disc", "glass"),
        "ui.compact.reconnect_bar_bottom_px": recipe.get("reconnect_bar_bottom_px", 22),
        "ui.compact.ad_actions": True,
        "ui.compact.touch_seek_captions": name == "edge",
        "ui.controls.centre_play": recipe["play_button"],
        "ui.controls.volume_direction": recipe["volume"],
        "ui.controls.volume_side": recipe["volume_side"],
        "ui.controls.skip_feedback": recipe["skip"],
        **quality_settings(recipe["quality"]),
        **template["settings"],
        **surface.get("settings", {}),
    }
    return document


def read_recipe(root, path, defaults, validator):
    recipe = read_json(path)
    where = f"{RECIPES}/{path.name}"
    problems = validator.messages(recipe)
    if problems:
        raise RecipeError("\n".join(f"{where}: {problem}" for problem in problems))
    if path.stem != recipe["name"].lower():
        raise RecipeError(f"{where}: the file must be named {recipe['name'].lower()}.json")
    recipe = merged(defaults, recipe)
    if not (root / BASE / "layouts" / f"{recipe['layout']}.json").is_file():
        raise RecipeError(f"{where}: {BASE}/layouts has no {recipe['layout']}.json")
    return recipe


def shared_files(root):
    base = root / BASE
    files = {"LICENCE": (base / "LICENCE").read_text(encoding="utf-8")}
    for folder in COPIED:
        if (base / folder).is_dir():
            for path in sorted((base / folder).iterdir()):
                files[f"{folder}/{path.name}"] = path.read_text(encoding="utf-8")
    if TOKEN_FILE in files:
        raise RecipeError(f"{BASE}/{TOKEN_FILE} is written from the recipe")
    return files


def render(root):
    template = read_json(root / BASE / "theme.json")
    defaults = read_json(root / BASE / "defaults.json")
    validator = Validator(read_json(root / SCHEMA))
    shared = shared_files(root)
    outputs = {}
    for path in sorted((root / RECIPES).glob("*.json")):
        recipe = read_recipe(root, path, defaults, validator)
        layout = read_json(root / BASE / "layouts" / f"{recipe['layout']}.json")
        outputs[path.stem] = {
            **shared,
            TOKEN_FILE: text_of(theme_tokens(recipe)),
            "theme.json": text_of(manifest_of(template, recipe, layout)),
        }
    if not outputs:
        raise RecipeError(f"{RECIPES} holds no recipe")
    return outputs


def written_files(folder):
    if not folder.is_dir():
        return set()
    return {path.relative_to(folder).as_posix() for path in folder.rglob("*") if path.is_file()}


def stale(root, outputs):
    problems = []
    for name, files in outputs.items():
        folder = root / THEMES / name
        present = written_files(folder)
        for relative, text in sorted(files.items()):
            where = f"{THEMES}/{name}/{relative}"
            if relative not in present:
                problems.append(f"{where} is missing")
            elif (folder / relative).read_text(encoding="utf-8") != text:
                problems.append(f"{where} is out of date")
        problems.extend(
            f"{THEMES}/{name}/{relative} is not generated" for relative in sorted(present - set(files)))
    listed = {entry["path"]: entry["id"] for entry in read_json(root / THEMES / "index.json")["themes"]}
    problems.extend(
        f"{THEMES}/index.json does not list {IDENTIFIER}{name}"
        for name in outputs if listed.get(name) != IDENTIFIER + name)
    problems.extend(
        f"{THEMES}/{name} has no recipe in {RECIPES}"
        for name in listed if name not in outputs)
    return problems


def write(root, outputs):
    for name, files in outputs.items():
        folder = root / THEMES / name
        for relative in written_files(folder) - set(files):
            (folder / relative).unlink()
        for relative, text in files.items():
            path = folder / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true", help="report generated files that differ from the base and the recipes")
    arguments = parser.parse_args(argv)
    try:
        outputs = render(ROOT)
        if not arguments.check:
            write(ROOT, outputs)
        problems = stale(ROOT, outputs)
    except RecipeError as error:
        print(error, file=sys.stderr)
        return 1
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems and arguments.check:
        print(f"run {COMMAND}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
