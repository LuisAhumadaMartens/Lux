import json
import unittest
from unittest import mock

import js_coverage
from js_coverage import PLAYER_BINDINGS, TEXT_TRACK_BINDINGS, report


def with_text(path, replace):
    original = path.read_text(encoding="utf-8")
    text = mock.Mock()
    text.read_text.return_value = replace(original)
    return text


class JsCoverageTest(unittest.TestCase):
    def test_report_lists_each_player_and_text_track_declaration(self):
        output = report()
        for declaration in PLAYER_BINDINGS:
            self.assertIn(f"`Player::{declaration}`", output)
        for declaration in TEXT_TRACK_BINDINGS:
            self.assertIn(f"`TextTrack::{declaration}`", output)

    def test_every_player_declaration_is_bound(self):
        self.assertNotIn("| Excluded |", report().split("## Text track declarations", 1)[0])

    def test_declarations_read_only_the_public_section_of_the_class(self):
        header = mock.Mock()
        header.read_text.return_value = """
class Other {
 public:
  void Elsewhere();
};
class Widget {
 public:
  const std::string& source() const;
  [[nodiscard]] std::vector<Widget*> widgets() const;
 private:
  Widget& hidden();
};
"""
        self.assertEqual(js_coverage.declarations(header, "Widget"), {"source", "widgets"})

    def test_report_rejects_an_unclassified_player_declaration(self):
        declarations = js_coverage.declarations(js_coverage.PLAYER_HEADER, "Player")
        with mock.patch.object(js_coverage, "declarations",
                               side_effect=[declarations | {"NewEntryPoint"}]):
            with self.assertRaisesRegex(RuntimeError, "Unclassified Player.*NewEntryPoint"):
                report()

    def test_report_rejects_a_player_binding_missing_from_bindings_json(self):
        def drop(text):
            spec = json.loads(text)
            spec["methods"] = [method for method in spec["methods"] if method[0] != "setAdTimeMapping"]
            return json.dumps(spec)
        with mock.patch.object(js_coverage, "BINDINGS", with_text(js_coverage.BINDINGS, drop)):
            with self.assertRaisesRegex(RuntimeError, "missing LuxPlayer members: setAdTimeMapping"):
                report()

    def test_report_rejects_an_event_without_a_javascript_name(self):
        events = with_text(js_coverage.EVENTS_HEADER,
                           lambda text: text + "\nstruct FrameDroppedEvent {\n};\n")
        with mock.patch.object(js_coverage, "EVENTS_HEADER", events):
            with self.assertRaisesRegex(RuntimeError, "framedropped"):
                report()

    def test_report_rejects_a_c_function_that_the_module_does_not_export(self):
        header = with_text(js_coverage.C_API_HEADER,
                           lambda text: text + "\nlux_status lux_player_new_entry(lux_handle player);\n")
        with mock.patch.object(js_coverage, "C_API_HEADER", header):
            with self.assertRaisesRegex(RuntimeError, "not exported.*lux_player_new_entry"):
                report()

    def test_report_rejects_a_player_export_that_the_c_abi_lacks(self):
        cmake = with_text(js_coverage.WEB_CMAKE,
                          lambda text: text.replace("'_main',", "'_main','_lux_player_gone',"))
        with mock.patch.object(js_coverage, "WEB_CMAKE", cmake):
            with self.assertRaisesRegex(RuntimeError, "not in the C ABI: lux_player_gone"):
                report()


if __name__ == "__main__":
    unittest.main()
