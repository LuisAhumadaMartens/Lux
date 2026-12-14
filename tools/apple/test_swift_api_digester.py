import json
import unittest

import swift_api_digester


class BreakingChangesTest(unittest.TestCase):
    def test_reports_marked_lines(self):
        output = (
            "LuxPlayer.swift:1:1: warning: API breakage: func a has been removed [#api-digester-breaking-change]\n"
            "    public func a()\n"
            "LuxPlayer.swift:2:1: note: unrelated\n"
        )
        self.assertEqual(
            swift_api_digester.breaking_changes(output),
            ["LuxPlayer.swift:1:1: warning: API breakage: func a has been removed [#api-digester-breaking-change]"],
        )

    def test_reports_errors(self):
        self.assertEqual(swift_api_digester.breaking_changes("error: unknown argument"), ["error: unknown argument"])

    def test_accepts_clean_output(self):
        self.assertEqual(swift_api_digester.breaking_changes("\n/* Removed Decls */\n"), [])


class NormaliseTest(unittest.TestCase):
    def test_drops_machine_specific_tool_arguments(self):
        document = {"ABIRoot": {"name": "LuxConsumer", "tool_arguments": ["-sdk", "/Applications/Xcode.app"]}}
        text = swift_api_digester.normalise(document)
        self.assertNotIn("tool_arguments", text)
        self.assertNotIn("/Applications", text)
        self.assertTrue(text.endswith("}\n"))

    def test_baseline_is_free_of_machine_paths(self):
        text = swift_api_digester.BASELINE.read_text(encoding="utf-8")
        self.assertNotIn("/Users/", text)
        self.assertNotIn("tool_arguments", text)
        self.assertEqual(json.loads(text)["ABIRoot"]["name"], "LuxConsumer")


if __name__ == "__main__":
    unittest.main()
