import json
import pathlib
import re
import shutil
import sys
import tempfile
import unittest
import xml.etree.ElementTree

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import sample_app
import tv_icons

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
            self.assertTrue((output / "TVIcons.xcassets" /
                             f"{tv_icons.BRAND_ASSETS}.brandassets/Contents.json").is_file())
            self.assertTrue((output / "Fixtures/master.m3u8").is_file())
            clip = pathlib.Path("test/fixtures/apple_sample/progressive-h264-mp3.mov")
            self.assertEqual((output / "Fixtures" / clip.name).read_bytes(),
                             (ROOT / clip).read_bytes())
            self.assertFalse((output / "Fixtures/generate.sh").exists())
            self.assertFalse((output / "Fixtures/generate_progressive.sh").exists())


SVG = "{http://www.w3.org/2000/svg}"


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def shapes(element):
    return [polygon.attrib for polygon in element.iter(f"{SVG}polygon")]


class TvIconsTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.output = pathlib.Path(temporary.name)
        tv_icons.main(["--output", str(self.output)])
        self.brand = self.output / f"{tv_icons.BRAND_ASSETS}.brandassets"
        self.assets = read_json(self.brand / "Contents.json")["assets"]
        self.mark = shapes(xml.etree.ElementTree.parse(ROOT / tv_icons.MARK).getroot())

    def artwork(self, image_set, size):
        images = read_json(image_set / "Contents.json")["images"]
        self.assertEqual(images, [{"filename": "image.svg", "idiom": "tv"}])
        svg = xml.etree.ElementTree.parse(image_set / "image.svg").getroot()
        width, height = size.split("x")
        self.assertEqual((svg.get("width"), svg.get("height"), svg.get("viewBox")),
                         (width, height, f"0 0 {width} {height}"))
        return svg

    def assert_plate(self, svg):
        self.assertEqual(svg[0].tag, f"{SVG}rect")
        self.assertEqual((svg[0].get("width"), svg[0].get("height"), svg[0].get("fill")),
                         (svg.get("width"), svg.get("height"), tv_icons.PLATE))

    def test_the_catalogue_holds_both_icon_sizes_and_top_shelf_images(self):
        self.assertEqual(
            [(asset["role"], asset["size"]) for asset in self.assets],
            [("primary-app-icon", "400x240"), ("primary-app-icon", "1280x768"),
             ("top-shelf-image", "1920x720"), ("top-shelf-image-wide", "2320x720")])
        for contents in self.output.rglob("Contents.json"):
            self.assertEqual(read_json(contents)["info"], tv_icons.INFO)

    def test_each_icon_keeps_the_mark_in_front_of_an_opaque_backplate(self):
        for asset in self.assets[:2]:
            stack = self.brand / asset["filename"]
            layers = [layer["filename"]
                      for layer in read_json(stack / "Contents.json")["layers"]]
            self.assertEqual(layers, ["Foreground.imagestacklayer",
                                      "Background.imagestacklayer"])
            front, back = (self.artwork(stack / layer / "Content.imageset", asset["size"])
                           for layer in layers)
            self.assertEqual(shapes(front), self.mark)
            self.assertFalse(list(front.iter(f"{SVG}rect")))
            self.assert_plate(back)
            self.assertFalse(shapes(back))

    def test_each_top_shelf_image_is_the_mark_on_an_opaque_backplate(self):
        for asset in self.assets[2:]:
            svg = self.artwork(self.brand / asset["filename"], asset["size"])
            self.assert_plate(svg)
            self.assertEqual(shapes(svg), self.mark)

    def test_the_sample_app_compiles_the_catalogue_for_apple_tv_only(self):
        project = (ROOT / sample_app.APP / "LuxSample.xcodeproj/project.pbxproj").read_text(
            encoding="utf-8")
        self.assertIn('"ASSETCATALOG_COMPILER_APPICON_NAME[sdk=appletv*]" = '
                      f'"{tv_icons.BRAND_ASSETS}";', project)
        reference = re.search(r"(\w+) = \{ isa = PBXFileReference;[^}]*path = TVIcons\.xcassets;",
                              project)
        build_file = re.search(r"(\w+) = \{ isa = PBXBuildFile; fileRef = "
                               rf"{reference.group(1)}; platformFilters = \(tvos, \); \}};", project)
        resources = re.findall(r"isa = PBXResourcesBuildPhase; files = \(([^)]*)\)", project)
        self.assertEqual(
            sum(build_file.group(1) in files.split(", ") for files in resources), 1)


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
