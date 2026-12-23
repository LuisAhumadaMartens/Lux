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

    def run_tool(self, status, output=""):
        tool = self.root / "tool.sh"
        tool.write_text(f"#!/bin/sh\necho '{output}' >&2\nexit {status}\n", encoding="utf-8")
        tool.chmod(tool.stat().st_mode | stat.S_IXUSR)
        return check_themes.run(self.root, str(tool))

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


if __name__ == "__main__":
    unittest.main()
