import contextlib
import io
import json
import pathlib
import shutil
import tempfile
import unittest
from unittest import mock

import generate_themes
from json_schema import Validator

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]
GUIDE = "docs/architecture/official-themes.md"
ALTERNATIVES = {
    "layout": "inline",
    "bar.rest_px": 6,
    "bar.awake_px": 10,
    "bar.rest_opacity": 0.22,
    "bar.near_opacity": 0.16,
    "bar.knob": "never",
    "bar.loaded": True,
    "bar.chapters": False,
    "time.mode": "split",
    "time.separator": "|",
    "time.text_px": 15,
    "spacing.side_px": 36,
    "spacing.bottom_px": 24,
    "spacing.gap_px": 22,
    "spacing.buttons_px": 26,
    "spacing.rows_px": 9,
    "spacing.captions_px": 98,
    "glass": "always",
    "accent": "#0096ff",
    "ad_accent": "#ffc24b",
    "play_button": "disc",
    "shade.height": 0.5,
    "shade.smallest_height": 0.7,
    "shade.rest_opacity": 0.5,
    "settings": "list",
    "skip": "number",
    "quality": "bars",
    "volume": "upwards",
    "volume_side": "beside_play",
    "details": True,
}


def nested(path, value):
    for part in reversed(path.split(".")):
        value = {part: value}
    return value


class GenerateThemesTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        shutil.copytree(REPOSITORY / generate_themes.SOURCES, self.root / generate_themes.SOURCES)
        for path in (self.root / generate_themes.RECIPES).glob("*.json"):
            path.unlink()
        self.add("Alpha")
        self.add("Beta", layout="edge", accent="#0096ff")
        self.write_index("alpha", "beta")
        generate_themes.write(self.root, generate_themes.render(self.root))

    def add(self, name, **changes):
        recipe = {"name": name, "version": "0.1.0", "description": f"The {name} theme.", **changes}
        path = self.root / generate_themes.RECIPES / f"{name.lower()}.json"
        path.write_text(json.dumps(recipe), encoding="utf-8")
        return path

    def write_index(self, *names):
        entries = [{"id": f"cat.lux.theme.{name}", "path": name} for name in names]
        (self.root / "themes").mkdir(exist_ok=True)
        (self.root / "themes/index.json").write_text(
            json.dumps({"format": 1, "themes": entries}), encoding="utf-8")

    def problems(self):
        return generate_themes.stale(self.root, generate_themes.render(self.root))

    def edit_base(self, relative, before, after):
        path = self.root / generate_themes.BASE / relative
        text = path.read_text(encoding="utf-8")
        self.assertIn(before, text)
        path.write_text(text.replace(before, after), encoding="utf-8")

    def assert_render_fails(self, message):
        with self.assertRaisesRegex(generate_themes.RecipeError, message):
            generate_themes.render(self.root)

    def test_the_repository_themes_are_up_to_date(self):
        self.assertEqual(
            generate_themes.stale(REPOSITORY, generate_themes.render(REPOSITORY)), [])

    def test_official_controls_travel_four_pixels_in_both_renderers(self):
        heights = {
            "aurora": (66, 54), "beam": (56, 44), "comet": (60, 48),
            "dawn": (66, 54), "daylight": (66, 54), "eclipse": (67, 55),
            "firefly": (50, 48), "glimmer": (60, 48), "haze": (50, 48),
            "horizon": (89, 76.875), "lantern": (50, 48), "laser": (56, 44),
            "lumen": (60, 48), "meridian": (58, 46), "opal": (67, 65),
            "spectrum": (67, 55), "twilight": (66, 54),
        }
        manifests = generate_themes.render(REPOSITORY)
        self.assertEqual(manifests.keys(), heights.keys())
        for name, (web, desktop) in heights.items():
            animations = json.loads(manifests[name]["theme.json"])["animations"]
            for slot, hidden, duration, tv_duration, easing in (
                ("controls.show", 0, 250, 360, [0.16, 0.84, 0.3, 1]),
                ("controls.hide", 1, 110, 240, [0.5, 0, 0.8, 0.4]),
            ):
                with self.subTest(theme=name, slot=slot):
                    animation = animations[slot]
                    properties = 4 if name in ("laser", "beam") else 2
                    self.assertEqual(len(animation["tracks"]), properties)
                    self.assertEqual(len(animation["reduced"]["tracks"]), properties // 2)
                    self.assertEqual(len(animation["tv"]["tracks"]), properties)
                    self.assertEqual(animation["duration_ms"], duration)
                    self.assertEqual(animation["tv"]["duration_ms"], tv_duration)
                    for track in animation["tracks"][1::2]:
                        share = track["keyframes"][hidden]["value"][1]
                        self.assertAlmostEqual(share * web, 4)
                        self.assertAlmostEqual(share * desktop * track["bottom_height"]["desktop_scale"], 4)
                    for track in animation["tv"]["tracks"][1::2]:
                        self.assertEqual(track["keyframes"][hidden]["value"], [0, 1])
                        self.assertEqual(track["keyframes"][0]["easing"], easing)
                        self.assertEqual(track["bottom_height"]["extra_px"], 45)

    def test_generated_themes_are_up_to_date_after_writing(self):
        self.assertEqual(self.problems(), [])

    def test_a_change_to_the_base_changes_every_theme(self):
        self.edit_base("theme.json", '"ui.controls.auto_hide_ms": 2500', '"ui.controls.auto_hide_ms": 3000')
        self.assertEqual(self.problems(), [
            "themes/alpha/theme.json is out of date", "themes/beta/theme.json is out of date"])
        self.edit_base("icons/play.svg", "currentColor", "none")
        self.assertIn("themes/alpha/icons/play.svg is out of date", self.problems())
        self.assertIn("themes/beta/icons/play.svg is out of date", self.problems())

    def test_a_change_to_a_recipe_changes_only_its_theme(self):
        before = generate_themes.render(self.root)
        self.add("Alpha", accent="#ffc83d")
        after = generate_themes.render(self.root)
        self.assertNotEqual(after["alpha"], before["alpha"])
        self.assertEqual(after["beta"], before["beta"])
        self.assertEqual(self.problems(), ["themes/alpha/tokens/theme.tokens.json is out of date"])

    def test_a_missing_and_an_extra_file_are_reported_and_repaired(self):
        (self.root / "themes/alpha/icons/play.svg").unlink()
        (self.root / "themes/beta/icons/other.svg").write_text("<svg/>", encoding="utf-8")
        self.assertEqual(self.problems(), [
            "themes/alpha/icons/play.svg is missing", "themes/beta/icons/other.svg is not generated"])
        generate_themes.write(self.root, generate_themes.render(self.root))
        self.assertEqual(self.problems(), [])

    def test_a_theme_missing_from_the_index_is_reported(self):
        self.write_index("alpha")
        self.assertEqual(self.problems(), ["themes/index.json does not list cat.lux.theme.beta"])

    def test_a_deleted_recipe_is_reported(self):
        (self.root / generate_themes.RECIPES / "beta.json").unlink()
        self.assertEqual(self.problems(), [f"themes/beta has no recipe in {generate_themes.RECIPES}"])

    def test_an_invisible_track_stays_invisible(self):
        self.add("Alpha", bar={"near_opacity": 0})
        tokens = json.loads(generate_themes.render(self.root)["alpha"][generate_themes.TOKEN_FILE])
        self.assertEqual(tokens["color"]["theme"]["track"]["$value"]["alpha"], 0)

    def test_recipes_declare_their_clock_and_cycle(self):
        self.add("Beta", time={"mode": "split"})
        generated = generate_themes.render(self.root)
        for name, modes in (
            ("alpha", ["elapsed_total", "elapsed_remaining"]),
            ("beta", ["split_remaining", "split_total"]),
        ):
            with self.subTest(theme=name):
                manifest = json.loads(generated[name]["theme.json"])
                self.assertEqual(manifest["requires"]["contract"], 3)
                self.assertEqual(manifest["clock"], {"mode": modes[0], "cycle": modes})
                self.assertNotIn("ui.time.mode", manifest["settings"])
                self.assertNotIn("ui.time.toggle", manifest["settings"])

    def test_text_that_looks_like_an_array_is_kept(self):
        description = "Steps of [1,  2] pixels."
        self.add("Alpha", description=description)
        text = generate_themes.render(self.root)["alpha"]["theme.json"]
        self.assertEqual(json.loads(text)["description"], description)
        self.assertEqual(
            generate_themes.text_of({"text": description, "list": [1, 2.5], "names": ["a"], "none": {}}),
            '{\n  "text": "Steps of [1,  2] pixels.",\n  "list": [1, 2.5],\n  "names": [\n    "a"\n  ],\n  "none": {}\n}\n')

    def test_the_check_fails_when_a_theme_is_out_of_date(self):
        output = io.StringIO()
        with mock.patch.object(generate_themes, "ROOT", self.root), contextlib.redirect_stderr(output):
            self.assertEqual(generate_themes.main(["--check"]), 0)
            self.edit_base("LICENCE", "Apache", "Other")
            self.assertEqual(generate_themes.main(["--check"]), 1)
            self.assertIn("themes/alpha/LICENCE is out of date", output.getvalue())
            self.assertEqual(generate_themes.main([]), 0)
            self.assertEqual(generate_themes.main(["--check"]), 0)

    def test_a_generated_theme_is_complete_and_names_no_source(self):
        schema = json.loads((REPOSITORY / "design/contract/theme.schema.json").read_text(encoding="utf-8"))
        for name, files in generate_themes.render(REPOSITORY).items():
            with self.subTest(theme=name):
                manifest = json.loads(files["theme.json"])
                self.assertEqual(Validator(schema).messages(manifest), [])
                self.assertEqual(manifest["id"], f"cat.lux.theme.{name}")
                named = [*manifest["icons"].values(), *manifest["tokens"]["base"]]
                for contexts in manifest["tokens"]["contexts"].values():
                    named.extend(path for paths in contexts.values() for path in paths)
                self.assertEqual({path for path in files if "/" in path}, set(named))
                self.assertFalse([path for path, text in files.items() if "official_themes" in text])

    def test_official_list_themes_do_not_offer_codec(self):
        lists = set()
        for name, files in generate_themes.render(REPOSITORY).items():
            manifest = json.loads(files["theme.json"])
            if manifest.get("settingsMenu") == "list":
                lists.add(name)
                self.assertFalse(manifest.get("detailed", False), name)
        self.assertEqual(lists, {"aurora", "comet", "eclipse", "glimmer", "laser", "meridian"})

    def test_the_folders_hold_no_empty_or_stray_directory(self):
        for name, files in generate_themes.render(REPOSITORY).items():
            folder = REPOSITORY / "themes" / name
            present = {path.name for path in folder.iterdir() if path.is_dir()}
            self.assertEqual(present, {path.split("/")[0] for path in files if "/" in path})

    def test_every_trait_changes_the_theme_or_is_listed_as_pending(self):
        defaults = json.loads(
            (self.root / generate_themes.BASE / "defaults.json").read_text(encoding="utf-8"))
        traits = generate_themes.traits_of(defaults)
        self.assertEqual(set(ALTERNATIVES), set(traits))
        self.assertLessEqual({*generate_themes.PENDING, *generate_themes.PARTLY_DRAWN}, set(traits))
        self.assertTrue(generate_themes.PENDING.keys().isdisjoint(generate_themes.PARTLY_DRAWN))
        before = generate_themes.render(self.root)["alpha"]
        for trait, value in ALTERNATIVES.items():
            with self.subTest(trait=trait):
                self.assertNotEqual(value, traits[trait])
                self.add("Alpha", **nested(trait, value))
                changed = generate_themes.render(self.root)["alpha"] != before
                self.assertEqual(changed, trait not in generate_themes.PENDING)

    def test_the_schema_and_the_defaults_name_the_same_traits(self):
        schema = json.loads((REPOSITORY / generate_themes.SCHEMA).read_text(encoding="utf-8"))
        named = set()
        for key, value in schema["properties"].items():
            named.update(f"{key}.{part}" for part in value["properties"]) if "properties" in value else named.add(key)
        self.assertEqual(named - {"name", "version", "description"}, set(ALTERNATIVES))

    def test_the_guide_lists_every_trait_and_the_issue_of_a_pending_one(self):
        rows = {}
        for line in (REPOSITORY / GUIDE).read_text(encoding="utf-8").splitlines():
            if line.startswith("| `"):
                cells = [cell.strip() for cell in line.strip("|").split("|")]
                rows[cells[0].strip("`")] = line
        defaults = generate_themes.traits_of(json.loads(
            (REPOSITORY / generate_themes.BASE / "defaults.json").read_text(encoding="utf-8")))
        issues = {**generate_themes.PENDING, **generate_themes.PARTLY_DRAWN}
        for trait in defaults:
            with self.subTest(trait=trait):
                self.assertIn(trait, rows)
                issue = issues.get(trait)
                if issue is not None:
                    self.assertIn(f"/issues/{issue})", rows[trait])

    def test_the_statistics_look_follows_glass_layout_and_details(self):
        for traits, surface, listed in (
            ({"glass": "never", "layout": "two", "details": False}, "bare", False),
            ({"glass": "never", "layout": "two", "details": True}, "box", True),
            ({"glass": "never", "layout": "edge", "details": False}, "corner", False),
            ({"glass": "never", "layout": "edge", "details": True}, "corner", True),
            ({"glass": "always", "layout": "edge", "details": True}, "glass", True),
            ({"glass": "wake", "layout": "inline", "details": False}, "glass", False),
        ):
            with self.subTest(traits=traits):
                self.assertEqual({"surface": surface, "inSettings": listed},
                                 generate_themes.statistics_of(traits))

    def test_an_unknown_trait_fails(self):
        self.add("Alpha", colour="#ffffff")
        self.assert_render_fails("alpha.json")

    def test_a_recipe_named_after_another_theme_fails(self):
        path = self.add("Gamma")
        path.rename(path.with_name("delta.json"))
        self.assert_render_fails("the file must be named gamma.json")

    def test_an_unknown_layout_fails(self):
        self.add("Alpha", layout="diagonal")
        self.assert_render_fails("has no diagonal.json")

    def test_a_base_that_shadows_the_recipe_tokens_fails(self):
        path = self.root / generate_themes.BASE / generate_themes.TOKEN_FILE
        path.write_text("{}", encoding="utf-8")
        self.assert_render_fails("is written from the recipe")

    def test_no_recipe_fails(self):
        for path in (self.root / generate_themes.RECIPES).glob("*.json"):
            path.unlink()
        self.assert_render_fails("holds no recipe")


if __name__ == "__main__":
    unittest.main()
