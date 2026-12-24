import json
import os
import pathlib
import stat
import tempfile
import unittest

import check_themes

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]


def write_json(path, document):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(document), encoding="utf-8")


class CheckThemesTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        self.index = {"format": 1, "themes": [{"id": "cat.example.one", "path": "one"}]}
        write_json(self.root / "themes/index.json", self.index)
        write_json(self.root / "themes/one/theme.json", {"id": "cat.example.one"})
        (self.root / "themes/one.lux").write_text("bundle", encoding="utf-8")
        (self.root / "themes/one.luxc").write_text("compiled", encoding="utf-8")

    def problems(self):
        return check_themes.run(self.root)

    def rewrite_index(self, document):
        write_json(self.root / "themes/index.json", document)

    def test_the_repository_themes_pass(self):
        self.assertEqual(check_themes.run(REPOSITORY), [])

    def test_a_consistent_index_passes(self):
        self.assertEqual(self.problems(), [])

    def test_an_entry_pointing_at_a_missing_folder_fails(self):
        self.index["themes"].append({"id": "cat.example.two", "path": "two"})
        self.rewrite_index(self.index)
        self.assertEqual(
            self.problems(),
            ["themes/index.json lists two, which is not a folder under themes/"])

    def test_a_folder_without_a_manifest_fails(self):
        (self.root / "themes/one/theme.json").unlink()
        self.assertEqual(self.problems(), ["themes/one/theme.json is missing"])

    def test_a_manifest_with_another_id_fails(self):
        write_json(self.root / "themes/one/theme.json", {"id": "cat.example.other"})
        self.assertIn("has id 'cat.example.other'", self.problems()[0])

    def test_an_unlisted_folder_fails(self):
        write_json(self.root / "themes/two/theme.json", {"id": "cat.example.two"})
        self.assertEqual(self.problems(), ["themes/two is not listed in themes/index.json"])

    def test_a_missing_index_fails(self):
        (self.root / "themes/index.json").unlink()
        self.assertIn("index.json", self.problems()[0])

    def test_a_malformed_index_fails(self):
        for document in (
            [],
            {"format": 1},
            {"format": 2, "themes": [{"id": "cat.example.one", "path": "one"}]},
            {"format": 1, "themes": []},
            {"format": 1, "themes": ["one"]},
            {"format": 1, "themes": [{"id": "One", "path": "one"}]},
            {"format": 1, "themes": [{"id": "cat.example.one", "path": "../one"}]},
            {"format": 1, "themes": [{"id": "cat.example.one", "path": "one", "extra": 1}]},
        ):
            with self.subTest(document=document):
                self.rewrite_index(document)
                self.assertNotEqual(self.problems(), [])

    def test_a_repeated_entry_fails(self):
        self.index["themes"].append(self.index["themes"][0])
        self.rewrite_index(self.index)
        joined = " ".join(self.problems())
        self.assertIn("id cat.example.one is listed twice", joined)
        self.assertIn("path one is listed twice", joined)

    def run_tool(self, status, output="", packed="bundle", update=False,
                 compiled="compiled"):
        tool = self.root / "tool.sh"
        tool.write_text(
            "#!/bin/sh\n"
            f"if [ \"$1\" = pack ]; then printf '%s' '{packed}' > \"$4\"; exit 0; fi\n"
            f"if [ \"$1\" = compile ]; then printf '%s' '{compiled}' > \"$4\"; exit 0; fi\n"
            f"echo '{output}' >&2\nexit {status}\n",
            encoding="utf-8")
        tool.chmod(tool.stat().st_mode | stat.S_IXUSR)
        return check_themes.run(self.root, str(tool), update)

    def test_a_tool_that_accepts_every_theme_passes(self):
        self.assertEqual(self.run_tool(0), [])

    def test_a_tool_that_rejects_a_theme_reports_its_errors(self):
        problems = self.run_tool(1, "error [theme.token.missing] /tokens/base: missing")
        self.assertEqual(problems[0], "lux-theme check --strict themes/one exited with 1")
        self.assertIn("theme.token.missing", problems[1])

    def test_the_tool_does_not_run_when_the_index_is_wrong(self):
        self.rewrite_index({"format": 1, "themes": []})
        problems = self.run_tool(1)
        self.assertNotEqual(problems, [])
        self.assertFalse(any(problem.startswith("lux-theme") for problem in problems))

    def test_a_missing_bundle_fails(self):
        (self.root / "themes/one.lux").unlink()
        self.assertEqual(len(self.problems()), 1)
        self.assertIn("themes/one.lux is missing", self.problems()[0])

    def test_a_bundle_without_a_listed_folder_fails(self):
        (self.root / "themes/stray.lux").write_text("bundle", encoding="utf-8")
        self.assertEqual(self.problems(), ["themes/stray.lux has no listed theme folder"])

    def test_a_bundle_that_differs_from_a_fresh_pack_is_drift(self):
        problems = self.run_tool(0, packed="newer")
        self.assertEqual(len(problems), 1)
        self.assertIn("themes/one.lux is out of date", problems[0])

    def test_updating_rewrites_the_bundle_and_the_next_check_passes(self):
        self.assertEqual(self.run_tool(0, packed="newer", update=True), [])
        self.assertEqual((self.root / "themes/one.lux").read_text(encoding="utf-8"), "newer")
        self.assertEqual(self.run_tool(0, packed="newer"), [])

    def test_updating_creates_a_missing_bundle(self):
        (self.root / "themes/one.lux").unlink()
        self.assertEqual(self.run_tool(0, update=True), [])
        self.assertTrue((self.root / "themes/one.lux").is_file())

    def test_a_missing_compiled_theme_fails(self):
        (self.root / "themes/one.luxc").unlink()
        self.assertEqual(len(self.problems()), 1)
        self.assertIn("themes/one.luxc is missing", self.problems()[0])

    def test_a_compiled_theme_without_a_listed_folder_fails(self):
        (self.root / "themes/stray.luxc").write_text("compiled", encoding="utf-8")
        self.assertEqual(self.problems(), ["themes/stray.luxc has no listed theme folder"])

    def test_compiled_data_that_differs_from_a_fresh_compile_is_drift(self):
        problems = self.run_tool(0, compiled="newer")
        self.assertEqual(len(problems), 1)
        self.assertIn("themes/one.luxc is out of date", problems[0])

    def test_updating_rewrites_the_compiled_theme(self):
        self.assertEqual(self.run_tool(0, compiled="newer", update=True), [])
        self.assertEqual((self.root / "themes/one.luxc").read_text(encoding="utf-8"), "newer")

    def test_updating_reports_an_output_that_no_listed_theme_owns(self):
        (self.root / "themes/stray.luxc").write_text("compiled", encoding="utf-8")
        self.assertEqual(self.run_tool(0, update=True), ["themes/stray.luxc has no listed theme folder"])

    def test_updating_stops_when_a_theme_is_rejected(self):
        problems = self.run_tool(1, "error [theme.token.missing] /x: missing", packed="newer", update=True)
        self.assertEqual(problems[0], "lux-theme check --strict themes/one exited with 1")
        self.assertEqual((self.root / "themes/one.lux").read_text(encoding="utf-8"), "bundle")


if __name__ == "__main__":
    unittest.main()
