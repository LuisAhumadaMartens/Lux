import json
import pathlib
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import sample_app

ROOT = sample_app.ROOT


class CheckTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = pathlib.Path(temporary.name)
        self.app = self.root / sample_app.APP
        shutil.copytree(ROOT / sample_app.APP, self.app,
                        ignore=shutil.ignore_patterns("Generated"))
        self.project = self.app / "LuxSample.xcodeproj/project.pbxproj"

    def write(self, name, text):
        path = self.app / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def edit_project(self, old, new):
        text = self.project.read_text(encoding="utf-8")
        self.assertIn(old, text)
        self.project.write_text(text.replace(old, new, 1), encoding="utf-8")

    def problems(self):
        return "\n".join(sample_app.check(self.root))

    def test_the_committed_app_passes(self):
        self.assertEqual(sample_app.check(ROOT), [])
        self.assertEqual(self.problems(), "")

    def test_an_import_outside_the_public_products_fails(self):
        for statement in ("import Lux", "import AVFoundation",
                          "@testable import LuxInternals",
                          "import class AVKit.AVRoutePickerView"):
            with self.subTest(statement=statement):
                self.write("Sources/Extra.swift", statement + "\n")
                self.assertIn("Sources/Extra.swift: imports", self.problems())

    def test_ui_tests_may_import_test_frameworks_and_the_app_may_not(self):
        self.write("UITests/Extra.swift", "import XCTest\nimport Network\n")
        self.assertEqual(self.problems(), "")
        self.write("Sources/Extra.swift", "import XCTest\n")
        self.assertIn("imports XCTest", self.problems())

    def test_playback_streaming_and_ad_logic_fails_with_its_line(self):
        for code in ("let player = AVPlayer()", "URLSession.shared",
                     "IMAAdsLoader()", "lux_player_create(nil, nil)",
                     'let tag = "#EXT-X-MEDIA"', "view.layer.sublayers",
                     "var output: AVSampleBufferDisplayLayer"):
            with self.subTest(code=code):
                self.write("Sources/Extra.swift", "import Foundation\n" + code + "\n")
                self.assertIn("Sources/Extra.swift:2:", self.problems())

    def test_another_package_product_fails(self):
        self.edit_project("productName = LuxPlayerUI;", "productName = LuxInternals;")
        self.assertIn("package product LuxInternals", self.problems())

    def test_another_package_fails(self):
        self.edit_project("relativePath = ../../../build/apple/swiftpm-consumer;",
                          "relativePath = ../../../penumbra/apple;")
        self.assertIn("must reference only the Swift package", self.problems())
        self.edit_project("isa = XCLocalSwiftPackageReference;",
                          "isa = XCRemoteSwiftPackageReference;")
        self.assertIn("remote Swift package", self.problems())

    def test_native_code_binaries_and_linker_flags_fail(self):
        self.write("Sources/Workaround.mm", "int value;\n")
        self.assertIn("native code and binaries", self.problems())
        (self.app / "Sources/Workaround.mm").unlink()
        self.edit_project("path = LoopbackServer.swift;",
                          "path = ../Lux.xcframework;")
        self.assertIn("links or compiles ../Lux.xcframework", self.problems())
        self.edit_project("ALWAYS_SEARCH_USER_PATHS = NO;",
                          "OTHER_LDFLAGS = -lc++;")
        self.assertIn("linker flags", self.problems())

    def test_a_missing_project_fails(self):
        self.project.unlink()
        self.assertIn("no Xcode project", self.problems())


class PrepareTest(unittest.TestCase):
    def test_the_catalogue_holds_playable_unprotected_manifest_entries(self):
        entries = sample_app.catalogue()
        ids = [entry["id"] for entry in entries]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertIn("apple-bipbop-advanced-hls", ids)
        self.assertIn("akamai-bbb-30fps-dash", ids)
        for entry in entries:
            self.assertTrue(entry["url"].split("?")[0].endswith(sample_app.PLAYABLE_SUFFIXES))
            self.assertFalse(sample_app.PROTECTED_TAGS.intersection(entry["tags"]))

    def test_the_settings_come_from_the_schema_for_apple_platforms(self):
        descriptors = {entry["key"]: entry for entry in sample_app.settings()}
        self.assertEqual(descriptors["ui.controls.auto_hide_ms"]["platforms"], ["ios", "tvos"])
        self.assertTrue(descriptors["ui.controls.auto_hide_ms"]["rangeMessage"])
        for descriptor in descriptors.values():
            self.assertTrue(set(descriptor["platforms"]) <= {"ios", "tvos"})
            if descriptor["control"] == "select":
                self.assertTrue(descriptor["values"], descriptor["key"])
        self.assertEqual(
            [key for key, value in descriptors.items() if value["secret"]],
            ["network.srt.streamid"])

    def test_the_catalogue_preserves_manifest_mirrors_in_order(self):
        import manifest

        catalogue = {entry["id"]: entry for entry in sample_app.catalogue()}
        entries = manifest.load(ROOT / "test/conformance/manifest.yaml", ROOT)["entries"]
        fixture = next(entry for entry in entries if entry["id"] == "tears-of-steel-720p-h264-mp3-mov")
        urls = fixture["urls"]
        self.assertGreater(len(urls), 1)
        stream = catalogue[fixture["id"]]
        self.assertEqual([stream["url"], *stream["mirrors"]], urls)

    def test_prepare_replaces_the_generated_resources(self):
        with tempfile.TemporaryDirectory() as temporary:
            output = pathlib.Path(temporary) / "Generated"
            output.mkdir()
            (output / "stale.txt").write_text("old", encoding="utf-8")

            self.assertEqual(sample_app.prepare(output=output), output)

            self.assertFalse((output / "stale.txt").exists())
            self.assertTrue(json.loads((output / "catalogue.json").read_text("utf-8")))
            self.assertTrue(json.loads((output / "settings.json").read_text("utf-8")))
            self.assertTrue((output / "LuxIcons.xcassets/Contents.json").is_file())
            self.assertTrue((output / "icon_tokens.json").is_file())
            self.assertTrue((output / "Fixtures/master.m3u8").is_file())
            self.assertFalse((output / "Fixtures/generate.sh").exists())


class FixtureTest(unittest.TestCase):
    def test_every_file_the_playlists_name_is_committed(self):
        fixtures = ROOT / "test/fixtures/apple_sample"
        for playlist in fixtures.glob("*.m3u8"):
            for line in playlist.read_text(encoding="utf-8").splitlines():
                name = None
                if line and not line.startswith("#"):
                    name = line
                elif 'URI="' in line:
                    name = line.split('URI="')[1].split('"')[0]
                if name:
                    self.assertTrue((fixtures / name).is_file(), f"{playlist.name}: {name}")


if __name__ == "__main__":
    unittest.main()
