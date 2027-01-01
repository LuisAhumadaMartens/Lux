import json
import os
import pathlib
import stat
import tempfile
import unittest

import check_guide_themes

ROOT = pathlib.Path(__file__).resolve().parents[2]


def write(root, relative, text):
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


class GuideThemesTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = pathlib.Path(self.directory.name)
        write(self.root, "themes/daylight/theme.json",
              json.dumps({"id": "a", "tokens": {"base": ["x"], "contexts": {}}}))
        write(self.root, "themes/daylight/icons/play.svg", "old\n")
        write(self.root, "test/themes/guide/icons/theme.patch.json",
              json.dumps({"id": "b", "tokens": {"base": ["y"]}}))
        write(self.root, "test/themes/guide/icons/icons/play.svg", "new\n")
        write(self.root, "umbra/theme/rules.cc", "\"theme.icon.route\"\n")
        write(self.root, "antumbra/apps/lux-theme/main.cc", "\n")
        for guide in check_guide_themes.GUIDES:
            write(self.root, guide, "# G\n")
        self.icons = check_guide_themes.GUIDES[1]
        patch = (self.root / "test/themes/guide/icons/theme.patch.json").read_text(encoding="utf-8")
        write(self.root, "test/themes/guide/icons/theme.patch.json", patch + "\n")
        self.shown = (
            f"```json title=\"test/themes/guide/icons/theme.patch.json\"\n{patch}\n```\n"
            "```xml title=\"test/themes/guide/icons/icons/play.svg\"\nnew\n```\n")
        write(self.root, self.icons, self.shown)

    def test_composes_an_example_over_the_starting_theme(self):
        theme = self.root / "composed"
        check_guide_themes.compose(self.root, "icons", theme)
        self.assertEqual(
            json.loads((theme / "theme.json").read_text(encoding="utf-8")),
            {"id": "b", "tokens": {"base": ["y"], "contexts": {}}})
        self.assertEqual((theme / "icons/play.svg").read_text(encoding="utf-8"), "new\n")
        self.assertFalse((theme / "theme.patch.json").exists())

    def test_shown_examples_pass(self):
        self.assertEqual(check_guide_themes.run(self.root), [])

    def test_a_block_without_a_title_fails(self):
        write(self.root, self.icons, self.shown + "```json\n{}\n```\n")
        self.assertEqual(check_guide_themes.run(self.root), [
            f"{self.icons}:7: a json block needs a title under test/themes/guide/"])

    def test_a_block_that_differs_from_its_file_fails(self):
        write(self.root, self.icons, self.shown.replace("\nnew\n", "\nother\n"))
        self.assertEqual(check_guide_themes.run(self.root), [
            f"{self.icons}:4: the block differs from test/themes/guide/icons/icons/play.svg"])

    def test_an_example_no_guide_shows_fails(self):
        write(self.root, "test/themes/guide/icons/icons/pause.svg", "x\n")
        self.assertEqual(check_guide_themes.run(self.root), [
            "test/themes/guide/icons/icons/pause.svg: no theme guide shows this example"])

    def test_a_rule_no_check_reports_fails(self):
        write(self.root, self.icons,
              self.shown + "`theme.icon.route` and `theme.icon.gone`\n")
        self.assertEqual(check_guide_themes.run(self.root), [
            f"{self.icons}: no check reports theme.icon.gone"])

    @unittest.skipIf(os.name == "nt", "needs an executable script")
    def test_a_rejected_example_reports_the_errors(self):
        tool = write(self.root, "tool.sh",
                     "#!/bin/sh\necho 'error [theme.x] no' >&2\nexit 1\n")
        tool.chmod(tool.stat().st_mode | stat.S_IXUSR)
        self.assertEqual(check_guide_themes.run(self.root, str(tool)), [
            "lux-theme check of the icons example exited with 1",
            "  error [theme.x] no"])

    def test_repository_guides_show_every_example(self):
        self.assertEqual(check_guide_themes.run(ROOT), [])


if __name__ == "__main__":
    unittest.main()
