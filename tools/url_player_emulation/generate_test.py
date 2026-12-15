import copy
from pathlib import Path
import tempfile
import unittest

import generate


def write(directory, text):
    path = Path(directory) / "emulation.toml"
    path.write_text(text)
    return path


class GeneratorTest(unittest.TestCase):
    def setUp(self):
        self.source = (generate.ROOT / generate.SOURCE).read_text()
        self.members, self.gaps, self.settings = generate.load(
            generate.ROOT / generate.SOURCE)
        self.rows = generate.implemented_rows(
            generate.ROOT / generate.CONFORMANCE)
        self.features = generate.features(
            (generate.ROOT / generate.FEATURES_HEADER).read_text())
        self.keys = generate.setting_keys(generate.ROOT / generate.SETTINGS)
        self.tests = generate.known_tests(generate.ROOT / generate.TEST_ROOT)

    def verify(self, members=None, gaps=None, settings=None, rows=None,
               features=None, keys=None, tests=None):
        return generate.verify(
            self.members if members is None else members,
            self.gaps if gaps is None else gaps,
            self.settings if settings is None else settings,
            self.rows if rows is None else rows,
            self.features if features is None else features,
            self.keys if keys is None else keys,
            self.tests if tests is None else tests)

    def load(self, text):
        with tempfile.TemporaryDirectory() as directory:
            return generate.load(write(directory, text))

    def test_committed_table_is_consistent_and_current(self):
        self.assertEqual(self.verify(), [])
        self.assertEqual(
            (generate.ROOT / generate.PAGE).read_text(),
            generate.render_page(self.members, self.gaps, self.settings))
        self.assertEqual(
            (generate.ROOT / generate.TABLE).read_text(),
            generate.render_table(self.members, self.gaps, self.settings,
                                  self.features))

    def test_every_implemented_member_has_a_row(self):
        trimmed = [member for member in self.members
                   if member["name"] != "play" or member["kind"] != "method"]
        self.assertEqual(self.verify(members=trimmed),
                         ["method play has no emulation row"])

    def test_a_row_for_an_unimplemented_member_fails(self):
        extra = self.members + [
            {"kind": "attribute", "name": "controls", "support": "full"}]
        self.assertEqual(
            self.verify(members=extra),
            ["attribute controls is not an implemented conformance row"])

    def test_rows_follow_the_conformance_order(self):
        swapped = [self.members[1], self.members[0]] + self.members[2:]
        self.assertEqual(
            self.verify(members=swapped),
            ["emulation rows must follow the conformance order"])

    def test_gap_support_needs_an_unconditional_gap(self):
        members = copy.deepcopy(self.members)
        for member in members:
            if member["name"] == "SelectAudioTrack":
                member["support"] = "gap"
        self.assertEqual(
            self.verify(members=members),
            ["SelectAudioTrack: support is 'gap' exactly when a gap always "
             "applies"])
        gaps = [gap for gap in self.gaps if gap["id"] != "select_video_track"]
        self.assertEqual(
            self.verify(gaps=gaps),
            ["SelectVideoTrack: support is 'gap' exactly when a gap always "
             "applies"])

    def test_a_gap_names_a_declared_feature_and_an_existing_test(self):
        gaps = copy.deepcopy(self.gaps)
        gaps[1]["feature"] = "telepathy"
        gaps[1]["tests"] = ["UrlPlayerEmulationTest.Missing"]
        self.assertEqual(
            self.verify(gaps=gaps),
            ["select_audio_track: unknown feature telepathy",
             "select_audio_track: test UrlPlayerEmulationTest.Missing does "
             "not exist"])

    def test_an_unhonoured_setting_matches_a_schema_key(self):
        settings = self.settings + [
            {"prefix": "zzz.", "reason": "No such group."}]
        self.assertEqual(self.verify(settings=settings),
                         ["unhonoured setting zzz. matches no key"])
        exact = [{"prefix": "playback.seek.fast_mode", "reason": "Partial."}]
        self.assertEqual(
            self.verify(settings=exact),
            ["unhonoured setting playback.seek.fast_mode matches no key"])

    def test_features_come_from_the_port_contract(self):
        self.assertEqual(
            self.features,
            ["external_playback", "interstitials", "audio_selection",
             "text_selection", "video_ceiling", "pitch_control", "fast_seek",
             "wall_clock"])
        for gap in self.gaps:
            if "feature" in gap:
                self.assertIn(gap["feature"], self.features)

    def test_invalid_sources_are_rejected(self):
        cases = {
            'support = "emulated"\nnote = "The platform\'s loaded range':
                'support = "partial"\nnote = "The platform\'s loaded range',
            'applies = "always"': 'applies = "sometimes"',
            'id = "select_video_track"': 'id = "Select Video"',
            'applies = "without_feature"\nfeature = "audio_selection"':
                'applies = "without_feature"',
            'prefix = "abr."': 'prefix = "zz."',
            "version = 1": "version = 2",
        }
        for old, new in cases.items():
            self.assertIn(old, self.source)
            with self.assertRaises(ValueError, msg=new):
                self.load(self.source.replace(old, new, 1))

    def test_a_member_that_deviates_needs_a_note(self):
        source = self.source.replace(
            'support = "gap"\nnote = "The platform player owns adaptation."',
            'support = "gap"', 1)
        self.assertNotEqual(source, self.source)
        with self.assertRaises(ValueError):
            self.load(source)

    def test_the_table_matches_the_formatter_at_eighty_columns(self):
        table = generate.render_table(self.members, self.gaps, self.settings,
                                      self.features)
        self.assertLessEqual(max(len(line) for line in table.splitlines()), 80)
        self.assertEqual(
            generate.pack(['.kind = "method"', '.name = "play"',
                           ".support = UrlPlayerSupport::kFull"]),
            ['    {.kind = "method", .name = "play", '
             '.support = UrlPlayerSupport::kFull},'])
        self.assertEqual(
            generate.pack(['.kind = "attribute"', '.name = "networkState"',
                           ".support = UrlPlayerSupport::kFull"]),
            ['    {.kind = "attribute",', '     .name = "networkState",',
             "     .support = UrlPlayerSupport::kFull},"])

    def test_the_page_lists_every_gap_and_setting(self):
        page = generate.render_page(self.members, self.gaps, self.settings)
        for gap in self.gaps:
            self.assertIn(f"| `{gap['id']}` | `{gap['member']}` |", page)
        for setting in self.settings:
            self.assertIn(f"| `{setting['prefix']}` |", page)
        self.assertIn("| `SelectVideoTrack` | API gap | "
                      "`select_video_track` (always) |", page)
        self.assertIn("`select_audio_track` (without `audio_selection`)",
                      page)


if __name__ == "__main__":
    unittest.main()
