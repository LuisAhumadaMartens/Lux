import copy
import json
import pathlib
import tempfile
import unittest

import check_caption_styles

ROOT = pathlib.Path(__file__).resolve().parents[2]


class CaptionStylesTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = pathlib.Path(self.directory.name)
        (self.root / "captions").mkdir()
        self.files = {
            name: check_caption_styles.load_json(ROOT / "captions" / name)
            for name in ("caption-style.schema.json", "cases.json", "default.json", "soft.json")
        }

    def run_with(self, **changed):
        for name, value in {**self.files, **changed}.items():
            (self.root / "captions" / name).write_text(json.dumps(value), encoding="utf-8")
        return check_caption_styles.run(self.root)

    def test_the_repository_passes(self):
        self.assertEqual(check_caption_styles.run(ROOT), [])
        self.assertEqual(check_caption_styles.main(["--root", str(ROOT)]), 0)

    def test_every_invalid_case_names_what_the_player_reports(self):
        for case in self.files["cases.json"]["invalid"]:
            self.assertTrue(case["rule"].startswith("caption_style."), case["name"])
            self.assertTrue(case["member"].startswith("/"), case["name"])

    def test_a_bundled_style_must_be_complete(self):
        bundled = copy.deepcopy(self.files["default.json"])
        del bundled["outline"]
        del bundled["background"]["radius"]
        self.assertEqual(self.run_with(**{"default.json": bundled}), [
            "captions/default.json: a bundled caption style needs outline",
            "captions/default.json: a bundled caption style needs background radius",
        ])

    def test_a_bundled_style_must_match_the_schema(self):
        bundled = copy.deepcopy(self.files["default.json"])
        bundled["text"]["colour"] = "white"
        found = self.run_with(**{"default.json": bundled})
        self.assertEqual(len(found), 1)
        self.assertIn("captions/default.json", found[0])

    def test_a_valid_case_the_schema_refuses_is_reported(self):
        cases = {"valid": [{"name": "bad", "style": {"format": 1}}], "invalid": []}
        found = self.run_with(**{"cases.json": cases})
        self.assertTrue(found)
        self.assertTrue(all(error.startswith("valid case 'bad'") for error in found))

    def test_an_invalid_case_the_schema_accepts_is_reported(self):
        style = {"format": 1, "id": "com.example.captions.fine", "name": "Fine"}
        cases = {"valid": [], "invalid": [{"name": "fine", "rule": "caption_style.id", "member": "/id", "style": style}]}
        self.assertEqual(self.run_with(**{"cases.json": cases}), ["invalid case 'fine': the schema accepts it"])

    def test_an_invalid_case_names_its_rule(self):
        cases = {"valid": [], "invalid": [{"name": "bare", "style": {"format": 2}}]}
        self.assertEqual(self.run_with(**{"cases.json": cases}),
                         ["invalid case 'bare': name the rule and the member the player reports"])

    def test_case_names_are_unique(self):
        style = {"format": 1, "id": "com.example.captions.fine", "name": "Fine"}
        cases = {"valid": [{"name": "same", "style": style}, {"name": "same", "style": style}], "invalid": []}
        self.assertEqual(self.run_with(**{"cases.json": cases}),
                         ["cases: every case needs its own name, found 'same' again"])

    def test_a_broken_schema_is_reported(self):
        found = self.run_with(**{"caption-style.schema.json": {"unknownKeyword": 1}})
        self.assertEqual(len(found), 1)
        self.assertTrue(found[0].startswith("schema: "))

    def test_a_missing_file_fails(self):
        self.assertEqual(check_caption_styles.main(["--root", str(self.root)]), 1)


if __name__ == "__main__":
    unittest.main()
