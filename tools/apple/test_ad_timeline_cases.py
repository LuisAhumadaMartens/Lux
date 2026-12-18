import unittest

from ad_timeline_cases import render, swift_string


class AdTimelineCasesTest(unittest.TestCase):
    def test_swift_string_escapes_quotes_and_backslashes(self):
        self.assertEqual(swift_string('a"b'), '"a\\"b"')
        self.assertEqual(swift_string("a\\(b)"), '"a\\\\(b)"')
        self.assertEqual(swift_string("plain"), '"plain"')

    def test_render_escapes_every_identifier_and_name(self):
        output = render([{
            "name": 'odd"name',
            "model": "client-side",
            "breaks": [('x"y', {"content_start": 1.0})],
            "expected": [('x"y', {"start": 1.0, "end": 1.0, "content_start": 1.0,
                                  "content_resume": 1.0})],
        }])
        self.assertIn('name: "odd\\"name"', output)
        self.assertIn('LuxClientSideAdBreak(id: "x\\"y", contentStart: 1)', output)
        self.assertIn('LuxAdBreak(id: "x\\"y", start: 1,', output)
        self.assertNotIn('"x"y"', output)


if __name__ == "__main__":
    unittest.main()
