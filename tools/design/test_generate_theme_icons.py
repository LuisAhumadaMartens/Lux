import json
import pathlib
import shutil
import tempfile
import unittest

import generate_theme_icons

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]


class ThemeIconsTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        (self.root / "design/icons").mkdir(parents=True)
        shutil.copyfile(REPOSITORY / "design/icons/icons.json", self.root / "design/icons/icons.json")
        shutil.copytree(REPOSITORY / "themes/classic/icons", self.root / "themes/classic/icons")

    def test_the_committed_icons_match_the_catalogue(self):
        self.assertEqual(generate_theme_icons.stale(REPOSITORY), [])

    def test_every_replaceable_catalogue_entry_has_a_file(self):
        names = [icon["name"] for icon in generate_theme_icons.load(REPOSITORY)["icons"]
                 if "path" in icon and not icon.get("fixed", False)]
        files = sorted(generate_theme_icons.render(generate_theme_icons.load(REPOSITORY)))
        self.assertEqual(files, sorted(f"icons/{name.replace('_', '-')}.svg" for name in names))

    def test_an_edited_icon_is_reported(self):
        path = self.root / "themes/classic/icons/play.svg"
        path.write_text(path.read_text(encoding="utf-8").replace("M 7", "M 8"), encoding="utf-8")
        self.assertEqual(
            generate_theme_icons.stale(self.root),
            ["themes/classic/icons/play.svg differs from design/icons/icons.json"])

    def test_a_missing_icon_is_reported(self):
        (self.root / "themes/classic/icons/play.svg").unlink()
        self.assertEqual(len(generate_theme_icons.stale(self.root)), 1)

    def test_an_extra_icon_is_reported(self):
        (self.root / "themes/classic/icons/extra.svg").write_text("<svg/>", encoding="utf-8")
        self.assertEqual(
            generate_theme_icons.stale(self.root),
            ["themes/classic/icons/extra.svg has no entry in design/icons/icons.json"])

    def test_writing_repairs_every_difference(self):
        shutil.rmtree(self.root / "themes/classic/icons")
        generate_theme_icons.write(self.root)
        self.assertEqual(generate_theme_icons.stale(self.root), [])

    def test_a_renamed_catalogue_entry_changes_the_file_name(self):
        path = self.root / "design/icons/icons.json"
        document = json.loads(path.read_text(encoding="utf-8"))
        document["icons"][0]["name"] = "play_big"
        path.write_text(json.dumps(document), encoding="utf-8")
        problems = generate_theme_icons.stale(self.root)
        self.assertIn("themes/classic/icons/play-big.svg differs from design/icons/icons.json", problems)
        self.assertIn("themes/classic/icons/play.svg has no entry in design/icons/icons.json", problems)


if __name__ == "__main__":
    unittest.main()
