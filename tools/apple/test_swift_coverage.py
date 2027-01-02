import pathlib
import tempfile
import time
import unittest
from unittest import mock

import swift_coverage
from swift_coverage import EVENT_TYPES, PLAYER_BINDINGS, report


class SwiftCoverageTest(unittest.TestCase):
    def test_report_lists_each_player_declaration(self):
        output = report()
        for declaration in PLAYER_BINDINGS:
            self.assertIn(f"`Player::{declaration}`", output)

    def test_report_lists_every_cpp_event(self):
        output = report()
        for event in EVENT_TYPES:
            self.assertIn(f"`{event}`", output)

    def test_report_lists_supporting_player_declarations(self):
        output = report()
        for declaration in (
            "AudioTrack", "TimedMetadataKind", "VideoOutputResult", "VideoTrack"
        ):
            self.assertIn(f"`{declaration}`", output)

    def test_report_records_settings_and_registration_status(self):
        output = report()
        self.assertIn("lux_settings_get", output)
        self.assertIn("`libpenumbra_apple_port.a`", output)
        self.assertIn("no separate port registration entry point", output)

    def test_declarations_include_pointer_and_reference_return_types(self):
        header = mock.Mock()
        header.read_text.return_value = """
 public:
    const std::string& source() const;
    TextTrackList& tracks();
    const Widget * item() const;
    [[nodiscard]] std::vector<Widget*> widgets() const;
    const char* data() const;
    Widget** slots() const;
    Widget&& movable();
 private:
    Widget& hidden();
"""
        with mock.patch.object(swift_coverage, "PLAYER_HEADER", header):
            self.assertEqual(swift_coverage.declarations(header),
                             {"source", "tracks", "item", "widgets",
                              "data", "slots", "movable"})

    def test_declarations_scan_long_qualifier_runs_in_linear_time(self):
        header = mock.Mock()
        header.read_text.return_value = "int" + " *" * 50000 + " ;"
        started = time.monotonic()
        self.assertEqual(swift_coverage.declarations(header), set())
        self.assertLess(time.monotonic() - started, 5.0)

    def test_report_rejects_stale_player_classifications(self):
        declarations = swift_coverage.declarations(swift_coverage.PLAYER_HEADER)
        with mock.patch.object(swift_coverage, "declarations",
                               return_value=declarations - {"Pause"}):
            with self.assertRaisesRegex(RuntimeError, "Stale Player.*Pause"):
                report()

    def test_report_rejects_new_unclassified_supporting_header_declaration(self):
        original_headers = swift_coverage.installed_headers
        with tempfile.TemporaryDirectory() as directory:
            replacement = pathlib.Path(directory) / "tracks.h"
            source = (swift_coverage.PLAYER_HEADER.parent / "tracks.h").read_text(
                encoding="utf-8"
            )
            replacement.write_text(
                source
                + "\nnamespace umbra::player {\n"
                + "struct SwiftCoverageUnclassifiedTrack {};\n}\n",
                encoding="utf-8",
            )

            def headers(root):
                for name, header in original_headers(root):
                    yield name, replacement if name == "umbra/player/tracks.h" else header

            with mock.patch.object(swift_coverage, "installed_headers", side_effect=headers):
                with self.assertRaisesRegex(
                    RuntimeError,
                    "Unclassified installed Player declarations: .*SwiftCoverageUnclassifiedTrack",
                ):
                    report()

    def test_report_rejects_stale_public_type_classifications(self):
        with mock.patch.dict(
            swift_coverage.EXTRA_PUBLIC_TYPES,
            {"SwiftCoverageRemovedType": "Excluded because it is no longer public."},
        ):
            with self.assertRaisesRegex(
                RuntimeError,
                "Stale public type classifications: SwiftCoverageRemovedType",
            ):
                report()


if __name__ == "__main__":
    unittest.main()
