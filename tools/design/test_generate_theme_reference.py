import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

import generate_theme_reference as reference


class ThemeReferenceTest(unittest.TestCase):
    def test_lists_schema_members_and_contract_entries(self):
        schema = json.loads((reference.ROOT / reference.SCHEMA).read_text(encoding="utf-8"))
        contract = json.loads((reference.ROOT / reference.CONTRACT).read_text(encoding="utf-8"))
        page = reference.render(schema, contract)

        for name in schema["properties"]:
            self.assertIn(f"`#/properties/{name}`", page)
        for name in schema["$defs"]:
            self.assertIn(f"### Definition `{name}`\n", page)
        for name in contract:
            self.assertIn(f"### Contract entry `{name}`\n", page)
        for entry in (
            "#/properties/requires/properties/contract", "/animations/slots/controls.show",
            "/filters/operations/blur/parameters/radius_px/maximum",
            "/settings/themeable/ui.progress.rest", "Missing icons", "Layout defaults",
        ):
            self.assertIn(entry, page)
        self.assertIn("[`filterStack`](#definition-filterstack)", page)

    def test_preserves_nested_schema_and_markdown_literals(self):
        rows = list(reference.property_rows({
            "allOf": [
                {"patternProperties": {"a/b~c": {"pattern": "red|green"}}},
                {"items": {"oneOf": [False, {"const": "a`b"}]}},
            ],
        }, "#"))
        self.assertIn(("`#/allOf/0/patternProperties/a~1b~0c`", "",
                       '`pattern` `"red\\|green"`'), rows)
        self.assertIn(("`#/allOf/1/items/oneOf/0`", "", "`false`"), rows)
        self.assertIn(("`#/allOf/1/items/oneOf/1`", "", '`const` `` "a`b" ``'), rows)

    def test_detects_input_changes_and_page_edits(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for path in (reference.SCHEMA, reference.CONTRACT, reference.REFERENCE):
                (root / path).parent.mkdir(parents=True, exist_ok=True)
            schema = {"properties": {"name": {"maxLength": 64}}, "$defs": {}}
            contract = {"format": 1}
            for path, model in ((reference.SCHEMA, schema), (reference.CONTRACT, contract)):
                (root / path).write_text(json.dumps(model), encoding="utf-8")

            with contextlib.redirect_stderr(io.StringIO()) as errors:
                self.assertEqual(reference.main(["--check"], root), 1)
                self.assertIn(reference.COMMAND, errors.getvalue())
                self.assertEqual(reference.main([], root), 0)
                self.assertEqual(reference.main(["--check"], root), 0)

                schema["properties"]["name"]["maxLength"] = 65
                (root / reference.SCHEMA).write_text(json.dumps(schema), encoding="utf-8")
                self.assertEqual(reference.main(["--check"], root), 1)
                self.assertEqual(reference.main([], root), 0)
                self.assertEqual(reference.main(["--check"], root), 0)

                contract["format"] = 2
                (root / reference.CONTRACT).write_text(json.dumps(contract), encoding="utf-8")
                self.assertEqual(reference.main(["--check"], root), 1)
                self.assertEqual(reference.main([], root), 0)
                self.assertEqual(reference.main(["--check"], root), 0)

                (root / reference.REFERENCE).write_text("# Edited\n", encoding="utf-8")
                self.assertEqual(reference.main(["--check"], root), 1)
