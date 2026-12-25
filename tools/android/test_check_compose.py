import pathlib
import tempfile
import unittest

import check_compose


class LiteralTests(unittest.TestCase):
    def test_reports_literal_sizes(self):
        for line in ("Modifier.size(48.dp)", "fontSize = 12.sp", "val x = 1.5f.dp", "Dp(4f)", "TextUnit(3)"):
            with self.subTest(line=line):
                self.assertEqual(check_compose.literal_violations(line), [(1, "size")])

    def test_reports_literal_colours(self):
        for line in ("Color(0xFF000000)", "Color(255, 0, 0)", "background(Color.Black)"):
            with self.subTest(line=line):
                self.assertEqual(check_compose.literal_violations(line), [(1, "colour")])

    def test_accepts_values_taken_from_tokens(self):
        source = "\n".join(
            (
                "val target = tokens.lux_token_target_sminimum.dp",
                "Modifier.size(style.target / 2)",
                "Color(red = components.red.toFloat(), green = 0f, blue = 0f)",
                "private const val MENU_MINIMUM_TARGETS = 4",
                "val text = Color.Transparent",
            )
        )
        self.assertEqual(check_compose.literal_violations(source), [])


class TreeTests(unittest.TestCase):
    def write(self, root, path, text):
        target = root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")

    def test_reports_a_string_without_a_mapping_and_a_literal(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            self.write(
                root,
                check_compose.STRINGS,
                '<resources><string name="control_play">Play</string>'
                '<string name="control_pause">Pause</string></resources>',
            )
            self.write(root, check_compose.SOURCES / "A.kt", "R.string.control_play\nval size = 4.dp\n")

            problems = check_compose.check(root)

        self.assertEqual(len(problems), 2)
        self.assertIn("A.kt:2: hard-coded size", problems[0])
        self.assertIn("control_pause", problems[1])

    def test_fails_when_there_is_nothing_to_check(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            self.write(root, check_compose.STRINGS, "<resources></resources>")

            self.assertTrue(check_compose.check(root))

    def test_the_repository_passes(self):
        self.assertEqual(check_compose.check(check_compose.ROOT), [])


if __name__ == "__main__":
    unittest.main()
