import json
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
GUIDE = ROOT / "docs/guides/animating-a-theme.md"
REFERENCE = ROOT / "docs/reference/theme-format.md"
EXAMPLES = "test/fixtures/theme_animation"

TARGET_KINDS = {
    "icon": "icon",
    "icon.<part>": "icon.part",
    "decoration.<name>": "decoration",
    "region.<name>": "region",
    "items": "items",
    "knob": "knob",
    "track": "track",
    "preview": "preview",
    "menu": "menu",
    "menu.header": "menu.header",
    "menu.categories": "menu.categories",
    "menu.page": "menu.page",
    "menu.rows": "menu.rows",
    "menu.selection": "menu.selection",
}


def reference_values():
    values = {}
    for line in REFERENCE.read_text(encoding="utf-8").splitlines():
        match = re.match(r"\| `(/animations/[^`]+)` \| (.+) \|$", line)
        if match:
            items = [json.loads(item)
                     for item in re.findall(r"`([^`]+)`", match[2])]
            values[match[1]] = items
    return values


def section(text, heading):
    match = re.search(rf"^##+ {re.escape(heading)}\n(.*?)(?=^##+ |\Z)", text,
                      re.MULTILINE | re.DOTALL)
    return match[1]


def rows(text):
    table = [line for line in text.splitlines() if line.startswith("|")]
    return [[cell.strip() for cell in line.strip("|").split("|")]
            for line in table[2:]]


def names(cell):
    return re.findall(r"`([^`]+)`", cell)


class AnimationGuideTest(unittest.TestCase):
    def setUp(self):
        self.guide = GUIDE.read_text(encoding="utf-8")
        self.reference = reference_values()

    def test_slot_table_matches_the_reference(self):
        slots = {key.split("/")[3] for key in self.reference
                 if key.startswith("/animations/slots/")}
        table = rows(section(self.guide, "Slots").split("A **transition**")[0])
        self.assertEqual({names(row[0])[0] for row in table}, slots)
        self.assertEqual(len(table), len(slots))
        for row in table:
            slot = names(row[0])[0]
            prefix = f"/animations/slots/{slot}"
            with self.subTest(slot=slot):
                self.assertEqual([row[1]], self.reference[f"{prefix}/kind"])
                self.assertEqual([row[2]],
                                 self.reference[f"{prefix}/direction"])
                targets = {TARGET_KINDS[name] for name in names(row[4])
                           if name in TARGET_KINDS}
                self.assertEqual(targets,
                                 set(self.reference[f"{prefix}/targets"]))

    def test_primitive_table_lists_every_property(self):
        table = rows(section(self.guide, "Primitives"))
        listed = [name for row in table for name in names(row[0])]
        self.assertEqual(sorted(listed),
                         sorted(self.reference["/animations/properties"]))

    def test_reduced_motion_lists_every_reduced_property(self):
        sentence = re.search(r"tracks can only animate ([^.]+)\.",
                             section(self.guide, "Reduced motion"))
        self.assertEqual(
            sorted(names(sentence[1])),
            sorted(self.reference["/animations/reducedProperties"]))

    def test_timing_and_limits_match_the_reference(self):
        def limit(name):
            return self.reference[f"/animations/limits/{name}"][0]

        timing = {row[0]: row[1] for row in rows(
            section(self.guide, "Timing").split("Each keyframe")[0])}
        self.assertEqual(timing, {
            "`duration_ms` of a transition": f"1 to {limit('transitionMs')}",
            "`delay_ms` of a transition": f"0 to {limit('delayMs')}",
            "`delay_ms` and `duration_ms` together":
                f"At most {limit('transitionMs')}",
            "`duration_ms` of a loop":
                f"{limit('loopMinMs')} to {limit('loopMaxMs')}",
            "`duration_ms` of a reduced transition":
                f"1 to {limit('reducedTransitionMs')}",
            "`duration_ms` of a reduced loop":
                f"{limit('reducedLoopMinMs')} to {limit('loopMaxMs')}",
            "`stagger_ms`": f"0 to {limit('staggerMs')}",
        })
        limits = dict(rows(section(self.guide, "Limits")))
        self.assertEqual(limits["Tracks in an animation"],
                         f"1 to {limit('tracks')}")
        self.assertEqual(limits["Keyframes in a track"],
                         f"2 to {limit('keyframes')}")

    def test_every_data_example_is_a_tested_file(self):
        fences = re.findall(r"^```(json|xml)(.*)$", self.guide, re.MULTILINE)
        shown = []
        for language, attributes in fences:
            match = re.fullmatch(rf' title="({EXAMPLES}/[^"]+)"', attributes)
            self.assertIsNotNone(match, f"untested {language} example")
            shown.append(match[1])
        files = [path.relative_to(ROOT).as_posix()
                 for path in (ROOT / EXAMPLES).rglob("*") if path.is_file()]
        self.assertEqual(sorted(shown), sorted(files))


if __name__ == "__main__":
    unittest.main()
