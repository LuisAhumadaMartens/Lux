import unittest

from json_schema import SchemaError, Validator, same


def valid(schema, instance):
    return Validator(schema).is_valid(instance)


class JsonSchemaTest(unittest.TestCase):
    def test_types_distinguish_booleans_from_numbers(self):
        self.assertTrue(valid({"type": "integer"}, 3))
        self.assertTrue(valid({"type": "integer"}, 3.0))
        self.assertFalse(valid({"type": "integer"}, 3.5))
        self.assertFalse(valid({"type": "integer"}, True))
        self.assertFalse(valid({"type": "number"}, False))
        self.assertTrue(valid({"type": ["string", "null"]}, None))
        self.assertFalse(valid({"type": "array"}, {}))

    def test_enum_and_const_use_strict_equality(self):
        self.assertTrue(valid({"enum": [1, "a"]}, 1))
        self.assertFalse(valid({"enum": [1]}, True))
        self.assertFalse(valid({"const": 0}, False))
        self.assertTrue(valid({"const": {"a": [1, 2]}}, {"a": [1, 2]}))
        self.assertFalse(valid({"const": {"a": [1, 2]}}, {"a": [1, 3]}))
        self.assertTrue(same([1, {"a": 2.0}], [1.0, {"a": 2}]))

    def test_numeric_and_length_bounds(self):
        schema = {"type": "number", "minimum": 1, "maximum": 3}
        self.assertTrue(valid(schema, 1))
        self.assertTrue(valid(schema, 3))
        self.assertFalse(valid(schema, 0.9))
        self.assertFalse(valid(schema, 3.1))
        self.assertTrue(valid({"minLength": 2, "maxLength": 3}, "ab"))
        self.assertFalse(valid({"minLength": 2}, "a"))
        self.assertFalse(valid({"maxLength": 3}, "abcd"))

    def test_pattern_anchors_the_end_without_allowing_a_newline(self):
        schema = {"type": "string", "pattern": "^[a-z]+$"}
        self.assertTrue(valid(schema, "abc"))
        self.assertFalse(valid(schema, "abc\n"))
        self.assertFalse(valid(schema, "ab1"))
        self.assertTrue(valid({"pattern": "\\.svg$"}, "a.svg"))

    def test_arrays(self):
        schema = {
            "type": "array",
            "minItems": 1,
            "maxItems": 2,
            "uniqueItems": True,
            "items": {"type": "integer"},
        }
        self.assertTrue(valid(schema, [1, 2]))
        self.assertFalse(valid(schema, []))
        self.assertFalse(valid(schema, [1, 2, 3]))
        self.assertFalse(valid(schema, [1, 1]))
        self.assertFalse(valid(schema, ["a"]))
        self.assertTrue(valid({"uniqueItems": True}, [1, True]))

    def test_prefix_items_leave_the_rest_to_items(self):
        schema = {"prefixItems": [{"const": "a"}], "items": {"type": "integer"}}
        self.assertTrue(valid(schema, ["a", 1, 2]))
        self.assertFalse(valid(schema, ["a", "b"]))
        self.assertFalse(valid(schema, [1]))

    def test_objects(self):
        schema = {
            "type": "object",
            "required": ["a"],
            "properties": {"a": {"type": "integer"}},
            "additionalProperties": False,
            "minProperties": 1,
            "maxProperties": 2,
        }
        self.assertTrue(valid(schema, {"a": 1}))
        self.assertFalse(valid(schema, {}))
        self.assertFalse(valid(schema, {"b": 1}))
        self.assertFalse(valid(schema, {"a": "x"}))
        self.assertFalse(valid({"maxProperties": 1}, {"a": 1, "b": 2}))

    def test_additional_properties_schema_and_property_names(self):
        schema = {
            "propertyNames": {"pattern": "^[a-z]+$"},
            "additionalProperties": {"type": "integer"},
        }
        self.assertTrue(valid(schema, {"abc": 1}))
        self.assertFalse(valid(schema, {"ABC": 1}))
        self.assertFalse(valid(schema, {"abc": "x"}))

    def test_combinators(self):
        self.assertTrue(valid({"oneOf": [{"type": "integer"}, {"type": "string"}]}, 1))
        self.assertFalse(valid({"oneOf": [{"type": "integer"}, {"minimum": 0}]}, 1))
        self.assertFalse(valid({"oneOf": [{"type": "integer"}]}, "a"))
        self.assertTrue(valid({"anyOf": [{"type": "integer"}, {"minimum": 0}]}, 1))
        self.assertFalse(valid({"anyOf": [{"type": "string"}]}, 1))
        self.assertTrue(valid({"allOf": [{"minimum": 0}, {"maximum": 2}]}, 1))
        self.assertFalse(valid({"allOf": [{"minimum": 0}, {"maximum": 2}]}, 3))
        self.assertTrue(valid({"not": {"const": 1}}, 2))
        self.assertFalse(valid({"not": {"const": 1}}, 1))

    def test_reference_applies_beside_sibling_keywords(self):
        schema = {
            "$defs": {"low": {"minimum": 0}},
            "properties": {"a": {"$ref": "#/$defs/low", "maximum": 5}},
        }
        self.assertTrue(valid(schema, {"a": 3}))
        self.assertFalse(valid(schema, {"a": -1}))
        self.assertFalse(valid(schema, {"a": 6}))

    def test_unresolved_and_remote_references_are_errors(self):
        with self.assertRaises(SchemaError):
            Validator({"$ref": "#/$defs/none"}).errors(1)
        with self.assertRaises(SchemaError):
            Validator({"$ref": "https://example.com/s.json"}).errors(1)

    def test_unsupported_keywords_are_errors(self):
        with self.assertRaisesRegex(SchemaError, "/format: unsupported keyword format"):
            Validator({"format": "uri"})

    def test_unvisited_schema_nodes_are_checked_at_construction(self):
        cases = [
            ("properties", {"authors": {"format": "uri"}}, "/properties/authors/format"),
            ("$defs", {"unused": {"format": "uri"}}, r"/\$defs/unused/format"),
            ("patternProperties", {"extra": {"format": "uri"}}, "/patternProperties/extra/format"),
            ("prefixItems", [True, {"format": "uri"}], "/prefixItems/1/format"),
            ("anyOf", [True, {"format": "uri"}], "/anyOf/1/format"),
            ("unevaluatedProperties", {"format": "uri"}, "/unevaluatedProperties/format"),
        ]
        for keyword, argument, location in cases:
            with self.subTest(keyword=keyword):
                with self.assertRaisesRegex(SchemaError, f"{location}: unsupported keyword format"):
                    Validator({keyword: argument})

    def test_schema_walk_skips_instance_data_and_allows_keyword_like_names(self):
        data = {"format": "uri", "properties": {"unevaluatedProperties": []}}
        schema = {
            "$defs": {"format": {"const": data}},
            "properties": {"format": {"$ref": "#/$defs/format"}},
            "const": {"format": data},
            "enum": [{"format": data}],
            "default": data,
            "examples": [data],
        }
        self.assertTrue(valid(schema, {"format": data}))

    def test_pattern_properties_apply_alongside_named_and_additional_properties(self):
        schema = {
            "properties": {"price": {"minimum": 0}},
            "patternProperties": {"price": {"type": "number"}, "^price": {"maximum": 10}},
            "additionalProperties": False,
        }
        self.assertTrue(valid(schema, {"price": 2, "old_price": 12}))
        self.assertFalse(valid(schema, {"price": -1}))
        self.assertFalse(valid(schema, {"price": 11}))
        self.assertFalse(valid(schema, {"old_price": "2"}))
        self.assertFalse(valid(schema, {"unknown": 2}))

    def test_pattern_property_anchors_preserve_regex_literals(self):
        for pattern, name in ((r"^[$]$", "$"), (r"^\\$", "\\")):
            with self.subTest(pattern=pattern):
                schema = {"patternProperties": {pattern: True}, "additionalProperties": False}
                self.assertTrue(valid(schema, {name: 1}))
                self.assertFalse(valid(schema, {name + "\n": 1}))

    def test_invalid_property_patterns_report_the_schema_path(self):
        with self.assertRaisesRegex(SchemaError, r"/patternProperties/\[: unterminated"):
            Validator({"patternProperties": {"[": True}})

    def test_unevaluated_properties_count_annotations_of_matching_branches(self):
        schema = {
            "properties": {"a": {}},
            "unevaluatedProperties": False,
            "oneOf": [
                {"properties": {"kind": {"const": "x"}, "x": {}}},
                {"properties": {"kind": {"const": "y"}, "y": {}}},
            ],
        }
        self.assertTrue(valid(schema, {"a": 1, "kind": "x", "x": 2}))
        self.assertFalse(valid(schema, {"a": 1, "kind": "x", "y": 2}))
        self.assertFalse(valid(schema, {"kind": "x", "z": 1}))

    def test_messages_name_the_location(self):
        validator = Validator({"properties": {"a": {"properties": {"b": {"type": "integer"}}}}})
        self.assertEqual(validator.messages({"a": {"b": "x"}}), ["/a/b: expected integer"])
        self.assertEqual(Validator({"type": "string"}).messages(1), ["/: expected string"])

    def test_pointer_escapes_slashes_and_tildes(self):
        validator = Validator({"additionalProperties": {"type": "integer"}})
        self.assertEqual(validator.messages({"a/b~": "x"}), ["/a~1b~0: expected integer"])


if __name__ == "__main__":
    unittest.main()
