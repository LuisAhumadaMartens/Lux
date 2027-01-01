import json
import unittest

from placement_cases import parse, render_kotlin, render_swift


def document(**changes):
    case = {"name": "a case", "home": [1, 2, 3, 4], "safe": [0, 0, 10, 10],
            "occupied": [[5, 6, 7, 8]], "expected": [1, 0]}
    case.update(changes)
    return json.dumps({"cases": [case]})


class PlacementCasesTest(unittest.TestCase):
    def test_renders_a_rectangle_for_each_language(self):
        cases = parse(document())
        self.assertIn("CGRect(x: 5, y: 6, width: 7, height: 8),", render_swift(cases))
        self.assertIn("Rect(5f, 6f, 12f, 14f),", render_kotlin(cases))

    def test_rejects_a_case_that_cannot_be_rendered(self):
        for changes in ({"name": 'a "quoted" name'}, {"home": [1, 2, 3]}, {"expected": [True, 0]}):
            with self.subTest(changes=changes), self.assertRaises(SystemExit):
                parse(document(**changes))

    def test_rejects_an_empty_list(self):
        with self.assertRaises(SystemExit):
            parse(json.dumps({"cases": []}))


if __name__ == "__main__":
    unittest.main()
