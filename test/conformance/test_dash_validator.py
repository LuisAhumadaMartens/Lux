import pathlib
import struct
import tempfile
import unittest

from dash_validator import validate


def box(kind, payload=b""):
    return struct.pack(">I4s", 8 + len(payload), kind) + payload


def self_initialising():
    return box(b"ftyp", b"iso6") + box(b"moov") + box(b"sidx", b"index") + box(b"moof") + box(b"mdat")


def report(state="PASS", messages=("\u2713 done",), verdict="PASS", schema="PASS"):
    return {
        "verdict": verdict,
        "entries": {
            "verdict": verdict,
            "Schematron": {"MPD": {"test": [
                {"test": validate.SCHEMA_TEST, "state": schema, "messages": []}]}},
            "SEGMENT_VALIDATION": {"test": [
                {"test": "std error output", "state": state, "messages": list(messages)}]},
        },
    }


class BoxTest(unittest.TestCase):
    def test_lists_top_level_boxes_with_offsets(self):
        self.assertEqual(validate.boxes(box(b"ftyp", b"iso6") + box(b"moov")),
                         [validate.Box("ftyp", 0, 12), validate.Box("moov", 12, 8)])

    def test_rejects_truncated_and_undersized_boxes(self):
        for data in (box(b"ftyp")[:6], box(b"ftyp", b"iso6")[:-1], struct.pack(">I4s", 4, b"free")):
            with self.subTest(data=data), self.assertRaises(ValueError):
                validate.boxes(data)


class RangeTest(unittest.TestCase):
    def test_accepts_ranges_that_match_the_layout(self):
        self.assertEqual(validate.range_problems(self_initialising(), (0, 19), (20, 32)), [])

    def test_reports_an_index_range_that_is_not_the_sidx_box(self):
        problems = validate.range_problems(self_initialising(), (0, 19), (20, 33))
        self.assertEqual(problems, ["indexRange 20-33 is not the sidx box 20-32"])

    def test_reports_an_initialisation_range_that_cuts_the_header(self):
        problems = validate.range_problems(self_initialising(), (0, 11), (20, 32))
        self.assertEqual(len(problems), 1)
        self.assertIn("Initialization range 0-11", problems[0])

    def test_requires_exactly_one_sidx_box(self):
        media = box(b"ftyp") + box(b"moov")
        self.assertEqual(validate.range_problems(media, (0, 15), (16, 20)),
                         ["expected one top-level sidx box, found 0"])


class RepresentationTest(unittest.TestCase):
    def parse(self, profile, body):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "fixture.mpd"
            path.write_text(
                f'<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" profiles="{profile}" '
                f'minBufferTime="PT2.0S"><Period><AdaptationSet startWithSAP="1">{body}'
                '</AdaptationSet></Period></MPD>', encoding="utf-8")
            return path.parent, validate.representations(path)

    def test_reads_segment_list_pieces_in_order_with_inherited_attributes(self):
        directory, result = self.parse(
            "urn:mpeg:dash:profile:full:2011",
            '<Representation id="1" bandwidth="64000" codecs="mp4a.40.2">'
            '<AudioChannelConfiguration value="1"/><SegmentList>'
            '<Initialization sourceURL="init.m4s"/><SegmentURL media="a.m4s"/>'
            '<SegmentURL media="b.m4s"/></SegmentList></Representation>')
        self.assertEqual(result, [validate.Representation(
            "1", ["-minbuffertime", "2", "-bandwidth", "64000", "-width", "0", "-height", "0",
                  "-startwithsap", "1", "-codecs", "mp4a.40.2", "-audiochvalue", "1"],
            [directory / "init.m4s", directory / "a.m4s", directory / "b.m4s"], None, None)])

    def test_reads_segment_base_ranges_and_on_demand_flags(self):
        directory, result = self.parse(
            "urn:mpeg:dash:profile:isoff-on-demand:2011",
            '<Representation id="0" bandwidth="1" codecs="avc1.42c01e" width="160" height="90" '
            'sar="1:1"><BaseURL>video.mp4</BaseURL><SegmentBase indexRange="20-32">'
            '<Initialization range="0-19"/></SegmentBase></Representation>')
        self.assertEqual(result[0].pieces, [directory / "video.mp4"])
        self.assertEqual((result[0].initialization, result[0].index), ((0, 19), (20, 32)))
        self.assertEqual(result[0].flags[-7:],
                         ["-isoondemand", "-codecs", "avc1.42c01e", "-audiochvalue", "0",
                          "-indexrange", "20-32"])
        self.assertIn("-sarx", result[0].flags)

    def test_splits_a_self_initialising_file_at_the_declared_range(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "video.mp4"
            path.write_bytes(self_initialising())
            representation = validate.Representation("0", [], [path], (0, 19), (20, 32))
            initialisation, media = validate.segments(representation)
        self.assertEqual(initialisation + media, self_initialising())
        self.assertEqual(len(initialisation), 20)

    def test_refuses_a_profile_it_has_no_flags_for(self):
        with self.assertRaises(KeyError):
            self.parse("urn:mpeg:dash:profile:isoff-main:2011", "")


class CheckerFindingsTest(unittest.TestCase):
    def test_keeps_a_whole_message_broken_by_carriage_returns(self):
        findings = validate.checker_findings(
            "### error:  \r###\t\tPostprocessData.cpp : 873 : SAP type 0 found\n"
            "ValidateAtoms.cpp : 345 : Warning for alternateGroup\n"
            "plain progress\n")
        self.assertEqual(findings.errors, ["error: PostprocessData.cpp : 873 : SAP type 0 found"])
        self.assertEqual(findings.warnings,
                         ["ValidateAtoms.cpp : 345 : Warning for alternateGroup"])


class DriverFindingsTest(unittest.TestCase):
    def test_passes_a_clean_report(self):
        self.assertEqual(validate.driver_findings(report()), validate.Findings([], []))

    def test_collects_failures_and_warnings_from_messages(self):
        findings = validate.driver_findings(report(
            state="FAIL", verdict="FAIL",
            messages=("! odd box", "\u2717 sidx is wrong", "\u2713 fine")))
        self.assertEqual(findings, validate.Findings(["sidx is wrong"], ["odd box"]))

    def test_names_a_failed_test_that_has_no_failure_message(self):
        findings = validate.driver_findings(report(state="FAIL", verdict="FAIL", messages=()))
        self.assertEqual(findings.errors, ["std error output failed"])

    def test_requires_the_schema_test_to_pass(self):
        findings = validate.driver_findings(report(schema="WARN"))
        self.assertEqual(findings.errors,
                         ["the MPD schema and Schematron validation did not pass"])

    def test_accepts_a_verdict_that_only_warns(self):
        findings = validate.driver_findings(report(
            state="WARN", verdict="WARN", messages=("! odd box",)))
        self.assertEqual(findings, validate.Findings([], ["odd box"]))

    def test_never_accepts_a_failing_verdict(self):
        findings = validate.driver_findings(report(verdict="FAIL"))
        self.assertEqual(findings.errors, ["the validator verdict is FAIL"])


if __name__ == "__main__":
    unittest.main()
